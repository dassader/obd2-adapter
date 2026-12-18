#ifndef OBD2_OTA_UPDATE_HPP
#define OBD2_OTA_UPDATE_HPP

#include "esp_err.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace obd2::ota {
inline constexpr std::size_t kDigestBytes = 32;
inline constexpr std::size_t kBlockBytes = 4096;
using Digest = std::array<std::uint8_t, kDigestBytes>;
enum class Phase : std::uint8_t { kIdle, kReceiving, kCommitted };

class Update {
  public:
    Update() = default;
    Update(const Update&) = delete;
    Update& operator=(const Update&) = delete;
    Update(Update&&) = delete;
    Update& operator=(Update&&) = delete;
    ~Update();
    [[nodiscard]] bool begin(std::size_t size, const Digest& digest);
    [[nodiscard]] bool accepts(std::size_t offset, std::size_t length) const;
    [[nodiscard]] bool write(std::size_t offset, std::span<const std::uint8_t> bytes);
    [[nodiscard]] bool commit();
    [[nodiscard]] bool abort();
    [[nodiscard]] Phase phase() const {
        return phase_;
    }
    [[nodiscard]] std::size_t offset() const {
        return offset_;
    }
    [[nodiscard]] std::size_t size() const {
        return size_;
    }

  private:
    esp_ota_handle_t handle_{};
    const esp_partition_t* partition_{nullptr};
    Digest digest_{};
    std::size_t size_{};
    std::size_t offset_{};
    Phase phase_{Phase::kIdle};
};

[[nodiscard]] bool verify(const esp_partition_t& partition, std::size_t size, const Digest& digest);
[[nodiscard]] esp_err_t confirm_boot();
}
#endif
