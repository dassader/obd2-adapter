#ifndef OBD2_CMD_CORE_DEFAULT_FILTERS_HPP
#define OBD2_CMD_CORE_DEFAULT_FILTERS_HPP

#include "cmd_core/filter.hpp"
#include "cmd_core/state.hpp"

#include <cstdint>
#include <optional>

namespace obd2::cmd {

inline constexpr std::uint32_t kDefaultIso11FlowPattern = 0x7E8;
inline constexpr std::uint32_t kDefaultIso11FlowMask = 0x7F8;
inline constexpr std::uint32_t kDefaultIso29FlowPrefix = 0x18DA0000;
inline constexpr std::uint32_t kDefaultIso29FlowMask = 0x1FFFFF00;

[[nodiscard]] std::optional<MessageFilter> default_iso_flow_filter(const State& state);

void install_default_iso_flow_filter(State& state);

void refresh_default_iso_flow_filter(State& state);
}

#endif
