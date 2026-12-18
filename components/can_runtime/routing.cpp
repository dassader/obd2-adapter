#include "can_core/bus.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "runtime_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace obd2::can {
std::optional<std::size_t> Runtime::owner(Route route) const {
    for (const auto& entry : routes_) {
        if (entry.route == route && (entry.references != 0 || entry.until > now())) {
            return entry.port;
        }
    }
    return std::nullopt;
}
bool Runtime::available(std::size_t port, Route route) const {
    const auto kOwner = owner(route);
    return route.id <= (route.extended ? kExtendedIdMask : kStandardIdMask) &&
           (!kOwner || *kOwner == port);
}
BusResult Runtime::claim(std::size_t port, Route route) {
    if (!available(port, route)) {
        return BusResult::kBusy;
    }
    auto* found = std::ranges::find_if(routes_, [route, port](const Reservation& entry) {
        return entry.route == route && entry.port == port && entry.references != 0;
    });
    if (found == routes_.end()) {
        found = std::ranges::find_if(routes_, [](const Reservation& entry) {
            return entry.references == 0 && entry.until <= now();
        });
        if (found == routes_.end()) {
            return BusResult::kOverflow;
        }
        *found = {.route = route, .port = port};
    }
    if (found->references == std::numeric_limits<std::uint16_t>::max()) {
        return BusResult::kOverflow;
    }
    ++found->references;
    return BusResult::kOk;
}
void Runtime::release(std::size_t port, Route route, std::uint64_t until) {
    for (auto& entry : routes_) {
        if (entry.port == port && entry.route == route && entry.references != 0) {
            --entry.references;
            entry.until = std::max(entry.until, until);
            return;
        }
    }
}
void Runtime::release_routes(std::size_t port, std::span<const Route> routes) {
    for (const auto& route : routes) {
        release(port, route, 0);
    }
}
BusResult Runtime::claim_routes(std::size_t port, std::span<const Route> routes) {
    std::size_t claimed = 0;
    for (const auto& route : routes) {
        const auto kResult = claim(port, route);
        if (kResult != BusResult::kOk) {
            release_routes(port, routes.first(claimed));
            return kResult;
        }
        ++claimed;
    }
    return BusResult::kOk;
}
BusResult Runtime::configure(std::size_t port, std::span<const Route> routes) {
    auto& endpoint = ports_.at(port);
    if (routes.size() > endpoint.configured_.size()) {
        return BusResult::kOverflow;
    }

    const auto kResult = claim_routes(port, routes);
    if (kResult != BusResult::kOk) {
        return kResult;
    }
    release_routes(port, std::span{endpoint.configured_}.first(endpoint.configured_count_));
    std::ranges::copy(routes, endpoint.configured_.begin());
    endpoint.configured_count_ = routes.size();
    return BusResult::kOk;
}
bool Runtime::accepts(std::size_t port, const Frame& frame) const {
    const auto& options = ports_.at(port).options_;
    if (!receive_id_allows(options.receive_id_width, frame.extended)) {
        return false;
    }
    return !options.acceptance || (frame.id & options.acceptance->mask) ==
                                      (options.acceptance->pattern & options.acceptance->mask);
}
bool Runtime::receive_one() {
    Frame frame;
    const auto kResult = physical_->receive(frame, 0);
    if (kResult == BusResult::kTimeout) {
        return false;
    }
    if (kResult != BusResult::kOk) {
        receive_error(kResult);
        return kResult == BusResult::kReceiveError;
    }
    deliver(frame);
    return true;
}
void Runtime::route_receive() {
    if (faulted_) {
        return;
    }
    constexpr std::size_t kEventBudget = 256;
    for (std::size_t event = 0; event < kEventBudget && physical_->is_open(); ++event) {
        if (!receive_one()) {
            return;
        }
    }
}
void Runtime::receive_error(BusResult result) {
    for (auto& port : ports_) {
        if (port.is_open()) {
            port.receive_error_ = result;
        }
    }
}
void Runtime::deliver(const Frame& frame) {
    const auto kOwner = owner({.id = frame.id, .extended = frame.extended});

    const auto kTarget = kOwner.value_or(0);
    auto& port = ports_.at(kTarget);
    if (port.is_open() && accepts(kTarget, frame) &&
        xQueueSend(port.received_, &frame, 0) != pdTRUE) {
        port.receive_error_ = BusResult::kOverflow;
    }
}
}
