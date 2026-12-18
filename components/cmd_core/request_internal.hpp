#ifndef OBD2_REQUEST_INTERNAL_HPP
#define OBD2_REQUEST_INTERNAL_HPP
#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "can_core/timing.hpp"
#include "can_responses.hpp"
#include "cmd_core/adaptive_timing.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/default_filters.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/filter.hpp"
#include "cmd_core/flow_control.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_request.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/output.hpp"
#include "cmd_core/passive_assembly.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/request_timing.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "config_core/protocol_store.hpp"
#include "isotp_core/pci.hpp"
#include "request_commands.hpp"
#include "request_io.hpp"
#include "request_sender.hpp"
#include "response_result.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::cmd::request {
constexpr std::size_t kMaximumSearchCandidates = kAtCanSearchOrder.size() + 1;
constexpr std::uint64_t kDiscoveryMinimumUs = 200000;
struct ReceiveState {
    std::optional<std::uint64_t> deadline;
    std::optional<std::uint8_t> remaining;
    std::uint64_t adaptive_timeout_us{};
    AdaptiveObservation observation;
    bool completed_response{false};
    bool pending_response{false};
};
struct SearchCandidate {
    std::uint8_t number{};
    SelectedProtocol protocol{};
};
struct SearchCandidates {
    std::array<SearchCandidate, kMaximumSearchCandidates> entries{};
    std::size_t count{};
    bool current_first{};
};
struct SearchOriginals {
    std::optional<SelectedProtocol> protocol;
    std::optional<std::uint8_t> start;
    std::optional<std::uint8_t> unsupported;
    TransmitHeader transmit;
    std::optional<MessageFilter> auto_filter;
    bool flow_ready{};
};
struct SearchRun {
    std::string_view canonical;
    State* state;
    OperationContext context;
    Replies* replies;
    const std::array<SearchCandidate, kMaximumSearchCandidates>* candidates;
    std::size_t count{};
    bool current_first{};
    SearchOriginals originals;
};
class DiscoveryOutput final : public Output {
  public:
    bool write([[maybe_unused]] std::span<const char> bytes) override {
        return true;
    }
};
enum class J1939Prepare : std::uint8_t { kReady, kInvalid, kOutOfMemory };
[[nodiscard]] Execution error(Replies& replies, std::string_view text, bool started = false);
[[nodiscard]] Execution request_error(Replies& replies, const OperationContext& context,
                                      std::string_view text);
[[nodiscard]] std::string_view receive_error(can::BusResult result);
[[nodiscard]] std::uint64_t arrival_time(const can::Frame& frame, const can::Clock& clock);
[[nodiscard]] std::optional<std::uint64_t> response_deadline(std::uint64_t at,
                                                             std::uint64_t timeout_us);
[[nodiscard]] bool response_pending(const can::Frame& frame, const State& state);
[[nodiscard]] std::uint64_t next_response_timeout(const State& state, bool pending);
[[nodiscard]] bool response_flow_control(const can::Frame& frame, const State& state);
[[nodiscard]] bool expired(const std::optional<std::uint64_t>& deadline, std::uint64_t now);
[[nodiscard]] bool after_deadline(const std::optional<std::uint64_t>& deadline,
                                  std::uint64_t arrival);
[[nodiscard]] std::optional<std::uint64_t> earlier(const std::optional<std::uint64_t>& left,
                                                   const std::optional<std::uint64_t>& right);
[[nodiscard]] std::optional<std::uint64_t>
next_receive_deadline(const CanResponses& responses, std::optional<std::uint64_t> response);
[[nodiscard]] bool response_arrived_late(const CanResponses& responses,
                                         const std::optional<std::uint64_t>& deadline,
                                         std::uint64_t arrival);
[[nodiscard]] bool completed(const std::optional<std::uint8_t>& remaining);
[[nodiscard]] bool waits_for_responses(const State& state, std::optional<std::uint8_t> maximum);
[[nodiscard]] std::uint32_t default_iso_identifier(bool extended, const State& state);
[[nodiscard]] TransmitHeader effective_transmit_header(const State& state);
[[nodiscard]] std::optional<SelectedProtocol> search_protocol(std::uint8_t number,
                                                              const State& state, can::Bus* bus);
