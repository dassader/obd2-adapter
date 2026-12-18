#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "ota_update/update.hpp"
#include "psa/crypto.h"
#include "psa/crypto_struct.h"
#include "psa/crypto_values.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace obd2::ota {
namespace {
bool hash_partition(const esp_partition_t& partition, std::size_t size,
                    psa_hash_operation_t& operation) {
    constexpr std::size_t kReadBytes = 512;
    std::array<std::uint8_t, kReadBytes> buffer{};
    for (std::size_t offset = 0; offset < size;) {
        const auto kLength = std::min(size - offset, buffer.size());
        if (esp_partition_read(&partition, offset, buffer.data(), kLength) != ESP_OK ||
            psa_hash_update(&operation, buffer.data(), kLength) != PSA_SUCCESS) {
            return false;
        }
        offset += kLength;
    }
    return true;
}
}
bool verify(const esp_partition_t& partition, std::size_t size, const Digest& digest) {
    esp_app_desc_t description{};
    if (esp_ota_get_partition_description(&partition, &description) != ESP_OK ||
        !std::ranges::equal(std::span{description.project_name},
                            std::span{esp_app_get_description()->project_name}) ||
        psa_crypto_init() != PSA_SUCCESS) {
        return false;
    }
    psa_hash_operation_t operation = psa_hash_operation_init();
    Digest actual{};
    std::size_t length{};
    const bool kValid =
        psa_hash_setup(&operation, PSA_ALG_SHA_256) == PSA_SUCCESS &&
        hash_partition(partition, size, operation) &&
        psa_hash_finish(&operation, actual.data(), actual.size(), &length) == PSA_SUCCESS &&
        length == actual.size() && actual == digest;
    static_cast<void>(psa_hash_abort(&operation));
    return kValid;
}
}
