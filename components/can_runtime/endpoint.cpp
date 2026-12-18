#include "can_core/bus.hpp"
#include "can_core/cancellation.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "runtime_internal.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

namespace obd2::can {
bool Endpoint::initialize() {
    mutex_ = xSemaphoreCreateMutex();
    replied_ = xSemaphoreCreateBinary();
    received_ = xQueueCreate(kReceiveDepth, sizeof(Frame));
    return mutex_ != nullptr && replied_ != nullptr && received_ != nullptr;
}
void Endpoint::release_resources() {
    if (received_ != nullptr) {
        vQueueDelete(received_);
        received_ = nullptr;
    }
    if (replied_ != nullptr) {
        vSemaphoreDelete(replied_);
        replied_ = nullptr;
    }
    if (mutex_ != nullptr) {
        vSemaphoreDelete(mutex_);
        mutex_ = nullptr;
    }
}
std::uint32_t Endpoint::clock_hz() const {
    return runtime_->frequency();
}
BusResult Endpoint::exchange(Request& request, Cancellation* cancellation) const {
    if (xSemaphoreTake(mutex_, portMAX_DELAY) != pdTRUE) {
        return BusResult::kFailure;
    }
    if (!runtime_->post({.port = kIndex, .request = &request})) {
        static_cast<void>(xSemaphoreGive(mutex_));
        return BusResult::kFailure;
    }
    while (xSemaphoreTake(replied_, 1) != pdTRUE) {
        if (cancellation != nullptr && cancellation->stop_requested()) {
            request.cancelled = true;
            runtime_->wake();
        }
    }
    const auto kResult = request.result;
    static_cast<void>(xSemaphoreGive(mutex_));
    return kResult;
}
BusResult Endpoint::open(const BusOptions& options) {
    Request request{.operation = Operation::kOpen, .options = options};
    return exchange(request);
}
BusResult Endpoint::close() {
    Request request{.operation = Operation::kClose};
    return exchange(request);
}
BusResult Endpoint::abort_transmit() {
    Request request{.operation = Operation::kAbort};
    return exchange(request);
}
void Endpoint::allow_iso_sharing(bool enabled) {
    Request request{.operation = Operation::kSharing, .sharing = enabled};
    static_cast<void>(exchange(request));
}
bool Endpoint::route_available(Route route) const {
    Request request{.operation = Operation::kAvailable, .route = route};
    return exchange(request) == BusResult::kOk;
}
BusResult Endpoint::claim_route(Route route) {
    Request request{.operation = Operation::kClaim, .route = route};
    return exchange(request);
}
void Endpoint::release_route(Route route, std::uint64_t quarantine_until) {
    Request request{.operation = Operation::kRelease, .route = route, .until = quarantine_until};
    static_cast<void>(exchange(request));
}
bool Endpoint::compatible(const BusOptions& options) const {
    Request request{.operation = Operation::kCompatible, .options = options};
    return exchange(request) == BusResult::kOk;
}
BusResult Endpoint::configure_routes(std::span<const Route> routes) {
    if (routes.size() > kEndpointRoutes) {
        return BusResult::kOverflow;
    }
    Request request{.operation = Operation::kConfigure};
    std::ranges::copy(routes, request.routes.begin());
    request.route_count = routes.size();
    return exchange(request);
}
BusResult Endpoint::send(const Frame& frame, std::uint32_t timeout_ms, bool wait_confirmation,
                         Cancellation* cancellation) {
    return send_with_options(
        frame, {.access_timeout_ms = timeout_ms, .wait_confirmation = wait_confirmation},
        cancellation);
}
BusResult Endpoint::send_with_options(const Frame& frame, TransmitOptions options,
                                      Cancellation* cancellation) {
    if (cancellation != nullptr && cancellation->stop_requested()) {
        return BusResult::kCancelled;
    }
    Request request{.operation = Operation::kSend, .frame = frame, .transmit = options};
    return exchange(request, cancellation);
}
std::optional<BusResult> Endpoint::receive_readiness(Cancellation* cancellation) {
    if (cancellation != nullptr && cancellation->stop_requested()) {
        return BusResult::kCancelled;
    }
    const auto kError = receive_error_.exchange(BusResult::kOk);
    if (kError != BusResult::kOk) {
        return kError;
    }
    if (!is_open()) {
        return BusResult::kClosed;
    }
    return std::nullopt;
}
BusResult Endpoint::receive(Frame& frame, std::uint32_t timeout_ms, Cancellation* cancellation) {
    const auto kStarted = xTaskGetTickCount();
    const auto kBudget = pdMS_TO_TICKS(timeout_ms);
    for (;;) {
        if (const auto kState = receive_readiness(cancellation)) {
            return *kState;
        }
        const auto kSpent = xTaskGetTickCount() - kStarted;
        const auto kWait = kSpent >= kBudget ? 0 : std::min<TickType_t>(kBudget - kSpent, 1);
        if (xQueueReceive(received_, &frame, kWait) == pdTRUE) {
            return BusResult::kOk;
        }
        if (xTaskGetTickCount() - kStarted >= kBudget) {
            return BusResult::kTimeout;
        }
    }
}
std::optional<BusStatus> Endpoint::status() const {
    Request request{.operation = Operation::kStatus};
    static_cast<void>(exchange(request));
    return request.status;
}
void Endpoint::discard_received() {
    Request request{.operation = Operation::kDiscard};
    static_cast<void>(exchange(request));
}
void Endpoint::poll() {
    runtime_->wake();
}
bool Endpoint::has_companion() const {
    return runtime_->companion_active(kIndex);
}
bool Endpoint::periodic_allowed() const {
    return !runtime_->tp_active();
}
}
