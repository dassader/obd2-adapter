#ifndef OBD2_CMD_CORE_MIXED_POLICY_HPP
#define OBD2_CMD_CORE_MIXED_POLICY_HPP
#include <string_view>
namespace obd2::can {
class Bus;
}
namespace obd2::cmd {
struct State;

[[nodiscard]] bool mixed_configuration_conflicts(std::string_view token, const State& state,
                                                 can::Bus& bus);
[[nodiscard]] bool mixed_command_allowed(std::string_view token, const State& state);
}
#endif
