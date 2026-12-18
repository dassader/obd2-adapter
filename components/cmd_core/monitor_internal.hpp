#ifndef OBD2_MONITOR_INTERNAL_HPP
#define OBD2_MONITOR_INTERNAL_HPP
#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "can_core/deadline_waiter.hpp"
#include "cmd_core/addressing.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/frame_text.hpp"
#include "cmd_core/hardware_filter.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/iso_text.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_receive.hpp"
#include "cmd_core/j1939_receive_session.hpp"
#include "cmd_core/j1939_request.hpp"
#include "cmd_core/j1939_text.hpp"
#include "cmd_core/j1939_tp_text.hpp"
#include "cmd_core/j1939_transport_types.hpp"
#include "cmd_core/numbers.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/passive_assembly.hpp"
#include "cmd_core/periodic_service.hpp"
#include "cmd_core/protocol.hpp"
#include "cmd_core/receive.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/pci.hpp"
#include "monitor_commands.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::cmd::monitor {
enum class MonitorEnd : std::uint8_t {
    kCount,
    kStopped,
    kDisconnected,
    kOverflow,
    kFailure,
    kOutputFailure
};

enum class MonitorMode : std::uint8_t { kFiltered, kAll, kReceiver, kTransmitter };
struct MonitorRequest {
    MonitorMode mode{MonitorMode::kFiltered};

    bool force_iso{false};
    j1939::PgnFilterBank* pgn_filters{nullptr};
    bool pgn_only{false};
    std::uint8_t address{};
    std::optional<std::uint16_t> maximum;
};
struct ParsedMonitorRequest {
    bool matched{false};
    bool valid{false};
    MonitorRequest request;
};
struct J1939Observation {
    j1939::ReceiveEvent event{j1939::ReceiveEvent::kIgnored};
    bool filter_match{true};
};
struct MonitorPresetPreview {
    SelectedProtocol protocol{};
    bool pending_user{false};
};
struct MonitorPgn {
    j1939::PgnFilter filter;
    std::optional<std::uint16_t> count;
};

[[nodiscard]] std::optional<MonitorPgn> parse_monitor_pgn(std::string_view argument);
[[nodiscard]] Execution error(Replies& replies, std::string_view text, bool started = false);
[[nodiscard]] bool parse_monitor_count(std::string_view argument,
                                       std::optional<std::uint16_t>& maximum);
[[nodiscard]] bool parse_monitor_address(std::string_view argument, std::uint8_t& address);
[[nodiscard]] std::uint64_t arrival_timestamp_us(const can::Frame& frame, const can::Clock* clock);
[[nodiscard]] std::uint8_t j1939_local_address(const State& state);
[[nodiscard]] ParsedMonitorRequest parse_monitor_request(std::string_view command);
[[nodiscard]] bool matches_receiver_address(const can::Frame& frame, std::uint8_t address);
[[nodiscard]] bool matches_transmitter_address(const can::Frame& frame, std::uint8_t address);
[[nodiscard]] std::optional<MonitorPresetPreview> preview_monitor_preset(const State& state,
                                                                         std::uint32_t clock_hz);
[[nodiscard]] bool preview_receive_policy_ready(const State& state,
                                                const MonitorPresetPreview& preview);
[[nodiscard]] bool monitoring_supported(const State& state, const MonitorRequest& request,
                                        const MonitorPresetPreview& preview);
[[nodiscard]] bool monitor_profile_supported(const State& state, const MonitorRequest& request,
                                             const MonitorPresetPreview& preview,
                                             bool clock_available);
[[nodiscard]] bool monitor_entry_ready(const State& state, const MonitorRequest& request,
                                       const OperationContext& context);
[[nodiscard]] Execution run_pgn_monitor(State& state, OperationContext context, Replies& replies,
                                        const MonitorPgn& pgn);
[[nodiscard]] std::optional<Execution> apply_j1939_monitor_command(std::string_view command,
                                                                   State& state,
                                                                   OperationContext context,
                                                                   Replies& replies);
[[nodiscard]] bool pending_receive_policy_ready(const State& state,
                                                const MonitorPresetPreview& preview);
struct ReceiveWindow {
    std::uint64_t started_us{};
    std::uint64_t deadline_us{};
};
class CanMonitor {
  public:
    CanMonitor(State& state, MonitorRequest request, OperationContext context, Replies& replies)
        : state_(&state), request_(request), formatted_(state.receive_allocate), assembly_(state),
          external_j1939_filters_(request.pgn_filters), j1939_pgn_only_(request.pgn_only),
          bus_(context.bus), clock_(context.clock), control_(context.control),
          periodic_(context.periodic), waiter_(context.waiter), replies_(&replies) {}
    [[nodiscard]] Execution run(std::optional<std::uint16_t> maximum);

