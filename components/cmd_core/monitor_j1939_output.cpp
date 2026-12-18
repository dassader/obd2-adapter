#include "can_core/bus.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_text.hpp"
#include "cmd_core/j1939_tp_text.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/state.hpp"
#include "monitor_internal.hpp"

#include <cstdint>
#include <optional>
#include <span>
namespace obd2::cmd::monitor {
namespace {}
std::optional<FrameText> CanMonitor::format_j1939_transport(const can::Frame& frame,
                                                            j1939::ReceiveEvent event,
                                                            bool& completed) const {
    j1939::TpTextKind kind = j1939::TpTextKind::kRaw;
    if (state_->can_auto_format) {
        if (event == j1939::ReceiveEvent::kStarted) {
            kind = j1939::TpTextKind::kLength;
        } else if (event == j1939::ReceiveEvent::kProgress ||
                   event == j1939::ReceiveEvent::kComplete) {
            kind = j1939::TpTextKind::kData;
        } else {
            return std::nullopt;
        }
    }
    completed = event == j1939::ReceiveEvent::kComplete;
    return j1939::tp_text(frame, kind, state_->can_auto_format && state_->j1939_header_formatting,
                          state_->presentation);
}
std::optional<FrameText> CanMonitor::format_j1939(const can::Frame& frame,
                                                  j1939::ReceiveEvent event,
                                                  bool& completed) const {
    completed = false;
    if (j1939::is_tp_frame(frame)) {
        return format_j1939_transport(frame, event, completed);
    }
    completed = true;
    if (frame.extended) {
        return j1939::frame_text(frame, state_->can_auto_format && state_->j1939_header_formatting,
                                 state_->presentation);
    }
    return frame_text(frame, state_->presentation);
}
bool CanMonitor::observation_rejected(const J1939Observation& observation) const {
    if (state_->can_auto_format && (observation.event == j1939::ReceiveEvent::kAborted ||
                                    observation.event == j1939::ReceiveEvent::kSequenceError ||
                                    observation.event == j1939::ReceiveEvent::kMalformed ||
                                    observation.event == j1939::ReceiveEvent::kTimeout)) {
        return true;
    }
    return !observation.filter_match && observation.event != j1939::ReceiveEvent::kProgress &&
           observation.event != j1939::ReceiveEvent::kComplete;
}
void CanMonitor::release_j1939_completed() {
    if (j1939_receiver_) {
        j1939_receiver_->release_completed();
    }
}
std::optional<MonitorEnd> CanMonitor::emit_j1939(const can::Frame& frame, bool& count_message,
                                                 std::uint64_t arrival_us) {
    count_message = false;
    expire_j1939_before_routing(arrival_us);
    const bool kTp = j1939::is_tp_frame(frame);
    J1939Observation observation;
    if (!j1939_receive_allowed(frame)) {
        release_j1939_completed();
        return std::nullopt;
    }

    if (kTp) {
        observation = route_j1939(frame, arrival_us);
    }
    if (!j1939_display_allowed(frame)) {
        release_j1939_completed();
        return std::nullopt;
    }
    if (!kTp) {
        observation = route_j1939(frame, arrival_us);
    }
    if (observation.event == j1939::ReceiveEvent::kOverflow) {
        return MonitorEnd::kOverflow;
    }
    if (observation_rejected(observation)) {
        release_j1939_completed();
        return std::nullopt;
    }

    if (state_->receive_segmentation && !j1939_pgn_only_) {
        const auto kEnd = emit_j1939_message(frame, observation.event, count_message);
        release_j1939_completed();
        return kEnd;
    }
    return emit_j1939_text(frame, observation.event, count_message);
}
std::optional<MonitorEnd> CanMonitor::emit_j1939_text(const can::Frame& frame,
                                                      j1939::ReceiveEvent event,
                                                      bool& count_message) {
    bool completed = false;
    const auto kText = format_j1939(frame, event, completed);
    if (!kText) {
        release_j1939_completed();
        return std::nullopt;
    }
    if (!emit_line(kText->view())) {
        return MonitorEnd::kOutputFailure;
    }

    count_message = j1939_pgn_only_ || completed;
    release_j1939_completed();
    return std::nullopt;
}
std::optional<MonitorEnd> CanMonitor::emit_j1939_message(const can::Frame& frame,
                                                         j1939::ReceiveEvent event,
                                                         bool& count_message) {
    if (frame.extended && frame.remote) {
        return std::nullopt;
    }
    const auto kId = j1939::decode_can_id(frame.id, frame.extended);
    if (!kId) {

        count_message = true;
        return emit_raw(frame, false);
    }
    std::optional<j1939::ResponseReceiver::MessageView> message;
    if (j1939::is_tp_frame(frame)) {
        if (event != j1939::ReceiveEvent::kComplete || !j1939_receiver_) {
            return std::nullopt;
        }
        message = j1939_receiver_->message({.peer = kId->source, .destination = kId->destination});
    } else {
        message = j1939::ResponseReceiver::MessageView{
            .id = *kId, .bytes = std::span{frame.data}.first(frame.dlc)};
    }
    if (!message) {
        return std::nullopt;
    }
    const auto kPrefix =
        j1939::assembled_prefix(message->id, state_->j1939_header_formatting, state_->presentation);
    count_message = true;
    return emit_message(message->bytes, kPrefix.view());
}
}
