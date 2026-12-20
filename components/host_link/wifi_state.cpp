#include "wifi_state.hpp"

#include "esp_timer.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/semphr.h"
#include "host_link/wireless.hpp"
#include "remote.hpp"

#include <chrono>
#include <cstdint>

namespace obd2::link::detail {
WifiState& wifi_state() {
    static WifiState instance;
    return instance;
}
bool claim_client(TcpConnection connection, bool websocket, std::uint32_t ticket) {
    auto& state = wifi_state();
    if (xSemaphoreTake(state.socket_lock, pdMS_TO_TICKS(kSocketTimeoutMs)) != pdTRUE) {
        return false;
    }
    const bool kAvailable =
        state.client.load() < 0 && mode() != Mode::kSwitching &&
        tcp_network_active(connection.generation) &&
        state.recovery.allows(ticket, std::chrono::microseconds{esp_timer_get_time()});
    if (kAvailable) {
        state.recovery.clear();
        state.websocket = websocket;
        state.client_generation = connection.generation;
        ++state.session;
        state.client = connection.socket;
    }
    xSemaphoreGive(state.socket_lock);
    return kAvailable;
}
void disconnect_stale_client() {
    auto& state = wifi_state();
    if (state.client_lost.exchange(false) &&
        xSemaphoreTake(state.socket_lock, portMAX_DELAY) == pdTRUE) {
        if (state.client.load() >= 0 && state.client_generation.load() != state.generation.load()) {
            interrupt_client(state.client.load());
        }
        xSemaphoreGive(state.socket_lock);
    }
}
}

namespace obd2::link {
bool client_connected() {
    const auto& state = detail::wifi_state();
    return detail::remote_active() ||
           (state.client.load() >= 0 && state.client_generation.load() == state.generation.load());
}
}