  private:
    [[nodiscard]] can::BusResult read_frame(can::Frame& frame);
    [[nodiscard]] std::optional<MonitorEnd>
    accept_j1939_frame(const can::Frame& frame, std::uint64_t arrival_us,
                       std::optional<std::uint16_t>& remaining);
    [[nodiscard]] can::BusResult receive_window(can::Frame& frame, std::uint32_t ordinary_wait,
                                                const ReceiveWindow& window);
    void expire_receivers();
    [[nodiscard]] std::optional<MonitorEnd> accept_frame(const can::Frame& frame,
                                                         std::optional<std::uint16_t>& remaining);
    [[nodiscard]] std::optional<FrameText> format_j1939_transport(const can::Frame& frame,
                                                                  j1939::ReceiveEvent event,
                                                                  bool& completed) const;
    [[nodiscard]] std::optional<MonitorEnd>
    emit_j1939_text(const can::Frame& frame, j1939::ReceiveEvent event, bool& count_message);
    [[nodiscard]] J1939Observation route_j1939_continuation(const can::Frame& frame,
                                                            std::uint64_t arrival_us);
    [[nodiscard]] J1939Observation route_j1939_start(const can::Frame& frame,
                                                     std::uint64_t arrival_us, bool announcement);
    [[nodiscard]] bool annotates(const can::Frame& frame, bool iso, bool assemble) const;

    [[nodiscard]] MonitorEnd receive(std::optional<std::uint16_t> remaining);
    [[nodiscard]] std::uint32_t receive_timeout_ms() const;
    [[nodiscard]] can::BusResult receive_frame(can::Frame& frame, std::size_t sent);
    void expire_strictly_before(std::uint64_t arrival_us);
    void expire_assemblies();
    void expire_j1939_before_routing(std::uint64_t arrival_us);
    void expire_j1939(std::uint64_t now_us);
    void reset_j1939_filter_contexts();
    [[nodiscard]] MonitorEnd cancellation() const;
    [[nodiscard]] std::optional<MonitorEnd> accept(can::BusResult result, const can::Frame& frame,
                                                   std::optional<std::uint16_t>& remaining);
    [[nodiscard]] Execution finish(MonitorEnd end);
    [[nodiscard]] bool visible(const can::Frame& frame) const;
    [[nodiscard]] bool iso_classified(const can::Frame& frame) const;
    [[nodiscard]] bool j1939_classified(const can::Frame& frame) const;
    [[nodiscard]] bool assembling(const can::Frame& frame) const;
    [[nodiscard]] bool j1939_receive_allowed(const can::Frame& frame) const;
    [[nodiscard]] bool standard_j1939_receive_allowed(const can::Frame& frame) const;
    [[nodiscard]] bool filtered_j1939_receive_allowed(const can::Frame& frame) const;
    [[nodiscard]] bool j1939_display_allowed(const can::Frame& frame) const;
    [[nodiscard]] std::optional<MonitorPresetPreview> commit_selection();
    void initialize_j1939(const MonitorPresetPreview& committed);
    [[nodiscard]] bool uses_iso_extension() const;
    [[nodiscard]] can::BusOptions monitor_options(const SelectedProtocol& protocol) const;
    [[nodiscard]] J1939Observation route_j1939(const can::Frame& frame, std::uint64_t arrival_us);
    [[nodiscard]] bool observation_rejected(const J1939Observation& observation) const;
    void release_j1939_completed();
    [[nodiscard]] std::optional<FrameText>
    format_j1939(const can::Frame& frame, j1939::ReceiveEvent event, bool& completed) const;
    [[nodiscard]] std::optional<MonitorEnd> emit_j1939(const can::Frame& frame, bool& count_message,
                                                       std::uint64_t arrival_us);
    [[nodiscard]] std::optional<MonitorEnd> emit(const can::Frame& frame, bool& count_message,
                                                 std::uint64_t arrival_us);
    [[nodiscard]] std::optional<MonitorEnd> emit_raw(const can::Frame& frame, bool invalid_pci);
    [[nodiscard]] std::optional<MonitorEnd> emit_formatted_iso(const can::Frame& frame,
                                                               const isotp::Pci& pci);
    [[nodiscard]] std::optional<MonitorEnd>
    emit_assembled(const can::Frame& frame, bool& count_message, std::uint64_t arrival_us);
    [[nodiscard]] std::optional<MonitorEnd>
    emit_j1939_message(const can::Frame& frame, j1939::ReceiveEvent event, bool& count_message);
    [[nodiscard]] std::optional<MonitorEnd> emit_message(std::span<const std::uint8_t> payload,
                                                         std::string_view prefix);
    [[nodiscard]] std::optional<MonitorEnd> emit_payload(const can::Frame& frame,
                                                         std::span<const std::uint8_t> payload);
    [[nodiscard]] bool emit_line(std::string_view text);
    State* state_;
    MonitorRequest request_;
    IsoText formatted_;
    PassiveReceiveAssembly assembly_;
    bool j1939_{false};
    j1939::PgnFilterBank* external_j1939_filters_{nullptr};
    j1939::PgnFilterBank* j1939_filters_{nullptr};
    bool j1939_pgn_only_;
    std::optional<j1939::ResponseReceiver> j1939_receiver_;
    can::Bus* bus_;
    can::Clock* clock_;
    OperationControl* control_;
    PeriodicService* periodic_;
    can::DeadlineWaiter* waiter_;
    Replies* replies_;
    bool started_{false};
};
}
#endif
