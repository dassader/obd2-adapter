#ifndef OBD2_CMD_CORE_SEGMENTED_ISO_HPP
#define OBD2_CMD_CORE_SEGMENTED_ISO_HPP
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "isotp_core/transmitter.hpp"
#include "request_io.hpp"

#include <optional>
namespace obd2::cmd {
[[nodiscard]] std::optional<isotp::TransmitOptions>
segmented_iso_options(const RequestView& request, const State& state);

[[nodiscard]] std::optional<isotp::TransmitOptions>
segmented_iso_options(const RequestView& request, const State& state, const ProtocolPreset& format,
                      const CanAddressing& addressing);
[[nodiscard]] std::optional<Execution> send_segmented_iso(const RequestView& request,
                                                          const State& state, RequestIo& io);
}
#endif
