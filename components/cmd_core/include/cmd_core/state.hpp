#ifndef OBD2_CMD_CORE_STATE_HPP
#define OBD2_CMD_CORE_STATE_HPP

#include "cmd_core/addressing.hpp"
#include "cmd_core/checked_text.hpp"
#include "cmd_core/filter.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/iso_text.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/transmit.hpp"
#include "config_core/protocol_store.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>

namespace obd2::cmd {

enum class AdaptiveTiming : std::uint8_t { kOff = 0, kNormal = 1, kAggressive = 2 };

inline constexpr std::uint8_t kDefaultTesterAddress = 0xF1;
inline constexpr std::uint32_t kDefaultCanTransmitTimeoutMs = 50;

inline constexpr std::uint32_t kLegacyResponseTickUs = 4096;
inline constexpr std::uint8_t kDefaultResponseTicks = 0x19;
inline constexpr std::uint64_t kDefaultResponseTimeoutUs =
    std::uint64_t{kDefaultResponseTicks} * kLegacyResponseTickUs;

inline constexpr std::uint64_t kDefaultFlowControlTimeoutUs = 75000;
inline constexpr std::uint64_t kDefaultConsecutiveTimeoutUs = 150000;

enum class CanTimeoutMultiplier : std::uint8_t { kTimesOne = 1, kTimesFive = 5 };
enum class ResponseTimerSource : std::uint8_t { kLegacy, kMilliseconds };

inline constexpr std::uint8_t kDefaultUser1Options = 0xE0;
inline constexpr std::uint8_t kDefaultUser1Divisor = 0x04;
inline constexpr std::uint8_t kDefaultUser2Options = 0x80;
inline constexpr std::uint8_t kDefaultUser2Divisor = 0x0A;

enum class BatchFormat : std::uint8_t { kVerbose, kSuppress, kCoalesce };

enum class InitializationState : std::uint8_t { kInactive, kInitialized, kBypassed };

enum class ProtocolSelection : std::uint8_t { kFixed, kAutomatic };

struct State {

    PeriodicMessages periodic;
    FlowPairList flow_pairs;
    ReceiveAllocate receive_allocate{std::malloc};
    using TransmitAllocate = void* (*)(std::size_t);
    TransmitAllocate transmit_allocate{std::malloc};
    TextAllocate text_allocate{std::malloc};
    FilterList block_filters;
    FilterList pass_filters;
    FilterList flow_filters;

    j1939::PgnFilterBank pgn_filters;

    std::optional<MessageFilter> automatic_flow_filter;
    std::uint64_t response_timeout_us{kDefaultResponseTimeoutUs};
    std::uint64_t flow_control_timeout_us{kDefaultFlowControlTimeoutUs};
    std::uint64_t consecutive_timeout_us{kDefaultConsecutiveTimeoutUs};

    std::uint64_t request_interval_us{};

    std::optional<SelectedProtocol> protocol;
    std::optional<SelectedProtocol> initialization_protocol;
    TransmitHeader transmit;
    FlowControl flow_control;

    HardwareFilter hardware_filter;

    std::optional<j1939::ReceiveTiming> j1939_receive_timing;
    std::optional<std::uint32_t> transmit_timeout_ms;

    std::optional<std::uint32_t> separation_time_us;

    InitializationState initialization{InitializationState::kInactive};

    ProtocolSelection protocol_selection{ProtocolSelection::kAutomatic};

    std::optional<config::ProtocolRecord> protocol_to_remember;

    std::optional<std::uint8_t> automatic_start;

    std::optional<std::uint8_t> unsupported_protocol;

    bool protocol_memory{true};

    std::uint8_t user1_options{kDefaultUser1Options};
    std::uint8_t user1_divisor{kDefaultUser1Divisor};
    std::uint8_t user2_options{kDefaultUser2Options};
    std::uint8_t user2_divisor{kDefaultUser2Divisor};
    bool user_profile_dirty{false};

    bool pending_user_bitrate_override{false};
    CanAddressing addressing;
    Presentation presentation;
    std::uint8_t tester_address{kDefaultTesterAddress};
    bool tester_address_set{false};

    std::optional<std::uint8_t> receive_address_override;
    std::optional<std::uint8_t> transmitter_filter;

    bool pass_filters_ready{false};
    bool flow_filters_ready{false};
    bool automatic_filtering{true};

    bool automatic_filtering_requested{true};

    bool pgn_flow_classification{true};
    ResponseTimerSource response_timer_source{ResponseTimerSource::kLegacy};
    CanTimeoutMultiplier can_timeout_multiplier{CanTimeoutMultiplier::kTimesOne};

    CanTimeoutMultiplier j1939_timeout_multiplier{CanTimeoutMultiplier::kTimesOne};

    bool j1939_at_data_order{true};
    bool j1939_header_formatting{true};
    AdaptiveTiming adaptive_timing{AdaptiveTiming::kNormal};
    bool response_wait{true};
    bool confirm_transmit{true};
    bool can_auto_format{true};
    bool receive_segmentation{false};
    bool transmit_segmentation{false};
    bool silent_monitoring{true};
    bool echo{true};
    bool linefeeds{false};
    bool batching{false};
    BatchFormat batch_format{BatchFormat::kVerbose};
};

[[nodiscard]] inline std::optional<std::uint32_t>
effective_transmit_timeout_ms(const State& state) {
    if (state.transmit_timeout_ms) {
        return state.transmit_timeout_ms;
    }
    if (state.protocol) {

        return kDefaultCanTransmitTimeoutMs;
    }
    return std::nullopt;
}

[[nodiscard]] inline bool j1939_protocol_selected(const State& state) {
    return state.protocol && state.protocol->preset.j1939_protocol;
}

[[nodiscard]] inline std::uint64_t effective_response_timeout_us(const State& state) {

    if (state.response_timer_source != ResponseTimerSource::kLegacy) {
        return state.response_timeout_us;
    }
    const auto kMultiplier = j1939_protocol_selected(state) ? state.j1939_timeout_multiplier
                                                            : state.can_timeout_multiplier;
    return state.response_timeout_us * static_cast<std::uint8_t>(kMultiplier);
}

}

#endif
