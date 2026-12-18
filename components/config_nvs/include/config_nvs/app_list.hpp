#ifndef OBD2_CONFIG_NVS_APP_LIST_HPP
#define OBD2_CONFIG_NVS_APP_LIST_HPP

#include <array>
#include <cstddef>
#include <span>

namespace obd2::config {
// Hex-encoded AT+APPS plus CR must fit in a single 4096-byte WebSocket frame.
inline constexpr std::size_t kMaxAppBytes = 2000;
using AppList = std::array<char, kMaxAppBytes + 1>;
[[nodiscard]] bool load_apps(std::span<char, kMaxAppBytes + 1> apps);
[[nodiscard]] bool store_apps(const AppList& apps);
}
#endif
