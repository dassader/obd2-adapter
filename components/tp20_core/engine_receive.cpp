#include "can_core/bus.hpp"
#include "engine_internal.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
namespace obd2::tp20 {
namespace {
constexpr std::uint8_t kSequenceMask = 15;
constexpr std::uint8_t kEndMask = 0x10;
constexpr std::uint8_t kNoAckMask = 0x20;
constexpr std::uint64_t kProgressFloorUs = 1000000;
}
bool Engine::data_allowed(Channel& channel, const can::Frame& frame) {
    if (channel.rx_ack_pending) {
        fault(channel, {.name = "PROTOCOL", .detail = "EARLY_DATA", .phase = "ASSEMBLY"}, &frame);
        return false;
    }
    if (channel.tx_state != TxState::kIdle && (!channel.block_final || !channel.ar_confirmed)) {
        fault(channel, {.name = "PROTOCOL", .detail = "EARLY_RESPONSE", .phase = "TX"}, &frame);
        return false;
    }
    return true;
}
void Engine::data(Channel& channel, const can::Frame& frame) {
    const auto kOpcode = frame.data.front();
    const bool kAck = (kOpcode & kNoAckMask) == 0;
    const bool kEnd = (kOpcode & kEndMask) != 0;
    if (!accept_sequence(channel, frame)) {
        return;
    }
    if (!data_allowed(channel, frame)) {
        return;
    }
    const std::size_t kHeader = channel.assembling ? 1 : 3;
    if (frame.dlc <= kHeader) {
        fault(channel, {.name = "PROTOCOL", .detail = "LENGTH", .phase = "ASSEMBLY"}, &frame);
        return;
    }
    if (!start_assembly(channel, frame)) {
        return;
    }
    const auto kCount = frame.dlc - kHeader;
    if (detail::invalid_length(channel, kCount, kEnd, kAck)) {
        fault(channel, {.name = "PROTOCOL", .detail = "LENGTH", .phase = "ASSEMBLY"}, &frame);
        return;
    }
    if (channel.history_complete) {
        channel.history_count = 0;
        channel.history_complete = false;
    }
    std::ranges::copy(std::span{frame.data}.subspan(kHeader, kCount),
                      std::span{channel.assembly.bytes}.subspan(channel.received).begin());
    channel.received = static_cast<std::uint16_t>(channel.received + kCount);
    channel.rx_sequence = static_cast<std::uint8_t>((channel.rx_sequence + 1) & kSequenceMask);
    ++channel.rx_block;
    channel.history.at(channel.history_count++) = frame;
    channel.last_activity = frame.received_us;
    arm(channel, Timer::kRxProgress,
        std::max(kProgressFloorUs, kTimingSafetyFactor * channel.local.t1_us()), frame.received_us);
    finish_data_frame(channel, kAck, kEnd);
}
void Engine::finish_data_frame(Channel& channel, bool ack, bool end) {
    if (ack) {
        channel.rx_ack_pending = true;
        channel.rx_block = 0;
        channel.history_complete = true;
        queue_control(channel,
                      detail::byte_frame(channel.tx, static_cast<std::uint8_t>(
                                                         kAcknowledgment | channel.rx_sequence)));
    }
    if (end) {
        channel.message_pending_ack = ack;
        if (!ack) {
            channel.history_complete = true;
            channel.rx_block = 0;
            commit_message(channel);
        }
        disarm(channel, Timer::kRxProgress);
        disarm(channel, Timer::kRxTotal);
    }
}
void Engine::commit_message(Channel& channel) {
    if (channel.message_counter == std::numeric_limits<std::uint32_t>::max()) {
        fault(channel, {.name = "LIMIT", .detail = "COUNTER", .phase = "RX"});
        return;
    }
    channel.assembly.number = ++channel.message_counter;
    channel.messages.at((channel.queue_head + channel.queue_size) % kReceiveSlots) =
        channel.assembly;
    ++channel.queue_size;
    channel.assembling = false;
    channel.received = 0;
    channel.message_pending_ack = false;
    channel.wait_reply = false;
}
bool Engine::start_assembly(Channel& channel, const can::Frame& frame) {
    if (channel.assembling) {
        return true;
    }
    if (channel.queue_size >= kReceiveSlots) {
        fault(channel, {.name = "LIMIT", .detail = "RX_QUEUE", .phase = "RX"}, &frame);
        return false;
    }
    const auto kLength = static_cast<std::uint16_t>(
        ((std::uint16_t{frame.data.at(1)} << 8) | frame.data.at(2)) & 0x7FFF);
    if (kLength == 0 || kLength > kMessageBytes) {
        fault(channel,
              {.name = kLength == 0 ? "PROTOCOL" : "LIMIT",
               .detail = kLength == 0 ? "LENGTH" : "PAYLOAD",
               .phase = "ASSEMBLY"},
              &frame);
        return false;
    }
    channel.assembly.length = kLength;
    channel.received = 0;
    channel.assembling = true;
    std::copy_n(frame.data.begin(), channel.assembly.header.size(),
                channel.assembly.header.begin());
    channel.assembly.transaction =
        channel.dialog ? std::optional{channel.transaction} : std::nullopt;
    arm(channel, Timer::kRxTotal, total_budget_us(kLength, channel.local).value_or(0),
        frame.received_us);

    return true;
}
bool Engine::accept_sequence(Channel& channel, const can::Frame& frame) {
    const auto kSequence = static_cast<std::uint8_t>(frame.data.front() & kSequenceMask);
    const bool kAck = (frame.data.front() & kNoAckMask) == 0;
    if (kSequence == channel.rx_sequence) {
        return true;
    }
    if (detail::history_contains(channel, frame)) {
        if (kAck) {
            queue_control(channel, detail::byte_frame(channel.tx,
                                                      static_cast<std::uint8_t>(
                                                          kAcknowledgment | channel.rx_sequence)));
        }
        return false;
    }
    fault(channel, {.name = "PROTOCOL", .detail = "SEQUENCE", .phase = "ASSEMBLY"}, &frame);
    return false;
}
}
