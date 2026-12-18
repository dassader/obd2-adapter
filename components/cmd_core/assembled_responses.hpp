#ifndef OBD2_CMD_CORE_ASSEMBLED_RESPONSES_HPP
#define OBD2_CMD_CORE_ASSEMBLED_RESPONSES_HPP
#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/pci.hpp"
#include "isotp_core/receive_sessions.hpp"
#include "request_io.hpp"
#include "response_result.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {

class AssembledResponses final {
  public:
    AssembledResponses(const State& state, RequestIo& io)
        : state_(&state), io_(&io),
          sessions_({.consecutive_timeout_us = state.consecutive_timeout_us,
                     .receive = {.zero_single = isotp::ZeroSingle::kAllow}},
                    state.receive_allocate) {}
    [[nodiscard]] isotp::PrepareReception prepare(const can::Frame& frame);
    [[nodiscard]] ResponseResult accept(const can::Frame& frame, std::uint64_t arrival_us,
                                        const ResponseFlow& flow);

    [[nodiscard]] std::optional<Execution> expire(std::uint64_t now_us);
    [[nodiscard]] bool confirm(const can::Frame& frame,
                               const std::optional<isotp::ReceiveFlow>& flow);
    [[nodiscard]] bool confirm(const isotp::Address& address, const isotp::ReceiveFlow& flow);
    [[nodiscard]] bool mark_flow_pending(const isotp::Address& address);
    [[nodiscard]] bool flow_needed(const can::Frame& frame) const;
    [[nodiscard]] bool pending() const {
        return sessions_.pending();
    }
    [[nodiscard]] std::optional<std::uint64_t> deadline() const;
    void discard_prepared();

  private:
    [[nodiscard]] isotp::Address address(const can::Frame& frame) const;
    [[nodiscard]] ResponseResult started(const isotp::Address& address,
                                         const std::optional<isotp::ReceiveFlow>& flow,
                                         std::optional<std::uint8_t> pending_block_size,
                                         std::optional<std::uint8_t> deferred_block_size);
    [[nodiscard]] ResponseResult progress(const isotp::Address& address,
                                          const std::optional<isotp::ReceiveFlow>& flow,
                                          std::optional<std::uint8_t> deferred_block_size);
    const State* state_;
    RequestIo* io_;
    isotp::ReceiveSessions sessions_;
};
}
#endif
