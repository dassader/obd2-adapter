#ifndef OBD2_LIN_COMMANDS_PARSE_FRAME_HPP
#define OBD2_LIN_COMMANDS_PARSE_FRAME_HPP
#include "lin_core/frame.hpp"
namespace obd2::lin {
[[nodiscard]] std::optional<std::uint8_t> identifier(std::string_view text);
[[nodiscard]] std::optional<Frame> parse_frame(std::string_view text, Role role, bool publish);
}
#endif