[[nodiscard]] std::optional<std::uint8_t> at_number_for_preset(NativePreset preset);
void install_search_candidate(State& state, const SearchCandidate& candidate);
void add_search_candidate(SearchCandidates& candidates, std::uint8_t number, const State& state,
                          can::Bus* bus);
[[nodiscard]] bool prepare_remote_filters(const State& state, const can::Frame& frame,
                                          j1939::PgnFilterBank& filters,
                                          J1939RequestContext& context);
[[nodiscard]] J1939Prepare prepare_j1939_request(const RequestView& request, const State& state,
                                                 j1939::PgnFilterBank& request_filters,
                                                 J1939RequestContext& context);
[[nodiscard]] bool request_can_guards(const State& state, const OperationContext& context,
                                      const RequestView& request);
[[nodiscard]] bool request_arguments_supported(const RequestView& request, const State& state,
                                               const OperationContext& context);
[[nodiscard]] bool
response_policy_supported(const State& state,
                          std::optional<std::uint8_t> response_count = std::nullopt);
[[nodiscard]] SearchOriginals capture_search_originals(const State& state);
void restore_search_state(State& state, const SearchOriginals& originals);
[[nodiscard]] bool build_search_candidates(const State& state, can::Bus* bus,
                                           SearchCandidates& candidates);
[[nodiscard]] bool search_request_ready(std::string_view canonical, const State& state,
                                        const OperationContext& context);
void accept_search_success(State& state, const SearchCandidate& candidate,
                           const SearchOriginals& originals);
[[nodiscard]] std::optional<Execution>
close_search_bus(State& state, can::Bus* bus, const SearchOriginals& originals, Replies& replies);
[[nodiscard]] std::optional<Execution> write_search_banner(SearchRun& run, std::size_t index,
                                                           bool& banner_written);
[[nodiscard]] std::uint64_t discovery_timeout(const State& state);
[[nodiscard]] Execution discover_candidate(SearchRun& run, const SearchCandidate& candidate,
                                           bool& complete);
[[nodiscard]] Execution try_preferred_candidate(SearchRun& run, bool& complete);
[[nodiscard]] std::optional<Execution> run_search_candidate(SearchRun& run, std::size_t index);
[[nodiscard]] Execution run_search(SearchRun& run);
[[nodiscard]] J1939Prepare add_automatic_pgn(const RequestView& request, const State& state,
                                             j1939::PgnFilterBank& request_filters);
[[nodiscard]] std::optional<Execution>
cancel_search_if_requested(SearchRun& run, const Execution& result, bool preferred);
class CanTransaction {
  public:
    CanTransaction(const State& state, OperationContext context, Replies& replies,
                   const J1939RequestContext& j1939 = {})
        : state_(&state), io_(state, context, replies), responses_(state, io_, j1939),
          adaptive_(context.timing != nullptr ? &context.timing->adaptive() : &local_adaptive_),
          complete_response_(context.complete_response_observed), discovery_assembly_(state) {}
    [[nodiscard]] Execution run(const RequestView& request);
    [[nodiscard]] Execution run_remote(const can::Frame& frame);

  private:
    [[nodiscard]] std::optional<Execution>
    accept_receive(can::BusResult result, const can::Frame& frame, ReceiveState& received);
    void record_response(const can::Frame& frame, const ResponseResult& response,
                         ReceiveState& received, std::uint64_t arrival);
    [[nodiscard]] Execution receive(std::optional<std::uint8_t> maximum, AdaptiveContext context);
    [[nodiscard]] ReceiveState begin_receive(std::optional<std::uint8_t> maximum,
                                             AdaptiveContext context);
    [[nodiscard]] std::optional<Execution> handle_receive_timeout(ReceiveState& received);
    [[nodiscard]] Execution finish_receive(const ReceiveState& received);
    [[nodiscard]] std::optional<Execution> emit(const can::Frame& frame, ReceiveState& received,
                                                std::uint64_t arrival);
    const State* state_;
    RequestIo io_;
    CanResponses responses_;
    AdaptiveTimingWindow local_adaptive_;
    AdaptiveTimingWindow* adaptive_;
    bool* complete_response_;
    PassiveReceiveAssembly discovery_assembly_;
    [[nodiscard]] bool discovery_complete(const can::Frame& frame, const ResponseResult& response,
                                          std::uint64_t arrival);
};
}
#endif
