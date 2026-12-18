#include "device_clock.hpp"

#include "can_core/cancellation.hpp"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/FreeRTOSConfig.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <algorithm>
#include <cstdint>

namespace obd2 {
esp_err_t DeviceClock::initialize() {
    if (timer_ != nullptr) {
        return ESP_OK;
    }
    ready_ = xSemaphoreCreateBinary();
    if (ready_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t kArgs{.callback = wake,
                                        .arg = this,
                                        .dispatch_method = ESP_TIMER_TASK,
                                        .name = "cmd_deadline",
                                        .skip_unhandled_events = false};
    const auto kError = esp_timer_create(&kArgs, &timer_);
    if (kError != ESP_OK) {
        vSemaphoreDelete(ready_);
        ready_ = nullptr;
    }
    return kError;
}
std::uint64_t DeviceClock::now_us() const {
    return static_cast<std::uint64_t>(esp_timer_get_time());
}
void DeviceClock::wait_slice(std::uint64_t remaining_us) {
    constexpr std::uint64_t kMicrosPerSecond = 1000000;
    constexpr std::uint64_t kTickUs = kMicrosPerSecond / configTICK_RATE_HZ;
    constexpr std::uint64_t kPollUs = 100;
    if (remaining_us / kTickUs > 1) {
        vTaskDelay(1);
    } else {

        static_cast<void>(esp_timer_stop(timer_));
        static_cast<void>(xSemaphoreTake(ready_, 0));
        if (esp_timer_start_once(timer_, std::min(remaining_us, kPollUs)) == ESP_OK) {
            static_cast<void>(xSemaphoreTake(ready_, 1));
        } else {
            vTaskDelay(1);
        }
    }
}
bool DeviceClock::wait_until(std::uint64_t deadline_us, can::Cancellation* cancellation) {
    for (;;) {
        if (cancellation != nullptr && cancellation->stop_requested()) {
            return false;
        }
        const auto kNow = now_us();
        if (kNow >= deadline_us) {
            return true;
        }
        wait_slice(deadline_us - kNow);
    }
}
void DeviceClock::wake(void* argument) {
    auto& clock = *static_cast<DeviceClock*>(argument);
    static_cast<void>(xSemaphoreGive(clock.ready_));
}
}
