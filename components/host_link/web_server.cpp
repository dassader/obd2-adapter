#include "config_nvs/app_list.hpp"
#include "disconnect.hpp"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "freertos/projdefs.h"
#include "freertos/semphr.h"
#include "host_link/wireless.hpp"
#include "http_parser.h"
#include "launcher.hpp"
#include "wifi_state.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace obd2::link::detail {
namespace {
// ESP-IDF appends a 32-bit length directly after the possibly unaligned pack.
extern const char kAppStart asm("_binary_app_html_pack_start");
extern const std::array<std::byte, sizeof(std::int32_t)> kAppLength asm("app_html_pack_length");

esp_err_t send_html(httpd_req_t* request, const char* data, std::size_t size) {
    if (httpd_resp_set_type(request, "text/html; charset=utf-8") != ESP_OK ||
        httpd_resp_set_hdr(request, "Cache-Control", "no-store") != ESP_OK ||
        httpd_resp_set_hdr(request, "X-Frame-Options", "DENY") != ESP_OK ||
        httpd_resp_set_hdr(request, "Connection", "close") != ESP_OK) {
        return ESP_FAIL;
    }
    const auto kResult = httpd_resp_send(request, data, static_cast<std::int32_t>(size));
    static_cast<void>(httpd_sess_trigger_close(request->handle, httpd_req_to_sockfd(request)));
    return kResult;
}

esp_err_t home_page(httpd_req_t* request) {
    if (httpd_resp_set_hdr(request, "Content-Encoding", "gzip") != ESP_OK) {
        return ESP_FAIL;
    }
    return send_html(request, &kAppStart, std::bit_cast<std::uint32_t>(kAppLength));
}

esp_err_t app_page(httpd_req_t* request) {
    const std::string_view kUri{&request->uri[0]};
    const auto kPath = kUri.substr(0, kUri.find('?'));
    const std::unique_ptr<char, decltype(&heap_caps_free)> kBody{
        static_cast<char*>(heap_caps_malloc(kAppPageSize, MALLOC_CAP_8BIT)), heap_caps_free};
    if (!kBody) {
        return ESP_FAIL;
    }
    const auto kSize = render_app({kBody.get(), kAppPageSize}, kPath, config::load_apps);
    if (kSize == 0) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "App not found");
    }
    return send_html(request, kBody.get(), kSize);
}

esp_err_t handshake(httpd_req_t* request) {
    const int kSocket = httpd_req_to_sockfd(request);
    if (!configure_client(kSocket)) {
        return ESP_FAIL;
    }
    if (!claim_client({.socket = kSocket, .generation = wifi_state().generation.load()}, true,
                      recovery_ticket(request))) {
        static_cast<void>(httpd_resp_set_status(request, "503 Service Unavailable"));
        static_cast<void>(httpd_resp_sendstr(request, "Adapter busy"));
        return ESP_FAIL;
    }
    return ESP_OK;
}

// Browsers can reserve idle HTTP sockets before sending a request. Prefer
// evicting those over the command WebSocket when the session table is full.
esp_err_t opened(httpd_handle_t server, [[maybe_unused]] int socket) {
    const int kClient = wifi_state().client.load();
    if (kClient >= 0) {
        static_cast<void>(httpd_sess_update_lru_counter(server, kClient));
    }
    return ESP_OK;
}

void closed([[maybe_unused]] httpd_handle_t server, int socket) {
    close_client(socket);
}

esp_err_t control(httpd_req_t* request, httpd_ws_frame_t& frame) {
    constexpr std::size_t kLimit = 125;
    if (!frame.final || frame.len > kLimit) {
        return ESP_FAIL;
    }
    if (frame.type == HTTPD_WS_TYPE_PONG) {
        return ESP_OK;
    }
    if (frame.type == HTTPD_WS_TYPE_PING) {
        frame.type = HTTPD_WS_TYPE_PONG;
    } else if (frame.type != HTTPD_WS_TYPE_CLOSE) {
        return ESP_FAIL;
    }
    auto& state = wifi_state();
    if (xSemaphoreTake(state.socket_lock, pdMS_TO_TICKS(kSocketTimeoutMs)) != pdTRUE) {
        return ESP_FAIL;
    }
    const auto kResult = httpd_ws_send_frame(request, &frame);
    xSemaphoreGive(state.socket_lock);
    return kResult;
}

