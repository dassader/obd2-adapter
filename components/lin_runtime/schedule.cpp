#include "schedule.hpp"

#include "esp_timer.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"
#include "lin_runtime/runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <esp_err.h>
#include <freertos/projdefs.h>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <portmacro.h>
#include <string_view>

namespace obd2::lin {
namespace {
constexpr std::int64_t kUsPerMs = 1000;
std::int64_t period(const Slot& slot) {
    return slot.poll.period_ms * kUsPerMs;
}
Slot* earliest(Scheduler& state) {
    auto& slots = state.slots;
    auto* const kNext = std::to_address(std::ranges::min_element(slots, {}, [](const Slot& slot) {
        return slot.poll.period_ms == 0 ? std::numeric_limits<std::int64_t>::max() : slot.due;
    }));
    return kNext->poll.period_ms == 0 ? nullptr : kNext;
}
void wake(void* context) {
    auto& state = *static_cast<Scheduler*>(context);
    static_cast<void>(xSemaphoreGive(state.wake));
}
void sample(Scheduler& state, Slot& slot) {
    PollResult result{};
    {
        const std::scoped_lock kLock{state.lock};
        result.frame = slot.poll.frame;
        const auto kStart = esp_timer_get_time();
        result.start_us = static_cast<std::uint64_t>(kStart);
        ++slot.stats.started;
        slot.stats.max_late_us =
            std::max(slot.stats.max_late_us, static_cast<std::uint64_t>(kStart - slot.due));
    }
    result.status = state.driver->transfer(result.frame);
    const auto kPeriod = period(slot);
    const auto kMissed = (esp_timer_get_time() - slot.due) / kPeriod;
    slot.due += (kMissed + 1) * kPeriod;
    {
        const std::scoped_lock kLock{state.lock};
        slot.stats.skipped += static_cast<std::uint64_t>(kMissed);
        slot.stats.succeeded += static_cast<unsigned>(result.status == Result::kOk);
    }
    if (state.connection.valid()) {
        record_poll(state.results, result);
    }
}
bool step(Scheduler& state) {
    auto* slot = earliest(state);
    if (slot == nullptr) {
        return false;
    }
    const auto kDelay = slot->due - esp_timer_get_time();
    if (kDelay <= 0) {
        sample(state, *slot);
        return true;
    }
    if (esp_timer_start_once(state.alarm, static_cast<std::uint64_t>(kDelay)) != ESP_OK) {
        const std::scoped_lock kLock{state.lock};
        record_poll(state.results, {.frame = slot->poll.frame, .status = Result::kError});
        return false;
    }
    static_cast<void>(xSemaphoreTake(state.wake, portMAX_DELAY));
    return true;
}
void worker(void* context) {
    auto& state = *static_cast<Scheduler*>(context);
    while (state.running.load() && state.connection.valid() && step(state)) {
    }
    state.running.store(false);
    static_cast<void>(xSemaphoreGive(state.done));
    vTaskDelete(nullptr);
}
void release_alarm(Scheduler& state) {
    static_cast<void>(esp_timer_stop_blocking(state.alarm, portMAX_DELAY));
    static_cast<void>(esp_timer_delete(state.alarm));
    state.alarm = nullptr;
    static_cast<void>(xSemaphoreTake(state.wake, 0));
}
void release_scheduler(std::unique_ptr<Scheduler>& state) {
    if (state) {
        vSemaphoreDelete(state->wake);
        vSemaphoreDelete(state->done);
        state.reset();
    }
}
bool supports(const Capabilities& caps, Role role, unsigned baud) {
    const bool kSupported =
        role == Role::kMaster ? caps.master : role == Role::kSlave && caps.slave;
    return kSupported && baud >= caps.min_baud && baud <= caps.max_baud;
}
}
Runtime::Runtime() = default;
Runtime::~Runtime() {
    close();
}
std::string_view Runtime::open(Role role, unsigned baud, Connection connection) {
    if (role_ != Role::kClosed) {
        return role == role_ && baud == baud_ ? "OK" : "BUS BUSY";
    }
    if (driver_ == nullptr || !connection.valid() ||
        !supports(driver_->capabilities(), role, baud)) {
        return "?";
    }
    if (role == Role::kMaster) {
        scheduler_ = std::unique_ptr<Scheduler>{new (std::nothrow) Scheduler{}};
        if (!scheduler_) {
            return "OUT OF MEMORY";
        }
        scheduler_->driver = driver_;
        scheduler_->connection = connection;
    }
    if (!driver_->open(role, baud, connection)) {
        release_scheduler(scheduler_);
        return "LIN ERROR";
    }
    role_ = role;
    baud_ = baud;
    return "OK";
}
void Runtime::close() {
    if (role_ != Role::kClosed) {
        stop_polling();
        release_scheduler(scheduler_);
        driver_->close();
        role_ = Role::kClosed;
        baud_ = 0;
    }
}
bool Runtime::polling() const {
    return scheduler_ && scheduler_->running.load();
}
void Runtime::stop_polling() {
    if (!scheduler_) {
        return;
    }
    auto& state = *scheduler_;
    if (state.alarm != nullptr) {
        state.running.store(false);
        wake(&state);
        static_cast<void>(xSemaphoreTake(state.done, portMAX_DELAY));
        release_alarm(state);
    }
}
std::string_view Runtime::start_polling() {
    if (polling()) {
        return "OK";
    }
    stop_polling();
    if (earliest(*scheduler_) == nullptr) {
        return "?";
    }
    auto& state = *scheduler_;
    esp_timer_create_args_t args{};
    args.callback = wake;
    args.arg = &state;
    args.name = "lin_poll";
    if (esp_timer_create(&args, &state.alarm) != ESP_OK) {
        return "OUT OF MEMORY";
    }
    const auto kStart = esp_timer_get_time();
    for (auto& slot : state.slots) {
        slot.due = kStart + (slot.poll.phase_ms.value_or(slot.poll.period_ms) * kUsPerMs);
        slot.stats = {};
    }
    constexpr unsigned kStack = 4096;
    constexpr unsigned kPriority = 14;
    state.running.store(true);
    if (xTaskCreate(worker, "lin_poll", kStack, &state, kPriority, nullptr) != pdPASS) {
        state.running.store(false);
        release_alarm(state);
        return "OUT OF MEMORY";
    }
    return "OK";
}
Poll Runtime::poll_for(std::uint8_t id) const {
    const std::scoped_lock kLock{scheduler_->lock};
    return scheduler_->slots.at(id).poll;
}
PollStats Runtime::poll_stats(std::uint8_t id) const {
    const std::scoped_lock kLock{scheduler_->lock};
    return scheduler_->slots.at(id).stats;
}
bool Runtime::update_poll(Frame frame) {
    const std::scoped_lock kLock{scheduler_->lock};
    auto& stored = scheduler_->slots.at(frame.id).poll.frame;
    if (!stored.publish || frame.length != stored.length) {
        return false;
    }
    frame.classic = stored.classic;
    frame.bytes.at(frame.length) = checksum(frame);
    stored = frame;
    return true;
}
void Runtime::set_poll(const Poll& entry) {
    scheduler_->slots.at(entry.frame.id) = {.poll = entry};
}
void Runtime::remove_poll(std::uint8_t id) {
    scheduler_->slots.at(id) = {};
}
void Runtime::clear_schedule() {
    stop_polling();
    scheduler_->slots.fill({});
    clear_poll_results(scheduler_->results);
}
}
