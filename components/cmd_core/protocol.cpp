#include "cmd_core/protocol.hpp"

#include "can_core/timing.hpp"
#include "cmd_core/default_filters.hpp"
#include "cmd_core/state.hpp"
#include "tester_address_commands.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

namespace obd2::cmd {
namespace {
constexpr std::uint32_t kFastCanBitrate = 500000;
constexpr std::uint32_t kMsCanBitrate = 125000;
constexpr std::uint32_t kSlowCanBitrate = 250000;
constexpr std::uint8_t kMaximumUserDivisor = 0x20;
constexpr std::uint8_t kPp2Transmit11 = 0x80;
constexpr std::uint8_t kPp2VariableDlc = 0x40;
constexpr std::uint8_t kPp2BaudMultiplier = 0x10;
constexpr std::uint8_t kPp2ReceiveBoth = 0x20;
constexpr std::uint8_t kPp2Reserved = 0x08;
constexpr std::uint8_t kPp2FormatMask = 0x07;
constexpr std::uint8_t kPp2FormatRaw = 0x00;
constexpr std::uint8_t kPp2FormatIso = 0x01;
constexpr std::uint8_t kPp2FormatJ1939 = 0x02;
constexpr std::uint32_t kUserCanBaseBitrate = 500000;
constexpr std::uint32_t kMultiplierNumerator = 8;
constexpr std::uint32_t kMultiplierDenominator = 7;
constexpr std::uint32_t kBitsPerKilobit = 1000;
constexpr std::array kPresets{
    ProtocolPreset{.id = NativePreset::kMsCanRaw11,
                   .transport = CanTransport::kRaw,
                   .extended = false,
                   .variable_dlc = true,
                   .default_bitrate = kMsCanBitrate},
    ProtocolPreset{.id = NativePreset::kRaw11,
                   .transport = CanTransport::kRaw,
                   .extended = false,
                   .variable_dlc = true,
                   .default_bitrate = kFastCanBitrate},
    ProtocolPreset{.id = NativePreset::kRaw29,
                   .transport = CanTransport::kRaw,
                   .extended = true,
                   .variable_dlc = true,
                   .default_bitrate = kFastCanBitrate},
    ProtocolPreset{.id = NativePreset::kIso11At500K,
                   .transport = CanTransport::kIsoTp,
                   .extended = false,
                   .variable_dlc = false,
                   .default_bitrate = kFastCanBitrate},
    ProtocolPreset{.id = NativePreset::kIso29At500K,
                   .transport = CanTransport::kIsoTp,
                   .extended = true,
                   .variable_dlc = false,
                   .default_bitrate = kFastCanBitrate},
    ProtocolPreset{.id = NativePreset::kIso11At250K,
                   .transport = CanTransport::kIsoTp,
                   .extended = false,
                   .variable_dlc = false,
                   .default_bitrate = kSlowCanBitrate},
    ProtocolPreset{.id = NativePreset::kIso29At250K,
                   .transport = CanTransport::kIsoTp,
                   .extended = true,
                   .variable_dlc = false,
                   .default_bitrate = kSlowCanBitrate},

    ProtocolPreset{.id = NativePreset::kJ1939Standard,
                   .transport = CanTransport::kRaw,
                   .extended = false,
                   .variable_dlc = false,
                   .default_bitrate = kSlowCanBitrate,
                   .j1939_protocol = true},
    ProtocolPreset{.id = NativePreset::kJ1939Extended,
                   .transport = CanTransport::kRaw,
                   .extended = true,
                   .variable_dlc = false,
                   .default_bitrate = kSlowCanBitrate,
                   .j1939_protocol = true},
};
}

std::optional<ProtocolPreset> native_preset(std::uint32_t number) {
    const auto* const kMatch =
        std::ranges::find_if(kPresets, [number](const ProtocolPreset& preset) noexcept {
            return static_cast<std::uint32_t>(preset.id) == number;
        });
    return kMatch == kPresets.end() ? std::nullopt : std::optional{*kMatch};
}
ProtocolPreset legacy_j1939_atsp_preset() {

    return {.id = NativePreset::kJ1939Extended,
            .transport = CanTransport::kRaw,
            .extended = true,
            .variable_dlc = false,
            .default_bitrate = kSlowCanBitrate,
            .j1939_protocol = true};
}
std::optional<ProtocolPreset> at_can_preset(std::uint8_t number) {
    switch (number) {
    case kAtCan11At500K:
        return native_preset(static_cast<std::uint32_t>(NativePreset::kIso11At500K));
    case kAtCan29At500K:
        return native_preset(static_cast<std::uint32_t>(NativePreset::kIso29At500K));
    case kAtCan11At250K:
        return native_preset(static_cast<std::uint32_t>(NativePreset::kIso11At250K));
    case kAtCan29At250K:
        return native_preset(static_cast<std::uint32_t>(NativePreset::kIso29At250K));
    default:
        return std::nullopt;
    }
}
namespace {
ReceiveIdWidth user_receive_width(std::uint8_t options) {
    if ((options & kPp2ReceiveBoth) != 0) {
        return ReceiveIdWidth::kBoth;
    }
    return (options & kPp2Transmit11) != 0 ? ReceiveIdWidth::kStandard : ReceiveIdWidth::kExtended;
}
std::uint32_t user_bitrate(UserCanOptions config) {
    const bool kMultiplier = (config.options & kPp2BaudMultiplier) != 0;
    const std::uint64_t kNumerator = kMultiplier
                                         ? std::uint64_t{kUserCanBaseBitrate} * kMultiplierNumerator
                                         : kUserCanBaseBitrate;
    const std::uint64_t kDenominator =
        kMultiplier ? std::uint64_t{config.divisor} * kMultiplierDenominator : config.divisor;
    return static_cast<std::uint32_t>(kNumerator / kDenominator);
}

}
std::optional<ProtocolPreset> user_can_preset(std::uint8_t number, UserCanOptions config) {

    if (number != kAtUser1Protocol && number != kAtUser2Protocol) {
        return std::nullopt;
    }
    if ((config.options & kPp2Reserved) != 0 || config.divisor == 0 ||
        config.divisor > kMaximumUserDivisor) {
        return std::nullopt;
    }
    const auto kFormat = static_cast<std::uint8_t>(config.options & kPp2FormatMask);
    if (kFormat != kPp2FormatRaw && kFormat != kPp2FormatIso && kFormat != kPp2FormatJ1939) {
        return std::nullopt;
    }
    const bool kExtended = (config.options & kPp2Transmit11) == 0;
    const bool kVariableDlc = (config.options & kPp2VariableDlc) != 0;
    const bool kMultiplier = (config.options & kPp2BaudMultiplier) != 0;
    const auto kBitrate = user_bitrate(config);
    return ProtocolPreset{
        .id = number == kAtUser1Protocol ? NativePreset::kUser1 : NativePreset::kUser2,
        .transport = kFormat == kPp2FormatIso ? CanTransport::kIsoTp : CanTransport::kRaw,
        .extended = kExtended,
        .variable_dlc = kVariableDlc,
        .default_bitrate = kBitrate,
        .j1939_protocol = kFormat == kPp2FormatJ1939,
        .receive_id_width = user_receive_width(config.options),

        .display_bitrate =
            kMultiplier ? std::optional{(kUserCanBaseBitrate / config.divisor / kBitsPerKilobit) *
                                        kBitsPerKilobit}
                        : std::nullopt};
}

void install_iso_selection_defaults(State& state) {
    apply_tester_source_address(state);
    if (state.automatic_filtering || state.automatic_flow_filter) {
        install_default_iso_flow_filter(state);
    }
}

void install_user_selection_defaults(State& state) {
    if (!state.protocol) {
        return;
    }
    if (state.protocol->preset.transport == CanTransport::kIsoTp) {
        install_iso_selection_defaults(state);
        return;
    }
    if (state.automatic_filtering || state.automatic_flow_filter) {
        state.flow_filters.clear();
        state.automatic_flow_filter.reset();
        state.flow_filters_ready = false;
    }
}

namespace {
std::optional<SelectedProtocol> preview_user_profile(const State& state, std::uint32_t clock_hz,
                                                     const SelectedProtocol& current) {
    const auto kPresetId = current.preset.id;
    const bool kUser1 = kPresetId == NativePreset::kUser1;
    const auto kOptions = kUser1 ? state.user1_options : state.user2_options;
    const auto kDivisor = kUser1 ? state.user1_divisor : state.user2_divisor;
    const auto kNumber = kUser1 ? kAtUser1Protocol : kAtUser2Protocol;
    const auto kPreset =
        user_can_preset(kNumber, UserCanOptions{.options = kOptions, .divisor = kDivisor});
    if (!kPreset || !kPreset->default_bitrate) {
        return std::nullopt;
    }
    const auto kTiming = can::nearest_timing(clock_hz, *kPreset->default_bitrate);
    if (!kTiming) {
        return std::nullopt;
    }
    SelectedProtocol preview = current;
    preview.preset = *kPreset;
    preview.options.timing =
        state.pending_user_bitrate_override ? current.options.timing : *kTiming;
    if (state.pending_user_bitrate_override) {
        preview.preset.display_bitrate.reset();
    }
    preview.timing_configured = true;
    return preview;
}
}
std::optional<SelectedProtocol> preview_user_selection(const State& state, std::uint32_t clock_hz) {
    if (!state.protocol) {
        return std::nullopt;
    }
    if (!state.user_profile_dirty) {
        return state.protocol;
    }
    const auto kPresetId = state.protocol->preset.id;
    if (kPresetId != NativePreset::kUser1 && kPresetId != NativePreset::kUser2) {
        return state.protocol;
    }
    return preview_user_profile(state, clock_hz, *state.protocol);
}

bool refresh_user_selection(State& state, std::uint32_t clock_hz) {
    if (!state.user_profile_dirty) {
        return true;
    }
    if (!state.protocol) {
        state.user_profile_dirty = false;
        state.pending_user_bitrate_override = false;
        return true;
    }
    const auto kPresetId = state.protocol->preset.id;
    if (kPresetId != NativePreset::kUser1 && kPresetId != NativePreset::kUser2) {
        state.user_profile_dirty = false;
        state.pending_user_bitrate_override = false;
        return true;
    }
    const auto kPreview = preview_user_selection(state, clock_hz);
    if (!kPreview) {
        return false;
    }
    state.protocol = *kPreview;
    install_user_selection_defaults(state);
    state.user_profile_dirty = false;
    state.pending_user_bitrate_override = false;
    return true;
}
}
