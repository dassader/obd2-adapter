#include "discovery.hpp"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_event_base.h"
#include "esp_log_color.h"
#include "esp_log_format.h"
#include "esp_log_level.h"
#include "esp_log_timestamp.h"
#include "esp_log_write.h"
#include "esp_netif.h"
#include "esp_netif_types.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_wifi_types_generic.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/projdefs.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host_link/wireless.hpp"
#include "lwip/sockets.h"
#include "wifi_state.hpp"

#include <cstdint>
#include <cstring>
#include <span>
namespace obd2::link {
using detail::kLifecycleEvent;
using detail::kSocketTimeoutMs;
using detail::wifi_state;
namespace {
constexpr std::uint32_t kTaskStack = 4096;
constexpr UBaseType_t kTaskPriority = 3;
esp_err_t configure_radio(Mode target, const Credentials& credentials, wifi_config_t& config) {
    if (target == Mode::kStation) {
        std::memcpy(std::span{config.sta.ssid}.data(), credentials.ssid.data(),
                    std::strlen(credentials.ssid.data()));
        std::memcpy(std::span{config.sta.password}.data(), credentials.password.data(),
                    std::strlen(credentials.password.data()));
        config.sta.threshold.authmode = credentials.secured ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    } else if (target == Mode::kAccessPoint) {
        std::memcpy(std::span{config.ap.ssid}.data(), credentials.ssid.data(),
                    std::strlen(credentials.ssid.data()));
        config.ap.ssid_len = static_cast<std::uint8_t>(std::strlen(credentials.ssid.data()));
        config.ap.channel = credentials.channel;
        config.ap.authmode = WIFI_AUTH_OPEN;
        config.ap.max_connection = 1;
    } else {
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}
void log_failure(const char* tag, esp_err_t result, const char* operation) {
    esp_log_write(ESP_LOG_ERROR, tag, LOG_FORMAT(E, "%s: %s"), esp_log_timestamp(), tag, operation,
                  esp_err_to_name(result));
}
void station_disconnected(const void* data) {
    if (data != nullptr) {
        const auto* disconnected = static_cast<const wifi_event_sta_disconnected_t*>(data);
        esp_log_write(ESP_LOG_WARN, "host_wifi", LOG_FORMAT(W, "Station disconnected: reason=%u"),
                      esp_log_timestamp(), "host_wifi",
                      static_cast<unsigned int>(disconnected->reason));
    }
    wifi_state().address = 0;
    ++wifi_state().generation;
    wifi_state().failed = true;
}
void on_wifi_event(std::int32_t event, const void* data) {
    if (event == WIFI_EVENT_STA_START && wifi_state().configured.load()) {
        if (esp_wifi_connect() != ESP_OK) {
            wifi_state().failed = true;
        }
    } else if (event == WIFI_EVENT_STA_DISCONNECTED && wifi_state().configured.load()) {
        station_disconnected(data);
    } else if (event == WIFI_EVENT_AP_STADISCONNECTED) {
        ++wifi_state().generation;
        wifi_state().client_lost = true;
    }
}
void on_event([[maybe_unused]] void* argument, esp_event_base_t base, std::int32_t event,
              void* data) {
    if (base == kLifecycleEvent) {
        xSemaphoreGive(wifi_state().barrier);
        return;
    }
    if (!wifi_state().enabled.load()) {
        return;
    }
    if (base == WIFI_EVENT) {
        on_wifi_event(event, data);
    } else if (base == IP_EVENT && event == IP_EVENT_STA_GOT_IP && wifi_state().configured.load() &&
               data != nullptr) {
        wifi_state().address = static_cast<ip_event_got_ip_t*>(data)->ip_info.ip.addr;
    }
}

esp_err_t initialize_interfaces() {
    if (const auto kResult = esp_netif_init(); kResult != ESP_OK) {
        log_failure("bench_wifi", kResult, "netif");
        return kResult;
    }
    if (const auto kResult = esp_event_loop_create_default(); kResult != ESP_OK) {
        log_failure("bench_wifi", kResult, "event loop");
        return kResult;
    }
    wifi_state().ap_netif = esp_netif_create_default_wifi_ap();
    if (esp_netif_create_default_wifi_sta() == nullptr || wifi_state().ap_netif == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
esp_err_t initialize_network() {
    if (const auto kResult = initialize_interfaces(); kResult != ESP_OK) {
        return kResult;
    }
    if (const auto kResult = esp_event_handler_register(kLifecycleEvent, 0, on_event, nullptr);
        kResult != ESP_OK) {
        log_failure("host_wifi", kResult, "lifecycle handler");
        return kResult;
    }
    if (const auto kResult =
            esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr);
        kResult != ESP_OK) {
        log_failure("bench_wifi", kResult, "wifi handler");
        return kResult;
    }
    if (const auto kResult =
            esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr);
        kResult != ESP_OK) {
        log_failure("bench_wifi", kResult, "ip handler");
        return kResult;
    }
    return ESP_OK;
}

esp_err_t apply_radio(Mode target, const Credentials& credentials) {
    if (const auto kResult = detail::initialize_radio(); kResult != ESP_OK) {
        return kResult;
    }
    wifi_config_t config{};
    const bool kStation = target == Mode::kStation;
    if (const auto kResult = configure_radio(target, credentials, config); kResult != ESP_OK) {
        return kResult;
    }
    const auto kMode = kStation ? WIFI_MODE_STA : WIFI_MODE_AP;
    if (const auto kResult = esp_wifi_set_mode(kMode); kResult != ESP_OK) {
        log_failure("host_wifi", kResult, "mode");
        return kResult;
    }
    if (const auto kResult = esp_wifi_set_config(kStation ? WIFI_IF_STA : WIFI_IF_AP, &config);
        kResult != ESP_OK) {
        log_failure("host_wifi", kResult, "config");
        return kResult;
    }
    return ESP_OK;
}

}
esp_err_t start_tcp_stream(ReceiveBytes handler) {
    if (handler == nullptr || wifi_state().handler != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    wifi_state().socket_lock = xSemaphoreCreateMutex();
    wifi_state().barrier = xSemaphoreCreateBinary();
    if (wifi_state().socket_lock == nullptr || wifi_state().barrier == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    wifi_state().handler = handler;
    wifi_state().address = 0;
    if (const auto kResult = initialize_network(); kResult != ESP_OK) {
        return kResult;
    }
    if (xTaskCreate(detail::server_task, "cmd_tcp", kTaskStack, nullptr, kTaskPriority, nullptr) !=
        pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t start_wifi(Mode target, const Credentials& credentials) {
    if (wifi_state().enabled.load() || !valid_credentials(credentials)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (const auto kResult = apply_radio(target, credentials); kResult != ESP_OK) {
        return kResult;
    }
    const bool kStation = target == Mode::kStation;
    wifi_state().failed = false;
    wifi_state().configured = kStation;
    wifi_state().address = 0;
    wifi_state().enabled = true;
    const auto kResult = esp_wifi_start();
    if (kResult != ESP_OK) {
        wifi_state().enabled = false;
        return kResult;
    }
    if (!kStation) {
        esp_netif_ip_info_t address{};
        if (esp_netif_get_ip_info(wifi_state().ap_netif, &address) == ESP_OK) {
            wifi_state().address = address.ip.addr;
        }
    }
    return ESP_OK;
}

esp_err_t stop_wifi() {
    stop_discovery();
    wifi_state().enabled = false;
    ++wifi_state().generation;
    wifi_state().configured = false;
    wifi_state().address = 0;
    ++wifi_state().session;
    if (xSemaphoreTake(wifi_state().socket_lock, pdMS_TO_TICKS(kSocketTimeoutMs)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    for (const int kSocket : {wifi_state().client.load(), wifi_state().listener.load()}) {
        if (kSocket >= 0) {
            static_cast<void>(shutdown(kSocket, SHUT_RDWR));
        }
    }
    xSemaphoreGive(wifi_state().socket_lock);
    if (!wifi_state().initialized) {
        return ESP_OK;
    }
    const auto kResult = esp_wifi_stop();
    if (kResult != ESP_OK && kResult != ESP_ERR_WIFI_NOT_STARTED) {
        return kResult;
    }
    if (esp_event_post(kLifecycleEvent, 0, nullptr, 0, pdMS_TO_TICKS(kSocketTimeoutMs)) != ESP_OK ||
        xSemaphoreTake(wifi_state().barrier, pdMS_TO_TICKS(kSocketTimeoutMs)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    const auto kDeinit = esp_wifi_deinit();
    if (kDeinit == ESP_OK) {
        wifi_state().initialized = false;
    }
    return kDeinit;
}

bool wifi_failed() {
    return wifi_state().failed.load();
}

std::uint32_t wifi_ipv4() {
    return wifi_state().address.load();
}

}
