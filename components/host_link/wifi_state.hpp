#ifndef OBD2_WIFI_STATE_HPP
#define OBD2_WIFI_STATE_HPP
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host_link/wireless.hpp"
#include "recovery.hpp"

#include <atomic>
#include <cstdint>
namespace obd2::link::detail {
inline constexpr std::uint32_t kSocketTimeoutMs = 2000;
inline constexpr auto* kLifecycleEvent = "host_link_barrier";
struct WifiState {
    std::atomic<std::uint32_t> session{0};
    std::atomic<std::uint32_t> address{0};
    std::atomic<int> client{-1};
    std::atomic<bool> client_lost{false};
    std::atomic<std::uint32_t> client_generation{0};
    bool websocket{false};
    RecoveryWindow recovery{};
    std::atomic<bool> configured{false};
    std::atomic<bool> enabled{false};
    bool initialized{false};
    std::atomic<bool> failed{false};
    std::atomic<int> listener{-1};
    esp_netif_t* ap_netif{nullptr};
    SemaphoreHandle_t socket_lock{nullptr};
    SemaphoreHandle_t barrier{nullptr};
    ParallelClient parallel_handler{nullptr};
    std::atomic<std::uint32_t> generation{0};
    ReceiveBytes handler{nullptr};
};
[[nodiscard]] WifiState& wifi_state();
[[nodiscard]] esp_err_t initialize_radio();
[[nodiscard]] esp_err_t start_web_server();
[[nodiscard]] bool claim_client(TcpConnection connection, bool websocket, std::uint32_t ticket = 0);
[[nodiscard]] bool configure_client(int socket);
void close_client(int socket);
void interrupt_client(int socket);
void disconnect_stale_client();
void serve_primary(TcpConnection connection);
void serve_parallel(TcpConnection connection);
[[nodiscard]] bool dispatch_client(TcpConnection connection);
void server_task(void* argument);
}
#endif
