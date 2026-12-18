#ifndef OBD2_LED_PATTERN_HPP
#define OBD2_LED_PATTERN_HPP
#include "profile.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace obd2::board {
using Levels = std::array<std::uint32_t, kLedCount>;
struct Indicators {
    bool online{};
    bool access_point{};
    bool client{};
    bool traffic{};
    bool fault{};
};
inline constexpr std::uint32_t kLedPeak = 800;
inline constexpr std::uint32_t kLedIdle = 5;
inline constexpr std::uint32_t kSearchMs = 1200;
inline constexpr std::uint32_t kSweepStepMs = 450;
inline constexpr std::uint32_t kIdleMs = 4 * kSweepStepMs;
inline constexpr std::uint32_t kApMs = 2800;
inline constexpr std::uint32_t kWelcomeMs = 850;
inline constexpr std::uint32_t kHeartbeatMs = 1500;
inline constexpr std::uint32_t kFlashMs = 100;
inline constexpr std::uint32_t kFaultMs = 2000;

enum class Scene : std::uint8_t { kSearch, kWaiting, kAccessPoint, kConnected, kFault };

constexpr Scene scene(Indicators state) {
    if (state.fault) {
        return Scene::kFault;
    }
    if (!state.online) {
        return Scene::kSearch;
    }
    if (state.client) {
        return Scene::kConnected;
    }
    return state.access_point ? Scene::kAccessPoint : Scene::kWaiting;
}

// Short attack, longer afterglow. Durations are in ms, with a maximum of 1800.
constexpr std::uint32_t ramp(std::uint32_t elapsed, std::uint32_t duration) {
    return (kLedPeak - kLedIdle) * elapsed * elapsed / (duration * duration);
}
constexpr std::uint32_t glow(std::uint32_t ms, std::uint32_t rise, std::uint32_t fall) {
    if (ms < rise) {
        return kLedIdle + ramp(ms, rise);
    }
    return ms < rise + fall ? kLedIdle + ramp(rise + fall - ms, fall) : kLedIdle;
}
constexpr std::uint32_t sweep(std::uint32_t ms, std::uint32_t peak) {
    constexpr std::uint32_t kRise = 325;
    constexpr std::uint32_t kTail = 800;
    return glow(((ms % kIdleMs) + kIdleMs + kRise - peak) % kIdleMs, kRise, kTail);
}
struct LedFrame {
    std::size_t count;
    std::uint32_t ms;
};
constexpr Levels waiting(LedFrame frame) {
    const auto [count, ms] = frame;
    constexpr std::uint32_t kInhale = 625;
    constexpr auto kExhale = kIdleMs - kInhale;
    if (count == 1) {
        return {glow(ms % kIdleMs, kInhale, kExhale), 0, 0};
    }
    if (count == kLedCount) {
        constexpr auto kFar = kIdleMs / 2;
        const auto kCenter = std::max(sweep(ms, kSweepStepMs), sweep(ms, kFar + kSweepStepMs));
        return {sweep(ms, 0), kCenter, sweep(ms, kFar)};
    }
    constexpr auto kPairMs = 1400U;
    constexpr auto kHalf = kPairMs / 2;
    constexpr auto kRise = 450U;
    constexpr auto kTail = kPairMs - kRise;
    const auto kPhase = ms % kPairMs;
    return {glow(kPhase, kRise, kTail), glow((kPhase + kHalf) % kPairMs, kRise, kTail), 0};
}
constexpr std::uint32_t heartbeat(std::uint32_t ms) {
    constexpr auto kRise = 75U;
    constexpr auto kFall = 225U;
    constexpr auto kEcho = kRise + kFall;
    constexpr auto kTrail = 400U;
    constexpr auto kAttenuation = 2;
    const auto kPhase = ms % kHeartbeatMs;
    if (kPhase < kEcho) {
        return glow(kPhase, kRise, kFall);
    }
    return kLedIdle + ((glow(kPhase - kEcho, kRise, kTrail) - kLedIdle) / kAttenuation);
}
constexpr Levels welcome(LedFrame frame) {
    constexpr auto kStagger = 175U;
    constexpr auto kRise = 100U;
    Levels result{};
    for (std::uint32_t i = 0; i < frame.count; ++i) {
        const auto kStart = i * kStagger;
        if (frame.ms >= kStart) {
            result.at(i) = glow(frame.ms - kStart, kRise, kWelcomeMs - kStart - kRise);
        }
    }
    return result;
}
constexpr Levels connected(LedFrame frame) {
    if (frame.ms < kWelcomeMs) {
        return welcome(frame);
    }
    Levels result{};
    constexpr auto kNetworkFloor = 80U;
    constexpr auto kAttenuation = 4;
    constexpr auto kHalf = kHeartbeatMs / 2;
    const auto kAge = frame.ms - kWelcomeMs;
    result.front() = kNetworkFloor + (glow(kAge % kHeartbeatMs, kHalf, kHalf) / kAttenuation);
    result.at(frame.count == 1 ? 0 : 1) = heartbeat(kAge);
    return result;
}
constexpr std::uint32_t warning(std::uint32_t ms) {
    constexpr auto kPairMs = kFaultMs / 2;
    constexpr auto kEcho = 250U;
    constexpr auto kFlash = 125U;
    const auto kPhase = ms % kPairMs;
    const bool kOn = kPhase < kFlash || (kPhase >= kEcho && kPhase < kEcho + kFlash);
    return kOn ? kLedPeak : kLedIdle;
}
constexpr Levels network(std::size_t count, Scene mode, std::uint32_t ms) {
    const LedFrame kFrame{.count = count, .ms = ms};
    if (mode == Scene::kWaiting) {
        return waiting(kFrame);
    }
    if (mode == Scene::kConnected) {
        return connected(kFrame);
    }
    Levels result{};
    if (mode != Scene::kSearch) {
        constexpr auto kApRise = 1050U;
        const auto kLevel =
            mode == Scene::kFault ? warning(ms) : glow(ms % kApMs, kApRise, kApMs - kApRise);
        std::fill_n(result.begin(), count, kLevel);
        return result;
    }
    const auto kStep = kSearchMs / static_cast<std::uint32_t>(count);
    constexpr auto kRise = 375U;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto kOffset = ((ms % kSearchMs) + kSearchMs - (i * kStep)) % kSearchMs;
        result.at(i) = glow(kOffset, kRise, kSearchMs - kRise);
    }
    return result;
}

