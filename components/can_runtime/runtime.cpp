#include "can_runtime/runtime.hpp"

#include "can_core/bus.hpp"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "runtime_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace obd2::can {
namespace {
constexpr UBaseType_t kCommandDepth = 8;
constexpr std::uint32_t kStackBytes = 4096;
constexpr UBaseType_t kOwnerPriority = 6;
Runtime& runtime() {
    static Runtime instance;
    return instance;
}
}
esp_err_t start_runtime(Bus& physical) {
    return runtime().start(physical);
}
Bus& legacy_port() {
    return runtime().port(0);
}
Bus& tp_port() {
    return runtime().port(1);
}
std::uint64_t Runtime::now() {
    return static_cast<std::uint64_t>(esp_timer_get_time());
}
esp_err_t Runtime::start(Bus& physical) {
    if (worker_ != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    physical_ = &physical;
    frequency_ = physical.clock_hz();
    auto result = initialize_resources();
    if (result == ESP_OK &&
        xTaskCreate(run, "can_owner", kStackBytes, this, kOwnerPriority, &worker_) != pdPASS) {
        result = ESP_ERR_NO_MEM;
    }
    constexpr std::uint64_t kOwnerTickUs = 500;
    if (result == ESP_OK) {
        result = esp_timer_start_periodic(timer_, kOwnerTickUs);
    }
    if (result != ESP_OK) {
        release_startup();
    }
    return result;
}
esp_err_t Runtime::initialize_resources() {
    commands_ = xQueueCreate(kCommandDepth, sizeof(Envelope));
    if (commands_ == nullptr ||
        !std::ranges::all_of(ports_, [](Endpoint& port) { return port.initialize(); })) {
        return ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t kArgs{.callback = tick,
                                        .arg = this,
                                        .dispatch_method = ESP_TIMER_TASK,
                                        .name = "can_tick",
                                        .skip_unhandled_events = true};
    return esp_timer_create(&kArgs, &timer_);
}
void Runtime::release_startup() {
    if (timer_ != nullptr) {
        static_cast<void>(esp_timer_stop(timer_));
    }
    if (worker_ != nullptr) {
        vTaskDelete(worker_);
        worker_ = nullptr;
    }
    if (timer_ != nullptr) {
        static_cast<void>(esp_timer_delete(timer_));
        timer_ = nullptr;
    }
    for (auto& port : ports_) {
        port.release_resources();
    }
    if (commands_ != nullptr) {
        vQueueDelete(commands_);
        commands_ = nullptr;
    }
}
void Runtime::tick(void* argument) {
    auto& owner = *static_cast<Runtime*>(argument);
    if (owner.any_open()) {
        owner.wake();
    }
}
bool Runtime::post(Envelope envelope) {
    if (xQueueSend(commands_, &envelope, 0) != pdTRUE) {
        return false;
    }
    wake();
    return true;
}
void Runtime::wake() const {
    xTaskNotifyGive(worker_);
}
void Runtime::run(void* argument) {
    static_cast<Runtime*>(argument)->loop();
}
void Runtime::loop() {
    for (;;) {
        static_cast<void>(ulTaskNotifyTake(pdTRUE, portMAX_DELAY));

        poll_transmit();
        route_receive();
        Envelope envelope;
        for (std::size_t count = 0;
             count < kCommandDepth && xQueueReceive(commands_, &envelope, 0) == pdTRUE; ++count) {
            dispatch(envelope);
        }
        schedule();
    }
}
BusResult Runtime::abort(std::size_t port) {
    const auto kWaiting = waiting_.at(port);
    if (kWaiting) {
        auto* request = kWaiting->request;
        waiting_.at(port).reset();
        answer(ports_.at(port), *request, BusResult::kCancelled);
    }
    if (!pending_ || pending_->port != port) {
        return BusResult::kOk;
    }
    const auto kResult = physical_->abort_transmit();
    auto saved = *pending_;
    pending_.reset();
    ports_.at(port).status_.transmit_pending = false;
    ports_.at(port).status_.transmit_completed_us = 0;
    if (!saved.answered) {
        answer(ports_.at(port), *saved.work.request, BusResult::kCancelled);
    }

    if (!physical_->is_open()) {
        fault(BusResult::kFailure);
    }
    return kResult;
}
void Runtime::fault(BusResult result) {
    if (!faulted_) {
        fault_result_ = result;
    }
    faulted_ = true;
    for (std::size_t index = 0; index < ports_.size(); ++index) {
        auto& endpoint = ports_.at(index);
        if (endpoint.is_open()) {
            endpoint.status_.bus_off = fault_result_ == BusResult::kBusOff;
            endpoint.receive_error_ = result;
        }
        const auto kWaiting = waiting_.at(index);
        if (kWaiting) {
            auto* request = kWaiting->request;
            waiting_.at(index).reset();
            answer(endpoint, *request, result);
        }
    }
}
void Runtime::publish_status() {
    const auto kPhysical = physical_->status();
    if (!kPhysical) {
        return;
    }
    for (std::size_t index = 0; index < ports_.size(); ++index) {
        auto& state = ports_.at(index).status_;
        state.tx_errors = kPhysical->tx_errors;
        state.rx_errors = kPhysical->rx_errors;
        state.bus_errors = kPhysical->bus_errors;
        state.bus_off = (faulted_ && fault_result_ == BusResult::kBusOff) || kPhysical->bus_off;
        if (pending_ && pending_->port == index) {
            state.transmit_fault = state.transmit_fault || kPhysical->transmit_fault;
        }
    }
}
}
