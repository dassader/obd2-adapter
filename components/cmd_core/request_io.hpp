#ifndef OBD2_CMD_CORE_REQUEST_IO_HPP
#define OBD2_CMD_CORE_REQUEST_IO_HPP
#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/execution.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/operation.hpp"
#include "cmd_core/replies.hpp"
#include "cmd_core/state.hpp"
#include "cmd_core/transmit.hpp"
#include "transport_routes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
namespace obd2::cmd {

class RequestIo final {
  public:
    RequestIo(const State& state, OperationContext context, Replies& replies)
        : state_(&state), context_(context), replies_(&replies) {}
    ~RequestIo();
    RequestIo(const RequestIo&) = delete;
    RequestIo& operator=(const RequestIo&) = delete;
    RequestIo(RequestIo&&) = delete;
    RequestIo& operator=(RequestIo&&) = delete;
    [[nodiscard]] std::optional<Execution> bind(const RequestView& request);
    [[nodiscard]] std::optional<Execution> open();
    [[nodiscard]] std::optional<Execution>
    send(const can::Frame& frame, bool confirm,
         std::optional<std::uint32_t> timeout_limit_ms = std::nullopt);
    [[nodiscard]] std::optional<Execution> send_control(const can::Frame& frame, bool confirm);
    [[nodiscard]] can::BusResult receive(can::Frame& frame,
                                         const std::optional<std::uint64_t>& deadline) const;
    [[nodiscard]] std::optional<Execution> wait_until(std::uint64_t deadline_us) const;

    [[nodiscard]] std::optional<Execution> wait_request_interval(std::uint64_t interval_us) const;
    void record_response(std::uint64_t at_us) const;
    void note_valid_response() const;
    [[nodiscard]] std::optional<std::uint64_t> confirmed_transmit_time() const;

    [[nodiscard]] bool confirmed_transmit_time_is_actual() const;
    [[nodiscard]] Execution stopped() const;
    [[nodiscard]] Execution error(std::string_view text) const;
    [[nodiscard]] Execution result() const;
    [[nodiscard]] Execution silent();
    [[nodiscard]] Execution output_failure() const;
    [[nodiscard]] bool line(std::string_view text);
    [[nodiscard]] std::optional<Execution> payload(const can::Frame& frame,
                                                   std::span<const std::uint8_t> bytes,
                                                   HexLineStatus status = HexLineStatus::kComplete);
    [[nodiscard]] std::optional<Execution> payload(std::span<const std::uint8_t> bytes,
                                                   std::string_view prefix,
                                                   HexLineStatus status = HexLineStatus::kComplete);

    [[nodiscard]] can::Bus& bus() const {
        return *context_.bus;
    }
    [[nodiscard]] can::Clock& clock() const {
        return *context_.clock;
    }
    [[nodiscard]] bool can_wait() const {
        return context_.waiter != nullptr;
    }
    [[nodiscard]] OperationControl* control() const {
        return context_.control;
    }
    [[nodiscard]] PeriodicService* periodic() const {
        return context_.periodic;
    }
    [[nodiscard]] bool started() const {
        return started_;
    }
    [[nodiscard]] bool interrupted() const;

  private:
    [[nodiscard]] std::optional<Execution> claim_routes(std::span<const can::Route> proposed);
    struct TransmitConfirmation {
        bool awaiting{false};
        bool baseline_valid{false};
        bool confirmed_actual{false};
        std::uint64_t baseline_completed_us{};
        std::uint64_t queued_at_us{};
        std::optional<std::uint64_t> confirmed_us;
    };
    void capture_pending_confirmation() const;
    [[nodiscard]] can::BusResult receive_once(can::Frame& frame,
                                              const std::optional<std::uint64_t>& deadline) const;
    void record_confirmed_send(const std::optional<can::BusStatus>& before,
                               std::uint64_t queued_at_us);
    void record_async_send(const std::optional<can::BusStatus>& before, std::uint64_t queued_at_us);
    [[nodiscard]] std::optional<Execution> send_failure(can::BusResult result) const;
    std::size_t service_periodic() const;
    [[nodiscard]] std::optional<std::uint64_t>
    receive_deadline(std::optional<std::uint64_t> deadline, std::size_t sent) const;
    [[nodiscard]] std::uint32_t receive_wait_ms(const std::optional<std::uint64_t>& deadline) const;
    [[nodiscard]] can::BusResult receive_tail(can::Frame& frame, std::uint64_t deadline_us) const;
    [[nodiscard]] Execution transmit_timeout(bool attempted) const;
    const State* state_;
    OperationContext context_;
    Replies* replies_;
    bool started_{false};
    can::TransmitClass priority_{can::TransmitClass::kData};
    mutable TransmitConfirmation last_transmit_;
    bool routes_complete_{true};
    std::array<can::Route, kRequestRouteCount> routes_{};
    std::size_t route_count_{};
};
}
#endif
