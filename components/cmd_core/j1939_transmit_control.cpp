#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transmitter.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "j1939_transport_internal.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
namespace obd2::j1939 {
bool Transmitter::accept_cts_sequence(std::uint8_t next) {
    const bool kRetransmission = next <= highest_transmitted_packet_;
    if (kRetransmission) {

        if (next < retry_window_start_ || cts_retries_ >= kMaximumCtsRetries) {
            abort_session(TransmitError::kProtocolError, kAbortUnassigned);
            return false;
        }
        ++cts_retries_;
    } else if (next != next_packet_) {
        abort_session(TransmitError::kProtocolError, kAbortUnassigned);
        return false;
    }
    return true;
}
void Transmitter::handle_cts(const ControlFrame& frame, std::uint64_t arrival_us) {
    const bool kWaitingEoma = state_ == TransmitState::kWaitingEoma;
    if (state_ != TransmitState::kWaitingCts && !kWaitingEoma) {
        abort_session(TransmitError::kProtocolError, kAbortCtsDuringTransfer);
        return;
    }
    const auto kPackets = frame.parameters.at(0);
    const auto kNext = frame.parameters.at(1);
    if (kPackets == 0) {

        const auto kTimeout = detail::TimeoutMs{.value = options_.timing.cts_zero_timeout_ms};
        deadline_ = detail::add_timeout(arrival_us, kTimeout);
        gap_deadline_.reset();

        return;
    }
    if (kNext == 0 || kNext > total_packets_) {
        abort_session(TransmitError::kProtocolError, kAbortUnassigned);
        return;
    }
    const auto kRemaining = static_cast<std::uint16_t>(total_packets_ - (kNext - 1));
    if (kPackets > kRemaining || kPackets > options_.max_packets_per_cts) {
        abort_session(TransmitError::kProtocolError, kAbortUnassigned);
        return;
    }

    if (!accept_cts_sequence(kNext)) {
        return;
    }
    retry_window_start_ = kNext;
    next_packet_ = kNext;
    block_remaining_ = kPackets;
    state_ = TransmitState::kReady;
    ready_at_ = arrival_us;
    deadline_.reset();
    gap_deadline_ =
        detail::add_timeout(arrival_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms});
}

void Transmitter::handle_eoma(const ControlFrame& frame) {
    if (state_ != TransmitState::kWaitingEoma || frame.pgn != options_.pgn) {
        return;
    }
    const auto kSize = static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(frame.parameters.at(0)) |
        (static_cast<std::uint16_t>(frame.parameters.at(1)) << detail::kBitsPerByte));
    if (kSize != message_size_ || frame.parameters.at(detail::kParameter3) != total_packets_) {
        abort_session(TransmitError::kProtocolError, kAbortUnassigned);
        return;
    }
    state_ = TransmitState::kComplete;
    payload_ = {};
    deadline_.reset();
    pending_deadline_.reset();
    gap_deadline_.reset();
}

void Transmitter::accept_control(const ControlFrame& frame, std::uint64_t arrival_us) {

    expire(arrival_us);
    if (state_ == TransmitState::kComplete || state_ == TransmitState::kAborted) {
        return;
    }
    if (bam_ || (control_lower_bound_us_ && arrival_us < *control_lower_bound_us_) ||
        frame.pgn != options_.pgn || frame.source != options_.destination ||
        frame.destination != options_.source) {
        return;
    }
    switch (frame.control) {
    case Control::kAbort:
        abort_session(TransmitError::kPeerAbort, std::nullopt);
        return;
    case Control::kCts:
        handle_cts(frame, arrival_us);
        return;
    case Control::kEndOfMessageAck:
        handle_eoma(frame);
        return;
    case Control::kRts:
    case Control::kBam:
    default:
        return;
    }
}

std::optional<can::Frame> Transmitter::abort_frame(std::uint8_t reason) const {
    const std::array<std::uint8_t, 4> kParameters{reason, detail::kReservedByte,
                                                  detail::kReservedByte, detail::kReservedByte};
    return encode_control(Control::kAbort, transport_address(), options_.pgn, kParameters);
}

void Transmitter::abort_session(TransmitError error, std::optional<std::uint8_t> reason) {
    if (state_ == TransmitState::kAborted) {
        return;
    }
    if (reason && !bam_ && announced_) {
        abort_frame_ = abort_frame(*reason);
    }
    state_ = TransmitState::kAborted;
    error_ = error;
    payload_ = {};
    deadline_.reset();
    pending_deadline_.reset();
    gap_deadline_.reset();
    block_remaining_ = 0;
}

void Transmitter::expire(std::uint64_t now_us) {
    if (pending_deadline_ && now_us > *pending_deadline_) {
        abort(TransmitError::kTimeout);
        return;
    }
    if (gap_deadline_ && now_us > *gap_deadline_) {
        abort_session(TransmitError::kTimeout, kAbortTimeout);
        return;
    }
    if (deadline_ && now_us >= *deadline_) {
        abort_session(TransmitError::kTimeout, kAbortTimeout);
    }
}

std::optional<std::uint64_t> Transmitter::next_deadline_us() const {
    auto next = deadline_;
    const auto kConsider = [&next](std::optional<std::uint64_t> value) {
        if (value && (!next || *value < *next)) {
            next = value;
        }
    };
    if (state_ == TransmitState::kReady && announced_ && bam_) {
        kConsider(ready_at_);
    }
    kConsider(pending_deadline_);
    kConsider(gap_deadline_);
    return next;
}

void Transmitter::abort(TransmitError reason) {
    if (state_ == TransmitState::kComplete || state_ == TransmitState::kAborted) {
        return;
    }
    state_ = TransmitState::kAborted;
    error_ = reason;
    payload_ = {};
    deadline_.reset();
    pending_deadline_.reset();
    gap_deadline_.reset();
    block_remaining_ = 0;
}

void Transmitter::cancel(std::uint8_t abort_reason) {
    if (state_ == TransmitState::kComplete || state_ == TransmitState::kAborted) {
        return;
    }
    abort_session(TransmitError::kCancelled, abort_reason);
}

std::optional<can::Frame> Transmitter::take_abort_frame() {
    auto frame = abort_frame_;
    abort_frame_.reset();
    return frame;
}
}
