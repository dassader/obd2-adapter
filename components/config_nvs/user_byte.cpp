#include "config_core/read_state.hpp"
#include "config_core/user_byte_store.hpp"
#include "config_nvs/nvs_store.hpp"
#include "esp_err.h"
#include "nvs.h"
#include "nvs_handle.hpp"

#include <cstdint>
namespace obd2::config {
namespace {
constexpr auto* kUserByteKey = "user_byte";
UserByteRead read_byte(nvs_handle_t handle) {
    const auto kState = detail::record_state(handle, kUserByteKey, NVS_TYPE_U8);
    if (kState != ReadState::kPresent) {
        return {.state = kState};
    }
    std::uint8_t value{};
    const auto kError = nvs_get_u8(handle, kUserByteKey, &value);
    return kError == ESP_OK ? UserByteRead{.state = ReadState::kPresent, .value = value}
                            : UserByteRead{};
}
}
UserByteRead NvsStore::read_user_byte() {
    const detail::Handle kHandle{NVS_READONLY};
    if (kHandle.error() == ESP_ERR_NVS_NOT_FOUND) {
        return {.state = ReadState::kUnset};
    }
    return kHandle.error() == ESP_OK ? read_byte(kHandle.get()) : UserByteRead{};
}
WriteResult NvsStore::store_user_byte(std::uint8_t value) {
    const detail::Handle kHandle{NVS_READWRITE};
    if (kHandle.error() != ESP_OK || nvs_set_u8(kHandle.get(), kUserByteKey, value) != ESP_OK ||
        nvs_commit(kHandle.get()) != ESP_OK) {
        return WriteResult::kUnavailable;
    }
    const auto kReadBack = read_byte(kHandle.get());
    return kReadBack.state == ReadState::kPresent && kReadBack.value == value
               ? WriteResult::kStored
               : WriteResult::kUnavailable;
}
}
