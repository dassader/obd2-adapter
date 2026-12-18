#include "cmd_core/periodic.hpp"
#include "command_service/command_service.hpp"
#include "config_nvs/initialize.hpp"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "hal/gpio_types.h"
#include "hardware.hpp"
#include "host_link/wireless.hpp"
#include "leds.hpp"
#include "ota_update/update.hpp"
#include "soc/gpio_num.h"

#include <cstdint>

namespace {

void enable_transceivers() {
    constexpr auto kCarCanNstb = GPIO_NUM_0;
    constexpr auto kBusEnable = GPIO_NUM_2;
    constexpr unsigned kModeSettleUs = 50;
    constexpr gpio_config_t kControls{
        .pin_bit_mask = (std::uint64_t{1} << kCarCanNstb) | (std::uint64_t{1} << kBusEnable),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_set_level(kBusEnable, 0));
    ESP_ERROR_CHECK(gpio_set_level(kCarCanNstb, 1));
    ESP_ERROR_CHECK(gpio_config(&kControls));
    esp_rom_delay_us(kModeSettleUs);
    ESP_ERROR_CHECK(gpio_set_level(kBusEnable, 1));
    esp_rom_delay_us(kModeSettleUs);
}

void configure_board() {
    ESP_ERROR_CHECK(gpio_set_level(GPIO_NUM_3, 0));
    constexpr int kAntennaSelect = 1;
    ESP_ERROR_CHECK(gpio_set_level(GPIO_NUM_14, kAntennaSelect));
    ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_3, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_14, GPIO_MODE_OUTPUT));
}
bool wait_for_network() {
    constexpr unsigned int kStartupAttempts = 2500;
    constexpr unsigned int kStartupPollMs = 10;
    for (unsigned int attempt = 0; attempt < kStartupAttempts; ++attempt) {
        if (obd2::link::ready()) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(kStartupPollMs));
    }
    return false;
}

}

extern "C" void app_main();

extern "C" void app_main() {
    ESP_ERROR_CHECK(obd2::config::initialize_nvs());
    auto* manager = obd2::board::initialize_hardware();
    ESP_ERROR_CHECK(manager == nullptr ? ESP_FAIL : ESP_OK);
    enable_transceivers();
    configure_board();
    ESP_ERROR_CHECK(obd2::start_command_service(*manager, &obd2::cmd::kDefaultPeriodicPolicy));
    ESP_ERROR_CHECK_WITHOUT_ABORT(obd2::board::start_leds(*manager));
    if (!wait_for_network()) {
        esp_restart();
    }
    ESP_ERROR_CHECK(obd2::ota::confirm_boot());
}