bool data_frame(httpd_ws_type_t type) {
    return type == HTTPD_WS_TYPE_TEXT || type == HTTPD_WS_TYPE_BINARY ||
           type == HTTPD_WS_TYPE_CONTINUE;
}
bool forward(std::span<const std::uint8_t> bytes) {
    const void* const kPayload = bytes.data();
    return tcp_session() != 0 &&
           wifi_state().handler({static_cast<const char*>(kPayload), bytes.size()});
}
esp_err_t read_data(httpd_req_t* request, httpd_ws_frame_t& frame, std::span<std::uint8_t> bytes) {
    while (frame.left_len != 0) {
        const auto kCount = std::min(frame.left_len, bytes.size());
        if (httpd_ws_recv_frame_part(request, &frame, bytes.size()) != ESP_OK ||
            !forward(bytes.first(kCount))) {
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}
esp_err_t receive(httpd_req_t* request) {
    auto& state = wifi_state();
    if (httpd_req_to_sockfd(request) != state.client.load()) {
        return ESP_FAIL;
    }
    constexpr std::size_t kChunk = 512;
    constexpr std::size_t kMaxFrame = 4096;
    std::array<std::uint8_t, kChunk> bytes{};
    httpd_ws_frame_t frame{};
    frame.payload = bytes.data();
    if (httpd_ws_recv_frame_part(request, &frame, 0) != ESP_OK || frame.len > kMaxFrame) {
        return ESP_FAIL;
    }
    if (data_frame(frame.type)) {
        return read_data(request, frame, bytes);
    }
    if (frame.left_len != 0 && httpd_ws_recv_frame(request, &frame, bytes.size()) != ESP_OK) {
        return ESP_FAIL;
    }
    return control(request, frame);
}

httpd_config_t server_config() {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = kWebPort;
    config.lru_purge_enable = true;
    config.open_fn = opened;
    config.close_fn = closed;
    constexpr std::size_t kStackBytes = 6144;
    constexpr unsigned kSockets = 3;
    constexpr unsigned kHandlers = 4;
    constexpr unsigned kReadTimeoutSeconds = 3;
    constexpr unsigned kWriteTimeoutSeconds = 2;
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.stack_size = kStackBytes;
    config.max_open_sockets = kSockets;
    config.max_uri_handlers = kHandlers;
    config.recv_wait_timeout = kReadTimeoutSeconds;
    config.send_wait_timeout = kWriteTimeoutSeconds;
    return config;
}
}
esp_err_t start_web_server() {
    const auto kConfig = server_config();
    httpd_handle_t server{};
    if (const auto kError = httpd_start(&server, &kConfig); kError != ESP_OK) {
        return kError;
    }
    httpd_uri_t root{};
    root.uri = "/";
    root.method = HTTP_GET;
    root.handler = home_page;
    auto disconnect = root;
    disconnect.uri = "/disconnect";
    disconnect.method = HTTP_POST;
    disconnect.handler = disconnect_page;
    auto app = root;
    app.uri = "/apps/*";
    app.handler = app_page;
    httpd_uri_t commands{};
    commands.uri = "/ws";
    commands.method = HTTP_GET;
    commands.handler = receive;
    commands.is_websocket = true;
    commands.ws_pre_handshake_cb = handshake;
    commands.handle_ws_control_frames = true;
    if (httpd_register_uri_handler(server, &root) != ESP_OK ||
        httpd_register_uri_handler(server, &disconnect) != ESP_OK ||
        httpd_register_uri_handler(server, &app) != ESP_OK ||
        httpd_register_uri_handler(server, &commands) != ESP_OK) {
        static_cast<void>(httpd_stop(server));
        return ESP_FAIL;
    }
    return ESP_OK;
}
}
