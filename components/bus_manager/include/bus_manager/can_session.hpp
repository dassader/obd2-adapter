#ifndef OBD2_BUS_MANAGER_CAN_SESSION_HPP
#define OBD2_BUS_MANAGER_CAN_SESSION_HPP
#include "can_core/bus.hpp"

#include <atomic>
#include <span>
#include <string_view>

namespace obd2::bus {
// One binding per physical port. The primary runtime and parallel client
// share the binding, never the driver's active session.
struct CanPort {
    can::Bus* driver{};
    std::string_view name;
    std::atomic_flag claimed;
};

class CanSession final : public can::Bus {
  public:
    explicit CanSession(std::span<CanPort> ports) : ports_(ports) {}
    [[nodiscard]] unsigned physical_count() const override;
    [[nodiscard]] can::BusResult select_physical(unsigned index,
                                                 can::PhysicalSelection selection) override;
    [[nodiscard]] std::uint32_t clock_hz() const override;
    [[nodiscard]] can::BusResult open(const can::BusOptions& options) override;
    [[nodiscard]] can::BusResult close() override;
    [[nodiscard]] bool is_open() const override;
    [[nodiscard]] can::BusResult send(const can::Frame& frame, std::uint32_t timeout, bool confirm,
                                      can::Cancellation* cancel) override;
    [[nodiscard]] can::BusResult send_with_options(const can::Frame& frame,
                                                   can::TransmitOptions options,
                                                   can::Cancellation* cancel) override;
    [[nodiscard]] can::BusResult submit_transmit(const can::Frame& frame,
                                                 can::TransmitOptions options) override;
    [[nodiscard]] std::optional<can::BusResult> poll_transmit(bool abort) override;
    [[nodiscard]] can::BusResult abort_transmit() override;
    [[nodiscard]] can::BusResult receive(can::Frame& frame, std::uint32_t timeout,
                                         can::Cancellation* cancel) override;
    [[nodiscard]] std::uint32_t receive_timeout_quantum_us() const override;
    [[nodiscard]] std::optional<can::BusStatus> status() const override;
    void discard_received() override;
    void poll() override;

  private:
    friend class Manager;
    void reset_selection() {
        selected_ = 0;
    }
    std::span<CanPort> ports_;
    std::size_t selected_{};
    can::Bus* active_{};
};
}
#endif
