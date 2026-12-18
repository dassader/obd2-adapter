#include "can_core/bus.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::tp20 {
namespace {
constexpr std::uint64_t kQuarantineUs = 2000000;
constexpr std::uint64_t kCleanupUs = 600000;
}
void Engine::record_error(Channel& channel, Failure& failure, const can::Frame* frame) {
    if (next_error_ == std::numeric_limits<std::uint32_t>::max()) {
        if (error_lost_ != std::numeric_limits<std::uint32_t>::max()) {
            ++error_lost_;
        }
        return;
    }
    failure.eid = ++next_error_;
    if (error_count_ == errors_.size()) {
        error_head_ = (error_head_ + 1) % errors_.size();
        if (error_lost_ != std::numeric_limits<std::uint32_t>::max()) {
            ++error_lost_;
        }
    } else {
        ++error_count_;
    }
    auto& record = errors_.at((error_head_ + error_count_ - 1) % errors_.size());
    record = {.failure = failure,
              .unit = channel.unit,
              .generation = channel.generation,
              .delivery = channel.delivery,
              .frame = frame == nullptr ? std::nullopt : std::optional{*frame}};
    const std::span<const std::uint8_t> kStorage =
        frame != nullptr ? std::span<const std::uint8_t>{frame->data}
                         : std::span<const std::uint8_t>{channel.assembly.bytes};
    const auto kAvailable =
        frame != nullptr ? std::size_t{frame->dlc} : std::size_t{channel.received};
    const auto kSize = std::min({kAvailable, kStorage.size(), record.raw.size()});
    std::ranges::copy(kStorage.first(kSize), record.raw.begin());
    record.raw_size = static_cast<std::uint8_t>(kSize);
    record.truncated = kAvailable > kSize;
}
void Engine::fault(Channel& channel, Failure failure, const can::Frame* frame) {
    if (channel.state == ChannelState::kAbsent || channel.state == ChannelState::kRetired) {
        return;
    }
    record_error(channel, failure, frame);
    if (channel.state == ChannelState::kClosing) {

        channel.cause.cleanup = failure.name;
        cancel_pending(channel);
        channel.wire = WireClose::kUnconfirmed;
        finish_close(channel);
        return;
    }
    start_close(channel, failure, false);
}
void Engine::start_close(Channel& channel, Failure failure, bool release) {
    channel.release = channel.release || release;
    if (channel.state == ChannelState::kClosing || channel.state == ChannelState::kRetired) {
        return;
    }
    if (channel.cause.name == "NONE") {
        channel.cause = failure;
    }
    channel.partial = channel.received;
    channel.assembling = false;
    channel.received = 0;
    channel.rx_ack_pending = false;
    channel.tx_state = TxState::kIdle;
    channel.control_count = 0;
    channel.dialog = false;
    channel.wait_reply = false;
    channel.probe = false;
    for (auto& timer : channel.timers) {
        timer.end.reset();
    }
    channel.state = ChannelState::kClosing;
    arm(channel, Timer::kCleanup, kCleanupUs, clock_->now_us());
    cancel_pending(channel);
    if (channel.tx == 0 || bus_fault_ || !bus_->is_open()) {
        channel.wire =
            channel.tx != 0 || channel.last_tx != 0 ? WireClose::kUnconfirmed : WireClose::kNone;
        finish_close(channel);
    }
}
void Engine::finish_close(Channel& channel) {
    const auto kUntil = clock_->now_us() + kQuarantineUs;
    quarantine_.at(channel.rx) = kUntil;
    if (channel.tx != 0) {
        quarantine_.at(channel.tx) = kUntil;
    }
    release_routes(channel, kUntil);
    channel.state = ChannelState::kRetired;
    for (auto& timer : channel.timers) {
        timer.end.reset();
    }
    if (channel.release) {
        channel.dropped = channel.queue_size;
        channel.queue_size = 0;
    }
    restore_bus();
}
void Engine::reset_defaults() {
    local_ = {};
    host_wait_ = kDefaultHostWaitMs;
    probe_period_ = kDefaultProbePeriodMs;
    error_count_ = 0;
    error_head_ = 0;
    error_lost_ = 0;
    if (bus_fault_ && bus_->close() == can::BusResult::kOk) {
        bus_fault_ = false;
    }
}
void Engine::close_empty() {
    if (bus_fault_) {
        error({.name = "CAN", .detail = "BUS_FAULT", .phase = "DRIVER"});
    } else {
        append("TP:CLOSE,COUNT=0000\r");
        ok();
    }
}
void Engine::close(bool all, bool reset) {
    resetting_ = reset;
    aggregate_failure_ = {};
    failed_count_ = 0;
    if (reset) {
        reset_defaults();
    }
    if (!all && selected() == nullptr) {
        close_empty();
        return;
    }
    target_ = all ? std::nullopt : selection_;
    for (auto& channel : channels_) {
        if (channel.state != ChannelState::kAbsent && (all || target_ == channel.unit)) {
            start_close(channel, {}, true);
        }
    }
    selection_.reset();
    finish_foreground();
}
void Engine::cancel() {
    if (!foreground_ || ready_) {
        return;
    }
    if (auto* channel = target_ ? find(*target_) : nullptr; channel != nullptr) {
        Failure failure{.name = "CANCELLED", .detail = "HOST_CANCEL", .phase = "HOST"};
        record_error(*channel, failure, nullptr);
        start_close(*channel, failure, true);
    } else {
        error({.name = "CANCELLED", .detail = "HOST_CANCEL", .phase = "HOST"});
    }
}
void Engine::detach() {
    detached_ = true;
    ready_ = false;
    output_size_ = 0;
    foreground_ = CommandKind::kReset;
    close(true, true);
}
void Engine::cancel_pending(Channel& channel) {
    if (!pending_ || &channels_.at(pending_->channel) != &channel) {
        return;
    }

    const auto kResult = bus_->abort_transmit();
    pending_.reset();
    if (kResult != can::BusResult::kOk) {
        bus_fault_ = true;
        channel.cause.cleanup = "CAN";
        fault_bus("BARRIER");
    } else if (!bus_->is_open()) {
        fault_bus("TX");
    }
}
}
