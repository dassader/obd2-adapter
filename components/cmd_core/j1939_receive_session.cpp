#include "cmd_core/j1939_receive_session.hpp"

#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "j1939_transport_internal.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
namespace obd2::j1939 {
void ReceiveSession::FreeDeleter::operator()(std::uint8_t* data) const noexcept {
    std::free(data);
}
ReceiveSession::ReceiveSession(ReceiveOptions options, ReceiveAllocate allocate)
    : options_(options), allocate_(allocate == nullptr ? std::malloc : allocate) {}

ReceiveSession::~ReceiveSession() {
    clear_pending_controls();
}

void ReceiveSession::reset() {
    buffer_.reset();
    buffer_size_ = 0;
    received_bytes_ = 0;
    total_packets_ = 0;
    received_packets_ = 0;
    block_remaining_ = 0;
    peer_max_packets_ = kMaximumPackets;
    passive_window_ = {};
    pgn_ = Pgn{};
    priority_ = 0;
    state_ = ReceiveState::kIdle;
    deadline_.reset();
    clear_session_responses();
    cmdt_ = false;
}

std::span<const std::uint8_t> ReceiveSession::payload() const {
    if (state_ != ReceiveState::kComplete || !buffer_) {
        return {};
    }
    return std::span<const std::uint8_t>{buffer_.get(), buffer_size_};
}

void ReceiveSession::abort_receive(std::optional<std::uint8_t> reason, std::uint64_t at_us) {
    clear_session_responses();
    const bool kWasActive =
        state_ == ReceiveState::kReceivingBam || state_ == ReceiveState::kReceivingCmdt;
    if (cmdt_ && sends_controls() && reason && kWasActive) {
        queue_abort({.reason = *reason, .at_us = at_us});
    }
    buffer_.reset();
    buffer_size_ = 0;
    received_bytes_ = 0;
    block_remaining_ = 0;
    state_ = ReceiveState::kAborted;
    deadline_.reset();
}

ReceiveEvent ReceiveSession::allocation_failed(const ControlFrame& frame, bool bam,
                                               std::uint64_t arrival_us) {
    reset();
    pgn_ = frame.pgn;
    priority_ = frame.priority;
    cmdt_ = !bam;
    if (!bam && sends_controls()) {

        queue_abort({.reason = kAbortBusy, .at_us = arrival_us});
    }

    state_ = ReceiveState::kAborted;
    return ReceiveEvent::kOverflow;
}
bool ReceiveSession::valid_reception(const ControlFrame& frame, bool bam,
                                     std::uint32_t timeout) const {
    return valid_announcement(frame) && timeout != 0 &&
           (bam || (options_.max_packets_per_cts != 0 && options_.timing.tr_timeout_ms != 0));
}
ReceiveEvent ReceiveSession::begin(const ControlFrame& frame, bool bam, std::uint64_t arrival_us) {
    const auto kSize = static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(frame.parameters.at(0)) |
        (static_cast<std::uint16_t>(frame.parameters.at(1)) << detail::kBitsPerByte));
    const auto kPackets = frame.parameters.at(detail::kParameter3);
    const auto kTimeout =
        bam ? options_.timing.bam_timeout_ms : options_.timing.cts_response_timeout_ms;
    if (!valid_reception(frame, bam, kTimeout)) {
        return ReceiveEvent::kMalformed;
    }
    auto* const kStorage = static_cast<std::uint8_t*>(allocate_(kSize));
    if (kStorage == nullptr) {
        return allocation_failed(frame, bam, arrival_us);
    }
    reset();
    buffer_.reset(kStorage);
    buffer_size_ = kSize;
    total_packets_ = kPackets;
    pgn_ = frame.pgn;
    priority_ = frame.priority;
    cmdt_ = !bam;
    peer_max_packets_ = bam ? kMaximumPackets : frame.parameters.at(detail::kParameter4);
    passive_window_.maximum_packets = peer_max_packets_;
    state_ = bam ? ReceiveState::kReceivingBam : ReceiveState::kReceivingCmdt;
    deadline_ = detail::add_timeout(arrival_us, detail::TimeoutMs{.value = kTimeout});
    if (!bam && sends_controls() && !queue_cts(arrival_us)) {
        return ReceiveEvent::kOverflow;
    }
    return ReceiveEvent::kStarted;
}

bool ReceiveSession::active() const noexcept {
    return state_ == ReceiveState::kReceivingBam || state_ == ReceiveState::kReceivingCmdt;
}

bool ReceiveSession::sends_controls() const noexcept {
    return !options_.passive && options_.controls_enabled;
}

bool ReceiveSession::occupied() const noexcept {
    return active() || response_ || response_awaiting_confirmation_ || response_deadline_ ||
           has_session_response();
}

bool ReceiveSession::has_session_response() const noexcept {
    if (response_awaiting_confirmation_ && response_affects_session_) {
        return true;
    }
    for (const PendingControl* control = pending_controls_.get(); control != nullptr;
         control = control->next.get()) {
        if (control->policy.affects_session) {
            return true;
        }
    }
    return false;
}

void ReceiveSession::cancel(std::uint8_t abort_reason, std::uint64_t at_us) {
    const bool kActive =
        state_ == ReceiveState::kReceivingBam || state_ == ReceiveState::kReceivingCmdt;
    if (!kActive) {
        return;
    }
    if (cmdt_) {
        abort_receive(abort_reason, at_us);
    } else {
        abort_receive(std::nullopt, at_us);
    }
}

bool ReceiveSession::release() {
    if (state_ == ReceiveState::kReceivingBam || state_ == ReceiveState::kReceivingCmdt ||
        response_ || pending_controls_ || response_awaiting_confirmation_ || response_deadline_) {
        return false;
    }
    reset();
    return true;
}
}
