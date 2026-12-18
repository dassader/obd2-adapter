#ifndef OBD2_LIN_RUNTIME_SCHEDULE_HPP
#define OBD2_LIN_RUNTIME_SCHEDULE_HPP
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lin_runtime/runtime.hpp"

#include <atomic>
#include <mutex>
namespace obd2::lin {
struct Slot {
    Poll poll{};
    PollStats stats{};
    std::int64_t due{};
};
constexpr std::size_t kDepth = 32;
struct Results {
    std::array<PollResult, kDepth> entries{};
    std::size_t head{};
    std::size_t count{};
    std::uint64_t lost{};
    bool overflow{};
    bool promised{};
    std::mutex lock;
};
struct Scheduler {
    Bus* driver{};
    Connection connection;
    Results results{};
    std::array<Slot, kResponse + 1U> slots{};
    std::mutex lock;
    StaticSemaphore_t wake_storage{};
    StaticSemaphore_t done_storage{};
    SemaphoreHandle_t wake = xSemaphoreCreateBinaryStatic(&wake_storage);
    SemaphoreHandle_t done = xSemaphoreCreateBinaryStatic(&done_storage);
    esp_timer_handle_t alarm{};
    std::atomic<bool> running;
};

void record_poll(Results& state, const PollResult& result);
void clear_poll_results(Results& state);
}
#endif
