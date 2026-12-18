#include "can_core/bus.hpp"
#include "can_core/timing.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
namespace obd2::tp20 {
namespace {
constexpr std::uint64_t kOpenUs = 4000000;
constexpr std::array<std::optional<std::uint64_t>, 16> kTimerLimits{
    4000000, 1500000, 1500000, std::nullopt, std::nullopt, std::nullopt, 1000000, std::nullopt,
    50000,   200000,  300000,  20000,        100000,       2500000,      1000000, 600000};
}
bool Engine::route_available(std::uint16_t identifier) const {
    if (identifier < kDataBaseId || identifier > can::kStandardIdMask ||
        quarantine_.at(identifier) > clock_->now_us()) {
        return false;
    }
    return bus_->route_available({.id = identifier}) &&
           std::ranges::none_of(channels_, [identifier](const Channel& channel) {
               return channel.state != ChannelState::kAbsent &&
                      channel.state != ChannelState::kRetired &&
                      (channel.tx == identifier || channel.rx == identifier);
           });
}
void Engine::open(std::uint8_t unit) {
    if (bus_fault_) {
        error({.name = "CAN", .detail = "BUS_FAULT", .phase = "DRIVER"});
        return;
    }
    if (auto* existing = find(unit); existing != nullptr) {
        reuse(*existing);
        return;
    }
    if (!open_allowed(unit)) {
        return;
    }
    auto* slot = std::ranges::find_if(
        channels_, [](const Channel& channel) { return channel.state == ChannelState::kAbsent; });
    if (slot == channels_.end()) {
        error({.name = "LIMIT", .detail = "CONTEXT"});
        return;
    }
    std::uint16_t route = kDataBaseId;
    while (route <= kLastProposedId && !route_available(route)) {
        ++route;
    }
    if (route > kLastProposedId) {
        error({.name = "LIMIT", .detail = "IDS"});
        return;
    }
    if (next_generation_ == std::numeric_limits<std::uint32_t>::max()) {
        error({.name = "LIMIT", .detail = "COUNTER"});
        return;
    }
    begin_open(*slot, {.unit = unit, .receive_id = route});
}
void Engine::begin_open(Channel& channel, SetupRequest request) {
    channel.state = ChannelState::kOpening;
    channel.unit = request.unit;
    channel.generation = ++next_generation_;
    channel.rx = request.receive_id;
    channel.local = local_;
    for (std::size_t timer = 0; timer < channel.timers.size(); ++timer) {
        channel.timers.at(timer).limit = kTimerLimits.at(timer);
    }
    target_ = request.unit;
    if (!reserve_open_routes(channel)) {
        fault(channel, {.name = "BUSY", .detail = "OWNER", .phase = "OPEN"});
        return;
    }
    if (!managed_) {
        const auto kTiming = can::nearest_timing(bus_->clock_hz(), kBitrate);
        if (!kTiming || can::rounded_bitrate(*kTiming) != kBitrate ||
            bus_->open({.timing = *kTiming}) != can::BusResult::kOk) {
            fault(channel, {.name = "CAN", .detail = "CONFIG", .phase = "DRIVER"});
            return;
        }
        managed_ = true;
    }
    arm(channel, Timer::kOpen, kOpenUs, clock_->now_us());
    channel.setup_pending = true;
}
bool Engine::open_allowed(std::uint8_t unit) {
    const auto kPhysicalTiming = can::nearest_timing(bus_->clock_hz(), kBitrate);
    if (!managed_ && (!kPhysicalTiming || !bus_->compatible({.timing = *kPhysicalTiming}))) {
        error({.name = "BUSY", .detail = "OWNER"});
        return false;
    }
    if (!bus_->route_available({.id = kSetupBaseId}) ||
        !bus_->route_available({.id = kSetupBaseId + unit})) {
        error({.name = "BUSY", .detail = "OWNER"});
        return false;
    }
    return true;
}
void Engine::setup_reply(Channel& channel, const can::Frame& frame) {
    if (frame.extended || frame.remote || frame.dlc != kSetupFrameBytes) {
        fault(channel, {.name = "PROTOCOL", .detail = "FRAME_FORMAT", .phase = "OPEN"}, &frame);
        return;
    }
    if (frame.data.front() != 0 || frame.data.at(kSetupProtocolIndex) != 1) {
        return;
    }
    if (frame.data.at(1) >= kSetupRejectFirst && frame.data.at(1) <= kSetupRejectLast) {
        fault(channel, {.name = "REJECT", .detail = "SETUP_REFUSED", .phase = "OPEN"}, &frame);
        return;
    }
    const auto kReply = decode_setup(frame, {.unit = channel.unit, .receive_id = channel.rx});
    if (!kReply || !route_available(kReply->transmit_id)) {
        fault(channel, {.name = "PROTOCOL", .detail = "SETUP_FORMAT", .phase = "OPEN"}, &frame);
        return;
    }
    if (bus_->claim_route({.id = kReply->transmit_id}) != can::BusResult::kOk) {
        fault(channel, {.name = "BUSY", .detail = "OWNER", .phase = "OPEN"}, &frame);
        return;
    }
    channel.route_claims |= kTransmitRouteClaim;
    channel.tx = kReply->transmit_id;
    disarm(channel, Timer::kSetup);
    channel.parameters_pending = true;
}
bool Engine::reserve_open_routes(Channel& channel) {
    const std::array<std::uint32_t, 3> kIds{kSetupBaseId, kSetupBaseId + channel.unit, channel.rx};
    for (std::size_t index = 0; index < kIds.size(); ++index) {
        if (bus_->claim_route({.id = kIds.at(index)}) != can::BusResult::kOk) {
            return false;
        }
        channel.route_claims |= static_cast<std::uint8_t>(1U << index);
    }
    return true;
}
void Engine::release_routes(Channel& channel, std::uint64_t until) {
    const std::array<std::uint32_t, 4> kIds{kSetupBaseId, kSetupBaseId + channel.unit, channel.rx,
                                            channel.tx};
    for (std::size_t index = 0; index < kIds.size(); ++index) {
        if ((channel.route_claims & (1U << index)) != 0) {
            bus_->release_route({.id = kIds.at(index)}, index < kSetupRouteCount ? 0 : until);
        }
    }
    channel.route_claims = 0;
}
void Engine::restore_bus() {
    if (!managed_ || std::ranges::any_of(channels_, [](const Channel& channel) {
            return channel.state == ChannelState::kOpen ||
                   channel.state == ChannelState::kOpening ||
                   channel.state == ChannelState::kClosing;
        })) {
        return;
    }
    if (bus_->close() != can::BusResult::kOk) {
        bus_fault_ = true;
    }
    managed_ = false;
}
void Engine::reuse(Channel& channel) {
    if (channel.state == ChannelState::kRetired) {
        error({.name = "STATE", .detail = "RETAINED"}, &channel);
        return;
    }
    if (!guard(channel, true)) {
        return;
    }
    selection_ = channel.unit;
    append("TP:OPEN");
    emit_identity(*&channel);
    append(",TX=");
    hex(channel.tx, kIdentifierHexDigits);
    append(",RX=");
    hex(channel.rx, kIdentifierHexDigits);
    append(",REUSED=1\r");
    ok();
}
}
