#include "leds.hpp"

#include "bus_manager/can_session.hpp"
#include "bus_manager/manager.hpp"
#include "can_core/bus.hpp"
#include "driver/ledc.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h" // IWYU pragma: keep
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "hal/ledc_types.h"
#include "host_link/wireless.hpp"
#include "led_pattern.hpp"
#include "profile.hpp"
#include "soc/clk_tree_defs.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace obd2::board {
namespace {
struct Outputs {
    const bus::Manager* manager{};
    std::size_t count{};
};
constexpr auto kMode = LEDC_LOW_SPEED_MODE;
constexpr auto kTimer = LEDC_TIMER_0;
constexpr std::uint32_t kFrequency = 5000;
constexpr std::uint32_t kPeriodMs = 25;
constexpr std::uint32_t kUsPerMs = 1000;

std::atomic<std::size_t>& active_channels() {
    static std::atomic<std::size_t> count{};
    return count;
}
TrafficSample traffic(const bus::Manager& manager, std::uint32_t ms) {
    TrafficSample total{.ms = ms, .frames = 0};
    for (const auto& port : manager.can_ports()) {
        if (const auto kCounters = port.driver->counters()) {
            total.frames += kCounters->received + kCounters->transmitted;
            total.errors += kCounters->bit_errors + kCounters->ack_errors + kCounters->bus_off;
        }
    }
    return total;
}
void update(Levels& last, const Levels& next, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        // This task owns the channels and generates fades in software.
        const auto kChannel = static_cast<ledc_channel_t>(i);
        if (last.at(i) != next.at(i) && ledc_set_duty(kMode, kChannel, next.at(i)) == ESP_OK &&
            ledc_update_duty(kMode, kChannel) == ESP_OK) {
            last.at(i) = next.at(i);
        }
    }
}
void run(void* context) {
    const auto& outputs = *static_cast<Outputs*>(context);
    Activity activity;
    Animation animation;
    Levels last{};
    active_channels().store(outputs.count);
    const auto kStart = esp_timer_get_time();
    for (;;) {
        const auto kElapsed = (esp_timer_get_time() - kStart) / kUsPerMs;
        const auto kNow = static_cast<std::uint32_t>(kElapsed);
        const Indicators kIndicators{.online = kElapsed >= std::int64_t{kSearchMs} && link::ready(),
                                     .access_point = link::mode() == link::Mode::kAccessPoint,
                                     .client = link::client_connected(),
                                     .traffic = activity.sample(traffic(*outputs.manager, kNow)),
                                     .fault = activity.fault()};
        update(last, animation.sample(outputs.count, kIndicators, kNow), outputs.count);
        vTaskDelay(pdMS_TO_TICKS(kPeriodMs));
    }
}
esp_err_t configure(const Profile& profile) {
    ledc_timer_config_t timer{};
    timer.speed_mode = kMode;
    timer.duty_resolution = LEDC_TIMER_10_BIT;
    timer.timer_num = kTimer;
    timer.freq_hz = kFrequency;
    timer.clk_cfg = LEDC_USE_XTAL_CLK;
    if (const auto kError = ledc_timer_config(&timer); kError != ESP_OK) {
        return kError;
    }
    for (std::size_t i = 0; i < profile.led_count; ++i) {
        ledc_channel_config_t channel{};
        channel.gpio_num = profile.leds.at(i);
        channel.speed_mode = kMode;
        channel.channel = static_cast<ledc_channel_t>(i);
        channel.timer_sel = kTimer;
        if (const auto kError = ledc_channel_config(&channel); kError != ESP_OK) {
            return kError;
        }
    }
    return ESP_OK;
}
}
std::optional<std::uint32_t> led_duty(std::size_t index) {
    if (index >= active_channels().load()) {
        return std::nullopt;
    }
    return ledc_get_duty(kMode, static_cast<ledc_channel_t>(index));
}

esp_err_t start_leds(const bus::Manager& manager) {
    const auto kProfile = parse_profile(manager.board().active);
    if (!kProfile || kProfile->led_count == 0) {
        return ESP_OK;
    }
    if (const auto kError = configure(*kProfile); kError != ESP_OK) {
        return kError;
    }
    static Outputs outputs{.manager = &manager, .count = kProfile->led_count};
    constexpr unsigned kStack = 3072;
    constexpr unsigned kPriority = 1;
    return xTaskCreate(run, "indicators", kStack, &outputs, kPriority, nullptr) == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}
}
