#ifndef OBD2_CMD_CORE_SEGMENTED_J1939_HPP
#define OBD2_CMD_CORE_SEGMENTED_J1939_HPP
#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/j1939_transmitter.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "request_io.hpp"

#include <optional>
namespace obd2::cmd {
[[nodiscard]] std::optional<j1939::TransmitOptions>
segmented_j1939_options(const RequestView& request);
[[nodiscard]] bool j1939_control_matches(const j1939::TransmitOptions& options,
                                         const j1939::ControlFrame& control);
[[nodiscard]] bool j1939_transmit_accepts(const State& state, const can::Frame& frame);
[[nodiscard]] std::optional<Execution> send_segmented_j1939(const RequestView& request,
                                                            const State& state, RequestIo& io);
}
#endif
