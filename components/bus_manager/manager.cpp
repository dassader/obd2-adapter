#include "bus_manager/manager.hpp"

#include "can_core/bus.hpp"
#include "lin_core/frame.hpp"
#include "lin_runtime/runtime.hpp"

#include <algorithm>

namespace obd2::bus {
can::Bus* Manager::parallel() {
    if (can_.empty() || parallel_.close() != can::BusResult::kOk) {
        return nullptr;
    }
    // New clients start on CAN1 even if another session has it open.
    parallel_.reset_selection();
    return &parallel_;
}
bool Manager::select_lin(unsigned index) {
    if (index == 0 || index > lin_.size()) {
        return false;
    }
    selected_ = index;
    return true;
}
lin::Runtime* Manager::current_lin() {
    return lin_.empty() ? nullptr : &lin_[selected_ - 1U].runtime;
}
bool Manager::lin_active() const {
    return std::ranges::any_of(
        lin_, [](const LinPort& port) { return port.runtime.role() != lin::Role::kClosed; });
}
void Manager::detach() {
    for (auto& port : lin_) {
        port.runtime.close();
    }
    selected_ = 1;
}
}
