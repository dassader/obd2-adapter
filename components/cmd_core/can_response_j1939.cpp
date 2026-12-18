#include "can_core/bus.hpp"
#include "can_responses.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_text.hpp"
#include "cmd_core/j1939_tp_text.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "request_io.hpp"
#include "response_result.hpp"

#include <cstdint>
#include <optional>
#include <span>
namespace obd2::cmd {
namespace {
std::optional<j1939::FrameText> j1939_display_text(const State& state, const can::Frame& frame,
                                                   j1939::ReceiveEvent event) {
    if (!state.can_auto_format) {
        return j1939::tp_text(frame, j1939::TpTextKind::kRaw,
                              state.can_auto_format && state.j1939_header_formatting,
                              state.presentation);
    }
    if (event == j1939::ReceiveEvent::kStarted) {
        return j1939::tp_text(frame, j1939::TpTextKind::kLength,
                              state.can_auto_format && state.j1939_header_formatting,
                              state.presentation);
    }
    if (event == j1939::ReceiveEvent::kProgress || event == j1939::ReceiveEvent::kComplete) {
        return j1939::tp_text(frame, j1939::TpTextKind::kData,
                              state.can_auto_format && state.j1939_header_formatting,
                              state.presentation);
    }
    if (j1939::is_tp_frame(frame)) {
        return std::nullopt;
    }
    return j1939::frame_text(frame, state.can_auto_format && state.j1939_header_formatting,
                             state.presentation);
}
}

std::optional<Execution> CanResponses::route_active_announcement(const can::Frame& frame,
                                                                 const j1939::ControlFrame& control,
                                                                 std::uint64_t arrival_us,
                                                                 J1939RouteState& route) {
    auto* const kReceiver = j1939_receiver_ ? &*j1939_receiver_ : nullptr;
    if (kReceiver == nullptr || !kReceiver->session_occupied(
                                    {.peer = control.source, .destination = control.destination})) {
        return std::nullopt;
    }
    route.event = kReceiver->observe_existing(frame, arrival_us);
    route.announcement_routed = true;
    return send_transport_responses();
}

std::optional<Execution> CanResponses::route_j1939_announcement(const can::Frame& frame,
                                                                const j1939::ControlFrame& control,
                                                                std::uint64_t arrival_us,
                                                                J1939RouteState& route) {
    auto* const kReceiver = j1939_receiver_ ? &*j1939_receiver_ : nullptr;
    if (const auto kFailed = route_active_announcement(frame, control, arrival_us, route)) {
        return kFailed;
    }
    if (j1939_filters_ != nullptr && !j1939_filters_->matches(frame)) {
        route.suppress_display = true;
        return std::nullopt;
    }
    if (kReceiver != nullptr && !route.announcement_routed) {
        route.event = kReceiver->observe(frame, arrival_us);
        return send_transport_responses();
    }
    return std::nullopt;
}

std::optional<Execution> CanResponses::route_j1939_existing(const can::Frame& frame,
                                                            std::uint64_t arrival_us,
                                                            J1939RouteState& route) {
    auto* const kReceiver = j1939_receiver_ ? &*j1939_receiver_ : nullptr;
    if (kReceiver != nullptr) {
        route.event = kReceiver->observe_existing(frame, arrival_us);
        if (const auto kFailed = send_transport_responses()) {
            return kFailed;
        }
    }
    const bool kFilterMatch = j1939_filters_ == nullptr || j1939_filters_->matches(frame);
    if (!kFilterMatch && route.event != j1939::ReceiveEvent::kProgress &&
        route.event != j1939::ReceiveEvent::kComplete) {
        route.suppress_display = true;
    }
    return std::nullopt;
}

std::optional<Execution>
CanResponses::route_j1939_frame(const can::Frame& frame,
                                const std::optional<j1939::ControlFrame>& control,
                                std::uint64_t arrival_us, J1939RouteState& route) {
    const bool kAnnouncement = control && (control->control == j1939::Control::kBam ||
                                           control->control == j1939::Control::kRts);
    std::optional<Execution> failed;
    if (kAnnouncement && control) {
        failed = route_j1939_announcement(frame, *control, arrival_us, route);
    } else {
        failed = route_j1939_existing(frame, arrival_us, route);
    }
    if (failed) {
        return failed;
    }
    if (!route.suppress_display) {

        route.suppress_display = state_->block_filters.matches(frame);
    }
    return std::nullopt;
}

ResponseResult CanResponses::j1939_response(const can::Frame& frame, std::uint64_t arrival_us) {

    if (const auto kFailed = expire(arrival_us)) {
        return {.finished = kFailed};
    }
    auto* const kReceiver = j1939_receiver_ ? &*j1939_receiver_ : nullptr;
    if (frame.remote || kReceiver == nullptr) {
        return {};
    }
    const auto kControl = j1939::decode_control(frame);
    J1939RouteState route;
    if (const auto kFailed = route_j1939_frame(frame, kControl, arrival_us, route)) {
        return {.finished = kFailed};
    }
    if (route.suppress_display) {
        kReceiver->release_completed();
        return {};
    }
    if (state_->receive_segmentation) {
        const auto kResult = j1939_message(frame, route.event);
        kReceiver->release_completed();
        return kResult;
    }
    kReceiver->release_completed();
    return j1939_display(frame, route.event);
}
ResponseResult CanResponses::j1939_display(const can::Frame& frame, j1939::ReceiveEvent event) {
    const auto kText = j1939_display_text(*state_, frame, event);
    if (!kText) {
        return {};
    }
    if (!io_->line(kText->view())) {
        return {.finished = io_->output_failure()};
    }
    const bool kComplete = !j1939::is_tp_frame(frame) || event == j1939::ReceiveEvent::kComplete;
    if (kComplete) {
        io_->note_valid_response();
    }
    return {.accepted = true, .complete = kComplete, .finished = std::nullopt};
}

ResponseResult CanResponses::j1939_message(const can::Frame& frame, j1939::ReceiveEvent event) {
    if (event == j1939::ReceiveEvent::kOverflow) {
        return {.finished = io_->error("BUFFER FULL")};
    }
    const auto kId = j1939::decode_can_id(frame.id, frame.extended);
    if (!kId || !j1939_receiver_) {
        return {};
    }
    std::optional<j1939::ResponseReceiver::MessageView> message;
    if (j1939::is_tp_frame(frame)) {
        if (event != j1939::ReceiveEvent::kComplete) {
            return {.accepted = event == j1939::ReceiveEvent::kStarted ||
                                event == j1939::ReceiveEvent::kProgress,
                    .complete = false,
                    .countable = false};
        }
        message = j1939_receiver_->message({.peer = kId->source, .destination = kId->destination});
    } else {
        message = j1939::ResponseReceiver::MessageView{
            .id = *kId, .bytes = std::span{frame.data}.first(frame.dlc)};
    }
    if (!message) {
        return {};
    }
    const auto kPrefix =
        j1939::assembled_prefix(message->id, state_->j1939_header_formatting, state_->presentation);
    if (const auto kFailed = io_->payload(message->bytes, kPrefix.view())) {
        return {.finished = kFailed};
    }
    io_->note_valid_response();
    return {.accepted = true, .complete = true};
}

ResponseResult CanResponses::j1939_response_dispatch(const can::Frame& frame,
                                                     std::uint64_t arrival_us) {
    if (!is_j1939_frame(*state_, frame, j1939_filters_)) {
        return raw_classified(frame);
    }
    if (!frame.extended) {
        return raw_j1939_non29(frame);
    }
    return j1939_response(frame, arrival_us);
}

ResponseResult CanResponses::raw_j1939_non29(const can::Frame& frame) {
    if (frame.remote && state_->can_auto_format && !state_->presentation.headers) {
        return {};
    }

    if (state_->block_filters.matches(frame)) {
        return {};
    }
    auto result = raw(frame);
    if (result.accepted && !frame.remote) {
        io_->note_valid_response();
    }
    return result;
}
}
