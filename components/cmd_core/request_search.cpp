#include "can_core/bus.hpp"
#include "can_core/timing.hpp"
#include "cmd_core/default_filters.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "config_core/protocol_store.hpp"
#include "request_commands.hpp"
#include "request_internal.hpp"
#include "request_sender.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd::request {
std::optional<SelectedProtocol> search_protocol(std::uint8_t number, const State& state,
                                                can::Bus* bus) {
    std::optional<ProtocolPreset> preset;
    if (number >= kAtCan11At500K && number <= kAtCan29At250K) {
        preset = at_can_preset(number);
    } else if (number == kAtJ1939Protocol) {
        preset = legacy_j1939_atsp_preset();
    } else if (number == kAtUser1Protocol || number == kAtUser2Protocol) {
        preset = user_can_preset(
            number,
            number == kAtUser1Protocol
                ? UserCanOptions{.options = state.user1_options, .divisor = state.user1_divisor}
                : UserCanOptions{.options = state.user2_options, .divisor = state.user2_divisor});
    }
    if (!preset || bus == nullptr || !preset->default_bitrate) {
        return std::nullopt;
    }
    const auto kTiming = can::nearest_timing(bus->clock_hz(), *preset->default_bitrate);
    if (!kTiming) {
        return std::nullopt;
    }
    return SelectedProtocol{.preset = *preset,
                            .options = {.timing = *kTiming},
                            .timing_configured = true,
                            .origin = ProtocolOrigin::kAt};
}

std::optional<std::uint8_t> at_number_for_preset(NativePreset preset) {
    switch (preset) {
    case NativePreset::kIso11At500K:
        return kAtCan11At500K;
    case NativePreset::kIso29At500K:
        return kAtCan29At500K;
    case NativePreset::kIso11At250K:
        return kAtCan11At250K;
    case NativePreset::kIso29At250K:
        return kAtCan29At250K;
    case NativePreset::kUser1:
        return kAtUser1Protocol;
    case NativePreset::kUser2:
        return kAtUser2Protocol;
    case NativePreset::kJ1939Extended:
        return kAtJ1939Protocol;
    case NativePreset::kJ1939Standard:
    case NativePreset::kMsCanRaw11:
    case NativePreset::kRaw11:
    case NativePreset::kRaw29:
    default:
        return std::nullopt;
    }
}

void install_search_candidate(State& state, const SearchCandidate& candidate) {
    state.protocol = candidate.protocol;
    if (state.automatic_filtering && candidate.protocol.preset.transport == CanTransport::kIsoTp) {
        state.automatic_flow_filter = default_iso_flow_filter(state);
        state.flow_filters_ready = state.automatic_flow_filter.has_value();
    }
}

void add_search_candidate(SearchCandidates& candidates, std::uint8_t number, const State& state,
                          can::Bus* bus) {
    if (candidates.count == candidates.entries.size()) {
        return;
    }
    const auto kProtocol = search_protocol(number, state, bus);
    if (kProtocol) {
        candidates.entries.at(candidates.count) =
            SearchCandidate{.number = number, .protocol = *kProtocol};
        ++candidates.count;
    }
}

SearchOriginals capture_search_originals(const State& state) {
    return {.protocol = state.protocol,
            .start = state.automatic_start,
            .unsupported = state.unsupported_protocol,
            .transmit = state.transmit,
            .auto_filter = state.automatic_flow_filter,
            .flow_ready = state.flow_filters_ready};
}

void restore_search_state(State& state, const SearchOriginals& originals) {
    state.protocol = originals.protocol;
    state.automatic_start = originals.start;
    state.unsupported_protocol = originals.unsupported;
    state.transmit = originals.transmit;
    state.automatic_flow_filter = originals.auto_filter;
    state.flow_filters_ready = originals.flow_ready;
}

bool build_search_candidates(const State& state, can::Bus* bus, SearchCandidates& candidates) {
    candidates = {};
    if (state.protocol && state.protocol->timing_configured) {
        if (const auto kNumber = at_number_for_preset(state.protocol->preset.id)) {
            candidates.entries.at(candidates.count) =
                SearchCandidate{.number = *kNumber, .protocol = *state.protocol};
            ++candidates.count;
            candidates.current_first = true;
        }
    }
    if (!candidates.current_first && state.automatic_start) {
        add_search_candidate(candidates, *state.automatic_start, state, bus);
        candidates.current_first = candidates.count != 0;
    }
    for (const auto kNumber : kAtCanSearchOrder) {
        add_search_candidate(candidates, kNumber, state, bus);
    }
    return candidates.count != 0;
}

bool search_request_ready(std::string_view canonical, const State& state,
                          const OperationContext& context) {
    if (!state.protocol || !state.protocol->timing_configured ||
        !effective_transmit_timeout_ms(state)) {
        return false;
    }
    const auto kRequest =
        request_view(canonical, effective_transmit_header(state), state.protocol->preset.extended);
    return kRequest && response_policy_supported(state, kRequest->response_count) &&
           request_supported(*kRequest, state, context.waiter != nullptr) &&
           (!kRequest->response_count || *kRequest->response_count != 0) &&
           (effective_response_timeout_us(state) != 0 || context.control != nullptr);
}

void accept_search_success(State& state, const SearchCandidate& candidate,
                           const SearchOriginals& originals) {
    state.protocol = candidate.protocol;
    state.automatic_start.reset();
    state.unsupported_protocol.reset();
    state.transmit = originals.transmit;
    state.automatic_flow_filter = originals.auto_filter;
    state.flow_filters_ready = originals.flow_ready;
    if (state.automatic_filtering) {
        refresh_default_iso_flow_filter(state);
    }

    state.protocol_to_remember =
        config::ProtocolRecord{.number = candidate.number, .automatic = true};
}
}
namespace obd2::cmd {
std::optional<Execution> apply_automatic_request(std::string_view canonical, State& state,
                                                 OperationContext context, Replies& replies) {
    using namespace request;
    if (state.protocol_selection != ProtocolSelection::kAutomatic || state.unsupported_protocol ||
        !state.response_wait) {
        return std::nullopt;
    }
    if (!valid_request_text(canonical)) {
        return error(replies, "?");
    }
    if (canonical.size() % kRequestHexDigitsPerByte != 0 && canonical.back() == '0') {

        return std::nullopt;
    }
    if (context.bus == nullptr || context.clock == nullptr) {
        return error(replies, "?");
    }
    SearchCandidates candidates;
    if (!build_search_candidates(state, context.bus, candidates)) {
        return error(replies, "?");
    }
    const auto kOriginals = capture_search_originals(state);
    install_search_candidate(state, candidates.entries.at(0));
    if (!search_request_ready(canonical, state, context)) {
        restore_search_state(state, kOriginals);
        return error(replies, "?");
    }
    SearchRun run{.canonical = canonical,
                  .state = &state,
                  .context = context,
                  .replies = &replies,
                  .candidates = &candidates.entries,
                  .count = candidates.count,
                  .current_first = candidates.current_first,
                  .originals = kOriginals};
    return run_search(run);
}
}
