#pragma once
#include "esp_err.h"

#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using nvs_handle_t = int;
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
enum nvs_type_t { NVS_TYPE_BLOB, NVS_TYPE_U8, NVS_TYPE_ANY };
inline constexpr auto NVS_DEFAULT_PART_NAME = "nvs";
inline constexpr auto NVS_NS_NAME_MAX_SIZE = 16;
struct nvs_entry_info_t {
    char namespace_name[NVS_NS_NAME_MAX_SIZE];
    char key[16];
};
using nvs_iterator_t = const nvs_entry_info_t*;
namespace fake_nvs {
inline std::string saved, staged;
inline std::map<std::string, std::string> blobs;
inline std::string blob_key, blob_data;
inline std::vector<nvs_entry_info_t> records;
inline std::string opened;
inline unsigned writes{};
inline bool fail_commit{};
}
inline int nvs_entry_find(const char*, const char*, nvs_type_t, nvs_iterator_t* it) {
    if (fake_nvs::records.empty()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    *it = fake_nvs::records.data();
    return ESP_OK;
}
inline int nvs_entry_info(nvs_iterator_t it, nvs_entry_info_t* info) {
    *info = *it;
    return ESP_OK;
}
inline int nvs_entry_next(nvs_iterator_t* it) {
    if (*it == &fake_nvs::records.back()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    ++(*it);
    return ESP_OK;
}
inline void nvs_release_iterator(nvs_iterator_t) {}
inline int nvs_open(const char* name, int, nvs_handle_t* handle) {
    fake_nvs::opened = name;
    *handle = 1;
    return 0;
}
inline int nvs_set_str(nvs_handle_t, const char*, const char* value) {
    fake_nvs::staged = value;
    ++fake_nvs::writes;
    return 0;
}
inline int nvs_commit(nvs_handle_t) {
    if (fake_nvs::fail_commit) {
        return -1;
    }
    if (!fake_nvs::blob_key.empty()) {
        fake_nvs::blobs[fake_nvs::blob_key] = fake_nvs::blob_data;
    } else {
        fake_nvs::saved = fake_nvs::staged;
    }
    return 0;
}
inline int nvs_get_str(nvs_handle_t, const char*, char* data, std::size_t* size) {
    const auto& saved = fake_nvs::saved;
    if (saved.empty()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (*size <= saved.size()) {
        return -1;
    }
    *size = saved.size() + 1;
    std::memcpy(data, saved.c_str(), *size);
    return 0;
}
inline void nvs_close(nvs_handle_t) {
    fake_nvs::blob_key.clear();
}
inline int nvs_find_key(nvs_handle_t, const char* key, nvs_type_t* type) {
    if (!fake_nvs::blobs.contains(key)) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    *type = NVS_TYPE_BLOB;
    return ESP_OK;
}
inline int nvs_set_blob(nvs_handle_t, const char* key, const void* data, std::size_t size) {
    fake_nvs::blob_key = key;
    fake_nvs::blob_data.assign(static_cast<const char*>(data), size);
    return ESP_OK;
}
inline int nvs_get_blob(nvs_handle_t, const char* key, void* data, std::size_t* size) {
    const auto& value = fake_nvs::blobs.at(key);
    if (*size < value.size()) {
        return -1;
    }
    *size = value.size();
    std::memcpy(data, value.data(), *size);
    return ESP_OK;
}
inline int nvs_get_u8(nvs_handle_t, const char*, std::uint8_t*) {
    return ESP_ERR_NVS_NOT_FOUND;
}
inline int nvs_set_u8(nvs_handle_t, const char*, std::uint8_t) {
    return -1;
}
