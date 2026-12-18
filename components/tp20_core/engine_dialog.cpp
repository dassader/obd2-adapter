#include "engine_internal.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
namespace obd2::tp20 {
namespace {
constexpr std::uint64_t kMicrosPerMs = 1000;
}
void Engine::arm(Channel& channel, Timer timer, std::uint64_t duration, std::uint64_t from) {
    auto& deadline = channel.timers.at(detail::timer_index(timer));
    deadline.limit = duration;
    if (duration > std::numeric_limits<std::uint64_t>::max() - from) {
        bus_fault_ = true;
        deadline.end = from;
    } else {
        deadline.end = from + duration;
    }
}
void Engine::disarm(Channel& channel, Timer timer) {
    channel.timers.at(detail::timer_index(timer)).end.reset();
}
bool Engine::due(const Channel& channel, Timer timer, std::uint64_t now) {
    const auto& deadline = channel.timers.at(detail::timer_index(timer));
    return deadline.end && now >= *deadline.end;
}
bool Engine::guard(Channel& channel, bool dialog) {
    Failure failure;
    if (bus_fault_) {
        failure = {.name = "CAN", .detail = "BUS_FAULT", .phase = "DRIVER"};
    } else if (channel.state == ChannelState::kRetired) {
        failure = {.name = "CLOSED", .detail = "RETIRED", .phase = "RX"};
    } else if (channel.state != ChannelState::kOpen || channel.tx_state != TxState::kIdle ||
               channel.probe || channel.control_count != 0 || channel.rx_ack_pending) {
        failure = {.name = "STATE", .detail = "TRANSPORT"};
    } else if (channel.assembling || channel.queue_size != 0) {
        failure = {.name = "STATE", .detail = "RX_PENDING"};
    } else if (dialog && channel.dialog) {
        failure = {.name = "STATE", .detail = "DIALOG"};
    } else {
        return true;
    }
    error(failure, &channel,
          foreground_ == CommandKind::kSend || foreground_ == CommandKind::kExchange);
    return false;
}
void Engine::select(std::uint8_t unit) {
    auto* channel = find(unit);
    if (channel == nullptr) {
        error({.name = "NO_CHANNEL", .detail = "UNIT"});
        return;
    }
    if (channel->state == ChannelState::kOpening || channel->state == ChannelState::kClosing) {
        error({.name = "STATE", .detail = "TRANSPORT"}, channel);
        return;
    }
    selection_ = unit;
    append("TP:SEL");
    emit_identity(*channel);
    append("\r");
    ok();
}
void Engine::done() {
    auto* channel = selected();
    if (channel == nullptr) {
        error({.name = "NO_CHANNEL", .detail = "SELECTION"});
        return;
    }
    if (!guard(*channel, false)) {
        return;
    }
    channel->dialog = false;
    channel->wait_reply = false;
    append("TP:DONE");
    emit_identity(*channel);
    append(",TXN=");
    hex(channel->transaction, kCounterHexDigits);
    append("\r");
    ok();
}
void Engine::probe() {
    auto* channel = selected();
    if (channel == nullptr) {
        error({.name = "NO_CHANNEL", .detail = "SELECTION"});
        return;
    }
    if (!guard(*channel, false)) {
        return;
    }
    target_ = channel->unit;
    start_probe(*channel);
}
void Engine::receive() {
    auto* channel = selected();
    if (channel == nullptr) {
        error({.name = "NO_CHANNEL", .detail = "SELECTION"});
        return;
    }
    if (channel->state == ChannelState::kOpening || channel->state == ChannelState::kClosing) {
        error({.name = "STATE", .detail = "TRANSPORT"}, channel);
        return;
    }
    target_ = channel->unit;
    if (channel->queue_size != 0) {
        emit_message(*channel);
        return;
    }
    if (channel->state == ChannelState::kRetired) {
        auto failure = channel->cause;
        failure.name = "CLOSED";
        failure.detail = "RETIRED";
        failure.phase = "RX";
        error(failure, channel);
        return;
    }
    arm(*channel, Timer::kHost, std::uint64_t{host_wait_} * kMicrosPerMs, clock_->now_us());
}
void Engine::payload(const Command& command) {
    auto* channel = selected();
    if (channel == nullptr) {
        error({.name = "NO_CHANNEL", .detail = "SELECTION"}, nullptr, true);
        return;
    }
    if (!guard(*channel, true)) {
        return;
    }
    if (channel->transaction == std::numeric_limits<std::uint32_t>::max()) {
        error({.name = "LIMIT", .detail = "COUNTER"}, channel, true);
        return;
    }
    payload_size_ = static_cast<std::uint16_t>(command.payload.size() / kPayloadByteHexDigits);
    for (std::size_t offset = 0; offset < payload_size_; ++offset) {
        payload_.at(offset) = static_cast<std::uint8_t>(
            hexadecimal(
                command.payload.substr(offset * kPayloadByteHexDigits, kPayloadByteHexDigits))
                .value_or(0));
    }
    ++channel->transaction;
    channel->dialog = true;
    channel->wait_reply = false;
    channel->delivery = Delivery::kNotSent;
    channel->tx_offset = 0;
    channel->retries = 0;
    channel->tx_state = TxState::kSending;
    target_ = channel->unit;
    arm(*channel, Timer::kTxTotal, total_budget_us(payload_size_, channel->peer).value_or(0),
        clock_->now_us());
    build_block(*channel);
}
void Engine::emit_message(Channel& channel) {
    const auto& message = channel.messages.at(channel.queue_head);
    append("TP:RX");
    emit_identity(channel);
    append(",CANID=");
    hex(channel.rx, kIdentifierHexDigits);
    append(",MSG=");
    hex(message.number, kCounterHexDigits);
    append(",TXN=");
    if (message.transaction) {
        hex(*message.transaction, kCounterHexDigits);
    } else {
        append("NONE");
    }
    append(",LEN=");
    hex(message.length, kWordHexDigits);
    append(",HDR=");
    for (const auto kByte : message.header) {
        hex(kByte, kByteHexDigits);
    }
    append("\r");
    for (std::size_t offset = 0; offset < message.length; ++offset) {
        hex(message.bytes.at(offset), kByteHexDigits);
    }
    append("\r");
    channel.queue_head = static_cast<std::uint8_t>((channel.queue_head + 1) % kReceiveSlots);
    --channel.queue_size;
    disarm(channel, Timer::kHost);
    ok();
}
}
