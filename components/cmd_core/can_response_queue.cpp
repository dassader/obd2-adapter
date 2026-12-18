#include "can_responses.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/receive_sessions.hpp"
#include "request_io.hpp"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>
namespace obd2::cmd {
CanResponses::~CanResponses() {
    clear_deferred();
}

void CanResponses::DeferredFlowNode::Deleter::operator()(DeferredFlowNode* node) const {
    std::destroy_at(node);

    std::free(node);
}

bool CanResponses::defer_flow(const isotp::Address& address, std::uint8_t block_size,
                              bool assembly_owned) {
    const auto kAllocate =
        state_->receive_allocate != nullptr ? state_->receive_allocate : std::malloc;
    void* storage = kAllocate(sizeof(DeferredFlowNode));
    if (storage == nullptr) {
        return false;
    }
    auto node =
        DeferredFlowNode::OwnedNode{std::construct_at(static_cast<DeferredFlowNode*>(storage))};
    node->address = address;
    node->block_size = block_size;
    node->assembly_owned = assembly_owned;
    node->next = std::move(deferred_head_);
    deferred_head_ = std::move(node);
    return true;
}

std::optional<CanResponses::IsoPendingFlow> CanResponses::take_deferred_flow() {
    if (!deferred_head_) {
        return std::nullopt;
    }
    auto node = std::move(deferred_head_);
    deferred_head_ = std::move(node->next);
    return IsoPendingFlow{.address = node->address,
                          .block_size = node->block_size,
                          .assembly_owned = node->assembly_owned};
}

void CanResponses::cancel_replaced_assembly_flows(const isotp::Address& address) {
    auto* link = &deferred_head_;
    while (*link) {
        const auto& queued = (*link)->address;
        if ((*link)->assembly_owned && queued.id == address.id &&
            queued.extended == address.extended && queued.extension == address.extension) {
            auto node = std::move(*link);
            *link = std::move(node->next);
        } else {
            link = &(*link)->next;
        }
    }
}

void CanResponses::clear_deferred() {
    while (deferred_head_) {
        auto next = std::move(deferred_head_->next);
        deferred_head_ = std::move(next);
    }
}

std::optional<Execution> CanResponses::poll_iso_confirmation() {
    if (!iso_pending_flow_) {
        return std::nullopt;
    }
    const auto kConfirmedAt = io_->confirmed_transmit_time();
    if (!kConfirmedAt) {
        return std::nullopt;
    }
    const auto kPending = *iso_pending_flow_;
    iso_pending_flow_.reset();
    (void)assembled_.confirm(
        kPending.address,
        isotp::ReceiveFlow{.at_us = *kConfirmedAt,
                           .block_size = kPending.block_size,
                           .actual_arrival_lower_bound_us = io_->confirmed_transmit_time_is_actual()
                                                                ? kConfirmedAt
                                                                : std::nullopt});
    return send_deferred_iso_flows();
}

std::optional<Execution> CanResponses::send_deferred_iso_flows() {
    if (j1939_pending_confirmation_) {
        return std::nullopt;
    }
    for (;;) {
        const auto kDeferred = take_deferred_flow();
        if (!kDeferred) {
            return std::nullopt;
        }
        const auto kNext = send_flow(kDeferred->address, kDeferred->assembly_owned);
        if (kNext.finished) {
            return kNext.finished;
        }
        if (kNext.confirmation) {
            (void)assembled_.confirm(kDeferred->address, *kNext.confirmation);
            continue;
        }
        if (kNext.pending_block_size) {
            return std::nullopt;
        }
    }
}

std::optional<Execution> CanResponses::flush_deferred_iso_flows() {
    while (const auto kDeferred = take_deferred_flow()) {

        iso_pending_flow_.reset();
        const auto kNext = send_flow(kDeferred->address, kDeferred->assembly_owned);
        if (kNext.finished) {
            return kNext.finished;
        }
        if (!kNext.deferred_block_size) {
            continue;
        }
        if (!defer_flow(kDeferred->address, *kNext.deferred_block_size,
                        kDeferred->assembly_owned)) {
            return io_->error("OUT OF MEMORY");
        }
        return std::nullopt;
    }
    iso_pending_flow_.reset();
    return std::nullopt;
}
}
