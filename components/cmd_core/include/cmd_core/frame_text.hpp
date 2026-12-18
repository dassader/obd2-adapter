#ifndef OBD2_CMD_CORE_FRAME_TEXT_HPP
#define OBD2_CMD_CORE_FRAME_TEXT_HPP
#include "can_core/bus.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
struct Presentation {
    bool spaces{true};
    bool headers{false};
    bool dlc{false};
};
enum class HexWidth : std::uint8_t { kNibble = 1, kByte = 2, kCan11 = 3 };
class FrameText {
  public:
    void character(char byte) {
        bytes_.at(length_++) = byte;
    }
    void hex(std::uint32_t value, HexWidth width);
    void append(std::string_view text) {
        for (const char kByte : text) {
            character(kByte);
        }
    }
    [[nodiscard]] std::string_view view() const {
        return {bytes_.data(), length_};
    }

  private:
    static constexpr std::size_t kCapacity = 52;
    std::array<char, kCapacity> bytes_{};
    std::size_t length_{};
};
[[nodiscard]] std::optional<FrameText> frame_text(const can::Frame& frame,
                                                  const Presentation& presentation);

[[nodiscard]] std::optional<FrameText>
frame_text(const can::Frame& frame, const Presentation& presentation, std::size_t data_size);
[[nodiscard]] std::optional<FrameText>
assembled_prefix(const can::Frame& frame, const Presentation& presentation,
                 std::size_t payload_size, std::optional<std::uint8_t> address = std::nullopt);
}
#endif
