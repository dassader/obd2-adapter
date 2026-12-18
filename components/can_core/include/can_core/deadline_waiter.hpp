#ifndef OBD2_CAN_CORE_DEADLINE_WAITER_HPP
#define OBD2_CAN_CORE_DEADLINE_WAITER_HPP
#include "can_core/cancellation.hpp"

#include <cstdint>
namespace obd2::can {

class DeadlineWaiter {
  public:
    DeadlineWaiter() = default;
    DeadlineWaiter(const DeadlineWaiter&) = delete;
    DeadlineWaiter& operator=(const DeadlineWaiter&) = delete;
    DeadlineWaiter(DeadlineWaiter&&) = delete;
    DeadlineWaiter& operator=(DeadlineWaiter&&) = delete;
    virtual ~DeadlineWaiter() = default;
    [[nodiscard]] virtual bool wait_until(std::uint64_t deadline_us,
                                          Cancellation* cancellation = nullptr) = 0;
};
}
#endif
