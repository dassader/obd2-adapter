#ifndef OBD2_OTA_COMMANDS_HPP
#define OBD2_OTA_COMMANDS_HPP

#include "bus_manager/manager.hpp"
#include "can_core/bus.hpp"
#include "cmd_core/command_extension.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/state.hpp"
#include "ota_update/update.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2 {
class OtaCommands {
  public:
    OtaCommands(const cmd::State& state, const cmd::CommandExtensions& extensions)
        : state_(&state), extensions_(&extensions) {}
    void attach(can::Bus& bus, const bus::Manager& manager) {
        manager_ = &manager;
        bus_ = &bus;
    }
    [[nodiscard]] std::optional<bool> execute(std::string_view command, cmd::Input& input,
                                              cmd::Output& output);
    void detach();
    [[nodiscard]] bool quarantined() const {
        return quarantined_;
    }

  private:
    [[nodiscard]] std::optional<bool> update_control(std::string_view token, cmd::Output& output);
    [[nodiscard]] bool dispatch(std::string_view token, cmd::Input& input, cmd::Output& output);
    [[nodiscard]] bool begin(std::string_view parameters);
    [[nodiscard]] bool write(std::string_view parameters, cmd::Input& input, cmd::Output& output);
    [[nodiscard]] bool receive(std::size_t length, cmd::Input& input);
    [[nodiscard]] bool status(cmd::Output& output) const;
    [[nodiscard]] bool reply(cmd::Output& output, std::string_view text) const;
    [[nodiscard]] bool restart(cmd::Output& output);
    const cmd::State* state_;
    const cmd::CommandExtensions* extensions_;
    const bus::Manager* manager_{};
    can::Bus* bus_{nullptr};
    ota::Update update_;
    std::array<std::uint8_t, ota::kBlockBytes> block_{};
    bool quarantined_{false};
};
}
#endif
