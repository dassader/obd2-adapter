#ifndef OBD2_CMD_CORE_EXECUTION_HPP
#define OBD2_CMD_CORE_EXECUTION_HPP

#include "cmd_core/replies.hpp"

namespace obd2::cmd {
struct Execution {
    ReplyKind kind{ReplyKind::kError};
    bool delivered{false};

    bool prompt_written{false};

    bool reset_applied{false};
};
}
#endif
