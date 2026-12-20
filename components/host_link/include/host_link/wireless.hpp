#ifndef OBD2_HOST_LINK_WIRELESS_HPP
#define OBD2_HOST_LINK_WIRELESS_HPP
#include "esp_err.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace obd2::link {
using ReceiveBytes = bool (*)(std::span<const char>);
inline constexpr std::uint16_t kWebPort = 80;
inline constexpr std::uint16_t kCommandPort = 35000;
class RemoteChannel;
struct TcpConnection {
    int socket{-1};
    std::uint32_t generation{};
    RemoteChannel* remote{};
};
using ParallelClient = void (*)(TcpConnection connection);
void register_parallel_client(ParallelClient handler);
[[nodiscard]] bool tcp_network_active(std::uint32_t generation);
enum class Mode : std::uint8_t { kStation = 1, kAccessPoint, kSwitching };
inline constexpr std::size_t kSsidCapacity = 33;
inline constexpr std::size_t kPasswordCapacity = 65;
struct Credentials {
    std::array<char, kSsidCapacity> ssid{};
    std::array<char, kPasswordCapacity> password{};
    std::uint8_t channel{1};
    bool secured{true};
};
[[nodiscard]] esp_err_t start(ReceiveBytes handler);
[[nodiscard]] Mode mode();
[[nodiscard]] std::uint32_t session();
[[nodiscard]] bool ready();
[[nodiscard]] bool client_connected();
inline constexpr std::size_t kHostnameCapacity = 64;
using Hostname = std::array<char, kHostnameCapacity>;
[[nodiscard]] Hostname default_hostname();
[[nodiscard]] Hostname hostname();
[[nodiscard]] bool configure_hostname(std::string_view name);
[[nodiscard]] esp_err_t write(std::string_view text, std::uint32_t epoch);
[[nodiscard]] bool access_point(Credentials& credentials);
[[nodiscard]] bool default_access_point(Credentials& credentials);
[[nodiscard]] bool prepare(Mode target);
[[nodiscard]] bool prepare_station(const Credentials& credentials);
[[nodiscard]] bool configure_ap(const Credentials& credentials);
void commit();
void cancel();
[[nodiscard]] bool load_credentials(bool access_point, Credentials& credentials);
[[nodiscard]] bool store_credentials(bool access_point, const Credentials& credentials);
[[nodiscard]] bool valid_credentials(const Credentials& credentials);
[[nodiscard]] esp_err_t start_tcp_stream(ReceiveBytes handler);
[[nodiscard]] esp_err_t start_wifi(Mode target, const Credentials& credentials);
[[nodiscard]] esp_err_t stop_wifi();
[[nodiscard]] bool wifi_failed();
[[nodiscard]] std::uint32_t wifi_ipv4();
[[nodiscard]] std::uint32_t tcp_session();
[[nodiscard]] esp_err_t write_tcp(std::string_view text, std::uint32_t epoch);
}
#endif
