#ifndef OBD2_CMD_CORE_OPERATION_HPP
#define OBD2_CMD_CORE_OPERATION_HPP
#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "can_core/deadline_waiter.hpp"
#include "cmd_core/input.hpp"
namespace obd2::cmd {
class RequestTiming;
class PeriodicService;

struct OperationContext {
    can::Bus* bus{nullptr};
    can::Clock* clock{nullptr};
    can::DeadlineWaiter* waiter{nullptr};
    OperationControl* control{nullptr};

    bool* valid_response_observed{nullptr};

    bool* complete_response_observed{nullptr};
    RequestTiming* timing{nullptr};
    bool search_attempt{false};
    PeriodicService* periodic{nullptr};
};
}
#endif
