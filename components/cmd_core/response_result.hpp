#ifndef OBD2_CMD_CORE_RESPONSE_RESULT_HPP
#define OBD2_CMD_CORE_RESPONSE_RESULT_HPP
#include "cmd_core/execution.hpp"
#include "isotp_core/receive_sessions.hpp"

#include <cstdint>
#include <optional>
namespace obd2::cmd {
struct ResponseFlow {
    std::optional<isotp::ReceiveFlow> confirmation = std::nullopt;
    std::optional<std::uint8_t> pending_block_size = std::nullopt;
    std::optional<std::uint8_t> deferred_block_size = std::nullopt;
    std::optional<Execution> finished = std::nullopt;
};

struct ResponseResult {
    bool accepted{false};
    bool complete{true};

    bool countable{true};
    std::optional<Execution> finished = std::nullopt;
};
}
#endif
