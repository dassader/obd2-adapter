#include "assembled_responses.hpp"

#include "can_core/bus.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/reassembler.hpp"
#include "isotp_core/receive_sessions.hpp"
#include "request_io.hpp"
#include "response_result.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {
isotp::Address AssembledResponses::address(const can::Frame& frame) const {
    return {.id = frame.id,
            .extended = frame.extended,
            .extension = uses_address_extension(state_->addressing)
                             ? std::optional{frame.data.front()}
                             : std::nullopt};
}
isotp::PrepareReception AssembledResponses::prepare(const can::Frame& frame) {
    return sessions_.prepare(frame, address(frame));
}
bool AssembledResponses::confirm(const can::Frame& frame,
                                 const std::optional<isotp::ReceiveFlow>& flow) {

    if (!flow || !sessions_.flow_confirmed(address(frame), *flow)) {
        sessions_.abort(address(frame));
        return false;
    }
    return true;
}
bool AssembledResponses::confirm(const isotp::Address& address, const isotp::ReceiveFlow& flow) {
    return sessions_.flow_confirmed(address, flow);
}
bool AssembledResponses::mark_flow_pending(const isotp::Address& address) {
    return sessions_.flow_pending(address);
}
ResponseResult AssembledResponses::started(const isotp::Address& address,
                                           const std::optional<isotp::ReceiveFlow>& flow,
                                           std::optional<std::uint8_t> pending_block_size,
                                           std::optional<std::uint8_t> deferred_block_size) {
    if (flow) {
        if (!sessions_.flow_confirmed(address, *flow)) {
            sessions_.abort(address);
            return {};
        }
        return {.accepted = true, .complete = false};
    }
    if (deferred_block_size) {
        (void)deferred_block_size;
        if (mark_flow_pending(address)) {
            return {.accepted = true, .complete = false};
        }
    } else if (pending_block_size) {
        if (mark_flow_pending(address)) {
            return {.accepted = true, .complete = false};
        }
    }
    sessions_.abort(address);
    return {};
}
ResponseResult AssembledResponses::progress(const isotp::Address& address,
                                            const std::optional<isotp::ReceiveFlow>& flow,
                                            std::optional<std::uint8_t> deferred_block_size) {
    if (flow && !sessions_.flow_confirmed(address, *flow)) {
        sessions_.abort(address);
        return {};
    }
    if (!flow && deferred_block_size) {
        (void)mark_flow_pending(address);
    }
    return {.accepted = true, .complete = false};
}
ResponseResult AssembledResponses::accept(const can::Frame& frame, std::uint64_t arrival_us,
                                          const ResponseFlow& flow) {
    if (arrival_us != 0) {
        if (const auto kExpired = expire(arrival_us - 1)) {
            return {.finished = kExpired};
        }
    }
    const auto kAddress = address(frame);
    const auto kResult = sessions_.accept(frame, kAddress, arrival_us);
    switch (kResult.transport.event) {
    case isotp::ReceiveEvent::kStarted:
        return started(kAddress, flow.confirmation, flow.pending_block_size,
                       flow.deferred_block_size);
    case isotp::ReceiveEvent::kProgress:
        return progress(kAddress, flow.confirmation, flow.deferred_block_size);
    case isotp::ReceiveEvent::kComplete: {
        const auto kFailed = io_->payload(frame, kResult.payload);
        sessions_.release_completed(kAddress);
        return {.accepted = !kFailed, .finished = kFailed};
    }
    case isotp::ReceiveEvent::kOverflow:
        return {.finished = io_->error("BUFFER FULL")};
    case isotp::ReceiveEvent::kIgnored:
        return {};
    case isotp::ReceiveEvent::kSequenceError:
    case isotp::ReceiveEvent::kLengthError:
    case isotp::ReceiveEvent::kMalformed:
    case isotp::ReceiveEvent::kTimeout:
    default:

        sessions_.abort(kAddress);
        return {};
    }
}
bool AssembledResponses::flow_needed(const can::Frame& frame) const {
    return sessions_.flow_needed(address(frame));
}
std::optional<std::uint64_t> AssembledResponses::deadline() const {
    return sessions_.next_deadline();
}
std::optional<Execution> AssembledResponses::expire(std::uint64_t now_us) {
    const auto kExpired = sessions_.expired_prefix(now_us);
    if (!kExpired) {
        return std::nullopt;
    }
    const can::Frame kFrame{.id = kExpired->address.id,
                            .data = {kExpired->address.extension.value_or(0)},
                            .extended = kExpired->address.extended};
    const auto kFailed = io_->payload(kFrame, kExpired->received_prefix, HexLineStatus::kDataError);
    sessions_.abort(kExpired->address);
    if (kFailed) {
        return kFailed;
    }

    return sessions_.pending()
               ? std::nullopt
               : std::optional{Execution{.kind = ReplyKind::kError, .delivered = true}};
}
void AssembledResponses::discard_prepared() {
    sessions_.discard_prepared();
}
}
