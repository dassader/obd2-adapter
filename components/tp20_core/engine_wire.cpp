#include "can_core/bus.hpp"
#include "engine_internal.hpp"
#include "tp20_core/codec.hpp"
#include "tp20_core/engine.hpp"
#include "tp20_core/wire_format.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
namespace obd2::tp20 {
namespace {
constexpr std::uint64_t kProgressFloorUs = 1000000;
}
void Engine::received(const can::Frame& frame) {
    for (auto& channel : channels_) {
        if (channel.state == ChannelState::kAbsent || channel.state == ChannelState::kRetired) {
            continue;
        }
        const bool kSetup = channel.state == ChannelState::kOpening && channel.tx == 0 &&
                            frame.id == kSetupBaseId + channel.unit;
        if (kSetup) {
            setup_reply(channel, frame);
            return;
        }
        if (frame.id == channel.rx) {
            receive_channel(channel, frame);
            return;
        }
    }
}
void Engine::closing_reply(Channel& channel, const can::Frame& frame) {
    if (frame.dlc == 1 && frame.data.front() == kDisconnect && channel.close_submitted) {
        channel.wire = WireClose::kConfirmed;
        finish_close(channel);
    }
}
void Engine::receive_channel(Channel& channel, const can::Frame& frame) {
    if (frame.extended || frame.remote || frame.dlc == 0 || frame.dlc > can::kMaximumDataLength) {
        fault(channel,
              {.name = "PROTOCOL",
               .detail = "FRAME_FORMAT",
               .phase = channel.state == ChannelState::kOpening ? "PARAM" : "RX"},
              &frame);
        return;
    }
    if (channel.state == ChannelState::kClosing) {
        closing_reply(channel, frame);
        return;
    }
    if (frame.data.front() <= kMaximumDataOpcode && channel.state == ChannelState::kOpen) {
        data(channel, frame);
    } else {
        control(channel, frame);
    }
}
void Engine::control(Channel& channel, const can::Frame& frame) {
    const auto kOpcode = frame.data.front();
    if (kOpcode == kDisconnect && frame.dlc == 1) {
        channel.peer_close = true;
        channel.wire = WireClose::kPeer;
        fault(channel, {.name = "CLOSED", .detail = "PEER_CLOSE", .phase = "CLOSE"}, &frame);
        return;
    }
    if (kOpcode == kChannelTest && frame.dlc == 1 && channel.tx != 0) {
        queue_control(channel, channel.local.reply(channel.tx));
        channel.last_activity = frame.received_us;
        return;
    }
    if ((kOpcode == kParameterRequest || kOpcode == kParameterResponse) &&
        frame.dlc == kParameterFrameBytes) {
        parameters(channel, frame);
        return;
    }
    if ((kOpcode & kOpcodeMask) == kAcknowledgment && frame.dlc == 1 &&
        channel.state == ChannelState::kOpen) {
        acknowledgment(channel, frame);
        return;
    }
    control_status(channel, frame);
}
void Engine::control_status(Channel& channel, const can::Frame& frame) {
    Failure failure{.name = "PROTOCOL", .detail = "CONTROL", .phase = "RX"};
    if (channel.state == ChannelState::kOpening) {
        failure.phase = "PARAM";
    }
    const auto kOpcode = frame.data.front();
    if (kOpcode == kChannelTestReply && frame.dlc == 1) {
        failure.detail = "BREAK_UNSUPPORTED";
        failure.phase = "CONTROL";
    }
    if ((kOpcode & kOpcodeMask) == kNegativeAcknowledgment && frame.dlc == 1) {
        failure.detail = "RNR_UNSUPPORTED";
        failure.phase = "ACK";
    }
    fault(channel, failure, &frame);
}
void Engine::queue_control(Channel& channel, const can::Frame& frame) {
    for (std::size_t position = 0; position < channel.control_count; ++position) {
        if (detail::same_frame(channel.controls.at(position), frame)) {
            return;
        }
    }
    if (channel.control_count == channel.controls.size()) {
        fault(channel, {.name = "LIMIT", .detail = "MEMORY", .phase = "CONTROL"});
        return;
    }
    channel.controls.at(channel.control_count++) = frame;
    if (!channel.timers.at(detail::timer_index(Timer::kControl)).end) {
        arm(channel, Timer::kControl, channel.local.t1_us() / kControlDeadlineDivisor,
            clock_->now_us());
    }
}
void Engine::accept_parameters(Channel& channel, const Parameters& peer,
                               std::uint64_t received_us) {
    channel.peer = peer;
    channel.peer_valid = true;
    channel.state = ChannelState::kOpen;
    for (auto& timer : channel.timers) {
        timer.end.reset();
    }
    channel.timers.at(detail::timer_index(Timer::kGap)).limit = peer.t3_us();
    channel.timers.at(detail::timer_index(Timer::kAck)).limit = peer.t1_us();
    channel.timers.at(detail::timer_index(Timer::kControl)).limit =
        channel.local.t1_us() / kControlDeadlineDivisor;
    channel.timers.at(detail::timer_index(Timer::kRxProgress)).limit =
        std::max(kProgressFloorUs, kTimingSafetyFactor * channel.local.t1_us());
    channel.last_activity = received_us;
}
void Engine::parameters(Channel& channel, const can::Frame& frame) {
    const auto kOpcode = frame.data.front();
    const Parameters kPeer{frame};
    if (!kPeer.valid() || channel.local.t1_us() <= kTimingSafetyFactor * kPeer.t3_us()) {
        fault(channel, {.name = "PROTOCOL", .detail = "PARAMETERS", .phase = "PARAM"}, &frame);
        return;
    }
    if (channel.state == ChannelState::kOpening && kOpcode == kParameterResponse &&
        channel.parameters_sent) {
        accept_parameters(channel, kPeer, frame.received_us);
        return;
    }
    if (!channel.peer_valid || !kPeer.same_tuple(channel.peer)) {
        fault(channel, {.name = "PROTOCOL", .detail = "PARAM_CHANGE", .phase = "CONTROL"}, &frame);
        return;
    }
    if (kOpcode == kParameterRequest) {
        queue_control(channel, channel.local.reply(channel.tx));
        channel.last_activity = frame.received_us;
    } else if (channel.probe && channel.timers.at(detail::timer_index(Timer::kTest)).end &&
               frame.received_us >= channel.last_tx) {
        channel.probe = false;
        disarm(channel, Timer::kTest);
        channel.last_activity = frame.received_us;
    }
}
}
