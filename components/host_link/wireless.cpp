#include "host_link/wireless.hpp"

#include "discovery.hpp"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host_link/wifi_scan.hpp"
#include "remote.hpp"
#include "wifi_state.hpp"

#include <atomic>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>

namespace obd2::link {
namespace {
constexpr std::uint32_t kPollMs = 50;
constexpr std::uint32_t kReplyDrainMs = 200;
constexpr std::uint64_t kJoinTimeoutUs = 15000000;
struct Controller {
    std::atomic<Mode> active{Mode::kSwitching};
    std::atomic<bool> pending{false};
    std::atomic<bool> committed{false};
    Mode target{Mode::kSwitching};
    Mode previous{Mode::kSwitching};
    Credentials credentials{};
    Credentials active_credentials{};
    ReceiveBytes handler{nullptr};
    TaskHandle_t task{nullptr};
    SemaphoreHandle_t lock{nullptr};
    std::uint64_t join_started{};
    bool joined{false};
};
Controller& controller() {
    static Controller value;
    return value;
}
bool receive(std::span<const char> bytes) {
    return controller().active.load() != Mode::kSwitching && controller().handler(bytes);
}
std::uint64_t now() {
    return static_cast<std::uint64_t>(esp_timer_get_time());
}
bool stage(Mode target, const Credentials& credentials) {
    auto& value = controller();
    if (value.lock == nullptr || xSemaphoreTake(value.lock, pdMS_TO_TICKS(kPollMs)) != pdTRUE) {
        return false;
    }
    const bool kAvailable = !value.pending.load() && value.active.load() != Mode::kSwitching;
    if (kAvailable) {
        value.target = target;
        value.previous = value.active.load();
        value.credentials = credentials;
        value.pending = true;
    }
    xSemaphoreGive(value.lock);
    return kAvailable;
}
esp_err_t activate(Mode target, const Credentials& credentials) {
    auto& value = controller();
    const auto kResult = start_wifi(target, credentials);
    if (kResult == ESP_OK) {
        value.active_credentials = credentials;
        value.join_started = now();
        value.joined = false;
        value.active = target;
    }
    return kResult;
}
esp_err_t fallback() {
    Credentials ap;
    if (!access_point(ap)) {
        return ESP_ERR_INVALID_STATE;
    }
    return activate(Mode::kAccessPoint, ap);
}
esp_err_t connect(Mode target, const Credentials& credentials) {
    const auto kResult = activate(target, credentials);
    if (kResult == ESP_OK || target != Mode::kStation) {
        return kResult;
    }
    const auto kStopped = stop_wifi();
    return kStopped == ESP_OK ? fallback() : kStopped;
}
void transition(Mode target, const Credentials& credentials) {
    auto& value = controller();
    if (xSemaphoreTake(value.lock, portMAX_DELAY) != pdTRUE || stop_wifi() != ESP_OK) {
        esp_restart();
    }
    const auto kResult = target == Mode::kSwitching ? fallback() : connect(target, credentials);
    if (kResult != ESP_OK) {
        esp_restart();
    }
    xSemaphoreGive(value.lock);
}
void check_station() {
    auto& value = controller();
    if (value.active.load() != Mode::kStation) {
        return;
    }
    if (wifi_ipv4() != 0 && !value.joined) {
        value.joined = true;
        static_cast<void>(store_credentials(false, value.active_credentials));
    }
    const bool kTimedOut = !value.joined && now() - value.join_started >= kJoinTimeoutUs;
    if (!wifi_failed() && !kTimedOut) {
        return;
    }
    if (xSemaphoreTake(value.lock, pdMS_TO_TICKS(kPollMs)) != pdTRUE) {
        return;
    }
    const bool kFallback = !value.pending.load() && value.active.load() == Mode::kStation;
    if (kFallback) {
        value.active = Mode::kSwitching;
    }
    xSemaphoreGive(value.lock);
    if (kFallback) {
        transition(Mode::kSwitching, {});
    }
}
void complete_transition(Controller& value) {
    vTaskDelay(pdMS_TO_TICKS(kReplyDrainMs));
    transition(value.target, value.credentials);
    if (xSemaphoreTake(value.lock, portMAX_DELAY) == pdTRUE) {
        value.committed = false;
        value.pending = false;
        xSemaphoreGive(value.lock);
    }
}
void worker([[maybe_unused]] void* argument) {
    auto& value = controller();
    static_cast<void>(ulTaskNotifyTake(pdTRUE, portMAX_DELAY));
    Credentials saved;
    const auto kStarted =
        load_credentials(false, saved) ? connect(Mode::kStation, saved) : fallback();
    if (kStarted != ESP_OK) {
        esp_restart();
    }
    for (;;) {
        static_cast<void>(ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kPollMs)));
        if (value.committed.load()) {
            complete_transition(value);
        }
        check_station();
        detail::disconnect_stale_client();
        refresh_discovery();
        detail::refresh_remote();
    }
}
}
esp_err_t start(ReceiveBytes handler) {
    auto& value = controller();
    if (handler == nullptr || value.handler != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    value.lock = xSemaphoreCreateMutex();
    if (value.lock == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    value.handler = handler;
    const auto kWifi = start_tcp_stream(receive);
    if (kWifi != ESP_OK) {
        return kWifi;
    }
    if (const auto kServer = detail::start_web_server(); kServer != ESP_OK) {
        return kServer;
    }
    constexpr std::uint32_t kStackBytes = 6144;
    constexpr UBaseType_t kPriority = 3;
    if (xTaskCreate(worker, "host_link", kStackBytes, nullptr, kPriority, &value.task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    xTaskNotifyGive(value.task);
    return ESP_OK;
}
Mode mode() {
    return controller().active.load();
}
bool ready() {
    return mode() != Mode::kSwitching && wifi_ipv4() != 0 && !wifi_failed() &&
           detail::wifi_state().listener.load() >= 0;
}
std::uint32_t session() {
    return mode() == Mode::kSwitching ? std::numeric_limits<std::uint32_t>::max() : tcp_session();
}
esp_err_t write(std::string_view text, std::uint32_t epoch) {
    auto& value = controller();
    constexpr std::uint32_t kIoTimeoutMs = 2500;
    if (xSemaphoreTake(value.lock, pdMS_TO_TICKS(kIoTimeoutMs)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    const auto kMode = mode();
    auto result = ESP_ERR_INVALID_STATE;
    if (epoch == session() && kMode != Mode::kSwitching) {
        result = write_tcp(text, epoch);
    }
    xSemaphoreGive(value.lock);
    if (result != ESP_OK) {
        cancel();
    } else if (text.ends_with('>')) {
        commit();
    }
    return result;
}

esp_err_t scan_wifi(WifiScan& result) {
    auto& value = controller();
    if (value.lock == nullptr || xSemaphoreTake(value.lock, pdMS_TO_TICKS(kPollMs)) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }
    const auto kResult =
        ready() && !value.pending.load() ? detail::scan_radio(result) : ESP_ERR_INVALID_STATE;
    xSemaphoreGive(value.lock);
    return kResult;
}
bool prepare(Mode target) {
    Credentials credentials;
    if (target == Mode::kSwitching ||
        !(target == Mode::kStation ? load_credentials(false, credentials)
                                   : access_point(credentials))) {
        return false;
    }
    return stage(target, credentials);
}
bool prepare_station(const Credentials& credentials) {
    return valid_credentials(credentials) && stage(Mode::kStation, credentials);
}
bool configure_ap(const Credentials& credentials) {
    constexpr std::uint8_t kMaximumChannel = 11;
    return !credentials.secured && credentials.channel >= 1 &&
           credentials.channel <= kMaximumChannel && mode() != Mode::kSwitching &&
           store_credentials(true, credentials);
}
void commit() {
    auto& value = controller();
    if (value.lock == nullptr || xSemaphoreTake(value.lock, pdMS_TO_TICKS(kPollMs)) != pdTRUE) {
        return;
    }
    const bool kCommit =
        value.pending.load() && !value.committed.load() && value.active.load() == value.previous;
    if (kCommit) {
        value.active = Mode::kSwitching;
        value.committed = true;
    }
    xSemaphoreGive(value.lock);
    if (kCommit) {
        xTaskNotifyGive(value.task);
    }
}
void cancel() {
    auto& value = controller();
    if (value.lock != nullptr && xSemaphoreTake(value.lock, pdMS_TO_TICKS(kPollMs)) == pdTRUE) {
        if (!value.committed.load()) {
            value.pending = false;
        }
        xSemaphoreGive(value.lock);
    }
}
}
