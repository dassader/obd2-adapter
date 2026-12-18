#include "parse_frame.hpp"

#include "cmd_core/numbers.hpp"
#include "lin_core/frame.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::lin {
namespace {
constexpr unsigned kHexWidth = 2;

bool decode(Frame& frame, std::string_view data) {
    if (!frame.publish) {
        const auto kLength = cmd::decimal_number(data);
        if (!kLength || *kLength == 0 || *kLength > kPayload) {
            return false;
        }
        frame.length = static_cast<std::uint8_t>(*kLength);
        return true;
    }
    if (data.empty() || data.size() > kPayload * kHexWidth || data.size() % kHexWidth != 0) {
        return false;
    }
    while (!data.empty()) {
        const auto kByte = cmd::hex_number(data.substr(0, kHexWidth));
        if (!kByte) {
            return false;
        }
        frame.bytes.at(frame.length++) = static_cast<std::uint8_t>(*kByte);
        data.remove_prefix(kHexWidth);
    }
    return true;
}
bool valid_direction(const Frame& frame, Role role) {
    if (frame.id < kRequest) {
        return true;
    }
    const bool kMasterPublishes = frame.publish == (role == Role::kMaster);
    return frame.classic && frame.length == kPayload && kMasterPublishes == (frame.id == kRequest);
}
}
std::optional<std::uint8_t> identifier(std::string_view text) {
    const auto kId = cmd::hex_number(text);
    if (text.size() != kHexWidth || !kId || *kId > kResponse) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>(*kId);
}
std::optional<Frame> parse_frame(std::string_view text, Role role, bool publish) {
    const auto kFirst = text.find(',');
    const auto kId = identifier(text.substr(0, kFirst));
    if (!kId || kFirst == std::string_view::npos) {
        return std::nullopt;
    }
    text.remove_prefix(kFirst + 1);
    const auto kSeparator = text.find(',');
    Frame frame{.id = *kId, .classic = *kId >= kRequest, .publish = publish};
    if (kSeparator != std::string_view::npos) {
        const auto kMode = text.substr(kSeparator + 1);
        if (kMode != "C" && kMode != "E") {
            return std::nullopt;
        }
        frame.classic = kMode == "C";
    }
    if (!decode(frame, text.substr(0, kSeparator)) || !valid_direction(frame, role)) {
        return std::nullopt;
    }
    frame.bytes.at(frame.length) = checksum(frame);
    return frame;
}
}
