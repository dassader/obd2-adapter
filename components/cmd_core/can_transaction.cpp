#include "can_core/bus.hpp"
#include "can_responses.hpp"
#include "cmd_core/adaptive_timing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/passive_assembly.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "request_internal.hpp"
#include "request_io.hpp"
#include "request_sender.hpp"
#include "response_result.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd::request {
Execution CanTransaction::run(const RequestView& request) {

    if (const auto kFailed = io_.wait_request_interval(state_->request_interval_us)) {
        return *kFailed;
    }
    if (const auto kFailed = io_.bind(request)) {
        return *kFailed;
    }
    if (const auto kFailed = io_.open()) {
        return *kFailed;
    }
    if (const auto kFailed = send_request(request, *state_, io_)) {
        return *kFailed;
    }
    const auto kResult =
        waits_for_responses(*state_, request.response_count)
            ? receive(request.response_count, {.mode = state_->adaptive_timing,
                                               .maximum_us = effective_response_timeout_us(*state_),
                                               .identifier = request.id,
                                               .extended = request.extended})
            : io_.silent();
    if (const auto kFailed = responses_.finish()) {
        return *kFailed;
    }
    return kResult;
}

Execution CanTransaction::run_remote(const can::Frame& frame) {
    if (const auto kFailed = io_.wait_request_interval(state_->request_interval_us)) {
        return *kFailed;
    }
    if (const auto kFailed = io_.open()) {
        return *kFailed;
    }
    {
        const PeriodicTransmitPause kPause{io_.periodic()};
        if (const auto kFailed = io_.send(frame, state_->confirm_transmit)) {
            return *kFailed;
        }
    }
    const auto kResult =
        state_->response_wait
            ? receive(std::nullopt, {.mode = state_->adaptive_timing,
                                     .maximum_us = effective_response_timeout_us(*state_),
                                     .identifier = frame.id,
                                     .extended = frame.extended})
            : io_.silent();
    if (const auto kFailed = responses_.finish()) {
        return *kFailed;
    }
    return kResult;
}

std::optional<Execution> CanTransaction::accept_receive(can::BusResult result,
                                                        const can::Frame& frame,
                                                        ReceiveState& received) {
    if (result == can::BusResult::kCancelled) {
        return io_.stopped();
    }
    if (result == can::BusResult::kTimeout) {
        return handle_receive_timeout(received);
    }
    if (result != can::BusResult::kOk) {
        return io_.error(receive_error(result));
    }
    const auto kArrival = arrival_time(frame, io_.clock());
    if (response_arrived_late(responses_, received.deadline, kArrival)) {
        return finish_receive(received);
    }
    return emit(frame, received, kArrival);
}
Execution CanTransaction::receive(std::optional<std::uint8_t> maximum, AdaptiveContext context) {
    auto received = begin_receive(maximum, context);
    while (!completed(received.remaining)) {
        can::Frame frame{};
        const auto kDeadline = next_receive_deadline(responses_, received.deadline);
        const auto kRead = io_.receive(frame, kDeadline);
        if (const auto kFinished = accept_receive(kRead, frame, received)) {
            return *kFinished;
        }
    }
    return io_.result();
}

bool CanTransaction::discovery_complete(const can::Frame& frame, const ResponseResult& response,
                                        std::uint64_t arrival) {
    if (complete_response_ == nullptr) {
        return true;
    }
    if (!is_isotp_frame(*state_, frame) || state_->receive_segmentation ||
        j1939_protocol_selected(*state_)) {
        return response.complete;
    }

    return discovery_assembly_.accept(frame, arrival).event == PassiveReceiveEvent::kComplete;
}

void CanTransaction::record_response(const can::Frame& frame, const ResponseResult& response,
                                     ReceiveState& received, std::uint64_t arrival) {
    if (response.complete) {
        io_.record_response(arrival);
    }
    const bool kPending = response_pending(frame, *state_);
    received.pending_response = kPending;
    const bool kDiscoveryComplete = discovery_complete(frame, response, arrival);
    received.completed_response = received.completed_response || (response.complete && !kPending);
    if (complete_response_ != nullptr && kDiscoveryComplete && response.complete &&
        response.countable && !kPending && !frame.remote) {
        *complete_response_ = true;
    }

    if (received.remaining && kDiscoveryComplete && response.complete && response.countable &&
        !kPending) {
        --*received.remaining;
    }
    received.observation.accept(arrival, kPending);

    const auto kTimeout = kPending || responses_.transport_pending()
                              ? next_response_timeout(*state_, kPending)
                              : received.adaptive_timeout_us;
    received.deadline = response_deadline(arrival, kTimeout);
}
std::optional<Execution> CanTransaction::emit(const can::Frame& frame, ReceiveState& received,
                                              std::uint64_t arrival) {
    const auto kResponse = responses_.accept(frame, arrival);
    if (kResponse.finished) {
        return kResponse.finished;
    }
    if (!kResponse.accepted) {
        return std::nullopt;
    }
    if (received.pending_response && response_flow_control(frame, *state_)) {

        return std::nullopt;
    }
    record_response(frame, kResponse, received, arrival);
    return std::nullopt;
}
}
