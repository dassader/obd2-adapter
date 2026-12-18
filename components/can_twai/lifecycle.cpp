#include "can_twai/lifecycle.hpp"

#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/timers.h"

#include <cstdint>

namespace obd2::can {
namespace {
constexpr TickType_t kWait = pdMS_TO_TICKS(1000);

struct Barrier {
    StaticSemaphore_t mutex_storage{};
    StaticSemaphore_t done_storage{};
    SemaphoreHandle_t mutex{xSemaphoreCreateMutexStatic(&mutex_storage)};
    SemaphoreHandle_t done{xSemaphoreCreateBinaryStatic(&done_storage)};
    bool poisoned{false};
};

Barrier& barrier() {
    static Barrier instance;
    return instance;
}

void completed(void* argument, [[maybe_unused]] std::uint32_t value) {
    auto* const kSemaphore = static_cast<SemaphoreHandle_t>(argument);
    static_cast<void>(xSemaphoreGive(kSemaphore));
}
}

bool synchronize_twai_deferred_callbacks() {
    auto& state = barrier();
    if (state.mutex == nullptr || state.done == nullptr ||
        xTaskGetCurrentTaskHandle() == xTimerGetTimerDaemonTaskHandle() ||
        xSemaphoreTake(state.mutex, kWait) != pdTRUE) {
        return false;
    }
    bool success = false;
    if (!state.poisoned && xTimerPendFunctionCall(completed, state.done, 0, kWait) == pdPASS) {
        success = xSemaphoreTake(state.done, kWait) == pdTRUE;

        if (!success) {
            state.poisoned = true;
        }
    }
    static_cast<void>(xSemaphoreGive(state.mutex));
    return success;
}
}
