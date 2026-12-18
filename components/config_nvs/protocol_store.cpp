#include "config_nvs/protocol_store.hpp"

#include "config_core/protocol_store.hpp"
#include "config_core/read_state.hpp"
#include "esp_err.h"
#include "nvs.h"
#include "nvs_handle.hpp"

#include <cstdint>
namespace obd2::config {
namespace {
constexpr auto* kProtocolKey = "proto_record";
constexpr std::uint16_t kAutomaticBit = 0x0100;
constexpr std::uint16_t kNumberMask = 0x00FF;
constexpr std::uint16_t kRecordMask = 0x01FF;
constexpr std::uint16_t kInvalidMask = static_cast<std::uint16_t>(~kRecordMask);

ProtocolRead read_record(nvs_handle_t handle) {
    const auto kState = detail::record_state(handle, kProtocolKey, NVS_TYPE_U16);
    if (kState != ReadState::kPresent) {
        return {.state = kState};
    }
    std::uint16_t raw{};
    const auto kError = nvs_get_u16(handle, kProtocolKey, &raw);

    if (kError != ESP_OK || (raw & kInvalidMask) != 0) {
        return {};
    }
    return {.state = ReadState::kPresent,
            .value = {.number = static_cast<std::uint8_t>(raw & kNumberMask),
                      .automatic = (raw & kAutomaticBit) != 0}};
}

ProtocolWriteResult write_record(nvs_handle_t handle, const ProtocolRecord& record) {
    const auto kRaw = static_cast<std::uint16_t>(static_cast<std::uint16_t>(record.number) |
                                                 (record.automatic ? kAutomaticBit : 0));
    if (nvs_set_u16(handle, kProtocolKey, kRaw) != ESP_OK || nvs_commit(handle) != ESP_OK) {
        return ProtocolWriteResult::kUnavailable;
    }
    const auto kReadBack = read_record(handle);
    return kReadBack.state == ReadState::kPresent && kReadBack.value.number == record.number &&
                   kReadBack.value.automatic == record.automatic
               ? ProtocolWriteResult::kStored
               : ProtocolWriteResult::kUnavailable;
}

ProtocolWriteResult erase_record(nvs_handle_t handle) {
    const auto kError = nvs_erase_key(handle, kProtocolKey);
    if ((kError != ESP_OK && kError != ESP_ERR_NVS_NOT_FOUND) || nvs_commit(handle) != ESP_OK) {
        return ProtocolWriteResult::kUnavailable;
    }
    return read_record(handle).state == ReadState::kUnset ? ProtocolWriteResult::kStored
                                                          : ProtocolWriteResult::kUnavailable;
}
}

ProtocolRead NvsProtocolStore::read_protocol() {
    const detail::Handle kHandle{NVS_READONLY};
    if (kHandle.error() == ESP_ERR_NVS_NOT_FOUND) {
        return {.state = ReadState::kUnset};
    }
    return kHandle.error() == ESP_OK ? read_record(kHandle.get()) : ProtocolRead{};
}

ProtocolWriteResult NvsProtocolStore::store_protocol(const ProtocolRecord& record) {
    const detail::Handle kHandle{NVS_READWRITE};
    if (kHandle.error() != ESP_OK) {
        return ProtocolWriteResult::kUnavailable;
    }
    return write_record(kHandle.get(), record);
}

ProtocolWriteResult NvsProtocolStore::clear_protocol() {
    const detail::Handle kHandle{NVS_READWRITE};
    if (kHandle.error() != ESP_OK) {
        return ProtocolWriteResult::kUnavailable;
    }
    return erase_record(kHandle.get());
}
}
