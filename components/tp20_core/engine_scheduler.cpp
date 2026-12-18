#include "can_core/bus.hpp"
#include "engine_internal.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
namespace obd2::tp20 {
namespace {
constexpr std::uint64_t kMicrosPerMs = 1000;
constexpr std::uint64_t kDriverUs = 20000;
}
bool Engine::schedule_close(Channel& channel, std::uint64_t now) {
    if (channel.state != ChannelState::kClosing || channel.close_submitted || channel.tx == 0) {
        return false;
    }
    if (channel.peer_valid && now < channel.last_tx + channel.peer.t3_us()) {
        return false;
    }
    transmit(channel, {.id = channel.tx, .data = {kDisconnect}, .dlc = 1}, Purpose::kClose);
    return true;
}
std::optional<std::size_t> Engine::next_control() const {
    std::optional<std::size_t> earliest;
    std::optional<std::uint64_t> deadline;
    for (std::size_t position = 0; position < channels_.size(); ++position) {
        const auto& channel = channels_.at(position);
        if (!detail::pending_control(channel)) {
            continue;
        }
        const auto kCandidate = channel.timers.at(detail::timer_index(Timer::kControl)).end;
        if (!kCandidate) {
            continue;
        }
        const bool kEarlier = !deadline || *kCandidate < *deadline;
        const bool kTied = deadline && *kCandidate == *deadline && earliest.has_value() &&
                           channel.unit < channels_.at(*earliest).unit;
        if (kEarlier || kTied) {
            deadline = kCandidate;
            earliest = position;
        }
    }
    return earliest;
}
bool Engine::schedule_control(std::uint64_t now) {
    const auto kNext = next_control();
    auto* earliest = kNext ? &channels_.at(*kNext) : nullptr;
    const auto kDeadline = earliest == nullptr
                               ? std::nullopt
                               : earliest->timers.at(detail::timer_index(Timer::kControl)).end;
    if (earliest != nullptr &&
        (!earliest->peer_valid || now >= earliest->last_tx + earliest->peer.t3_us())) {
        transmit(*earliest, earliest->controls.front(), Purpose::kControl);
        return true;
    }
    if (kDeadline && now + kDriverUs >= *kDeadline) {
        return true;
    }
    return schedule_closing(now);
}
bool Engine::schedule_closing(std::uint64_t now) {
    Channel* first = nullptr;
    for (auto& channel : channels_) {
        if (channel.state != ChannelState::kClosing || channel.close_submitted || channel.tx == 0) {
            continue;
        }
        if (first == nullptr || channel.unit < first->unit) {
            first = &channel;
        }
    }
    return first != nullptr && schedule_close(*first, now);
}
void Engine::schedule_opening(Channel& channel) {
    if (channel.setup_pending) {
        transmit(channel, setup_frame({.unit = channel.unit, .receive_id = channel.rx}),
                 Purpose::kSetup);
    } else if (channel.parameters_pending) {
        auto parameters = channel.local.reply(channel.tx);
        parameters.data.front() = kParameterRequest;
        transmit(channel, parameters, Purpose::kParameters);
    }
}
void Engine::schedule_channel(Channel& channel, std::uint64_t now) {
    if (channel.peer_valid && now < channel.last_tx + channel.peer.t3_us()) {
        return;
    }
    if (channel.state == ChannelState::kOpening) {
        schedule_opening(channel);
        return;
    }
    if (channel.state != ChannelState::kOpen) {
        return;
    }
    const bool kSending =
        channel.tx_state == TxState::kSending || channel.tx_state == TxState::kReplay;
    if (kSending && channel.block_position < channel.block_count) {
        transmit(channel, channel.block.at(channel.block_position), Purpose::kData);
        return;
    }
    const bool kIdle = !channel.probe && channel.tx_state == TxState::kIdle &&
                       !channel.assembling && channel.control_count == 0;
    if (kIdle && probe_period_ != 0 &&
        now >= channel.last_activity + (std::uint64_t{probe_period_} * kMicrosPerMs)) {
        start_probe(channel);
    }
}
void Engine::schedule() {
    if (pending_ || bus_fault_ || !managed_) {
        return;
    }
    const auto kNow = clock_->now_us();
    if (schedule_control(kNow)) {
        return;
    }
    for (std::size_t count = 0; count < channels_.size(); ++count) {
        const auto kPosition = (round_robin_ + count) % channels_.size();
        schedule_channel(channels_.at(kPosition), kNow);
        if (pending_) {
            round_robin_ = (kPosition + 1) % channels_.size();
            return;
        }
    }
}
}
