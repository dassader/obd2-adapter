#ifndef OBD2_CMD_CORE_RUNTIME_DEFAULTS_HPP
#define OBD2_CMD_CORE_RUNTIME_DEFAULTS_HPP

#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "config_core/protocol_store.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

namespace obd2::cmd {

struct RuntimeDefaults {
    std::optional<SelectedProtocol> protocol;
    std::uint8_t user1_options{kDefaultUser1Options};
    std::uint8_t user1_divisor{kDefaultUser1Divisor};
    std::uint8_t user2_options{kDefaultUser2Options};
    std::uint8_t user2_divisor{kDefaultUser2Divisor};

    ProtocolSelection protocol_selection{ProtocolSelection::kAutomatic};
    std::optional<std::uint8_t> automatic_start;
    std::optional<std::uint8_t> unsupported_protocol;
    bool protocol_memory{true};
    TransmitHeader transmit{};
    CanAddressing addressing{};
    FlowControl flow_control{};
    Presentation presentation{};
    std::optional<MessageFilter> automatic_flow_filter;
    HardwareFilter hardware_filter;
    std::uint8_t tester_address{kDefaultTesterAddress};
    bool tester_address_set{false};
    std::optional<std::uint8_t> receive_address_override;
    std::optional<std::uint8_t> transmitter_filter;
    bool automatic_filtering{true};

    std::optional<std::uint32_t> transmit_timeout_ms;
    std::uint64_t response_timeout_us{kDefaultResponseTimeoutUs};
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
    std::uint64_t flow_control_timeout_us{kDefaultFlowControlTimeoutUs};
    std::uint64_t consecutive_timeout_us{kDefaultConsecutiveTimeoutUs};
    std::uint64_t request_interval_us{};
    bool transmit_segmentation{false};
    std::optional<std::uint32_t> separation_time_us;
    bool silent_monitoring{true};
    bool echo{true};
    bool linefeeds{false};
    bool batching{false};
    BatchFormat batch_format{BatchFormat::kVerbose};
};

struct RuntimeResetContext {
    std::reference_wrapper<const RuntimeDefaults> defaults;
    can::Bus* bus{nullptr};
    config::ProtocolStore* protocol_store{nullptr};
};

[[nodiscard]] RuntimeDefaults default_runtime_defaults();

void restore_runtime_defaults(State& state, const RuntimeDefaults& defaults);

[[nodiscard]] std::optional<Execution> apply_runtime_default_command(std::string_view command,
                                                                     State& state,
                                                                     RuntimeResetContext context,
                                                                     Replies& replies);

}

#endif
