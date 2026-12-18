#ifndef OBD2_CMD_CORE_REQUEST_SENDER_HPP
#define OBD2_CMD_CORE_REQUEST_SENDER_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "request_io.hpp"

#include <optional>
namespace obd2::cmd {
[[nodiscard]] bool request_supported(const RequestView& request, const State& state, bool can_wait);
[[nodiscard]] std::optional<Execution> send_request(const RequestView& request, const State& state,
                                                    RequestIo& io);
}
#endif
