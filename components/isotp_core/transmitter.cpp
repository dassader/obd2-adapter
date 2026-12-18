#include "isotp_core/transmitter.hpp"

#include "can_core/bus.hpp"
#include "isotp_core/address.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
namespace obd2::isotp {
namespace {
constexpr std::uint8_t kSingleCapacity = can::kMaximumDataLength - 1;
constexpr std::uint8_t kByteBits = 8;
constexpr std::uint8_t kByteMask = 0xFF;
constexpr std::uint8_t kSequenceMask = 0xF;
constexpr std::uint8_t kFirstType = 0x10;
constexpr std::uint8_t kConsecutiveType = 0x20;
constexpr std::uint8_t kFlowType = 0x30;
constexpr std::uint8_t kTypeMask = 0xF0;
constexpr std::uint8_t kFlowSize = 3;
constexpr std::uint8_t kOverflowStatus = 2;
constexpr std::uint8_t kShortFirstSize = 2;
constexpr std::uint8_t kLongFirstSize = 6;
constexpr std::uint32_t kShortLengthMaximum = 0xFFF;
constexpr std::uint8_t kMaximumMillisecondCode = 0x7F;
constexpr std::uint8_t kFirstMicrosecondCode = 0xF1;
constexpr std::uint8_t kLastMicrosecondCode = 0xF9;
constexpr std::uint8_t kMicrosecondBase = 0xF0;
constexpr std::uint32_t kMicrosPerMillisecond = 1000;
constexpr std::uint32_t kMicrosecondStep = 100;
constexpr std::uint32_t kReservedSeparationUs = 127000;
std::uint64_t deadline(std::uint64_t start, std::uint64_t duration) {
    constexpr auto kMaximum = std::numeric_limits<std::uint64_t>::max();
    return start + std::min(duration, kMaximum - start);
}
}
Transmitter::Transmitter(std::span<const std::uint8_t> payload, TransmitOptions options)
    : payload_(payload), options_(options) {
    const bool kSegmented =
        payload.size() > std::size_t{kSingleCapacity} -
                             static_cast<std::size_t>(options.transmit.extension.has_value());
    if (payload.empty() || payload.size() > std::numeric_limits<std::uint32_t>::max() ||
        !valid_address(options.transmit) || !valid_address(options.flow_control) ||
        (kSegmented && (options.functional || options.flow_timeout_us == 0))) {
        abort(TransmitError::kInvalidRequest);
    }
}
std::uint8_t Transmitter::first_header(can::Frame& frame) const {
    const auto kOffset = static_cast<std::uint8_t>(options_.transmit.extension.has_value());
    const auto kLength = static_cast<std::uint32_t>(payload_.size());
    frame.data.at(kOffset) = kFirstType;
    if (kLength <= kShortLengthMaximum) {
        frame.data.at(kOffset) |= static_cast<std::uint8_t>(kLength >> kByteBits);
        frame.data.at(kOffset + 1) = static_cast<std::uint8_t>(kLength & kByteMask);
        return static_cast<std::uint8_t>(kOffset + kShortFirstSize);
    }
    frame.data.at(kOffset + 1) = 0;
    for (auto index = kShortFirstSize; index < kLongFirstSize; ++index) {
        const auto kShift = (kLongFirstSize - 1 - index) * kByteBits;
        frame.data.at(kOffset + index) = static_cast<std::uint8_t>((kLength >> kShift) & kByteMask);
    }
    return static_cast<std::uint8_t>(kOffset + kLongFirstSize);
}
can::Frame Transmitter::next_frame() {
    can::Frame frame{.id = options_.transmit.id, .extended = options_.transmit.extended};
    if (options_.filler) {
        frame.data.fill(*options_.filler);
    }
    const auto kOffset = static_cast<std::uint8_t>(options_.transmit.extension.has_value());
    if (options_.transmit.extension) {
        frame.data.at(0) = *options_.transmit.extension;
    }
    auto data_offset = static_cast<std::uint8_t>(kOffset + 1);
    if (payload_.size() <= std::size_t{kSingleCapacity} - kOffset) {
        frame.data.at(kOffset) = static_cast<std::uint8_t>(payload_.size());
    } else if (confirmed_ == 0) {
        data_offset = first_header(frame);
    } else {
        frame.data.at(kOffset) = static_cast<std::uint8_t>(kConsecutiveType | sequence_);
    }
    pending_size_ = std::min(payload_.size() - confirmed_, can::kMaximumDataLength - data_offset);
    std::ranges::copy(payload_.subspan(confirmed_, pending_size_),
                      std::span{frame.data}.subspan(data_offset).begin());
    frame.dlc = options_.filler ? static_cast<std::uint8_t>(can::kMaximumDataLength)
                                : static_cast<std::uint8_t>(data_offset + pending_size_);
    return frame;
}
std::optional<can::Frame> Transmitter::prepare(std::uint64_t now_us) {
    if (state_ != TransmitState::kReady || now_us < ready_at_) {
        return std::nullopt;
    }
    state_ = TransmitState::kPending;
    return next_frame();
}
void Transmitter::begin_flow_wait(std::uint64_t at_us, bool actual_completion) {
    flow_deadline_ = deadline(at_us, options_.flow_timeout_us);
    flow_lower_bound_us_ = actual_completion ? std::optional{at_us} : std::nullopt;
    state_ = TransmitState::kWaitingFlow;
}
void Transmitter::restart_flow_wait(std::uint64_t at_us) {
    flow_deadline_ = deadline(at_us, options_.flow_timeout_us);
    state_ = TransmitState::kWaitingFlow;
}
void Transmitter::confirmed(std::uint64_t at_us, bool actual_completion) {
    if (state_ != TransmitState::kPending) {
        return;
    }
    const bool kFirst = confirmed_ == 0;
    confirmed_ += pending_size_;
    pending_size_ = 0;
    if (confirmed_ == payload_.size()) {
        state_ = TransmitState::kComplete;
        payload_ = {};
        return;
    }
    if (kFirst) {
        begin_flow_wait(at_us, actual_completion);
        return;
    }
    last_consecutive_us_ = at_us;
    has_consecutive_ = true;
    sequence_ = static_cast<std::uint8_t>((sequence_ + 1) & kSequenceMask);
    if (block_size_ != 0) {
        ++block_sent_;
    }
    if (block_size_ != 0 && block_sent_ == block_size_) {
        begin_flow_wait(at_us, actual_completion);
    } else {
        ready_at_ = deadline(at_us, separation_us_);
        state_ = TransmitState::kReady;
    }
}
std::uint32_t Transmitter::separation(std::uint8_t encoded) {
    std::uint32_t micros = kReservedSeparationUs;
    if (encoded <= kMaximumMillisecondCode) {
        micros = std::uint32_t{encoded} * kMicrosPerMillisecond;
    } else if (encoded >= kFirstMicrosecondCode && encoded <= kLastMicrosecondCode) {
        micros = static_cast<std::uint32_t>(encoded - kMicrosecondBase) * kMicrosecondStep;
    } else {
        reserved_separation_ = true;
    }
    if (reserved_separation_) {
        micros = kReservedSeparationUs;
    }
    const auto kAdjusted = std::uint64_t{micros} + options_.separation_adjustment_us;

    const auto kLimited = std::min(kAdjusted, std::uint64_t{options_.separation_limit_us});
    return static_cast<std::uint32_t>(std::max(std::uint64_t{micros}, kLimited));
}
void Transmitter::continue_flow(const can::Frame& frame, std::uint64_t arrival_us) {
    const auto kOffset = static_cast<std::uint8_t>(options_.flow_control.extension.has_value());
    block_size_ = frame.data.at(kOffset + 1);
    block_sent_ = 0;
    separation_us_ = separation(frame.data.at(kOffset + kShortFirstSize));
    ready_at_ = arrival_us;
    if (has_consecutive_) {
        ready_at_ = std::max(arrival_us, deadline(last_consecutive_us_, separation_us_));
    }
    state_ = TransmitState::kReady;
}
void Transmitter::accept_flow(const can::Frame& frame, std::uint64_t arrival_us) {
    expire(arrival_us);
    const auto kOffset = static_cast<std::uint8_t>(options_.flow_control.extension.has_value());
    if (state_ != TransmitState::kWaitingFlow || !matches_address(options_.flow_control, frame) ||
        frame.dlc < kOffset + kFlowSize || (frame.data.at(kOffset) & kTypeMask) != kFlowType) {
        return;
    }
    if (flow_lower_bound_us_ && arrival_us < *flow_lower_bound_us_) {

        return;
    }
    switch (frame.data.at(kOffset) & kSequenceMask) {
    case 0:
        continue_flow(frame, arrival_us);
        return;
    case 1:
        restart_flow_wait(arrival_us);
        return;
    case kOverflowStatus:
        abort(TransmitError::kPeerOverflow);
        return;
    default:
        abort(TransmitError::kInvalidFlowStatus);
        return;
    }
}
void Transmitter::expire(std::uint64_t now_us) {
    if (state_ == TransmitState::kWaitingFlow && now_us >= flow_deadline_) {
        abort(TransmitError::kFlowTimeout);
    }
}
void Transmitter::abort(TransmitError reason) {
    state_ = TransmitState::kAborted;
    error_ = reason;
    payload_ = {};
    pending_size_ = 0;
    flow_deadline_ = 0;
    ready_at_ = 0;
}
}
