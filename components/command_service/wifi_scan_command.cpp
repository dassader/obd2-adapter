#include "wifi_scan_command.hpp"

#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "esp_err.h"
#include "host_link/wifi_scan.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace obd2 {
namespace {
constexpr std::string_view kHex = "0123456789ABCDEF";
std::string escaped_byte(unsigned char byte) {
    if (byte < ' ' || byte > '~') {
        constexpr unsigned int kNibbleBits = 4;
        constexpr unsigned int kNibbleMask = 0xF;
        return std::string{"\\x"} + kHex[byte >> kNibbleBits] + kHex[byte & kNibbleMask];
    }
    const auto kCharacter = static_cast<char>(byte);
    const bool kEscape = byte == '\\' || byte == '"' || byte == ',';
    return kEscape ? std::string{"\\"} + kCharacter : std::string(1, kCharacter);
}
std::string address_text(const std::array<std::uint8_t, link::kBssidLength>& address) {
    constexpr unsigned int kNibbleBits = 4;
    constexpr unsigned int kNibbleMask = 0xF;
    std::string result;
    for (const auto kByte : address) {
        if (!result.empty()) {
            result += ':';
        }
        result += kHex[kByte >> kNibbleBits];
        result += kHex[kByte & kNibbleMask];
    }
    return result;
}
bool network_line(cmd::Replies& replies, const link::WifiNetwork& network) {
    const auto kLine = "+CWLAP:(" + std::to_string(network.security) + ",\"" +
                       escaped_ssid(network.ssid.data()) + "\"," + std::to_string(network.rssi) +
                       ",\"" + address_text(network.bssid) + "\"," +
                       std::to_string(network.channel) + ")";
    return replies.write(cmd::ReplyKind::kData, kLine);
}
}
std::string escaped_ssid(std::string_view text) {
    std::string result;
    for (const unsigned char kByte : text) {
        result += escaped_byte(kByte);
    }
    return result;
}
cmd::Execution wifi_scan_command(cmd::Replies& replies) {
    link::WifiScan scan;
    if (link::scan_wifi(scan) != ESP_OK) {
        return {.kind = cmd::ReplyKind::kError,
                .delivered = replies.write(cmd::ReplyKind::kError, "ERROR")};
    }
    for (const auto& network : std::span{scan.networks}.first(scan.count)) {
        if (!network_line(replies, network)) {
            return {.kind = cmd::ReplyKind::kData, .delivered = false};
        }
    }
    return {.kind = cmd::ReplyKind::kData, .delivered = replies.write(cmd::ReplyKind::kOk, "OK")};
}
}
