#ifndef OBD2_CMD_CORE_FLOW_SETTINGS_HPP
#define OBD2_CMD_CORE_FLOW_SETTINGS_HPP
#include "cmd_core/execution.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/flow_pairs.hpp"
#include "cmd_core/replies.hpp"

#include <optional>
#include <string_view>
namespace obd2::cmd {
[[nodiscard]] std::optional<Execution> apply_flow_setting(std::string_view command,
                                                          FlowControl& control, FlowPairList& pairs,
                                                          Replies& replies);
}
#endif
