#include "can_core/timing.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>

namespace obd2::can {
namespace {
constexpr std::uint32_t kPermill = 1000;
constexpr std::uint32_t kHalfDivisor = 2;
constexpr std::uint32_t kHighSpeedThreshold = 800000;
constexpr std::uint32_t kMediumSpeedThreshold = 500000;
constexpr std::uint32_t kHighSpeedSample = 750;
constexpr std::uint32_t kMediumSpeedSample = 800;
constexpr std::uint32_t kLowSpeedSample = 875;

std::uint32_t divider(const Timing& timing) {
    return timing.brp * (1U + timing.segment1 + timing.segment2);
}

struct Fraction {
    std::uint64_t numerator;
    std::uint32_t denominator;
};

int compare(Fraction left, Fraction right) {
    const auto kLeftWhole = left.numerator / left.denominator;
    const auto kRightWhole = right.numerator / right.denominator;
    if (kLeftWhole != kRightWhole) {
        return kLeftWhole < kRightWhole ? -1 : 1;
    }
    const auto kLeft = (left.numerator % left.denominator) * right.denominator;
    const auto kRight = (right.numerator % right.denominator) * left.denominator;
    if (kLeft == kRight) {
        return 0;
    }
    return kLeft < kRight ? -1 : 1;
}

std::uint64_t distance(std::uint64_t left, std::uint64_t right) {
    return left > right ? left - right : right - left;
}

Fraction rate_error(const Timing& timing, std::uint32_t requested) {
    const auto kDivider = divider(timing);
    return {.numerator = distance(timing.clock_hz, std::uint64_t{requested} * kDivider),
            .denominator = kDivider};
}

std::uint32_t sample_point(std::uint32_t requested) {
    if (requested >= kHighSpeedThreshold) {
        return kHighSpeedSample;
    }
    return requested >= kMediumSpeedThreshold ? kMediumSpeedSample : kLowSpeedSample;
}

Fraction sample_error(const Timing& timing, std::uint32_t requested) {
    const auto kTarget = sample_point(requested);
    const std::uint32_t kTotal = 1U + timing.segment1 + timing.segment2;
    return {.numerator = distance(std::uint64_t{1U + timing.segment1} * kPermill,
                                  std::uint64_t{kTarget} * kTotal),
            .denominator = kTotal};
}

bool better(const Timing& candidate, const Timing& best, std::uint32_t requested) {
    const int kRate = compare(rate_error(candidate, requested), rate_error(best, requested));
    if (kRate != 0) {
        return kRate < 0;
    }
    const int kSample = compare(sample_error(candidate, requested), sample_error(best, requested));
    return kSample < 0 || (kSample == 0 && candidate.brp < best.brp);
}

void consider(Timing candidate, std::uint32_t requested, std::optional<Timing>& best) {
    if (!best || better(candidate, *best, requested)) {
        best = candidate;
    }
}
}

bool valid_timing(const Timing& timing) {
    return timing.clock_hz != 0 && timing.brp >= kMinimumBrp && timing.brp <= kMaximumBrp &&
           timing.brp % kBrpStep == 0 && timing.segment1 >= 1 &&
           timing.segment1 <= kMaximumSegment1 && timing.segment2 >= 1 &&
           timing.segment2 <= kMaximumSegment2 && timing.sjw >= 1 &&
           timing.sjw <= std::min(timing.segment2, kMaximumSjw);
}

std::uint32_t rounded_bitrate(const Timing& timing) {
    if (!valid_timing(timing)) {
        return 0;
    }
    const auto kDivider = divider(timing);
    return static_cast<std::uint32_t>((std::uint64_t{timing.clock_hz} + kDivider / kHalfDivisor) /
                                      kDivider);
}

std::optional<Timing> nearest_timing(std::uint32_t clock_hz, std::uint32_t requested_bps) {
    if (clock_hz == 0) {
        return std::nullopt;
    }
    std::optional<Timing> best;
    for (std::uint8_t segment1 = 1; segment1 <= kMaximumSegment1; ++segment1) {
        for (std::uint8_t segment2 = 1; segment2 <= kMaximumSegment2; ++segment2) {
            const std::uint32_t kTotal = 1U + segment1 + segment2;
            const auto kIdeal = requested_bps == 0
                                    ? kMaximumBrp
                                    : clock_hz / (std::uint64_t{requested_bps} * kTotal);
            const auto kLower = static_cast<std::uint32_t>(std::clamp(kIdeal - (kIdeal % kBrpStep),
                                                                      std::uint64_t{kMinimumBrp},
                                                                      std::uint64_t{kMaximumBrp}));
            const auto kUpper = std::min(kMaximumBrp, kLower + kBrpStep);
            const Timing kCandidate{
                .clock_hz = clock_hz,
                .brp = kLower,
                .segment1 = segment1,
                .segment2 = segment2,
                .sjw = std::max(std::uint8_t{1}, static_cast<std::uint8_t>(std::min(
                                                     std::uint32_t{segment2} / kHalfDivisor,
                                                     std::uint32_t{kMaximumSjw})))};
            consider(kCandidate, requested_bps, best);
            Timing upper = kCandidate;
            upper.brp = kUpper;
            consider(upper, requested_bps, best);
        }
    }
    return best;
}
}
