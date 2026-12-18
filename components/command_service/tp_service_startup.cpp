#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "checked_owner.hpp"
#include "cmd_core/command_extension.hpp"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tp20_core/engine.hpp"
#include "tp_service.hpp"
#include "tp_service_internal.hpp"

#include <cstdint>
#include <portmacro.h>
#include <string_view>
namespace obd2::tp_service_detail {
esp_err_t TpService::create_queues() {
    requests_ = xQueueCreate(1, sizeof(std::string_view));
    if (requests_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    replies_ = xQueueCreate(1, sizeof(std::string_view));
    if (replies_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
esp_err_t TpService::create_scheduler() {
    constexpr std::uint32_t kStack = 8192;
    constexpr UBaseType_t kPriority = 5;
    if (xTaskCreate(run, "tp_owner", kStack, this, kPriority, &worker_) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t kArgs{.callback = wake,
                                        .arg = this,
                                        .dispatch_method = ESP_TIMER_TASK,
                                        .name = "tp_tick",
                                        .skip_unhandled_events = true};
    const auto kResult = esp_timer_create(&kArgs, &timer_);
    if (kResult != ESP_OK) {
        return kResult;
    }
    return ESP_OK;
}
esp_err_t TpService::start(can::Bus& bus, can::Clock& clock) {
    if (engine_ != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    StartupTransaction transaction{*this};
    const auto kQueues = create_queues();
    if (kQueues != ESP_OK) {
        return kQueues;
    }
    const auto kScheduler = create_scheduler();
    if (kScheduler != ESP_OK) {
        return kScheduler;
    }
    engine_ = allocate_owner<tp20::Engine>(bus, clock);
    if (engine_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    constexpr std::uint64_t kServiceTickUs = 500;
    const auto kStarted = esp_timer_start_periodic(timer_, kServiceTickUs);
    if (kStarted == ESP_OK) {
        transaction.commit();
    }
    return kStarted;
}
void TpService::release_startup() {

    if (timer_ != nullptr) {
        static_cast<void>(esp_timer_stop(timer_));
        static_cast<void>(esp_timer_delete(timer_));
        timer_ = nullptr;
    }
    if (worker_ != nullptr) {
        vTaskDelete(worker_);
        worker_ = nullptr;
    }
    if (replies_ != nullptr) {
        vQueueDelete(replies_);
        replies_ = nullptr;
    }
    if (requests_ != nullptr) {
        vQueueDelete(requests_);
        requests_ = nullptr;
    }
    engine_.reset();
}
TpService& service() {
    static TpService value;
    return value;
}
}
namespace obd2 {
esp_err_t start_tp_service(can::Bus& bus, can::Clock& clock) {
    return tp_service_detail::service().start(bus, clock);
}
cmd::CommandExtension& tp_service() {
    return tp_service_detail::service();
}
}
