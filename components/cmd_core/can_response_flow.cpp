#include "can_core/bus.hpp"
#include "can_responses.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/pci.hpp"
#include "isotp_core/receive_sessions.hpp"
#include "request_io.hpp"
#include "response_result.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {
isotp::Address CanResponses::address(const can::Frame& frame) const {
    return {.id = frame.id,
            .extended = frame.extended,
            .extension = uses_address_extension(state_->addressing)
                             ? std::optional{frame.data.front()}
                             : std::nullopt};
}

ResponseFlow CanResponses::flow(const can::Frame& frame, const isotp::Pci& pci, bool force,
                                bool assembly_owned) {
    if ((pci.kind != isotp::Kind::kFirst && !state_->flow_control.every_frame && !force) ||
        !state_->flow_control.enabled) {
        return {};
    }
    return send_flow(address(frame), assembly_owned && !state_->flow_control.every_frame);
}

ResponseFlow CanResponses::send_flow(const isotp::Address& address, bool assembly_owned) {
    if (!state_->protocol) {
        return {.finished = io_->error("?")};
    }
    can::Frame received{.id = address.id, .extended = address.extended};
    if (address.extension) {
        received.data.front() = *address.extension;
        received.dlc = 1;
    }
    const auto kReply = routed_flow_reply(state_->flow_control, received, state_->flow_pairs,
                                          {.variable_dlc = state_->protocol->preset.variable_dlc,
                                           .address = transmit_extension(state_->addressing)});
    if (!kReply.supported) {
        return {.finished = io_->error("?")};
    }
    if (!kReply.frame) {
        return {};
    }
    const auto kPci = isotp::decode(*kReply.frame, uses_address_extension(state_->addressing));
    const bool kCts = kPci && kPci->kind == isotp::Kind::kFlow &&
                      kPci->flow_status == isotp::FlowStatus::kContinue;
    const auto kBlockSize = kPci ? kPci->block_size : std::uint8_t{0};
    const bool kConfirm = state_->confirm_transmit;
    if (const auto kDeferred = defer_if_owned(
            {.address = address, .block_size = kBlockSize, .assembly_owned = assembly_owned}, kCts,
            kConfirm)) {
        return *kDeferred;
    }
    if (const auto kFailed = io_->send_control(*kReply.frame, kConfirm)) {
        return {.finished = kFailed};
    }
    if (!kCts) {
        return {};
    }
    return finish_flow_confirmation({.address = address, .block_size = kBlockSize}, kConfirm);
}
ResponseFlow CanResponses::finish_flow_confirmation(const IsoPendingFlow& pending, bool confirm) {
    if (!confirm) {
        iso_pending_flow_ =
            IsoPendingFlow{.address = pending.address, .block_size = pending.block_size};
        return {.pending_block_size = pending.block_size};
    }
    const auto kConfirmedAt = io_->confirmed_transmit_time();
    if (!kConfirmedAt) {
        return {.finished = io_->error("?")};
    }

    return {.confirmation = isotp::ReceiveFlow{
                .at_us = *kConfirmedAt,
                .block_size = pending.block_size,
                .actual_arrival_lower_bound_us =
                    io_->confirmed_transmit_time_is_actual() ? kConfirmedAt : std::nullopt}};
}

std::optional<ResponseFlow> CanResponses::defer_if_owned(const IsoPendingFlow& pending, bool cts,
                                                         bool confirm) {
    if (confirm || (!iso_pending_flow_ && !j1939_pending_confirmation_)) {
        return std::nullopt;
    }

    if (!defer_flow(pending.address, pending.block_size, pending.assembly_owned && cts)) {
        return ResponseFlow{.finished = io_->error("OUT OF MEMORY")};
    }
    return cts ? ResponseFlow{.deferred_block_size = pending.block_size} : ResponseFlow{};
}

ResponseResult CanResponses::assembled(const can::Frame& frame, const isotp::Pci& pci,
                                       std::uint64_t arrival_us, const ResponseFlow& sent) {
    const auto kResult = assembled_.accept(frame, arrival_us, sent);
    if (kResult.finished || !assembled_.flow_needed(frame)) {
        return kResult;
    }
    const auto kNext = flow(frame, pci, true, true);
    if (kNext.finished) {
        return {.finished = kNext.finished};
    }
    if (kNext.confirmation) {
        (void)assembled_.confirm(frame, kNext.confirmation);
    } else if (kNext.deferred_block_size || kNext.pending_block_size) {
        (void)assembled_.mark_flow_pending(address(frame));
    }
    return kResult;
}
}
