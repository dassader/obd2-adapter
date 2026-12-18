#ifndef OBD2_LIN_BUS_COMMAND_REPLY_HPP
#define OBD2_LIN_BUS_COMMAND_REPLY_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "lin_core/bus.hpp"
namespace obd2::lin {
[[nodiscard]] cmd::Execution reply(cmd::Replies& replies, std::string_view text);
[[nodiscard]] cmd::Execution data(cmd::Replies& replies, const cmd::FrameText& line);
[[nodiscard]] cmd::Execution payload(cmd::Replies& replies, const Frame& frame, bool with_id);
[[nodiscard]] std::string_view message(Result result);
void decimal(cmd::FrameText& text, std::uint64_t value);
}
#endif
