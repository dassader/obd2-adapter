#include "hardware_filter_commands.hpp"

#include "cmd_core/default_filters.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/filter.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"

#include <optional>
#include <string_view>

namespace obd2::cmd {
namespace {
Execution answer(Replies& replies, ReplyKind kind, std::string_view text) {
    return {.kind = kind, .delivered = replies.write(kind, text)};
}
bool set_pattern(std::string_view argument, State& state) {
    const auto kPattern = hardware_filter_operand(argument);
    if (!kPattern) {
        return false;
    }
    state.hardware_filter.pattern = *kPattern;
    state.hardware_filter.pattern_set = true;
    if (!state.hardware_filter.mask_set) {

        state.hardware_filter.mask = 0;
        state.hardware_filter.mask_set = true;
    }

    state.automatic_filtering = false;
    return true;
}
bool set_mask(std::string_view argument, State& state) {
    const auto kMask = hardware_filter_operand(argument);
    if (!kMask) {
        return false;
    }
    state.hardware_filter.mask = *kMask;
    state.hardware_filter.mask_set = true;
    if (!state.hardware_filter.pattern_set) {

        state.hardware_filter.pattern = 0;
        state.hardware_filter.pattern_set = true;
    }
    state.automatic_filtering = false;
    return true;
}
bool set_address(std::string_view argument, State& state) {
    const auto kAddress = hardware_filter_address(argument);
    if (!kAddress) {
        return false;
    }
    state.hardware_filter = HardwareFilter{.pattern = kAddress->pattern,
                                           .mask = kAddress->mask,
                                           .pattern_set = true,
                                           .mask_set = true};
    state.automatic_filtering = false;
    return true;
}
void reset_hardware(State& state) {

    state.hardware_filter = HardwareFilter{};

    state.automatic_filtering = state.automatic_filtering_requested;
    if (state.automatic_filtering) {
        refresh_default_iso_flow_filter(state);
    }
}
void reset_all_custom(State& state) {

    reset_hardware(state);
    state.pass_filters.clear();
    state.block_filters.clear();
    state.pgn_filters.clear();
    state.pgn_flow_classification = true;
    state.pass_filters_ready = false;
    if (state.protocol && state.protocol->preset.transport == CanTransport::kIsoTp) {
        install_default_iso_flow_filter(state);
    } else {
        state.flow_filters.clear();
        state.automatic_flow_filter.reset();
        state.flow_filters_ready = false;
    }
    state.automatic_filtering = true;
    state.automatic_filtering_requested = true;
}
HardwareFilterChange change_address(std::string_view kArgument, State& state) {
    if (kArgument.empty()) {
        reset_hardware(state);

        state.block_filters.clear();
        state.pass_filters.clear();
        state.pass_filters_ready = false;
        return HardwareFilterChange::kOk;
    }
    return set_address(kArgument, state) ? HardwareFilterChange::kOk
                                         : HardwareFilterChange::kInvalid;
}
HardwareFilterChange change_pattern(std::string_view command, State& state) {
    constexpr std::string_view kPatternPrefix = "ATCF";
    if (command == "ATCFC0" || command == "ATCFC1") {
        return HardwareFilterChange::kNotHandled;
    }
    return set_pattern(command.substr(kPatternPrefix.size()), state)
               ? HardwareFilterChange::kOk
               : HardwareFilterChange::kInvalid;
}

}
bool changes_hardware_filter(std::string_view command) {
    if (command == "ATAR" || command == "STFAC") {
        return true;
    }
    constexpr std::string_view kAddressPrefix = "ATCRA";
    if (command.starts_with(kAddressPrefix)) {
        const auto kArgument = command.substr(kAddressPrefix.size());
        return kArgument.empty() || hardware_filter_address(kArgument).has_value();
    }
    constexpr std::string_view kPatternPrefix = "ATCF";
    if (command.starts_with(kPatternPrefix)) {
        if (command == "ATCFC0" || command == "ATCFC1") {
            return false;
        }
        return hardware_filter_operand(command.substr(kPatternPrefix.size())).has_value();
    }
    constexpr std::string_view kMaskPrefix = "ATCM";
    return command.starts_with(kMaskPrefix) &&
           hardware_filter_operand(command.substr(kMaskPrefix.size())).has_value();
}
HardwareFilterChange apply_hardware_filter_change(std::string_view command, State& state) {
    if (command == "ATAR") {
        reset_all_custom(state);
        return HardwareFilterChange::kOk;
    }
    constexpr std::string_view kAddressPrefix = "ATCRA";
    if (command.starts_with(kAddressPrefix)) {
        return change_address(command.substr(kAddressPrefix.size()), state);
    }
    constexpr std::string_view kPatternPrefix = "ATCF";
    if (command.starts_with(kPatternPrefix)) {

        return change_pattern(command, state);
    }
    constexpr std::string_view kMaskPrefix = "ATCM";
    if (command.starts_with(kMaskPrefix)) {
        return set_mask(command.substr(kMaskPrefix.size()), state) ? HardwareFilterChange::kOk
                                                                   : HardwareFilterChange::kInvalid;
    }
    return HardwareFilterChange::kNotHandled;
}
std::optional<Execution> apply_hardware_filter(std::string_view command, State& state,
                                               Replies& replies) {
    const auto kChange = apply_hardware_filter_change(command, state);
    if (kChange == HardwareFilterChange::kNotHandled) {
        return std::nullopt;
    }
    return kChange == HardwareFilterChange::kOk ? answer(replies, ReplyKind::kOk, "OK")
                                                : answer(replies, ReplyKind::kError, "?");
}
}
