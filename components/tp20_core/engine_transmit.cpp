#include "can_core/bus.hpp"
#include "engine_internal.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
namespace obd2::tp20 {
namespace {
constexpr std::uint8_t kSequenceMask = 15;
constexpr std::uint8_t kNoAckMask = 0x20;
constexpr std::uint64_t kSetupUs = 1500000;
constexpr std::uint64_t kProbeUs = 200000;
constexpr std::uint64_t kCloseUs = 300000;
constexpr std::uint64_t kDriverUs = 20000;
}
void Engine::build_block(Channel& channel) {
    channel.block_count = 0;
    channel.block_position = 0;
    channel.ar_confirmed = false;
    channel.ack_during_pending = false;
    auto offset = std::size_t{channel.tx_offset};
    auto sequence = channel.tx_sequence;
    for (std::size_t position = 0; position < channel.peer.block_size(); ++position) {
        const auto kEncoded =
            encode_data(channel.tx, {payload_.data(), payload_size_},
                        {.offset = offset,
                         .sequence = sequence,
                         .block_boundary = position + 1 == channel.peer.block_size()});
        if (!kEncoded) {
            return;
        }
        channel.block.at(channel.block_count++) = kEncoded->frame;
        offset += kEncoded->consumed;
        sequence = static_cast<std::uint8_t>((sequence + 1) & kSequenceMask);
        channel.block_final = kEncoded->end;
        if (kEncoded->requests_ack) {
            break;
        }
    }
    channel.tx_offset = static_cast<std::uint16_t>(offset);
    channel.expected_ack = sequence;
}
void Engine::confirm_block(Channel& channel, const can::Frame& frame) {
    const auto kSequence = static_cast<std::uint8_t>(frame.data.front() & kSequenceMask);
    channel.last_ack = kSequence;
    channel.last_activity = frame.received_us;
    disarm(channel, Timer::kAck);
    if (channel.block_final) {
        channel.tx_state = TxState::kIdle;
        channel.delivery = Delivery::kAcked;
        channel.wait_reply = channel.queue_size == 0;
        disarm(channel, Timer::kTxTotal);
    } else {
        channel.tx_state = TxState::kSending;
        channel.retries = 0;
        build_block(channel);
    }
}
void Engine::acknowledgment(Channel& channel, const can::Frame& frame) {
    const auto kAck = static_cast<std::uint8_t>(frame.data.front() & kSequenceMask);
    if (channel.tx_state != TxState::kIdle && kAck == channel.expected_ack) {
        if (!channel.ar_confirmed) {
            fault(channel, {.name = "PROTOCOL", .detail = "ACK_SEQUENCE", .phase = "ACK"}, &frame);
            return;
        }
        if (pending_ && &channels_.at(pending_->channel) == &channel &&
            pending_->purpose == Purpose::kData) {
            channel.ack_during_pending = true;
            return;
        }
        confirm_block(channel, frame);
    } else if (!channel.last_ack || kAck != *channel.last_ack) {
        fault(channel, {.name = "PROTOCOL", .detail = "ACK_SEQUENCE", .phase = "ACK"}, &frame);
    }
}
void Engine::start_probe(Channel& channel) {
    channel.probe = true;
    queue_control(channel, detail::byte_frame(channel.tx, kChannelTest));
}
void Engine::transmit(Channel& channel, const can::Frame& frame, Purpose purpose) {
    if (pending_ || !bus_->is_open()) {
        return;
    }
    std::size_t position = 0;
    while (position < channels_.size() && &channels_.at(position) != &channel) {
        ++position;
    }
    if (position == channels_.size()) {
        return;
    }
    const auto kPosition = position;
    const auto kNow = clock_->now_us();
    if (purpose == Purpose::kData) {
        channel.delivery = Delivery::kUnknown;
    }
    const auto kResult = bus_->send_with_options(
        frame, {.access_timeout_ms = kDriverTimeoutMs,
                .wait_confirmation = false,
                .overall_timeout_ms = kDriverTimeoutMs,
                .priority = purpose == Purpose::kData ? can::TransmitClass::kData
                                                      : can::TransmitClass::kControl,
                .deadline_us = std::min(kNow + kDriverUs,
                                        channel.timers.at(detail::timer_index(Timer::kControl))
                                            .end.value_or(kNow + kDriverUs))});
    if (kResult != can::BusResult::kOk) {
        fault(channel, {.name = "CAN", .detail = "TX", .phase = "DRIVER"}, &frame);
        return;
    }
    pending_ = Pending{.channel = kPosition, .purpose = purpose, .frame = frame, .started = kNow};
    arm(channel, Timer::kDriver, kDriverUs, kNow);
}
void Engine::completed(const Pending& pending, std::uint64_t timestamp) {
    auto& channel = channels_.at(pending.channel);
    channel.last_tx = timestamp;
    disarm(channel, Timer::kDriver);
    if (channel.peer_valid) {
        arm(channel, Timer::kGap, channel.peer.t3_us(), timestamp);
    }
    switch (pending.purpose) {
    case Purpose::kSetup:
        channel.setup_pending = false;
        arm(channel, Timer::kSetup, kSetupUs, timestamp);
        break;
    case Purpose::kParameters:
        channel.parameters_pending = false;
        channel.parameters_sent = true;
        arm(channel, Timer::kParam, kSetupUs, timestamp);
        break;
    case Purpose::kData:
        data_completed(channel, pending, timestamp);
        break;
    case Purpose::kControl:
        control_completed(channel, pending, timestamp);
        break;
    case Purpose::kProbe:
        arm(channel, Timer::kTest, kProbeUs, timestamp);
        break;
    case Purpose::kClose:
        channel.close_submitted = true;
        if (channel.peer_close) {
            channel.wire = WireClose::kPeer;
            finish_close(channel);
        } else {
            arm(channel, Timer::kClose, kCloseUs, timestamp);
        }
        break;
    default:
        break;
    }
}
void Engine::data_completed(Channel& channel, const Pending& pending, std::uint64_t timestamp) {
    if (channel.tx_state != TxState::kReplay) {
        channel.tx_sequence = static_cast<std::uint8_t>((channel.tx_sequence + 1) & kSequenceMask);
    }
    ++channel.block_position;
    if ((pending.frame.data.front() & kNoAckMask) == 0) {
        channel.ar_confirmed = true;
        channel.tx_state = TxState::kWaitAck;
        arm(channel, Timer::kAck, channel.peer.t1_us(), timestamp);
    }
    if (channel.ack_during_pending) {
        channel.ack_during_pending = false;
        auto frame = detail::byte_frame(
            channel.rx, static_cast<std::uint8_t>(kAcknowledgment | channel.expected_ack));
        frame.received_us = timestamp;
        acknowledgment(channel, frame);
    }
}
void Engine::control_completed(Channel& channel, const Pending& pending, std::uint64_t timestamp) {
    if (channel.control_count != 0) {
        std::ranges::move(std::span{channel.controls}.subspan(1, channel.control_count - 1),
                          channel.controls.begin());
        --channel.control_count;
    }
    if (channel.control_count == 0) {
        disarm(channel, Timer::kControl);
    }
    if ((pending.frame.data.front() & kOpcodeMask) == kAcknowledgment) {
        channel.rx_ack_pending = false;
        if (channel.message_pending_ack) {
            commit_message(channel);
        }
    } else if (pending.frame.data.front() == kChannelTest) {
        arm(channel, Timer::kTest, kProbeUs, timestamp);
    }
}
}
