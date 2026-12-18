#include "driver.hpp"
#include "esp_timer.h"
#include "lin_core/frame.hpp"

#include <cstdint>

namespace obd2::lin::rmt {
namespace {
constexpr unsigned kSyncRuns = 9;
constexpr unsigned kHalves = 2;
unsigned now() {
    return static_cast<std::uint32_t>(esp_timer_get_time());
}
}
void SlaveReceiver::reset() {
    phase_ = Phase::kBreak;
    active_ = false;
    offset_ = 0;
}
void SlaveReceiver::event(const Edge& edge) {
    if (edge.type == EdgeType::kWake) {
        return;
    }
    if (edge.epoch != epoch_) {
        reset();
        seen_ = false;
        epoch_ = edge.epoch;
    }
    constexpr unsigned kBreakBits = 11;
    if (seen_ && low_ && edge.type == EdgeType::kHigh &&
        edge.tick - previous_ >= (kBreakBits * kMicros + driver_->baud_ - 1U) / driver_->baud_) {
        reset();
        phase_ = Phase::kDelimiter;
    } else {
        signal(edge);
    }
    seen_ = true;
    low_ = edge.type == EdgeType::kLow;
    previous_ = edge.tick;
}
void SlaveReceiver::signal(const Edge& edge) {
    if (phase_ == Phase::kDelimiter) {
        if (edge.type == EdgeType::kLow && edge.tick - previous_ >= kMicros / driver_->baud_) {
            phase_ = Phase::kSyncField;
            sync_runs_ = 0;
            nine_ticks_ = 0;
        } else {
            reset();
        }
    } else if (phase_ == Phase::kSyncField) {
        sync(edge);
    } else if (phase_ == Phase::kPid || phase_ == Phase::kBody) {
        serial(edge);
    }
}
void SlaveReceiver::sync(const Edge& edge) {
    constexpr unsigned kTolerance = kMicros / 5U;
    const auto kWidth = edge.tick - previous_;
    const auto kScaled = static_cast<std::uint64_t>(kWidth) * driver_->baud_;
    const bool kHigh = edge.type == EdgeType::kHigh;
    if (kHigh != (sync_runs_ % kHalves == 0) || kScaled < kMicros - kTolerance ||
        kScaled > kMicros + kTolerance + driver_->baud_) {
        reset();
        return;
    }
    nine_ticks_ += kWidth;
    if (++sync_runs_ == kSyncRuns) {
        baud_ = (kSyncRuns * kMicros + nine_ticks_ / kHalves) / nine_ticks_;
        phase_ = Phase::kPid;
    }
}
void SlaveReceiver::start_byte(const Edge& edge) {
    start_ = edge.tick;
    wall_ = edge.wall;
    active_ = true;
    sample_ = 0;
    value_ = 0;
    level_ = false;
    const auto kElapsed = now() - wall_;
    const auto kLength = (kCharacterBits * nine_ticks_ + kSyncRuns - 1U) / kSyncRuns;
    if (!driver_->wake_after(kElapsed < kLength ? kLength - kElapsed : 1U)) {
        reset();
    }
}
bool SlaveReceiver::sample(unsigned ticks) {
    constexpr unsigned kStop = kCharacterBits - 1U;
    while (sample_ < kCharacterBits &&
           ticks >= ((kHalves * sample_ + 1U) * nine_ticks_ + kSyncRuns) / (kHalves * kSyncRuns)) {
        if ((sample_ == 0 && level_) || (sample_ == kStop && !level_)) {
            reset();
            return false;
        }
        if (level_ && sample_ > 0 && sample_ < kStop) {
            value_ |= 1U << (sample_ - 1U);
        }
        ++sample_;
    }
    return true;
}
void SlaveReceiver::serial(const Edge& edge) {
    const bool kHigh = edge.type == EdgeType::kHigh;
    if (active_) {
        if (!sample(edge.tick - start_)) {
            return;
        }
        if (sample_ < kCharacterBits) {
            level_ = kHigh;
            return;
        }
        complete();
    }
    if (kHigh || phase_ == Phase::kBreak) {
        return;
    }
    if (phase_ == Phase::kPid &&
        (edge.tick - previous_) * std::uint64_t{kSyncRuns} < nine_ticks_ / kHalves) {
        reset();
        return;
    }
    start_byte(edge);
}
void SlaveReceiver::elapsed() {
    if (!active_) {
        return;
    }
    const auto kElapsed = now() - wall_;
    if (kElapsed * std::uint64_t{kSyncRuns} >= std::uint64_t{kCharacterBits} * nine_ticks_ &&
        sample(kElapsed) && sample_ == kCharacterBits) {
        complete();
    }
}
void SlaveReceiver::identifier(std::uint8_t value) {
    constexpr unsigned kIdMask = 0x3F;
    const auto kId = static_cast<std::uint8_t>(value & kIdMask);
    if (pid(kId) != value || kId > kResponse) {
        reset();
        return;
    }
    frame_ = driver_->registration(kId);
    if (frame_.length == 0) {
        reset();
        return;
    }
    if (!frame_.publish) {
        phase_ = Phase::kBody;
        return;
    }
    constexpr unsigned kSlackBitsPerByte = 4;
    const auto kMaxBits = kCharacterBits + (kSlackBitsPerByte * (frame_.length + 1U));
    if ((now() - wall_) * std::uint64_t{kSyncRuns} <= std::uint64_t{kMaxBits} * nine_ticks_ &&
        driver_->connection_.valid()) {
        static_cast<void>(driver_->transmit(frame_, baud_, false));
    }
    reset();
}
void SlaveReceiver::complete() {
    active_ = false;
    const auto kValue = static_cast<std::uint8_t>(value_);
    if (phase_ == Phase::kPid) {
        identifier(kValue);
        return;
    }
    frame_.bytes.at(offset_++) = kValue;
    if (offset_ == wire_bytes(frame_).size()) {
        if (kValue == checksum(frame_) && driver_->connection_.valid()) {
            driver_->enqueue(frame_);
        }
        reset();
    }
}
}
