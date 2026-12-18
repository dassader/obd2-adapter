#ifndef OBD2_CMD_CORE_CAN_RESPONSES_HPP
#define OBD2_CMD_CORE_CAN_RESPONSES_HPP
#include "assembled_responses.hpp"
#include "can_core/bus.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/iso_text.hpp"
#include "cmd_core/j1939_filter.hpp"
#include "cmd_core/j1939_receive.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/address.hpp"
#include "isotp_core/pci.hpp"
#include "isotp_core/receive_sessions.hpp"
#include "request_io.hpp"
#include "response_result.hpp"

#include <cstdint>
#include <memory>
#include <optional>
namespace obd2::cmd {
struct J1939RequestContext {
    j1939::PgnFilterBank* filters{};
    std::uint8_t local_address{};
    std::optional<j1939::ReceiveTiming> timing;
};
class CanResponses final {
  public:
    CanResponses(const State& state, RequestIo& io, const J1939RequestContext& j1939 = {})
        : state_(&state), io_(&io), formatted_(state.receive_allocate), assembled_(state, io),
          j1939_filters_(j1939.filters) {
        if (j1939_protocol_selected(state)) {
            j1939_receiver_.emplace(j1939.local_address,
                                    j1939::ResponseReceiver::Options{
                                        .timing = j1939.timing.value_or(j1939::ReceiveTiming{}),
                                        .controls_enabled = state.flow_control.enabled},
                                    state.receive_allocate);
        }
    }
    CanResponses(const CanResponses&) = delete;
    CanResponses& operator=(const CanResponses&) = delete;
    CanResponses(CanResponses&&) = delete;
    CanResponses& operator=(CanResponses&&) = delete;
    ~CanResponses();
    [[nodiscard]] ResponseResult accept(const can::Frame& frame, std::uint64_t arrival_us);
    [[nodiscard]] std::optional<std::uint64_t> deadline() const;
    [[nodiscard]] bool transport_pending() const {
        return formatted_.pending() || deadline().has_value();
    }
    [[nodiscard]] bool iso_assembly_pending() const {
        return assembled_.pending();
    }
    [[nodiscard]] std::optional<Execution> expire(std::uint64_t now_us);
    [[nodiscard]] std::optional<Execution> finish();

  private:
    struct IsoPendingFlow;
    [[nodiscard]] std::optional<can::Frame> overflow_frame(const can::Frame& frame) const;
    [[nodiscard]] std::optional<ResponseResult>
    prepare_classified(const can::Frame& frame, const std::optional<isotp::Pci>& pci);
    [[nodiscard]] ResponseResult accept_iso(const can::Frame& frame, std::uint64_t arrival_us);
    [[nodiscard]] ResponseFlow finish_flow_confirmation(const IsoPendingFlow& pending,
                                                        bool confirm);
    void forget_transport(j1939::ResponseReceiver::SessionKey key, j1939::Pgn pgn);
    [[nodiscard]] std::optional<Execution>
    drain_transport_responses(j1939::ResponseReceiver& receiver);
    [[nodiscard]] ResponseResult j1939_display(const can::Frame& frame, j1939::ReceiveEvent event);

