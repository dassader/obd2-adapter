#include "can_core/bus.hpp"
#include "can_responses.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/state.hpp"
#include "request_io.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
namespace obd2::cmd {
std::optional<std::uint64_t> CanResponses::deadline() const {
    auto iso_deadline = assembled_.deadline();
    if (iso_pending_flow_) {
        const auto kQuantum = io_->bus().receive_timeout_quantum_us();
        const auto kService = io_->clock().now_us() + std::max<std::uint64_t>(kQuantum, 1);
        iso_deadline = iso_deadline ? std::min(*iso_deadline, kService) : std::optional{kService};
    }
    const auto kJ1939 = j1939_receiver_ ? j1939_receiver_->next_deadline_us() : std::nullopt;
    if (!iso_deadline) {
        return kJ1939;
    }
    if (!kJ1939) {
        return iso_deadline;
    }
    return std::min(*iso_deadline, *kJ1939);
}

void CanResponses::forget_transport(j1939::ResponseReceiver::SessionKey key, j1939::Pgn pgn) {
    if (j1939_filters_ != nullptr) {
        j1939_filters_->forget_transport(pgn, {.source = key.peer, .destination = key.destination});
    }
}
std::optional<Execution> CanResponses::expire(std::uint64_t now_us) {
    if (const auto kIsoFailed = poll_iso_confirmation()) {
        return kIsoFailed;
    }
    const bool kConfirmed = poll_transport_confirmation();

    if (const auto kIsoExpired = assembled_.expire(now_us)) {
        return kIsoExpired;
    }
    auto* const kReceiver = j1939_receiver_ ? &*j1939_receiver_ : nullptr;
    const bool kExpired =
        kReceiver != nullptr &&
        kReceiver->expire(now_us, [this](j1939::ResponseReceiver::SessionKey key, j1939::Pgn pgn) {
            forget_transport(key, pgn);
        });
    if ((kConfirmed || kExpired) && kReceiver != nullptr) {
        if (const auto kFailed = send_transport_responses()) {
            return kFailed;
        }
        kReceiver->release_completed();
    }
    return std::nullopt;
}

std::optional<Execution> CanResponses::finish() {

    if (io_->interrupted() || !io_->bus().is_open()) {
        clear_deferred();
        iso_pending_flow_.reset();
        return std::nullopt;
    }
    if (const auto kIsoFailed = flush_deferred_iso_flows()) {
        return kIsoFailed;
    }
    auto* const kReceiver = j1939_receiver_ ? &*j1939_receiver_ : nullptr;
    if (kReceiver == nullptr) {
        return std::nullopt;
    }
    (void)poll_transport_confirmation();
    kReceiver->cancel_all(j1939::kAbortResource, io_->clock().now_us());
    if (!io_->bus().is_open()) {
        return std::nullopt;
    }
    auto finished = send_transport_responses();
    if (!finished) {
        kReceiver->release_completed();
    }
    return finished;
}

bool CanResponses::poll_transport_confirmation() {
    auto* const kReceiver = j1939_receiver_ ? &*j1939_receiver_ : nullptr;
    if (kReceiver == nullptr || !j1939_pending_confirmation_) {
        return false;
    }
    const auto kConfirmedAt = io_->confirmed_transmit_time();
    if (!kConfirmedAt) {
        return false;
    }
    kReceiver->confirmed(*j1939_pending_confirmation_, *kConfirmedAt);
    j1939_pending_confirmation_.reset();

    return true;
}

std::optional<Execution> CanResponses::send_transport_responses() {
    if (const auto kIsoFailed = poll_iso_confirmation()) {
        return kIsoFailed;
    }
    if (iso_pending_flow_) {
        return std::nullopt;
    }
    auto* const kReceiver = j1939_receiver_ ? &*j1939_receiver_ : nullptr;
    if (kReceiver == nullptr) {
        return std::nullopt;
    }
    (void)poll_transport_confirmation();
    if (j1939_pending_confirmation_) {

        return std::nullopt;
    }
    return drain_transport_responses(*kReceiver);
}
std::optional<Execution>
CanResponses::drain_transport_responses(j1939::ResponseReceiver& receiver) {
    for (;;) {
        auto response = receiver.take_response();
        if (!response) {
            return std::nullopt;
        }
        const bool kConfirm = state_->confirm_transmit;
        if (const auto kFailed = io_->send(response->frame, kConfirm)) {
            return kFailed;
        }
        const auto kKey = j1939::ResponseReceiver::SessionKey{.peer = response->peer,
                                                              .destination = response->destination};

        j1939_pending_confirmation_ = kKey;
        if (!poll_transport_confirmation()) {
            return std::nullopt;
        }
    }
}
}
