#include "can_core/bus.hpp"
#include "tp20_core/engine.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::tp20 {
namespace {}
bool Engine::expire_protocol_timers(Channel& channel, std::uint64_t now) {
    struct Expiry {
        Timer timer;
        std::string_view detail;
        std::string_view phase;
    };
    constexpr std::array kExpiries{
        Expiry{.timer = Timer::kOpen, .detail = "OPEN", .phase = "OPEN"},
        Expiry{.timer = Timer::kSetup, .detail = "OPEN", .phase = "OPEN"},
        Expiry{.timer = Timer::kParam, .detail = "PARAM", .phase = "PARAM"},
        Expiry{.timer = Timer::kTxTotal, .detail = "TX", .phase = "TX"},
        Expiry{.timer = Timer::kRxProgress, .detail = "ASSEMBLY", .phase = "ASSEMBLY"},
        Expiry{.timer = Timer::kRxTotal, .detail = "ASSEMBLY", .phase = "ASSEMBLY"},
        Expiry{.timer = Timer::kControl, .detail = "CONTROL", .phase = "CONTROL"},
        Expiry{.timer = Timer::kTest, .detail = "TEST", .phase = "TEST"}};
    for (const auto& expiry : kExpiries) {
        if (due(channel, expiry.timer, now)) {
            fault(channel, {.name = "TIMEOUT", .detail = expiry.detail, .phase = expiry.phase});
            return false;
        }
    }
    return true;
}
void Engine::expire(Channel& channel, std::uint64_t now) {
    if (channel.state == ChannelState::kAbsent || channel.state == ChannelState::kRetired) {
        return;
    }
    if (channel.state == ChannelState::kClosing) {
        expire_close(channel, now);
        return;
    }
    if (!expire_protocol_timers(channel, now)) {
        return;
    }
    if (due(channel, Timer::kAck, now)) {
        disarm(channel, Timer::kAck);
        constexpr std::uint8_t kMaximumRetries = 2;
        if (channel.retries < kMaximumRetries) {
            ++channel.retries;
            channel.block_position = 0;
            channel.tx_state = TxState::kReplay;
        } else {
            fault(channel, {.name = "TIMEOUT", .detail = "ACK", .phase = "ACK"});
            return;
        }
    }
    if (due(channel, Timer::kHost, now) && target_ == channel.unit && !ready_) {
        disarm(channel, Timer::kHost);
        error({.name = "TIMEOUT", .detail = "HOST_RX", .phase = "RX"}, &channel);
    }
}
void Engine::poll() {
    if (managed_) {
        poll_driver();
        poll_receive();
    }
    const auto kNow = clock_->now_us();
    for (auto& channel : channels_) {
        expire(channel, kNow);
    }
    finish_foreground();
    schedule();
}
void Engine::poll_driver() {
    bus_->poll();
    const auto kStatus = bus_->status();
    if (!kStatus || kStatus->bus_off) {
        bus_fault_ = true;
        fault_bus("BUS_FAULT");
        return;
    }
    if (!pending_) {
        return;
    }
    auto& channel = channels_.at(pending_->channel);
    if (!kStatus->transmit_pending && kStatus->transmit_completed_us >= pending_->started) {
        const auto kPending = *pending_;
        pending_.reset();
        completed(kPending, kStatus->transmit_completed_us);
    } else if (kStatus->transmit_fault || due(channel, Timer::kDriver, clock_->now_us())) {
        if (channel.message_pending_ack) {
            commit_message(channel);
        }
        fault(channel, {.name = "CAN", .detail = "TX", .phase = "DRIVER"});
    }
}
void Engine::received_event(const can::Frame& frame) {
    for (auto& channel : channels_) {
        expire(channel, frame.received_us);
    }
    received(frame);
}
void Engine::poll_receive() {
    constexpr std::size_t kEventBudget = 256;
    for (std::size_t event = 0; event < kEventBudget && bus_->is_open(); ++event) {
        can::Frame frame;
        const auto kResult = bus_->receive(frame, 0);
        if (kResult == can::BusResult::kTimeout) {
            break;
        }
        if (kResult != can::BusResult::kOk) {
            fault_bus(kResult == can::BusResult::kOverflow ? "EVENT_OVERFLOW" : "BUS_FAULT");
            break;
        }
        received_event(frame);
    }
}
void Engine::expire_close(Channel& channel, std::uint64_t now) {
    if (due(channel, Timer::kClose, now) || due(channel, Timer::kCleanup, now)) {
        channel.wire = WireClose::kUnconfirmed;
        Failure failure{.name = "TIMEOUT", .detail = "CLOSE", .phase = "CLOSE"};
        record_error(channel, failure, nullptr);
        if (channel.cause.name == "NONE") {
            channel.cause = failure;
        } else {
            channel.cause.cleanup = "TIMEOUT";
        }
        finish_close(channel);
    }
}
void Engine::fault_bus(std::string_view detail) {
    for (auto& channel : channels_) {
        if (channel.state == ChannelState::kOpen || channel.state == ChannelState::kOpening) {
            fault(channel, {.name = "CAN", .detail = detail, .phase = "DRIVER"});
        }
    }
}
}
