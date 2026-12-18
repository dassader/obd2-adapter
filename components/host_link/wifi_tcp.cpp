#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host_link/wireless.hpp"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "wifi_state.hpp"
#include "ws_reply.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
namespace obd2::link {
using detail::kSocketTimeoutMs;
using detail::wifi_state;
namespace {
constexpr std::uint32_t kRetryMs = 500;
constexpr std::size_t kInputSize = 512;
class WriteDeadline {
  public:
    [[nodiscard]] bool prepare_socket(int client) const;

  private:
    std::uint32_t started_us_{static_cast<std::uint32_t>(esp_timer_get_time())};
};
bool WriteDeadline::prepare_socket(int client) const {
    constexpr std::uint32_t kMicrosPerMillisecond = 1000;
    constexpr std::uint32_t kMicrosPerSecond = 1000000;
    constexpr auto kBudgetUs = kSocketTimeoutMs * kMicrosPerMillisecond;
    const auto kElapsed = static_cast<std::uint32_t>(esp_timer_get_time()) - started_us_;
    if (kElapsed >= kBudgetUs) {
        return false;
    }

    const auto kRemaining =
        ((kBudgetUs - kElapsed + kMicrosPerMillisecond - 1) / kMicrosPerMillisecond) *
        kMicrosPerMillisecond;
    timeval timeout{};
    timeout.tv_sec = static_cast<decltype(timeout.tv_sec)>(kRemaining / kMicrosPerSecond);
    timeout.tv_usec = static_cast<decltype(timeout.tv_usec)>(kRemaining % kMicrosPerSecond);
    return setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == 0;
}

}

void detail::close_client(int socket) {
    auto& state = wifi_state();
    if (xSemaphoreTake(state.socket_lock, portMAX_DELAY) == pdTRUE) {
        if (state.client.load() == socket) {
            state.client = -1;
            ++state.session;
            state.websocket = false;
        }
        xSemaphoreGive(state.socket_lock);
        static_cast<void>(close(socket));
    }
}
void detail::interrupt_client(int socket) {
    static_cast<void>(shutdown(socket, SHUT_RDWR));
}
void detail::serve_primary(TcpConnection connection) {
    const int kClient = connection.socket;
    std::array<char, kInputSize> bytes{};
    for (;;) {
        const auto kCount = recv(kClient, bytes.data(), bytes.size(), 0);
        if (kCount <= 0 || !tcp_network_active(connection.generation) ||
            !wifi_state().handler(std::span{bytes}.first(static_cast<std::size_t>(kCount)))) {
            break;
        }
    }
    close_client(kClient);
}

void detail::serve_parallel(TcpConnection connection) {
    wifi_state().parallel_handler(connection);
    static_cast<void>(close(connection.socket));
}

namespace {
int open_listener() {
    const int kServer = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (kServer < 0) {
        return -1;
    }
    int enable = 1;
    static_cast<void>(setsockopt(kServer, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable)));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(kCommandPort);
    address.sin_addr.s_addr = htonl(INADDR_ANY);

    constexpr int kBacklog = 2;
    if (bind(kServer, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
        listen(kServer, kBacklog) != 0) {
        static_cast<void>(close(kServer));
        return -1;
    }
    return kServer;
}
}
bool detail::configure_client(int socket) {
    constexpr timeval kTimeout{.tv_sec = 2, .tv_usec = 0};
    constexpr int kNoDelay = 1;
    return setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &kTimeout, sizeof(kTimeout)) == 0 &&
           setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, &kNoDelay, sizeof(kNoDelay)) == 0;
}
namespace {
void handle_client(TcpConnection connection) {
    if (!detail::configure_client(connection.socket) || !detail::dispatch_client(connection)) {
        detail::close_client(connection.socket);
    }
}
void accept_clients(int server) {
    while (wifi_state().enabled.load()) {
        const int kClient = accept(server, nullptr, nullptr);
        if (kClient < 0) {
            break;
        }
        handle_client({.socket = kClient, .generation = wifi_state().generation.load()});
    }
}
}
void detail::server_task([[maybe_unused]] void* argument) {
    for (;;) {
        if (!wifi_state().enabled.load()) {
            vTaskDelay(pdMS_TO_TICKS(kRetryMs));
            continue;
        }
        const int kServer = open_listener();
        if (kServer < 0) {
            vTaskDelay(pdMS_TO_TICKS(kRetryMs));
            continue;
        }
        wifi_state().listener = kServer;
        accept_clients(kServer);
        wifi_state().listener = -1;
        static_cast<void>(close(kServer));
    }
}
void register_parallel_client(ParallelClient handler) {
    wifi_state().parallel_handler = handler;
}
bool tcp_network_active(std::uint32_t generation) {
    return wifi_state().enabled.load() && wifi_ipv4() != 0 &&
           wifi_state().generation.load() == generation;
}
std::uint32_t tcp_session() {
    return wifi_state().client_generation.load() == wifi_state().generation.load()
               ? wifi_state().session.load()
               : 0;
}

namespace {
bool send_all(int client, std::string_view text, std::uint32_t epoch,
              const WriteDeadline& deadline) {
    std::size_t offset{};
    while (client >= 0 && epoch == tcp_session() && offset < text.size() &&
           deadline.prepare_socket(client)) {
        const auto kPending = std::span{text}.subspan(offset);
        const auto kCount = send(client, kPending.data(), kPending.size(), 0);
        if (kCount <= 0) {
            break;
        }
        offset += static_cast<std::size_t>(kCount);
    }
    return offset == text.size();
}
}
esp_err_t write_tcp(std::string_view text, std::uint32_t epoch) {
    if (text.size() > detail::kReplyCapacity || epoch == 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    const WriteDeadline kDeadline;
    if (xSemaphoreTake(wifi_state().socket_lock, pdMS_TO_TICKS(kSocketTimeoutMs)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    const int kClient = wifi_state().client.load();
    detail::ReplyFrame frame{};
    if (wifi_state().websocket) {
        text = detail::encode_reply(text, frame);
    }
    const bool kSent = send_all(kClient, text, epoch, kDeadline);
    if (!kSent && kClient >= 0 && epoch == wifi_state().session.load()) {
        detail::interrupt_client(kClient);
    }
    xSemaphoreGive(wifi_state().socket_lock);
    return kSent ? ESP_OK : ESP_FAIL;
}
}
