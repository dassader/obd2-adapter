#ifndef OBD2_TP_REPLY_HPP
#define OBD2_TP_REPLY_HPP

#include "cmd_core/output.hpp"
#include "cmd_core/state.hpp"

#include <string_view>

namespace obd2 {
struct TpExchange {
    std::string_view command;
    std::string_view response;
};
[[nodiscard]] bool emit_tp_reply(const TpExchange& exchange, const cmd::State& state,
                                 cmd::Output& output);
}
#endif
