#ifndef OBD2_CMD_CORE_PROTOCOL_MEMORY_HPP
#define OBD2_CMD_CORE_PROTOCOL_MEMORY_HPP

#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "config_core/protocol_store.hpp"

#include <cstdint>
#include <optional>

namespace obd2::cmd {

struct SavedSelection {
    std::optional<SelectedProtocol> protocol;
    ProtocolSelection selection{ProtocolSelection::kFixed};
    std::optional<std::uint8_t> automatic_start;
    std::optional<std::uint8_t> unsupported_protocol;
};

[[nodiscard]] SavedSelection saved_selection(const config::ProtocolRecord& record,
                                             std::uint32_t clock_hz);
[[nodiscard]] SavedSelection saved_selection(const config::ProtocolRecord& record,
                                             const State& state, std::uint32_t clock_hz);

[[nodiscard]] bool remember_detected_protocol(const State& state, config::ProtocolStore* storage,
                                              const config::ProtocolRecord& record);

enum class ProtocolRestoreStatus : std::uint8_t { kNoStore, kUnset, kUnavailable, kRestored };

[[nodiscard]] ProtocolRestoreStatus
restore_saved_protocol_status(State& state, config::ProtocolStore* storage, std::uint32_t clock_hz);

[[nodiscard]] bool restore_saved_protocol(State& state, config::ProtocolStore* storage,
                                          std::uint32_t clock_hz);

}

#endif
