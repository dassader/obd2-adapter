#ifndef OBD2_DEVICE_CLOCK_HPP
#define OBD2_DEVICE_CLOCK_HPP

#include "can_core/cancellation.hpp"
#include "can_core/clock.hpp"
#include "can_core/deadline_waiter.hpp"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <cstdint>

namespace obd2 {
class DeviceClock final : public can::Clock, public can::DeadlineWaiter {
  public:
    [[nodiscard]] esp_err_t initialize();
    [[nodiscard]] std::uint64_t now_us() const override;
    [[nodiscard]] bool wait_until(std::uint64_t deadline_us,
                                  can::Cancellation* cancellation) override;

  private:
    static void wake(void* argument);
    void wait_slice(std::uint64_t remaining_us);
    SemaphoreHandle_t ready_{nullptr};
    esp_timer_handle_t timer_{nullptr};
};
}
#endif