// Use local time so every connection and error starts on the first beat.
class Animation {
  public:
    Levels sample(std::size_t count, Indicators state, std::uint32_t ms) {
        if (count == 0 || count > kLedCount) {
            return {};
        }
        const auto kNext = scene(state);
        if (mode_ != kNext) {
            mode_ = kNext;
            started_ = ms;
        }
        auto result = network(count, mode_, ms - started_);
        if (state.online && state.traffic && !state.fault) {
            result.at(count - 1) = kLedPeak;
        }
        return result;
    }

  private:
    Scene mode_{Scene::kSearch};
    std::uint32_t started_{};
};

// Hold short bursts long enough to see and leave a gap during sustained traffic.
struct TrafficSample {
    std::uint32_t ms;
    std::uint32_t frames;
    std::uint32_t errors{};
};
class Activity {
  public:
    bool sample(TrafficSample reading) {
        const auto [ms, frames, errors] = reading;
        if (errors != errors_) {
            errors_ = errors;
            fault_started_ = ms;
            fault_ = true;
        }
        fault_ = fault_ && ms - fault_started_ < kFaultMs;
        constexpr auto kCycleMs = kFlashMs + kFlashMs;
        const bool kChanged = frames != frames_;
        frames_ = frames;
        const auto kAge = ms - started_;
        if (active_ && kAge >= kCycleMs) {
            active_ = false;
        }
        if (!active_ && kChanged) {
            started_ = ms;
            active_ = true;
        }
        return active_ && ms - started_ < kFlashMs;
    }

    [[nodiscard]] bool fault() const {
        return fault_;
    }

  private:
    std::uint32_t errors_{};
    std::uint32_t fault_started_{};
    bool fault_{};
    std::uint32_t started_{};
    std::uint32_t frames_{};
    bool active_{};
};
}
#endif
