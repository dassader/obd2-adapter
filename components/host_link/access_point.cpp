#include "host_link/wireless.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace obd2::link {
bool access_point(Credentials& credentials) {
    constexpr std::uint8_t kLastChannel = 11;
    if (load_credentials(true, credentials) && credentials.channel >= 1 &&
        credentials.channel <= kLastChannel) {
        // Keep the name and channel of an AP saved by pre-WebSocket firmware.
        credentials.password.fill(0);
        credentials.secured = false;
        return true;
    }
    return default_access_point(credentials);
}
bool default_access_point(Credentials& credentials) {
    credentials = {};
    credentials.secured = false;
    const auto kHost = default_hostname();
    if (kHost.front() == 0) {
        return false;
    }
    constexpr std::string_view kPrefix = "OBD2-";
    constexpr std::size_t kSuffixSize = 6;
    std::ranges::copy(kPrefix, credentials.ssid.begin());
    const std::string_view kMac{kHost.data()};
    std::ranges::copy(kMac.substr(kMac.size() - kSuffixSize),
                      std::span{credentials.ssid}.subspan(kPrefix.size()).begin());
    return true;
}
}
