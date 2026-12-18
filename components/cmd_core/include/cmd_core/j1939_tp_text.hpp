#ifndef OBD2_CMD_CORE_J1939_TP_TEXT_HPP
#define OBD2_CMD_CORE_J1939_TP_TEXT_HPP

#include "cmd_core/j1939_text.hpp"

#include <cstdint>
#include <optional>

namespace obd2::j1939 {

enum class TpTextKind : std::uint8_t { kRaw, kLength, kData };

[[nodiscard]] bool is_tp_frame(const can::Frame& frame) noexcept;

[[nodiscard]] std::optional<FrameText> tp_text(const can::Frame& frame, TpTextKind kind,
                                               bool formatted, const Presentation& presentation);

}

#endif
