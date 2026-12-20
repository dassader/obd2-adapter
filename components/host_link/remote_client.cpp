#include "esp_crt_bundle.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"
#include "host_link/remote.hpp"
#include "host_link/wireless.hpp"
#include "remote.hpp"
#include "wifi_state.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace obd2::link::detail {
namespace {
constexpr int kTimeoutMs = 2000;
constexpr int kIdleSeconds = 15;
constexpr int kProbeSeconds = 5;
constexpr int kProbes = 3;

class WebSocket final : public RemoteChannel {
  public:
    WebSocket(const RemoteTarget& target, std::uint32_t generation)
        : revision_(target.revision), generation_(generation),
          parent_(target.secure ? esp_transport_ssl_init() : esp_transport_tcp_init()) {}
    WebSocket(const WebSocket&) = delete;
    WebSocket& operator=(const WebSocket&) = delete;
    WebSocket(WebSocket&&) = delete;
    WebSocket& operator=(WebSocket&&) = delete;
    ~WebSocket() override {
        static_cast<void>(esp_transport_destroy(socket_));
        static_cast<void>(esp_transport_destroy(parent_));
    }
    bool connect(const RemoteTarget& target) {
        if (socket_ == nullptr || !active()) {
            return false;
        }
        if (target.secure) {
            esp_transport_ssl_crt_bundle_attach(parent_, esp_crt_bundle_attach);
            esp_transport_ssl_set_keep_alive(parent_, &keep_alive_);
        } else {
            esp_transport_tcp_set_keep_alive(parent_, &keep_alive_);
        }
        const auto kPath = std::string_view{target.url.data()}.substr(target.path);
        esp_transport_ws_config_t config{};
        config.ws_path = kPath.empty() ? "/" : kPath.data();
        if (esp_transport_ws_set_config(socket_, &config) != ESP_OK) {
            return false;
        }
        constexpr int kUpgrade = 101;
        return esp_transport_connect(socket_, target.host.data(), target.port, kTimeoutMs) == 0 &&
               esp_transport_ws_get_upgrade_request_status(socket_) == kUpgrade && active();
    }
    [[nodiscard]] bool active() const override {
        return revision_ == remote_revision() && tcp_network_active(generation_) &&
               mode() == Mode::kStation;
    }
    int receive(std::span<char> bytes) override {
        const int kReady = esp_transport_poll_read(socket_, 0);
        if (kReady <= 0) {
            return kReady;
        }
        // The transport handles ping/pong internally. Never pass control frames to CAN.
        const int kRead =
            esp_transport_read(socket_, bytes.data(), static_cast<int>(bytes.size()), kTimeoutMs);
        if (kRead > 0) {
            remote_traffic(revision_, {.received = static_cast<std::size_t>(kRead)});
        }
        return active() ? kRead : -1;
    }
    bool send(std::span<char> bytes) override {
        if (!active() || bytes.empty()) {
            return active();
        }
        const auto kLength = static_cast<int>(bytes.size());
        if (esp_transport_write(socket_, bytes.data(), kLength, kTimeoutMs) != kLength) {
            return false;
        }
        remote_traffic(revision_, {.sent = bytes.size()});
        return true;
    }
    [[nodiscard]] bool wait(unsigned timeout_us) const override {
        constexpr unsigned kUsPerMs = 1000;
        return active() &&
               esp_transport_poll_read(socket_, static_cast<int>(timeout_us / kUsPerMs)) >= 0;
    }

  private:
    std::uint32_t revision_;
    std::uint32_t generation_;
    esp_transport_keep_alive_t keep_alive_{.keep_alive_enable = true,
                                           .keep_alive_idle = kIdleSeconds,
                                           .keep_alive_interval = kProbeSeconds,
                                           .keep_alive_count = kProbes};
    esp_transport_handle_t parent_;
    esp_transport_handle_t socket_{esp_transport_ws_init(parent_)};
};
}

std::uint32_t remote_seconds() {
    constexpr std::int64_t kMicrosPerSecond = 1000000;
    return static_cast<std::uint32_t>(esp_timer_get_time() / kMicrosPerSecond);
}

void serve_remote(TcpConnection connection) {
    const auto kTarget = remote_target();
    WebSocket channel{kTarget, connection.generation};
    if (channel.connect(kTarget)) {
        connection.remote = &channel;
        remote_connected(kTarget.revision);
        wifi_state().parallel_handler(connection);
        remote_connected(0);
    }
}
}
