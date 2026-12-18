#include "protocol_status.hpp"

#include "can_core/timing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>

namespace obd2::cmd {
namespace {
Execution answer(Replies& replies, ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies.write(kind, text)};
}

Execution write_description(std::string_view text, Replies& replies) {
    return answer(replies, ReplyKind::kData, text);
}

constexpr std::array kHexDigits{'0', '1', '2', '3', '4', '5', '6', '7',
                                '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};
constexpr std::size_t kAutomaticNumberSize = 2;

class ProtocolText {
  public:
    void append(std::string_view text) {
        if (!valid_ || text.size() > bytes_.size() - length_) {
            valid_ = false;
            return;
        }
        std::ranges::copy(text, std::span{bytes_}.subspan(length_).begin());
        length_ += text.size();
    }
    void decimal(std::uint32_t value) {
        constexpr std::size_t kDigits = std::numeric_limits<std::uint32_t>::digits10 + 1;
        std::array<char, kDigits> digits{};
        const auto kConverted = std::to_chars(digits.data(), std::to_address(digits.end()), value);
        if (kConverted.ec != std::errc{}) {
            valid_ = false;
            return;
        }
        append({digits.data(),
                static_cast<std::size_t>(std::distance(digits.data(), kConverted.ptr))});
    }
    [[nodiscard]] std::optional<std::string_view> view() const {
        return valid_ ? std::optional{std::string_view{bytes_.data(), length_}} : std::nullopt;
    }

  private:
    static constexpr std::size_t kCapacity = 80;
    std::array<char, kCapacity> bytes_{};
    std::size_t length_{};
    bool valid_{true};
};

void kilobits(ProtocolText& text, std::uint32_t rate) {
    constexpr std::uint32_t kBitsPerKilobit = 1000;
    constexpr std::uint32_t kHundreds = 100;
    constexpr std::uint32_t kDecimalBase = 10;
    text.decimal(rate / kBitsPerKilobit);
    auto fraction = rate % kBitsPerKilobit;
    if (fraction == 0) {
        return;
    }
    text.append(".");
    if (fraction < kHundreds) {
        text.append("0");
    }
    if (fraction < kDecimalBase) {
        text.append("0");
    }
    while (fraction % kDecimalBase == 0) {
        fraction /= kDecimalBase;
    }
    text.decimal(fraction);
}

std::string_view at_status_name(const ProtocolPreset& preset) {
    if (preset.id == NativePreset::kUser1) {
        return "USER1";
    }
    if (preset.id == NativePreset::kUser2) {
        return "USER2";
    }
    if (preset.j1939_protocol) {
        return "SAE J1939";
    }
    return preset.transport == CanTransport::kIsoTp ? "ISO 15765-4" : "ISO 11898";
}

std::string_view native_status_name(const ProtocolPreset& preset) {
    if (preset.j1939_protocol) {
        return "J1939";
    }
    return preset.transport == CanTransport::kIsoTp ? "ISO 15765" : "ISO 11898";
}

void append_rate(ProtocolText& text, std::optional<std::uint32_t> rate) {
    if (rate) {
        kilobits(text, *rate);
    } else {
        text.append("?");
    }
}

void at_description(ProtocolText& text, const ProtocolPreset& preset,
                    std::optional<std::uint32_t> rate, bool mark_origin) {
    text.append(at_status_name(preset));
    text.append(preset.extended ? " (CAN 29/" : " (CAN 11/");
    append_rate(text, rate);
    text.append(mark_origin ? ") [AT]" : ")");
}

void selected_description(ProtocolText& text, const SelectedProtocol& selected, bool legacy) {
    const auto kRate = selected.timing_configured
                           ? std::optional{selected.preset.display_bitrate.value_or(
                                 can::rounded_bitrate(selected.options.timing))}
                           : std::nullopt;
    if (legacy || selected.origin == ProtocolOrigin::kAt) {
        at_description(text, selected.preset, kRate, !legacy);
        return;
    }
    text.append(selected.preset.id == NativePreset::kMsCanRaw11 ? "MS CAN (" : "HS CAN (");
    text.append(native_status_name(selected.preset));
    text.append(", ");
    append_rate(text, kRate);
    text.append(selected.preset.extended ? "K/29B)" : "K/11B)");
}

Execution finish_description(const ProtocolText& text, Replies& replies) {
    const auto kText = text.view();
    return kText ? write_description(*kText, replies) : answer(replies, ReplyKind::kError, "?");
}

std::optional<ProtocolPreset> preferred_can_preset(std::uint8_t number, const State& state) {
    if (number == kAtJ1939Protocol) {
        return legacy_j1939_atsp_preset();
    }
    if (number == kAtUser1Protocol) {
        return user_can_preset(number,
                               {.options = state.user1_options, .divisor = state.user1_divisor});
    }
    if (number == kAtUser2Protocol) {
        return user_can_preset(number,
                               {.options = state.user2_options, .divisor = state.user2_divisor});
    }
    return at_can_preset(number);
}

Execution unselected_legacy_description(const State& state, Replies& replies) {
    const bool kAutomatic = state.protocol_selection == ProtocolSelection::kAutomatic;
    const auto kNumber =
        kAutomatic ? state.automatic_start.value_or(0) : state.unsupported_protocol.value_or(0);
    if (kNumber == 0) {
        return write_description(kAutomatic ? "AUTO" : "NONE", replies);
    }
    ProtocolText text;
    if (kAutomatic) {
        text.append("AUTO, ");
    }

    constexpr std::array kNonCanNames{
        "AUTO",       "SAE J1850 PWM",           "SAE J1850 VPW",
        "ISO 9141-2", "ISO 14230-4 (KWP 5BAUD)", "ISO 14230-4 (KWP FAST)"};
    if (kNumber < kNonCanNames.size()) {
        text.append(kNonCanNames.at(kNumber));
    } else if (const auto kPreset = preferred_can_preset(kNumber, state)) {

        at_description(
            text, *kPreset,
            kPreset->display_bitrate ? kPreset->display_bitrate : kPreset->default_bitrate, false);
    } else {
        return answer(replies, ReplyKind::kError, "?");
    }
    return finish_description(text, replies);
}

Execution protocol_description(const State& state, Replies& replies, bool legacy) {
    if (legacy && !state.protocol) {
        return unselected_legacy_description(state, replies);
    }
    if (!state.protocol) {
        if (state.protocol_selection == ProtocolSelection::kAutomatic) {
            return write_description("AUTO", replies);
        }
        return write_description(state.unsupported_protocol ? "UNSUPPORTED [AT]" : "NONE", replies);
    }

    const auto kSelected = preview_user_selection(state, state.protocol->options.timing.clock_hz);
    if (!kSelected) {
        return answer(replies, ReplyKind::kError, "?");
    }
    ProtocolText text;
    if (state.protocol_selection == ProtocolSelection::kAutomatic) {
        text.append("AUTO, ");
    }
    selected_description(text, *kSelected, legacy);
    return finish_description(text, replies);
}

std::optional<std::uint8_t> legacy_protocol_number(const ProtocolPreset& preset) {

    switch (preset.id) {
    case NativePreset::kIso11At500K:
        return kAtCan11At500K;
    case NativePreset::kIso29At500K:
        return kAtCan29At500K;
    case NativePreset::kIso11At250K:
        return kAtCan11At250K;
    case NativePreset::kIso29At250K:
        return kAtCan29At250K;
    case NativePreset::kUser1:
        return kAtUser1Protocol;
    case NativePreset::kUser2:
        return kAtUser2Protocol;
    case NativePreset::kJ1939Extended:
        return kAtJ1939Protocol;
    case NativePreset::kJ1939Standard:
    case NativePreset::kMsCanRaw11:
    case NativePreset::kRaw11:
    case NativePreset::kRaw29:
    default:
        return std::nullopt;
    }
}

Execution legacy_number(const State& state, Replies& replies) {
    const bool kAutomatic = state.protocol_selection == ProtocolSelection::kAutomatic;
    auto number = state.unsupported_protocol;
    if (state.protocol) {
        number = legacy_protocol_number(state.protocol->preset);
    } else if (kAutomatic) {
        number = state.automatic_start.value_or(0);
    }
    if (!number || *number >= kHexDigits.size()) {

        return answer(replies, ReplyKind::kError, "?");
    }
    const char kDigit = kHexDigits.at(*number);
    if (!kAutomatic) {
        return write_description(std::string_view{&kDigit, 1}, replies);
    }
    const std::array<char, kAutomaticNumberSize> kText{'A', kDigit};
    return write_description(std::string_view{kText.data(), kText.size()}, replies);
}
}

std::optional<Execution> apply_protocol_status(std::string_view command, const State& state,
                                               Replies& replies) {
    if (command != "ATDP" && command != "ATDPN" && command != "STPRS") {
        return std::nullopt;
    }
    return command == "ATDPN" ? legacy_number(state, replies)
                              : protocol_description(state, replies, command == "ATDP");
}
}
