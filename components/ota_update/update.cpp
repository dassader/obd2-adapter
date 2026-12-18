#include "ota_update/update.hpp"

#include "esp_err.h"
#include "esp_flash_partitions.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace obd2::ota {
Update::~Update() {
    static_cast<void>(abort());
}
bool Update::begin(std::size_t size, const Digest& digest) {
    if (phase_ != Phase::kIdle || size == 0) {
        return false;
    }
    const auto* target = esp_ota_get_next_update_partition(nullptr);
    const auto* running = esp_ota_get_running_partition();
    if (target == nullptr || running == nullptr || target->address == running->address ||
        size > target->size) {
        return false;
    }
    if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle_) != ESP_OK) {
        handle_ = 0;
        return false;
    }
    partition_ = target;
    digest_ = digest;
    size_ = size;
    offset_ = 0;
    phase_ = Phase::kReceiving;
    return true;
}
bool Update::accepts(std::size_t offset, std::size_t length) const {
    return phase_ == Phase::kReceiving && offset == offset_ && length != 0 &&
           length <= kBlockBytes && length <= size_ - offset_;
}
bool Update::write(std::size_t offset, std::span<const std::uint8_t> bytes) {
    if (!accepts(offset, bytes.size())) {
        return false;
    }
    if (esp_ota_write(handle_, bytes.data(), bytes.size()) != ESP_OK) {
        static_cast<void>(abort());
        return false;
    }
    offset_ += bytes.size();
    return true;
}
bool Update::commit() {
    if (phase_ != Phase::kReceiving || offset_ != size_) {
        return false;
    }
    const auto kResult = esp_ota_end(handle_);
    handle_ = 0;
    if (kResult != ESP_OK || !verify(*partition_, size_, digest_) ||
        esp_ota_set_boot_partition(partition_) != ESP_OK) {
        static_cast<void>(abort());
        return false;
    }
    phase_ = Phase::kCommitted;
    return true;
}
bool Update::abort() {
    if (phase_ == Phase::kCommitted) {
        return false;
    }
    if (handle_ != 0) {
        static_cast<void>(esp_ota_abort(handle_));
    }
    handle_ = 0;
    partition_ = nullptr;
    size_ = 0;
    offset_ = 0;
    digest_ = {};
    phase_ = Phase::kIdle;
    return true;
}
esp_err_t confirm_boot() {
    esp_ota_img_states_t state{};
    const auto* running = esp_ota_get_running_partition();
    if (running == nullptr) {
        return ESP_ERR_NOT_FOUND;
    }
    const auto kResult = esp_ota_get_state_partition(running, &state);
    if (kResult == ESP_ERR_NOT_FOUND) {
        return ESP_OK;
    }
    if (kResult != ESP_OK || state != ESP_OTA_IMG_PENDING_VERIFY) {
        return kResult;
    }
    return esp_ota_mark_app_valid_cancel_rollback();
}
}
