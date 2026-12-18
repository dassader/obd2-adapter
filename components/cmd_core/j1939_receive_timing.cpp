#include "can_core/bus.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "j1939_transport_internal.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
namespace obd2::j1939 {
bool ReceiveSession::expire_pending_controls(std::uint64_t now_us) {
    bool session_response_expired = false;
    OwnedPendingControl* link = &pending_controls_;
    while (*link) {
        const auto kPolicy = (*link)->policy;
        if (now_us <= kPolicy.deadline) {
            link = &(*link)->next;
            continue;
        }
        session_response_expired = session_response_expired || kPolicy.affects_session;
        OwnedPendingControl removed = std::move(*link);
        *link = std::move(removed->next);
    }
    if (session_response_expired && active()) {

        abort_receive(kAbortTimeout, now_us);
        return true;
    }
    return false;
}

void ReceiveSession::response_confirmed(std::uint64_t at_us) {
    if (!response_awaiting_confirmation_ || !response_taken_) {
        return;
    }
    const bool kLate = response_deadline_ && at_us > *response_deadline_;
    if (kLate) {

        (void)expire(at_us);
        return;
    }
    response_awaiting_confirmation_ = false;
    response_taken_ = false;
    const bool kAdvancesDeadline = response_advances_deadline_;
    response_advances_deadline_ = false;
    response_affects_session_ = false;
    response_deadline_.reset();
    const bool kActive =
        state_ == ReceiveState::kReceivingBam || state_ == ReceiveState::kReceivingCmdt;
    if (kActive && kAdvancesDeadline && options_.timing.cts_response_timeout_ms != 0) {
        deadline_ = detail::add_timeout(
            at_us, detail::TimeoutMs{.value = options_.timing.cts_response_timeout_ms});
    }
}

std::optional<can::Frame> ReceiveSession::take_response() {
    if (!response_ && !response_awaiting_confirmation_ && !response_taken_ && pending_controls_) {
        OwnedPendingControl removed = std::move(pending_controls_);
        pending_controls_ = std::move(removed->next);
        response_ = removed->frame;
        response_deadline_ = removed->policy.deadline;
        response_awaiting_confirmation_ = true;
        response_taken_ = false;
        response_advances_deadline_ = removed->policy.advances_deadline;
        response_affects_session_ = removed->policy.affects_session;
    }
    const auto kFrame = response_;
    if (kFrame) {
        response_taken_ = true;
    }
    response_.reset();
    return kFrame;
}

std::optional<std::uint64_t> ReceiveSession::next_deadline_us() const {
    std::optional<std::uint64_t> next = deadline_;
    if (response_deadline_ && (!next || *response_deadline_ < *next)) {
        next = response_deadline_;
    }
    for (const PendingControl* control = pending_controls_.get(); control != nullptr;
         control = control->next.get()) {
        if (!next || control->policy.deadline < *next) {
            next = control->policy.deadline;
        }
    }
    return next;
}

bool ReceiveSession::expire_current_response(std::uint64_t now_us) {
    if (!response_deadline_) {
        return false;
    }
    const bool kAffectsSession = response_affects_session_;

    const bool kExpired = now_us > *response_deadline_;
    if (!kExpired) {
        return false;
    }
    const bool kWasActive = active();
    response_.reset();
    response_deadline_.reset();
    response_awaiting_confirmation_ = false;
    response_taken_ = false;
    response_advances_deadline_ = false;
    response_affects_session_ = false;
    if (kAffectsSession && kWasActive) {
        abort_receive(kAbortTimeout, now_us);
        return true;
    }
    return false;
}

ReceiveEvent ReceiveSession::expire(std::uint64_t now_us) {
    const bool kResponseExpired = expire_current_response(now_us);
    const bool kPendingExpired = expire_pending_controls(now_us);
    if (kResponseExpired || kPendingExpired) {
        return ReceiveEvent::kTimeout;
    }
    if (!active() || !deadline_ || now_us < *deadline_) {
        return ReceiveEvent::kIgnored;
    }
    if (cmdt_) {
        abort_receive(kAbortTimeout, now_us);
    } else {
        abort_receive(std::nullopt, now_us);
    }
    return ReceiveEvent::kTimeout;
}
}