    [[nodiscard]] ResponseResult raw(const can::Frame& frame);
    [[nodiscard]] ResponseResult iso(const can::Frame& frame, const std::optional<isotp::Pci>& pci);
    [[nodiscard]] ResponseResult classified(const can::Frame& frame,
                                            const std::optional<isotp::Pci>& pci,
                                            std::uint64_t arrival_us);
    [[nodiscard]] std::optional<ResponseResult> prepared(const can::Frame& frame,
                                                         const std::optional<isotp::Pci>& pci);
    [[nodiscard]] ResponseResult receive_overflow(const can::Frame& frame);
    [[nodiscard]] bool blocked(const can::Frame& frame) const;
    [[nodiscard]] bool assembly_presentation(const can::Frame& frame) const;
    [[nodiscard]] ResponseFlow flow(const can::Frame& frame, const isotp::Pci& pci,
                                    bool force = false, bool assembly_owned = false);
    [[nodiscard]] ResponseFlow send_flow(const isotp::Address& address,
                                         bool assembly_owned = false);
    [[nodiscard]] std::optional<ResponseFlow> defer_if_owned(const IsoPendingFlow& pending,
                                                             bool cts, bool confirm);
    [[nodiscard]] std::optional<Execution> poll_iso_confirmation();
    [[nodiscard]] std::optional<Execution> send_deferred_iso_flows();
    [[nodiscard]] std::optional<Execution> flush_deferred_iso_flows();
    [[nodiscard]] isotp::Address address(const can::Frame& frame) const;
    [[nodiscard]] ResponseResult assembled(const can::Frame& frame, const isotp::Pci& pci,
                                           std::uint64_t arrival_us, const ResponseFlow& sent);
    [[nodiscard]] ResponseResult raw_classified(const can::Frame& frame);
    [[nodiscard]] ResponseResult raw_j1939_non29(const can::Frame& frame);
    [[nodiscard]] ResponseResult j1939_response_dispatch(const can::Frame& frame,
                                                         std::uint64_t arrival_us);
    struct J1939RouteState {
        j1939::ReceiveEvent event{j1939::ReceiveEvent::kIgnored};
        bool suppress_display{false};
        bool announcement_routed{false};
    };
    [[nodiscard]] ResponseResult j1939_response(const can::Frame& frame, std::uint64_t arrival_us);
    [[nodiscard]] ResponseResult j1939_message(const can::Frame& frame, j1939::ReceiveEvent event);
    [[nodiscard]] std::optional<Execution>
    route_j1939_frame(const can::Frame& frame, const std::optional<j1939::ControlFrame>& control,
                      std::uint64_t arrival_us, J1939RouteState& route);
    [[nodiscard]] std::optional<Execution>
    route_j1939_announcement(const can::Frame& frame, const j1939::ControlFrame& control,
                             std::uint64_t arrival_us, J1939RouteState& route);
    [[nodiscard]] std::optional<Execution>
    route_j1939_existing(const can::Frame& frame, std::uint64_t arrival_us, J1939RouteState& route);
    [[nodiscard]] std::optional<Execution> send_transport_responses();
    [[nodiscard]] bool poll_transport_confirmation();
    [[nodiscard]] std::optional<Execution>
    route_active_announcement(const can::Frame& frame, const j1939::ControlFrame& control,
                              std::uint64_t arrival_us, J1939RouteState& route);
    const State* state_;
    RequestIo* io_;
    IsoText formatted_;
    AssembledResponses assembled_;
    j1939::PgnFilterBank* j1939_filters_;
    std::optional<j1939::ResponseReceiver> j1939_receiver_;
    std::optional<j1939::ResponseReceiver::SessionKey> j1939_pending_confirmation_;
    struct IsoPendingFlow {
        isotp::Address address;
        std::uint8_t block_size{};
        bool assembly_owned{false};
    };
    struct DeferredFlowNode {
        isotp::Address address;
        std::uint8_t block_size{};
        bool assembly_owned{false};
        struct Deleter {
            void operator()(DeferredFlowNode* node) const;
        };
        using OwnedNode = std::unique_ptr<DeferredFlowNode, Deleter>;
        OwnedNode next;
    };
    [[nodiscard]] bool defer_flow(const isotp::Address& address, std::uint8_t block_size,
                                  bool assembly_owned);
    [[nodiscard]] std::optional<IsoPendingFlow> take_deferred_flow();
    void cancel_replaced_assembly_flows(const isotp::Address& address);
    void clear_deferred();
    std::optional<IsoPendingFlow> iso_pending_flow_;
    DeferredFlowNode::OwnedNode deferred_head_;
};
}
#endif
