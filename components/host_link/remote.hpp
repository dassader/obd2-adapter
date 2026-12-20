#ifndef OBD2_REMOTE_HPP
#define OBD2_REMOTE_HPP

#include "host_link/wireless.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace obd2::link::detail {
inline constexpr std::size_t kUrlBytes = 256;
inline constexpr std::size_t kHostBytes = 128;
struct RemoteTarget {
    std::array<char, kHostBytes> host{};
    std::uint16_t port{};
    bool secure{};
    std::array<char, kUrlBytes> url{};
    std::size_t path{};
    std::uint32_t revision{};
};
[[nodiscard]] RemoteTarget remote_target();
[[nodiscard]] std::uint32_t remote_revision();
void remote_connected(std::uint32_t revision);
[[nodiscard]] std::uint32_t remote_seconds();
struct RemoteBytes {
    std::size_t received{};
    std::size_t sent{};
};
void remote_traffic(std::uint32_t revision, RemoteBytes bytes);
[[nodiscard]] bool remote_active();
void pause_remote();
void refresh_remote();
void serve_remote(TcpConnection connection);
}
#endif
