#include "config_nvs/nvs_store.hpp"

#include "config_core/identity_store.hpp"
#include "config_core/read_state.hpp"
#include "config_core/store.hpp"
#include "esp_err.h"
#include "nvs.h"
#include "nvs_handle.hpp"

namespace obd2::config {
namespace {
constexpr auto* kIdentifierKey = "identifier";
constexpr auto* kAtiKey = "ati_id";
constexpr auto* kDescriptionKey = "description";

const char* identity_key(IdentitySlot slot) noexcept {
    switch (slot) {
    case IdentitySlot::kAti:
        return kAtiKey;
    case IdentitySlot::kSti:
        return "sti_id";
    case IdentitySlot::kManufacturer:
        return "manufacturer";
    case IdentitySlot::kDescription:
    default:
        return kDescriptionKey;
    }
}

IdentityTextRead read_text(nvs_handle_t handle, IdentitySlot slot) {
    const auto kState = detail::record_state(handle, identity_key(slot), NVS_TYPE_BLOB);
    if (kState != ReadState::kPresent) {
        return {.state = kState};
    }
    IdentityText value;
    auto size = value.bytes.size();
    const auto kError = nvs_get_blob(handle, identity_key(slot), value.bytes.data(), &size);
    if (kError != ESP_OK || size > value.bytes.size()) {
        return {};
    }
    value.length = size;
    if (!valid_identity_text(value, identity_text_max(slot))) {
        return {};
    }
    return {.state = ReadState::kPresent, .value = value};
}

IdentifierRead read(nvs_handle_t handle) {
    const auto kState = detail::record_state(handle, kIdentifierKey, NVS_TYPE_BLOB);
    if (kState != ReadState::kPresent) {
        return {.state = kState};
    }
    Identifier value;
    auto size = value.bytes.size();
    const auto kError = nvs_get_blob(handle, kIdentifierKey, value.bytes.data(), &size);
    if (kError != ESP_OK || size != value.bytes.size() || !valid_identifier(value)) {
        return {};
    }
    return {.state = ReadState::kPresent, .value = value};
}
}
IdentifierRead NvsStore::read_identifier() {
    const detail::Handle kHandle{NVS_READONLY};
    if (kHandle.error() == ESP_ERR_NVS_NOT_FOUND) {
        return {.state = ReadState::kUnset};
    }
    return kHandle.error() == ESP_OK ? read(kHandle.get()) : IdentifierRead{};
}
ProgramResult NvsStore::program_identifier(const Identifier& identifier) {
    if (!valid_identifier(identifier)) {
        return ProgramResult::kUnavailable;
    }
    const detail::Handle kHandle{NVS_READWRITE};
    if (kHandle.error() != ESP_OK) {
        return ProgramResult::kUnavailable;
    }
    const auto kExisting = read(kHandle.get());
    if (kExisting.state == ReadState::kPresent) {
        return ProgramResult::kAlreadyProgrammed;
    }
    if (kExisting.state != ReadState::kUnset ||
        nvs_set_blob(kHandle.get(), kIdentifierKey, identifier.bytes.data(),
                     identifier.bytes.size()) != ESP_OK ||
        nvs_commit(kHandle.get()) != ESP_OK) {
        return ProgramResult::kUnavailable;
    }
    const auto kReadBack = read(kHandle.get());
    return kReadBack.state == ReadState::kPresent && kReadBack.value.bytes == identifier.bytes
               ? ProgramResult::kStored
               : ProgramResult::kUnavailable;
}
IdentityTextRead NvsStore::read_identity(IdentitySlot slot) {
    const detail::Handle kHandle{NVS_READONLY};
    if (kHandle.error() == ESP_ERR_NVS_NOT_FOUND) {
        return {.state = ReadState::kUnset};
    }
    return kHandle.error() == ESP_OK ? read_text(kHandle.get(), slot) : IdentityTextRead{};
}
IdentityWriteResult NvsStore::store_identity(IdentitySlot slot, const IdentityText& text) {
    if (!valid_identity_text(text, identity_text_max(slot))) {
        return IdentityWriteResult::kUnavailable;
    }
    const detail::Handle kHandle{NVS_READWRITE};
    if (kHandle.error() != ESP_OK) {
        return IdentityWriteResult::kUnavailable;
    }

    if (nvs_set_blob(kHandle.get(), identity_key(slot), text.bytes.data(), text.length) != ESP_OK ||
        nvs_commit(kHandle.get()) != ESP_OK) {
        return IdentityWriteResult::kUnavailable;
    }
    const auto kReadBack = read_text(kHandle.get(), slot);
    return kReadBack.state == ReadState::kPresent && identity_equal(kReadBack.value, text)
               ? IdentityWriteResult::kStored
               : IdentityWriteResult::kUnavailable;
}
}
