#ifndef OBD2_CMD_CORE_PROTOCOL_COMMANDS_HPP
#define OBD2_CMD_CORE_PROTOCOL_COMMANDS_HPP
#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "config_core/protocol_store.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd {
class ProtocolCommands {
  public:
    ProtocolCommands(State& state, can::Bus* bus, config::ProtocolStore* store, Replies& replies)
        : state_(&state), bus_(bus), store_(store), replies_(&replies) {}
    [[nodiscard]] std::optional<Execution> apply(std::string_view command);

  private:
    enum class ReadValue : std::uint8_t { kPresetNumber, kActualBitrate };
    enum class AtSelectionKind : std::uint8_t {
        kFixed,
        kAutomatic,
        kAutomaticClear,
        kAutomaticStart
    };
    struct AtSelection {
        AtSelectionKind kind{AtSelectionKind::kFixed};
        std::uint8_t number{};
    };
    struct AtSelectionRequest {
        std::uint8_t number{};
        bool save{false};
    };
    [[nodiscard]] Execution answer(ReplyKind kind, std::string_view text);
    [[nodiscard]] std::optional<Execution> close_attached_bus();
    [[nodiscard]] static std::optional<AtSelection> at_automatic_start(std::string_view text);
    [[nodiscard]] static std::optional<AtSelection> at_selection(std::string_view text);
    [[nodiscard]] std::optional<Execution>
    prepare_fixed_selection(AtSelectionRequest request,
                            const std::optional<ProtocolPreset>& preset);
    [[nodiscard]] Execution select_at_fixed(AtSelectionRequest request);
    [[nodiscard]] Execution select_legacy_j1939(bool save);
    [[nodiscard]] Execution select_user(AtSelectionRequest request);
    [[nodiscard]] Execution select_unsupported(AtSelectionRequest request);
    [[nodiscard]] Execution select_automatic(bool clear);
    [[nodiscard]] Execution select_automatic_start(AtSelectionRequest request);
    [[nodiscard]] std::optional<Execution> apply_fixed_selection(AtSelectionRequest request);
    [[nodiscard]] std::optional<Execution>
    apply_automatic_start_selection(AtSelectionRequest request);
    [[nodiscard]] std::optional<Execution> apply_at_protocol(std::string_view command);
    [[nodiscard]] Execution set_protocol_b(std::string_view argument);
    [[nodiscard]] Execution set_bitrate(std::string_view argument);
    [[nodiscard]] std::optional<Execution> open_selection(bool pending_user);
    [[nodiscard]] Execution open_protocol(bool bypass = false);
    [[nodiscard]] Execution close_protocol();
    [[nodiscard]] Execution set_transmit_timer(std::string_view argument);
    [[nodiscard]] Execution set_variable_dlc(bool enabled);
    [[nodiscard]] Execution read_value(ReadValue field);
    [[nodiscard]] std::optional<Execution> read_query(std::string_view command);
    void update_user_bitrate(bool pending, bool was_open);
    [[nodiscard]] std::optional<Execution> reserve_iso_routes(const ProtocolPreset& preset);
    [[nodiscard]] std::optional<Execution> apply_options(std::string_view command);
    State* state_;
    can::Bus* bus_;
    config::ProtocolStore* store_;
    Replies* replies_;
};
}
#endif
