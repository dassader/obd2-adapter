#include "driver.hpp"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lin_core/frame.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <freertos/idf_additions.h>
#include <freertos/projdefs.h>
#include <mutex>
#include <optional>
#include <portmacro.h>

namespace obd2::lin::rmt {
namespace {
constexpr std::size_t kQueueDepth = 16;
}
void Driver::worker(void* argument) {
    auto& driver = *static_cast<Driver*>(argument);
    SlaveReceiver receiver{driver};
    Edge event{};
    auto& state = driver.slave_;
    while (xQueueReceive(state.edges, &event, portMAX_DELAY) == pdTRUE && state.running.load()) {
        if (!driver.connection_.valid()) {
            continue;
        }
        receiver.event(event);
        if (uxQueueMessagesWaiting(state.edges) == 0) {
            receiver.elapsed();
        }
    }
    static_cast<void>(xSemaphoreGive(state.done));
    vTaskDelete(nullptr);
}
Frame Driver::registration(std::uint8_t id) {
    auto& state = slave_;
    const std::scoped_lock kGuard{state.lock};
    return state.registrations.at(id);
}
void Driver::enqueue(const Frame& frame) const {
    static_cast<void>(xQueueSend(slave_.frames, &frame, 0));
}
bool Driver::start_slave() {
    auto& state = slave_;
    state.frames = xQueueCreate(kQueueDepth, sizeof(Frame));
    constexpr unsigned kEdgeDepth = 160;
    state.edges = xQueueCreate(kEdgeDepth, sizeof(Edge));
    state.done = xSemaphoreCreateBinaryStatic(&state.done_storage);
    if (state.frames == nullptr || state.done == nullptr || state.edges == nullptr ||
        !start_edges(state.edges)) {
        return false;
    }
    constexpr unsigned kStack = 3072;
    constexpr unsigned kPriority = 18;
    state.running = true;
    if (xTaskCreate(worker, "lin_slave", kStack, this, kPriority, nullptr) != pdPASS) {
        state.running = false;
        return false;
    }
    return true;
}
void Driver::stop_slave() {
    auto& state = slave_;
    if (state.running.exchange(false)) {
        const Edge kWake{.type = EdgeType::kWake};
        static_cast<void>(xQueueSendToFront(state.edges, &kWake, 0));
        static_cast<void>(xSemaphoreTake(state.done, portMAX_DELAY));
    }
    stop_edges();
    if (state.edges != nullptr) {
        vQueueDelete(state.edges);
        state.edges = nullptr;
    }
    if (state.frames != nullptr) {
        vQueueDelete(state.frames);
        state.frames = nullptr;
    }
    if (state.done != nullptr) {
        vSemaphoreDelete(state.done);
        state.done = nullptr;
    }
    state.registrations.fill({});
}
void Driver::register_frame(const Frame& frame) {
    auto& state = slave_;
    const std::scoped_lock kGuard{state.lock};
    state.registrations.at(frame.id) = frame;
}
std::optional<Frame> Driver::dequeue() {
    Frame frame;
    if (xQueueReceive(slave_.frames, &frame, 0) == pdTRUE) {
        return frame;
    }
    return std::nullopt;
}
}
