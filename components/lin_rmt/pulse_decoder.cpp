#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"
#include "pulse.hpp"

#include <bit>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <hal/rmt_types.h>
#include <optional>
#include <span>

namespace obd2::lin::rmt {
namespace {
constexpr unsigned kSyncRuns = 9;
constexpr unsigned kHalves = 2;
struct Run {
    unsigned ticks{};
    bool high{};
};
class Cursor {
  public:
    explicit Cursor(std::span<const rmt_symbol_word_t> symbols) : symbols_(symbols) {
        next();
    }
    void next() {
        start_ += run_.ticks;
        while (index_ < symbols_.size() * kHalves) {
            const auto& symbol = symbols_[index_ / kHalves];
            const bool kSecond = index_++ % kHalves != 0;
            constexpr unsigned kHalfWidth = 16;
            constexpr unsigned kDuration = 0x7fff;
            constexpr unsigned kLevel = 0x8000;
            const auto kWord = std::bit_cast<std::uint32_t>(symbol);
            const auto kHalf = kSecond ? kWord >> kHalfWidth : kWord;
            run_ = {.ticks = kHalf & kDuration, .high = (kHalf & kLevel) != 0};
            if (run_.ticks != 0) {
                return;
            }
        }
        run_ = {.high = true};
    }
    [[nodiscard]] bool start_bit() {
        while (run_.high && run_.ticks != 0) {
            next();
        }
        return !run_.high;
    }
    bool high_at(unsigned tick) {
        while (run_.ticks != 0 && tick >= start_ + run_.ticks) {
            next();
        }
        return run_.high;
    }
    [[nodiscard]] Run run() const {
        return run_;
    }
    [[nodiscard]] unsigned start() const {
        return start_;
    }

  private:
    std::span<const rmt_symbol_word_t> symbols_;
    std::size_t index_{};
    unsigned start_{};
    Run run_{};
};
unsigned measure(Cursor cursor, unsigned baud) {
    unsigned sum{};
    const auto kClock = pulse_clock(baud);
    constexpr unsigned kToleranceDenominator = 5;
    for (unsigned i = 0; i < kSyncRuns; ++i) {
        const auto kRun = cursor.run();
        const auto kPeriod = static_cast<std::uint64_t>(kRun.ticks) * baud;
        if (kRun.high != (i % kHalves != 0) ||
            kPeriod < kClock - (kClock / kToleranceDenominator) ||
            kPeriod > kClock + (kClock / kToleranceDenominator) + baud) {
            return 0;
        }
        sum += kRun.ticks;
        cursor.next();
    }
    return sum;
}
std::optional<std::uint8_t> byte(Cursor& cursor, unsigned nine_bits) {
    if (!cursor.start_bit()) {
        return std::nullopt;
    }
    const auto kStart = cursor.start();
    const auto kSample = [&](unsigned halves) {
        return cursor.high_at(kStart + ((halves * nine_bits + kSyncRuns) / (kHalves * kSyncRuns)));
    };
    if (kSample(1)) {
        return std::nullopt;
    }
    std::uint8_t value{};
    for (unsigned i = 0; i < CHAR_BIT; ++i) {
        constexpr unsigned kFirstDataSample = 3;
        if (kSample(kFirstDataSample + (kHalves * i))) {
            value |= static_cast<std::uint8_t>(1U << i);
        }
    }
    constexpr unsigned kStopSample = 19;
    return kSample(kStopSample) ? std::optional{value} : std::nullopt;
}
unsigned header(Cursor& cursor, const Frame& frame, unsigned baud) {
    constexpr unsigned kMinimumBreak = 11;
    const auto kBit = pulse_clock(baud) / baud;
    if (!cursor.start_bit() || cursor.run().ticks < kMinimumBreak * kBit) {
        return 0;
    }
    cursor.next();
    if (!cursor.run().high || cursor.run().ticks < kBit || !cursor.start_bit()) {
        return 0;
    }
    const auto kNine = measure(cursor, baud);
    if (kNine == 0 || byte(cursor, kNine) != kSync || byte(cursor, kNine) != pid(frame.id)) {
        return 0;
    }
    return kNine;
}
Result missing(const Frame& frame, std::size_t offset) {
    if (frame.publish) {
        return Result::kError;
    }
    return offset == 0 ? Result::kNoData : Result::kPartial;
}
Result body(Cursor& cursor, Frame& frame, unsigned nine) {
    for (std::size_t i = 0; i < wire_bytes(frame).size(); ++i) {
        if (!cursor.start_bit()) {
            return missing(frame, i);
        }
        const auto kValue = byte(cursor, nine);
        if (!kValue || (frame.publish && *kValue != frame.bytes.at(i))) {
            return Result::kError;
        }
        frame.bytes.at(i) = *kValue;
    }
    if (cursor.start_bit()) {
        return Result::kError;
    }
    return frame.bytes.at(frame.length) == checksum(frame) ? Result::kOk : Result::kChecksum;
}
}
Result decode(std::span<const rmt_symbol_word_t> symbols, Frame& frame, unsigned baud) {
    Cursor cursor{symbols};
    const auto kNine = header(cursor, frame, baud);
    return kNine == 0 ? Result::kError : body(cursor, frame, kNine);
}
}
