#include "profile.hpp"

#include <charconv>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>

namespace obd2::board {
namespace {
std::string_view take(std::string_view& text, char delimiter) {
    const auto kEnd = text.find(delimiter);
    const auto kField = text.substr(0, kEnd);
    text.remove_prefix(kEnd == std::string_view::npos ? text.size() : kEnd + 1);
    return kField;
}
bool assign(int& pin, std::string_view value, std::uint32_t& used) {
    auto allowed = kPins;
    while (!allowed.empty()) {
        if (take(allowed, ',') != value) {
            continue;
        }
        const auto kResult =
            std::from_chars(std::to_address(value.begin()), std::to_address(value.end()), pin);
        if (kResult.ec != std::errc{}) {
            return false;
        }
        const auto kBit = std::uint32_t{1} << pin;
        if ((used & kBit) != 0) {
            return false;
        }
        used |= kBit;
        return true;
    }
    return false;
}
bool append(Profile& profile, std::string_view row, std::uint32_t& used) {
    const auto kName = take(row, ',');
    if (kName == "PWM") {
        if (profile.led_count == kLedCount || row == "1" ||
            !assign(profile.leds.at(profile.led_count), row, used)) {
            return false;
        }
        ++profile.led_count;
        return true;
    }
    Pins pins{};
    if (!assign(pins.tx, take(row, ','), used) || !assign(pins.rx, row, used)) {
        return false;
    }
    if (kName == kTwai && profile.can_count < profile.can.size()) {
        profile.can.at(profile.can_count++) = pins;
        return true;
    }
    if (kName == kRmt && profile.lin_count < profile.lin.size()) {
        profile.lin.at(profile.lin_count++) = pins;
        return true;
    }
    return false;
}
}
std::optional<Profile> parse_profile(std::string_view text) {
    if (text.empty() || text.size() > kMaxProfile || text.back() == ';') {
        return std::nullopt;
    }
    Profile result;
    std::uint32_t used{};
    while (!text.empty()) {
        if (!append(result, take(text, ';'), used)) {
            return std::nullopt;
        }
    }
    if (result.can_count == 0 && result.lin_count == 0) {
        return std::nullopt;
    }
    return result;
}
}
