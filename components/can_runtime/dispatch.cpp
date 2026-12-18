#include "can_core/bus.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "runtime_internal.hpp"

#include <cstddef>
#include <optional>

namespace obd2::can {
void Runtime::answer(Endpoint& endpoint, Request& request, BusResult result) {
    request.result = result;
    static_cast<void>(xSemaphoreGive(endpoint.replied_));
}
void Runtime::dispatch(Envelope envelope) {
    auto& endpoint = ports_.at(envelope.port);
    auto& request = *envelope.request;
    if (request.operation == Operation::kSend) {
        if (!endpoint.is_open()) {
            answer(endpoint, request, BusResult::kClosed);
            return;
        }
        if (faulted_) {
            answer(endpoint, request, fault_result_);
            return;
        }
        if (!valid_frame(request.frame) || waiting_.at(envelope.port)) {
            answer(endpoint, request, BusResult::kInvalid);
            return;
        }
        if (!available(envelope.port,
                       {.id = request.frame.id, .extended = request.frame.extended})) {
            answer(endpoint, request, BusResult::kBusy);
            return;
        }
        waiting_.at(envelope.port) = Transmission{.request = &request,
                                                  .frame = request.frame,
                                                  .options = request.transmit,
                                                  .admitted_us = now(),
                                                  .epoch = endpoint.epoch_};
        return;
    }
    answer(endpoint, request, apply(envelope.port, request));
}
void Runtime::read_status(std::size_t port, Request& request) {
    const auto& endpoint = ports_.at(port);
    publish_status();

    if (faulted_ && fault_result_ != BusResult::kBusOff) {
        return;
    }
    if (physical_options_ || endpoint.status_.bus_off || endpoint.status_.transmit_fault) {
        request.status = endpoint.status_;
    }
}
BusResult Runtime::apply(std::size_t port, Request& request) {
    auto& endpoint = ports_.at(port);
    switch (request.operation) {
    case Operation::kSelect:
        return select_physical(port, request);
    case Operation::kOpen:
        return open(port, request.options);
    case Operation::kClose:
        return close(port);
    case Operation::kAbort:
        return abort(port);
    case Operation::kStatus:
        read_status(port, request);
        return BusResult::kOk;
    case Operation::kDiscard:

        xQueueReset(endpoint.received_);
        endpoint.receive_error_ = BusResult::kOk;
        return BusResult::kOk;
    case Operation::kAvailable:
        return available(port, request.route) ? BusResult::kOk : BusResult::kBusy;
    case Operation::kClaim:
        return claim(port, request.route);
    case Operation::kRelease:
        release(port, request.route, request.until);
        return BusResult::kOk;
    case Operation::kCompatible:
        return compatible(port, request.options) ? BusResult::kOk : BusResult::kBusy;
    case Operation::kSharing:
        endpoint.sharing_ = request.sharing;
        return BusResult::kOk;
    case Operation::kConfigure:
        return configure(port, std::span{request.routes}.first(request.route_count));
    case Operation::kSend:
    default:
        return BusResult::kInvalid;
    }
    return BusResult::kInvalid;
}
}
