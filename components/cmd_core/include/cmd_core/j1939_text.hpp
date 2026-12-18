#ifndef OBD2_CMD_CORE_J1939_TEXT_HPP
#define OBD2_CMD_CORE_J1939_TEXT_HPP

#include "cmd_core/frame_text.hpp"
#include "cmd_core/j1939_pgn.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace obd2::j1939 {

using FrameText = cmd::FrameText;
using Presentation = cmd::Presentation;

inline constexpr std::size_t kMaximumHeaderTextLength = 11;

struct HeaderText {
    std::array<char, kMaximumHeaderTextLength> bytes{};
    std::size_t length{};
};

[[nodiscard]] std::string_view header_view(const HeaderText& text) noexcept;

[[nodiscard]] HeaderText header_text(const CanIdFields& id, bool formatted, bool spaces);

[[nodiscard]] FrameText assembled_prefix(const CanIdFields& id, bool formatted,
                                         const Presentation& presentation);

[[nodiscard]] std::optional<FrameText> frame_text(const can::Frame& frame, bool formatted,
                                                  const Presentation& presentation);
}

#endif
