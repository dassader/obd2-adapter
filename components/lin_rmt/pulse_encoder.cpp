#include "lin_core/frame.hpp"
#include "pulse.hpp"

#include <climits>
#include <cstddef>
#include <cstdint>
#include <hal/rmt_types.h>
#include <span>

namespace obd2::lin::rmt {
unsigned pulse_clock(unsigned baud) {
    constexpr unsigned kFastBaud = 10000;
    constexpr unsigned kMediumBaud = 2500;
    constexpr unsigned kFast = 4000000;
    constexpr unsigned kSlow = 500000;
    if (baud >= kFastBaud) {
        return kFast;
    }
    return baud >= kMediumBaud ? kMicros : kSlow;
}
namespace {
constexpr unsigned kHalves = 2;
class Encoder {
  public:
    Encoder(Symbols& symbols, Timing timing)
        : symbols_(symbols), clock_(timing.clock), baud_(timing.baud) {}
    void bits(bool high, unsigned count) {
        position_ += count;
        const auto kBoundary = (position_ * clock_ + baud_ / kHalves) / baud_;
        constexpr unsigned kLevelShift = 15;
        constexpr unsigned kHalfWord = 16;
        const auto kPulse = (static_cast<unsigned>(high) << kLevelShift) | (kBoundary - ticks_);
        auto& symbol = symbols_[halves_ / kHalves];
        if (halves_ % kHalves == 0) {
            symbol.val = kPulse;
        } else {
            symbol.val |= kPulse << kHalfWord;
        }
        ticks_ = kBoundary;
        ++halves_;
    }
    void byte(std::uint8_t value) {
        bits(false, 1);
        for (unsigned index = 0; index < CHAR_BIT; ++index) {
            bits(((value >> index) & 1U) != 0, 1);
        }
        bits(true, 1);
    }
    [[nodiscard]] std::size_t size() const {
        return halves_ / kHalves;
    }

  private:
    std::span<rmt_symbol_word_t> symbols_;
    unsigned clock_;
    unsigned baud_;
    unsigned position_{};
    unsigned ticks_{};
    std::size_t halves_{};
};
}
std::size_t encode(Symbols& symbols, const Frame& frame, Timing timing, bool header) {
    Encoder encoder{symbols, timing};
    if (header) {
        constexpr unsigned kBreakBits = 14;
        constexpr unsigned kDelimiterBits = 2;
        encoder.bits(false, kBreakBits);
        encoder.bits(true, kDelimiterBits);
        encoder.byte(kSync);
        encoder.byte(pid(frame.id));
    }
    if (frame.publish) {
        for (auto value : wire_bytes(frame)) {
            encoder.byte(value);
        }
    }
    return encoder.size();
}
}
