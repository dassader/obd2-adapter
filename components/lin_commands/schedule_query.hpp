#ifndef OBD2_LIN_BUS_SCHEDULE_QUERY_HPP
#define OBD2_LIN_BUS_SCHEDULE_QUERY_HPP
#include "cmd_core/execution.hpp"
#include "lin_runtime/runtime.hpp"

#include <string_view>
namespace obd2::lin {
[[nodiscard]] std::optional<cmd::Execution> schedule_command(Runtime& port, std::string_view token,
                                                             cmd::Replies& replies);
[[nodiscard]] cmd::Execution list_polls(Runtime& port, cmd::Replies& replies);
[[nodiscard]] cmd::Execution read_results(Runtime& port, std::string_view args,
                                          cmd::Replies& replies);
[[nodiscard]] cmd::Execution read_stats(Runtime& port, std::string_view args,
                                        cmd::Replies& replies);
}
#endif
