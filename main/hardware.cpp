#include "hardware.hpp"

#include "bus_manager/can_session.hpp"
#include "bus_manager/manager.hpp"
#include "can_twai/twai_bus.hpp"
#include "esp_err.h"
#include "leds.hpp"
#include "lin_rmt/port.hpp"
#include "nvs.h"
#include "profile.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace obd2::board {
namespace {
constexpr auto* kNamespace = "obd2_board";
constexpr auto* kKey = "ports_v1";
using Storage = std::array<char, kMaxProfile + 1>;

bool save(std::string_view text) {
    if (!parse_profile(text)) {
        return false;
    }
    nvs_handle_t handle{};
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    Storage encoded{};
    std::ranges::copy(text, encoded.begin());
    const bool kSaved =
        nvs_set_str(handle, kKey, encoded.data()) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return kSaved;
}
std::string_view load(Storage& encoded) {
    nvs_handle_t handle{};
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return kDefaults;
    }
    auto length = encoded.size();
    const auto kResult = nvs_get_str(handle, kKey, encoded.data(), &length);
    nvs_close(handle);
    if (kResult != ESP_OK || length == 0) {
        return kDefaults;
    }
    const std::string_view kText{encoded.data(), length - 1};
    return parse_profile(kText) ? kText : kDefaults;
}
std::string_view saved() {
    static Storage encoded{};
    return load(encoded);
}
}
bus::Manager* initialize_hardware() {
    static std::array<bus::CanPort, kTwaiCount> can_ports{};
    static std::array<bus::LinPort, kRmtCount> lin_ports{};
    static Storage active{};
    const auto kText = load(active);
    const auto kProfile = parse_profile(kText);
    if (!kProfile) {
        return nullptr;
    }
    for (std::size_t i = 0; i < kProfile->can_count; ++i) {
        const auto kPinsForPort = kProfile->can.at(i);
        auto& port = can_ports.at(i);
        port.name = kTwai;
        port.driver = can::twai_bus(i, kPinsForPort.tx, kPinsForPort.rx);
        if (port.driver == nullptr) {
            return nullptr;
        }
    }
    for (std::size_t i = 0; i < kProfile->lin_count; ++i) {
        const auto kPinsForPort = kProfile->lin.at(i);
        auto* driver = lin::rmt_bus(i, kPinsForPort.tx, kPinsForPort.rx);
        if (driver == nullptr) {
            return nullptr;
        }
        auto& port = lin_ports.at(i);
        port.name = kRmt;
        port.runtime.attach(*driver);
    }
    static bus::Manager manager{std::span{can_ports}.first(kProfile->can_count),
                                std::span{lin_ports}.first(kProfile->lin_count),
                                {.active = kText,
                                 .defaults = kDefaults,
                                 .pins = kPins,
                                 .drivers = "CAN,TWAI,2;LIN,RMT,2;LED,PWM,3",
                                 .saved = saved,
                                 .save = save,
                                 .led_duty = led_duty}};
    return &manager;
}
}
