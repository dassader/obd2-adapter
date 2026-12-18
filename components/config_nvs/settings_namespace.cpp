#include "esp_err.h"
#include "nvs.h"
#include "nvs_handle.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <string_view>

namespace obd2::config::detail {
namespace {
constexpr auto* kDefault = "obd2_commands";
struct Settings {
    std::array<char, NVS_NS_NAME_MAX_SIZE> name{};
    esp_err_t error{ESP_OK};
};

// Older images used a three-letter namespace suffix. Keep using the
// existing records in place so an OTA rollback can still read them.
bool previous_settings(std::string_view name, std::string_view key) {
    constexpr std::string_view kPrefix = "obd2_";
    constexpr std::size_t kSuffixLength = 3;
    constexpr std::array<std::string_view, 7> kKeys{"ati_id",      "sti_id",     "manufacturer",
                                                    "description", "identifier", "user_byte",
                                                    "proto_record"};
    return name.starts_with(kPrefix) && name.size() == kPrefix.size() + kSuffixLength &&
           std::ranges::find(kKeys, key) != kKeys.end();
}
// Stop early only when the current namespace is present. Otherwise
// require a single unambiguous match for the older layout.
bool select_record(Settings& result, const nvs_entry_info_t& info) {
    const std::string_view kName{std::data(info.namespace_name)};
    if (kName == kDefault) {
        result = {};
        return true;
    }
    if (!previous_settings(kName, std::data(info.key))) {
        return false;
    }
    if (result.name.front() != '\0' && kName != result.name.data()) {
        result.error = ESP_ERR_INVALID_STATE;
    }
    std::ranges::copy(kName, result.name.begin());
    return false;
}
Settings find_settings() {
    Settings result;
    nvs_iterator_t it{};
    auto status = nvs_entry_find(NVS_DEFAULT_PART_NAME, nullptr, NVS_TYPE_ANY, &it);
    while (status == ESP_OK) {
        nvs_entry_info_t info{};
        status = nvs_entry_info(it, &info);
        if (status != ESP_OK) {
            break;
        }
        if (select_record(result, info)) {
            break;
        }
        status = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    if (status != ESP_OK && status != ESP_ERR_NVS_NOT_FOUND) {
        result.error = status;
    }
    return result;
}
}
esp_err_t open_settings(nvs_open_mode_t mode, nvs_handle_t* handle) {
    static const auto kSettings = find_settings();
    if (kSettings.error != ESP_OK) {
        return kSettings.error;
    }
    const auto* const kName = kSettings.name.front() == '\0' ? kDefault : kSettings.name.data();
    return nvs_open(kName, mode, handle);
}
}
