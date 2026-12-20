#include "disconnect.hpp"

#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/projdefs.h"
#include "freertos/semphr.h"
#include "http_parser.h"
#include "recovery.hpp"
#include "remote.hpp"
#include "wifi_state.hpp"

#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>

namespace obd2::link::detail {
namespace {
std::string header(httpd_req_t* request, const char* name) {
    constexpr std::size_t kLimit = 32;
    std::array<char, kLimit> value{};
    if (httpd_req_get_hdr_value_len(request, name) == 0) {
        return {};
    }
    return httpd_req_get_hdr_value_str(request, name, value.data(), value.size()) == ESP_OK
               ? value.data()
               : "unknown";
}

void retire_websocket(httpd_handle_t server, int socket) {
    // Application close code 4001 tells Apps to stop automatic reconnects.
    constexpr std::uint16_t kReplaced = 4001;
    constexpr unsigned kByteBits = 8;
    std::array<std::uint8_t, sizeof(kReplaced)> payload{
        static_cast<std::uint8_t>(kReplaced >> kByteBits), static_cast<std::uint8_t>(kReplaced)};
    httpd_ws_frame_t frame{};
    frame.type = HTTPD_WS_TYPE_CLOSE;
    frame.payload = payload.data();
    frame.len = payload.size();
    static_cast<void>(httpd_ws_send_frame_async(server, socket, &frame));
    if (httpd_sess_trigger_close(server, socket) != ESP_OK) {
        interrupt_client(socket);
    }
}

bool disconnect_commands(httpd_handle_t server, std::uint32_t ticket) {
    auto& state = wifi_state();
    if (xSemaphoreTake(state.socket_lock, pdMS_TO_TICKS(kSocketTimeoutMs)) != pdTRUE) {
        return false;
    }
    // Both raw TCP workers check the generation. The socket owner still
    // performs close(), so a recycled descriptor cannot close a new client.
    pause_remote();
    ++state.generation;
    const int kClient = state.client.load();
    if (kClient >= 0) {
        if (state.websocket) {
            retire_websocket(server, kClient);
        } else {
            interrupt_client(kClient);
        }
    }
    state.recovery.reserve(ticket, std::chrono::microseconds{esp_timer_get_time()});
    xSemaphoreGive(state.socket_lock);
    return true;
}
}

std::uint32_t recovery_ticket(httpd_req_t* request) {
    constexpr std::string_view kPrefix = "/ws?claim=";
    const std::string_view kUri{&request->uri[0]};
    if (!kUri.starts_with(kPrefix)) {
        return 0;
    }
    const auto kDigits = kUri.substr(kPrefix.size());
    const auto* const kEnd = std::to_address(kDigits.end());
    std::uint32_t value{};
    const auto kResult = std::from_chars(std::to_address(kDigits.begin()), kEnd, value);
    return kResult.ec == std::errc{} && kResult.ptr == kEnd ? value : 0;
}

esp_err_t disconnect_page(httpd_req_t* request) {
    if (request->method != HTTP_POST || request->content_len != 0 ||
        !recovery_navigation(header(request, "Sec-Fetch-Dest"), header(request, "Sec-Purpose"),
                             header(request, "Sec-Fetch-Mode")) ||
        httpd_req_get_hdr_value_len(request, "Purpose") != 0 ||
        httpd_req_get_hdr_value_len(request, "X-Moz") != 0) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "Open this page directly");
    }
    const auto kTicket = esp_random() | 1U;
    const auto kCookie =
        "obd_claim=" + std::to_string(kTicket) + "; Max-Age=10; Path=/; SameSite=Lax";
    if (!disconnect_commands(request->handle, kTicket)) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Try again");
    }
    if (httpd_resp_set_status(request, "303 See Other") != ESP_OK ||
        httpd_resp_set_hdr(request, "Location", "/") != ESP_OK ||
        httpd_resp_set_hdr(request, "Cache-Control", "no-store") != ESP_OK ||
        httpd_resp_set_hdr(request, "Set-Cookie", kCookie.c_str()) != ESP_OK ||
        httpd_resp_set_hdr(request, "Connection", "close") != ESP_OK) {
        return ESP_FAIL;
    }
    const auto kResult = httpd_resp_send(request, nullptr, 0);
    static_cast<void>(httpd_sess_trigger_close(request->handle, httpd_req_to_sockfd(request)));
    return kResult;
}
}
