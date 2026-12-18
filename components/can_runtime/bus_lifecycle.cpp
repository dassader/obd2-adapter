#include "can_core/bus.hpp"
#include "can_core/timing.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "runtime_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace obd2::can {
namespace {
bool same_timing(const Timing& left, const Timing& right) {
    return left.clock_hz == right.clock_hz && left.brp == right.brp &&
           left.segment1 == right.segment1 && left.segment2 == right.segment2 &&
           left.sjw == right.sjw;
}
}
bool Runtime::any_open() const {
    return std::ranges::any_of(ports_, [](const Endpoint& port) { return port.is_open(); });
}
bool Runtime::compatible(std::size_t port, const BusOptions& options) const {
    const auto kOther = (port + 1) % ports_.size();
    if (!ports_.at(kOther).is_open()) {
        return true;
    }
    const bool kLegacyShared = port == 0 ? ports_.at(port).sharing_ : ports_.front().sharing_;
    return kLegacyShared && physical_options_ && !options.listen_only &&
           !physical_options_->listen_only &&
           same_timing(options.timing, physical_options_->timing);
}
BusResult Runtime::open(std::size_t port, const BusOptions& options) {
    auto& endpoint = ports_.at(port);
    if (endpoint.epoch_ == std::numeric_limits<std::uint32_t>::max()) {
        return BusResult::kFailure;
    }
    if (!compatible(port, options)) {
        return BusResult::kBusy;
    }
    if (endpoint.is_open()) {
        return BusResult::kInvalid;
    }
    if (faulted_ && any_open()) {
        return fault_result_;
    }
    if (!any_open()) {

        auto physical = options;
        physical.acceptance.reset();
        physical.receive_id_width = ReceiveIdWidth::kBoth;
        const auto kResult = physical_->open(physical);
        if (kResult != BusResult::kOk) {
            return kResult;
        }
        physical_options_ = physical;
        faulted_ = false;
    }
    endpoint.options_ = options;
    endpoint.status_ = {};
    endpoint.receive_error_ = BusResult::kOk;
    xQueueReset(endpoint.received_);
    endpoint.open_ = true;
    return BusResult::kOk;
}
BusResult Runtime::close(std::size_t port) {
    auto& endpoint = ports_.at(port);
    const auto kAborted = abort(port);
    if (kAborted != BusResult::kOk) {
        return kAborted;
    }
    static_cast<void>(configure(port, {}));
    endpoint.open_ = false;
    if (endpoint.epoch_ != std::numeric_limits<std::uint32_t>::max()) {
        ++endpoint.epoch_;
    }
    endpoint.receive_error_ = BusResult::kOk;
    xQueueReset(endpoint.received_);

    if (!any_open()) {
        const auto kResult = physical_->close();
        if (kResult != BusResult::kOk) {
            return kResult;
        }
        physical_options_.reset();
        faulted_ = false;
        for (auto& item : ports_) {
            item.status_ = {};
        }
    }
    return BusResult::kOk;
}
}
