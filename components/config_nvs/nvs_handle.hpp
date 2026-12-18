#ifndef OBD2_CONFIG_NVS_NVS_HANDLE_HPP
#define OBD2_CONFIG_NVS_NVS_HANDLE_HPP
#include "config_core/read_state.hpp"
#include "esp_err.h"
#include "nvs.h"
namespace obd2::config::detail {

[[nodiscard]] inline ReadState record_state(nvs_handle_t handle, const char* key,
                                            nvs_type_t expected) {
    nvs_type_t actual{};
    const auto kFound = nvs_find_key(handle, key, &actual);
    if (kFound == ESP_ERR_NVS_NOT_FOUND) {
        return ReadState::kUnset;
    }
    return kFound == ESP_OK && actual == expected ? ReadState::kPresent : ReadState::kUnavailable;
}

[[nodiscard]] esp_err_t open_settings(nvs_open_mode_t mode, nvs_handle_t* handle);

class Handle final {
  public:
    explicit Handle(nvs_open_mode_t mode) : error_(open_settings(mode, &handle_)) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&&) = delete;
    Handle& operator=(Handle&&) = delete;
    ~Handle() {
        if (error_ == ESP_OK) {
            nvs_close(handle_);
        }
    }
    [[nodiscard]] esp_err_t error() const {
        return error_;
    }
    [[nodiscard]] nvs_handle_t get() const {
        return handle_;
    }

  private:
    nvs_handle_t handle_{};
    esp_err_t error_;
};
}
#endif
