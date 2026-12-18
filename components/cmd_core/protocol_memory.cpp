#include "protocol_memory.hpp"

#include "can_core/timing.hpp"
#include "cmd_core/default_filters.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "config_core/protocol_store.hpp"
#include "config_core/read_state.hpp"
#include "initialization_commands.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace obd2::cmd {
namespace {
struct AtMapping {
    std::uint8_t number;
    NativePreset preset;
};

constexpr std::uint8_t kAtIso11At500KNumber = 6;
constexpr std::uint8_t kAtIso29At500KNumber = 7;
constexpr std::uint8_t kAtIso11At250KNumber = 8;
constexpr std::uint8_t kAtIso29At250KNumber = 9;
constexpr std::uint8_t kAtJ1939Number = 0x0A;

constexpr std::array kAtMappings{
    AtMapping{.number = kAtIso11At500KNumber, .preset = NativePreset::kIso11At500K},
    AtMapping{.number = kAtIso29At500KNumber, .preset = NativePreset::kIso29At500K},
    AtMapping{.number = kAtIso11At250KNumber, .preset = NativePreset::kIso11At250K},
    AtMapping{.number = kAtIso29At250KNumber, .preset = NativePreset::kIso29At250K},
};

SavedSelection automatic_selection(std::uint8_t number) {
    SavedSelection result{};
    result.selection = ProtocolSelection::kAutomatic;
    if (number != 0) {
        result.automatic_start = number;
    }
    return result;
}

std::optional<SelectedProtocol> selected_from_preset(const ProtocolPreset& preset,
                                                     std::uint32_t clock_hz) {
    if (!preset.default_bitrate) {
        return std::nullopt;
    }
    const auto kTiming = can::nearest_timing(clock_hz, *preset.default_bitrate);
    if (!kTiming) {
        return std::nullopt;
    }
    return SelectedProtocol{
        .preset = preset, .options = {.timing = *kTiming}, .origin = ProtocolOrigin::kAt};
}

void install_restored_selection_defaults(State& state) {
    if (state.protocol && (state.protocol->preset.id == NativePreset::kUser1 ||
                           state.protocol->preset.id == NativePreset::kUser2)) {

        install_user_selection_defaults(state);
        return;
    }
    if (state.automatic_filtering && !state.automatic_flow_filter && state.protocol &&
        state.protocol->preset.transport == CanTransport::kIsoTp) {

        install_default_iso_flow_filter(state);
    }
}
SavedSelection saved_user_selection(std::uint8_t number, const State& state,
                                    std::uint32_t clock_hz) {
    SavedSelection result{};
    const bool kUser1 = number == kAtUser1Protocol;
    const auto kSettings =
        kUser1 ? UserCanOptions{.options = state.user1_options, .divisor = state.user1_divisor}
               : UserCanOptions{.options = state.user2_options, .divisor = state.user2_divisor};
    const auto kPreset = user_can_preset(number, kSettings);
    if (kPreset) {
        result.protocol = selected_from_preset(*kPreset, clock_hz);
    } else {
        result.unsupported_protocol = number;
    }
    return result;
}
std::optional<SavedSelection> mapped_selection(const config::ProtocolRecord& record,
                                               std::uint32_t clock_hz) {
    SavedSelection result{};
    for (const auto& mapping : kAtMappings) {
        if (mapping.number != record.number) {
            continue;
        }
        const auto kPreset = native_preset(static_cast<std::uint32_t>(mapping.preset));
        if (kPreset) {
            result.protocol = selected_from_preset(*kPreset, clock_hz);
        }
        return result;
    }
    return std::nullopt;
}

}

SavedSelection saved_selection(const config::ProtocolRecord& record, const State& state,
                               std::uint32_t clock_hz) {
    if (record.automatic) {
        return automatic_selection(record.number);
    }
    if (record.number == 0) {

        return automatic_selection(0);
    }
    SavedSelection result{};
    if (record.number == kAtJ1939Number) {

        result.protocol = selected_from_preset(legacy_j1939_atsp_preset(), clock_hz);
        return result;
    }
    if (record.number == kAtUser1Protocol || record.number == kAtUser2Protocol) {
        return saved_user_selection(record.number, state, clock_hz);
    }
    if (const auto kMapped = mapped_selection(record, clock_hz)) {
        return *kMapped;
    }

    result.unsupported_protocol = record.number;
    return result;
}

SavedSelection saved_selection(const config::ProtocolRecord& record, std::uint32_t clock_hz) {
    const State kDefaultState{};
    return saved_selection(record, kDefaultState, clock_hz);
}

bool remember_detected_protocol(const State& state, config::ProtocolStore* storage,
                                const config::ProtocolRecord& record) {
    if (!state.protocol_memory || storage == nullptr) {
        return false;
    }
    return storage->store_protocol(record) == config::ProtocolWriteResult::kStored;
}

ProtocolRestoreStatus restore_saved_protocol_status(State& state, config::ProtocolStore* storage,
                                                    std::uint32_t clock_hz) {
    if (storage == nullptr) {
        return ProtocolRestoreStatus::kNoStore;
    }
    const auto kRead = storage->read_protocol();
    if (kRead.state == config::ReadState::kUnset) {
        return ProtocolRestoreStatus::kUnset;
    }
    if (kRead.state != config::ReadState::kPresent) {
        return ProtocolRestoreStatus::kUnavailable;
    }
    const auto kSaved = saved_selection(kRead.value, state, clock_hz);
    state.protocol = kSaved.protocol;
    state.protocol_selection = kSaved.selection;
    state.automatic_start = kSaved.automatic_start;
    state.unsupported_protocol = kSaved.unsupported_protocol;
    state.user_profile_dirty = false;
    state.pending_user_bitrate_override = false;
    install_restored_selection_defaults(state);
    clear_initialization(state);
    return ProtocolRestoreStatus::kRestored;
}

bool restore_saved_protocol(State& state, config::ProtocolStore* storage, std::uint32_t clock_hz) {
    return restore_saved_protocol_status(state, storage, clock_hz) ==
           ProtocolRestoreStatus::kRestored;
}
}
