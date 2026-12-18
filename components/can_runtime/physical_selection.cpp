#include "can_core/bus.hpp"
#include "runtime_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <freertos/idf_additions.h>
#include <span>
#include <utility>
namespace obd2::can {
unsigned Endpoint::physical_count() const {
    return runtime_->physical_count();
}
BusResult Endpoint::select_physical(unsigned index, PhysicalSelection selection) {
    Request request{
        .operation = Operation::kSelect, .physical_index = index, .selection = selection};
    return exchange(request);
}
bool Runtime::selection_routes_busy(std::size_t port, PhysicalSelection selection) const {
    const auto& endpoint = ports_.at(port);
    const auto kConfigured = std::span{endpoint.configured_}.first(endpoint.configured_count_);
    const auto kNow = now();
    return std::ranges::any_of(routes_, [&](const Reservation& route) {
        // A protocol change releases this endpoint's filter reservations.
        // A live TP lease or quarantined route must still block the switch.
        const auto kReleasable =
            selection == PhysicalSelection::kReplaceProtocol && route.port == port
                ? std::ranges::count(kConfigured, route.route)
                : 0;
        return route.until > kNow || std::cmp_greater(route.references, kReleasable);
    });
}
BusResult Runtime::select_physical(std::size_t port, const Request& request) {
    const bool kOpenConflict =
        request.selection == PhysicalSelection::kIdleOnly ? any_open() : companion_active(port);
    if (kOpenConflict || pending_ ||
        std::ranges::any_of(waiting_, [](const auto& item) { return item.has_value(); }) ||
        selection_routes_busy(port, request.selection)) {
        return BusResult::kBusy;
    }
    const auto kResult = physical_->select_physical(request.physical_index, request.selection);
    if (kResult == BusResult::kOk) {
        if (ports_.at(port).is_open()) {
            // The physical driver has already closed this endpoint's protocol.
            ports_.at(port).open_ = false;
            ++ports_.at(port).epoch_;
        }
        frequency_ = physical_->clock_hz();
        routes_.fill({});
        for (auto& endpoint : ports_) {
            endpoint.configured_count_ = 0;
            endpoint.options_ = {};
            endpoint.status_ = {};
            endpoint.sharing_ = false;
            endpoint.receive_error_ = BusResult::kOk;
            xQueueReset(endpoint.received_);
        }
        physical_options_.reset();
        faulted_ = false;
    }
    return kResult;
}
}
