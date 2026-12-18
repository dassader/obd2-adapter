#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "request_commands.hpp"
#include "request_internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
namespace obd2::cmd::request {
std::optional<Execution> close_search_bus(State& state, can::Bus* bus,
                                          const SearchOriginals& originals, Replies& replies) {

    if (bus->close() == can::BusResult::kOk) {
        return std::nullopt;
    }
    restore_search_state(state, originals);
    return error(replies, "CAN ERROR");
}

std::optional<Execution> write_search_banner(SearchRun& run, std::size_t index,
                                             bool& banner_written) {
    if ((run.current_first && index == 0) || banner_written) {
        return std::nullopt;
    }
    if (!run.replies->write(ReplyKind::kData, "SEARCHING...")) {
        restore_search_state(*run.state, run.originals);
        return Execution{.kind = ReplyKind::kError, .delivered = false};
    }
    banner_written = true;
    return std::nullopt;
}

std::uint64_t discovery_timeout(const State& state) {

    return std::max(kDiscoveryMinimumUs, effective_response_timeout_us(state));
}

Execution discover_candidate(SearchRun& run, const SearchCandidate& candidate, bool& complete) {
    State probe;
    probe.protocol_selection = ProtocolSelection::kFixed;
    probe.response_timer_source = ResponseTimerSource::kMilliseconds;
    probe.response_timeout_us = discovery_timeout(*run.state);
    probe.adaptive_timing = AdaptiveTiming::kOff;
    probe.receive_segmentation = true;
    probe.receive_allocate = run.state->receive_allocate;
    probe.transmit_allocate = run.state->transmit_allocate;
    probe.text_allocate = run.state->text_allocate;
    install_search_candidate(probe, candidate);
    DiscoveryOutput sink;
    Replies replies{sink, probe};
    auto context = run.context;
    context.search_attempt = true;
    context.valid_response_observed = nullptr;
    context.complete_response_observed = &complete;

    context.periodic = nullptr;
    return apply_request("01001", probe, context, replies);
}

Execution try_preferred_candidate(SearchRun& run, bool& complete) {
    auto context = run.context;
    context.search_attempt = true;
    context.valid_response_observed = nullptr;
    context.complete_response_observed = &complete;
    return apply_request(run.canonical, *run.state, context, *run.replies);
}

std::optional<Execution> cancel_search_if_requested(SearchRun& run, const Execution& result,
                                                    bool preferred) {
    if (run.context.control == nullptr || !run.context.control->stop_requested()) {
        return std::nullopt;
    }
    if (const auto kFailed =
            close_search_bus(*run.state, run.context.bus, run.originals, *run.replies)) {
        return kFailed;
    }
    restore_search_state(*run.state, run.originals);
    return preferred ? result : error(*run.replies, "STOPPED");
}
std::optional<Execution> run_search_candidate(SearchRun& run, std::size_t index) {
    if (const auto kFailed =
            close_search_bus(*run.state, run.context.bus, run.originals, *run.replies)) {
        return kFailed;
    }
    const auto& k_candidate = run.candidates->at(index);
    const bool kPreferred = run.current_first && index == 0;
    bool complete = false;
    install_search_candidate(*run.state, k_candidate);
    const auto kResult = kPreferred ? try_preferred_candidate(run, complete)
                                    : discover_candidate(run, k_candidate, complete);
    if (!kResult.delivered) {

        (void)run.context.bus->close();
        restore_search_state(*run.state, run.originals);
        return kResult;
    }
    if (const auto kCancelled = cancel_search_if_requested(run, kResult, kPreferred)) {
        return kCancelled;
    }
    if (kResult.kind != ReplyKind::kData || !complete) {
        return std::nullopt;
    }
    accept_search_success(*run.state, k_candidate, run.originals);
    if (run.context.valid_response_observed != nullptr) {
        *run.context.valid_response_observed = true;
    }
    if (kPreferred) {
        return kResult;
    }

    if (run.context.bus->close() != can::BusResult::kOk) {
        return error(*run.replies, "CAN ERROR");
    }
    return apply_request(run.canonical, *run.state, run.context, *run.replies);
}

Execution run_search(SearchRun& run) {
    bool banner_written = false;
    for (std::size_t index = 0; index < run.count; ++index) {
        if (const auto kBanner = write_search_banner(run, index, banner_written)) {
            return *kBanner;
        }
        if (const auto kResult = run_search_candidate(run, index)) {
            return *kResult;
        }
    }
    if (const auto kFailed =
            close_search_bus(*run.state, run.context.bus, run.originals, *run.replies)) {
        return *kFailed;
    }
    restore_search_state(*run.state, run.originals);
    return Execution{.kind = ReplyKind::kNoData,
                     .delivered = run.replies->write(ReplyKind::kNoData, "NO DATA")};
}
}
