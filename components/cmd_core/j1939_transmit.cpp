#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transmitter.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "j1939_transport_internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
namespace obd2::j1939 {
Transmitter::Transmitter(std::span<const std::uint8_t> payload, TransmitOptions options)
    : payload_(payload), options_(options) {
    const auto kCanonicalPgn = canonical_pgn(options.pgn.value);
    if (options.pgn.value > kPgnMask || kCanonicalPgn.value != options.pgn.value) {
        state_ = TransmitState::kAborted;
        error_ = TransmitError::kInvalidRequest;
        payload_ = {};
        return;
    }
    options_.pgn = kCanonicalPgn;
    bam_ = options_.destination == kBroadcastAddress;
    if (!valid_request()) {
        state_ = TransmitState::kAborted;
        error_ = TransmitError::kInvalidRequest;
        payload_ = {};
        return;
    }
    message_size_ = static_cast<std::uint16_t>(payload_.size());
    total_packets_ = detail::packet_count(payload_.size());
}

bool Transmitter::valid_request() const {
    if (payload_.size() < kMinimumTransportPayload || payload_.size() > kMaximumTransportPayload ||
        options_.priority > detail::kMaximumPriority) {
        return false;
    }
    if (bam_) {
        return options_.timing.tr_timeout_ms != 0 &&
               options_.timing.bam_interval_ms >= kDefaultBamIntervalMs &&
               options_.timing.bam_interval_ms <= kMaximumBamIntervalMs;
    }
    return options_.timing.tr_timeout_ms != 0 && options_.timing.cts_ack_timeout_ms != 0 &&
           options_.timing.cts_zero_timeout_ms != 0 && options_.max_packets_per_cts != 0;
}

SessionAddress Transmitter::transport_address() const {
    return {.priority = options_.priority,
            .source = options_.source,
            .destination = options_.destination};
}

std::optional<can::Frame> Transmitter::announcement() const {
    const std::array<std::uint8_t, 4> kParameters{
        static_cast<std::uint8_t>(payload_.size() & detail::kByteMask),
        static_cast<std::uint8_t>((payload_.size() >> detail::kBitsPerByte) & detail::kByteMask),
        static_cast<std::uint8_t>(total_packets_),
        bam_ ? detail::kReservedByte
             : static_cast<std::uint8_t>(
                   std::min<std::uint16_t>(total_packets_, options_.max_packets_per_cts))};
    return encode_control(bam_ ? Control::kBam : Control::kRts, transport_address(), options_.pgn,
                          kParameters);
}

std::optional<can::Frame> Transmitter::data_frame() const {
    const auto kOffset = static_cast<std::size_t>(next_packet_ - 1) * kTransportDataBytes;
    if (kOffset >= payload_.size()) {
        return std::nullopt;
    }
    const auto kSize = std::min(kTransportDataBytes, payload_.size() - kOffset);
    return encode_data(static_cast<std::uint8_t>(next_packet_), payload_.subspan(kOffset, kSize),
                       transport_address());
}

std::optional<can::Frame> Transmitter::prepare(std::uint64_t now_us) {
    expire(now_us);
    if (state_ != TransmitState::kReady || now_us < ready_at_) {
        return std::nullopt;
    }
    gap_deadline_.reset();
    if (!announced_) {
        auto frame = announcement();
        if (!frame) {
            abort_session(TransmitError::kInvalidRequest, std::nullopt);
            return std::nullopt;
        }
        pending_announcement_ = true;
        state_ = TransmitState::kPending;
        pending_deadline_ =
            detail::add_timeout(now_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms});
        return frame;
    }
    if (!bam_ && block_remaining_ == 0) {
        return std::nullopt;
    }
    auto frame = data_frame();
    if (!frame) {
        abort_session(TransmitError::kInvalidRequest, std::nullopt);
        return std::nullopt;
    }
    pending_announcement_ = false;
    state_ = TransmitState::kPending;
    pending_deadline_ =
        detail::add_timeout(now_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms});
    return frame;
}

void Transmitter::finish_announcement(std::uint64_t at_us) {
    if (bam_) {
        next_packet_ = 1;
        state_ = TransmitState::kReady;
        ready_at_ =
            detail::add_timeout(at_us, detail::TimeoutMs{.value = options_.timing.bam_interval_ms});
        gap_deadline_ =
            detail::add_timeout(at_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms});
        return;
    }
    state_ = TransmitState::kWaitingCts;
    deadline_ =
        detail::add_timeout(at_us, detail::TimeoutMs{.value = options_.timing.cts_ack_timeout_ms});
    gap_deadline_.reset();
}

void Transmitter::finish_data(std::uint64_t at_us) {
    highest_transmitted_packet_ = std::max(highest_transmitted_packet_, next_packet_);
    if (next_packet_ == total_packets_) {
        gap_deadline_.reset();
        if (bam_) {
            payload_ = {};
            state_ = TransmitState::kComplete;
            return;
        }

        state_ = TransmitState::kWaitingEoma;
        deadline_ = detail::add_timeout(
            at_us, detail::TimeoutMs{.value = options_.timing.cts_ack_timeout_ms});
        return;
    }
    ++next_packet_;
    if (bam_) {
        state_ = TransmitState::kReady;
        ready_at_ =
            detail::add_timeout(at_us, detail::TimeoutMs{.value = options_.timing.bam_interval_ms});
        gap_deadline_ =
            detail::add_timeout(at_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms});
        return;
    }
    if (block_remaining_ > 0) {
        --block_remaining_;
    }
    if (block_remaining_ == 0) {
        state_ = TransmitState::kWaitingCts;
        deadline_ = detail::add_timeout(
            at_us, detail::TimeoutMs{.value = options_.timing.cts_ack_timeout_ms});
        gap_deadline_.reset();
        return;
    }
    state_ = TransmitState::kReady;
    ready_at_ = at_us;
    gap_deadline_ =
        detail::add_timeout(at_us, detail::TimeoutMs{.value = options_.timing.tr_timeout_ms});
}

void Transmitter::confirmed(std::uint64_t at_us, bool actual_completion) {
    expire(at_us);
    if (state_ != TransmitState::kPending) {
        return;
    }
    pending_deadline_.reset();
    control_lower_bound_us_ = actual_completion ? std::optional{at_us} : std::nullopt;
    if (pending_announcement_) {
        pending_announcement_ = false;
        announced_ = true;
        finish_announcement(at_us);
        return;
    }
    finish_data(at_us);
}

void Transmitter::final_confirmation(std::uint64_t at_us, bool actual_completion) {
    if (state_ != TransmitState::kWaitingEoma) {
        return;
    }
    control_lower_bound_us_ = actual_completion ? std::optional{at_us} : std::nullopt;
    deadline_ =
        detail::add_timeout(at_us, detail::TimeoutMs{.value = options_.timing.cts_ack_timeout_ms});
}
}
