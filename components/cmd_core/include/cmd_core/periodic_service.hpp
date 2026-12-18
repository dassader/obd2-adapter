#ifndef OBD2_CMD_CORE_PERIODIC_SERVICE_HPP
#define OBD2_CMD_CORE_PERIODIC_SERVICE_HPP

#include "can_core/bus.hpp"
#include "can_core/clock.hpp"
#include "cmd_core/input.hpp"
#include "cmd_core/periodic.hpp"
#include "cmd_core/state.hpp"
#include "isotp_core/transmitter.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace obd2::cmd {

class PeriodicService final : public PeriodicSink {
  public:
    PeriodicService() = default;
    PeriodicService(const PeriodicService&) = delete;
    PeriodicService& operator=(const PeriodicService&) = delete;
    PeriodicService(PeriodicService&&) = delete;
    PeriodicService& operator=(PeriodicService&&) = delete;
    ~PeriodicService() override = default;

    void attach(const State& state, PeriodicMessages& messages, can::Bus& bus, can::Clock& clock);

    void set_policy(PeriodicPolicy policy) {
        policy_ = policy;
    }
    [[nodiscard]] const PeriodicPolicy* configured_policy() const {
        return policy_ ? &*policy_ : nullptr;
    }

    std::size_t poll(bool monitoring, OperationControl* control);

    [[nodiscard]] bool last_poll_attempted() const {
        return attempted_;
    }

    std::size_t poll_idle();
    bool observe(can::BusResult result, const can::Frame& frame);
    void cancel_transfer();
    void begin_manual_transmit();
    void end_manual_transmit();

    [[nodiscard]] std::optional<std::uint64_t> next_deadline_us(bool monitoring) const;

  private:
    [[nodiscard]] bool available(bool monitoring) const;
    [[nodiscard]] bool bus_ready();

    [[nodiscard]] bool send(const PeriodicJob& job) override;
    [[nodiscard]] bool send_single(const PeriodicJob& job);
    [[nodiscard]] bool start_iso(const PeriodicJob& job, std::span<const std::uint8_t> payload);
    [[nodiscard]] std::optional<std::uint64_t> service_time_us() const override;
    [[nodiscard]] bool progress();
    [[nodiscard]] bool transfer_ready();
    [[nodiscard]] bool observe_iso(can::BusResult result, const can::Frame& frame);
    [[nodiscard]] bool confirmed_piece(const PeriodicJob& job);
    [[nodiscard]] bool progress_j1939();
    [[nodiscard]] bool settle_j1939();
    [[nodiscard]] std::optional<std::uint64_t> j1939_deadline() const;
    [[nodiscard]] bool observe_j1939(can::BusResult result, const can::Frame& frame,
                                     const PeriodicJob& job);
    void accept_j1939_control(j1939::Transmitter& transmitter, const can::Frame& frame,
                              const std::optional<j1939::ControlFrame>& control, bool owned) const;
    void validate_active(OperationControl* control);
    [[nodiscard]] bool submit(const can::Frame& frame,
                              std::optional<std::uint32_t> timeout_limit_ms = std::nullopt);
    [[nodiscard]] std::optional<can::Frame> prepare_raw(const PeriodicJob& job) const;
    [[nodiscard]] const PeriodicJob* active_job() const;
    void finish_transfer();
    struct ActiveTransfer {
        PeriodicHandle handle{};
        std::uint64_t registration{};
        std::optional<isotp::Transmitter> iso{std::nullopt};
        std::size_t offset{};
        std::uint64_t ready_at_us{};
        CanAddressing addressing{};
        std::optional<isotp::Address> flow_control{std::nullopt};
    };
    std::optional<ActiveTransfer> active_;
    std::optional<j1939::Transmitter> j1939_;
    bool manual_transmit_{false};
    bool attempted_{false};
    std::uint64_t completed_us_{};
    bool completion_exact_{false};
    std::size_t submitted_{};
    const State* state_{nullptr};
    PeriodicMessages* messages_{nullptr};
    can::Bus* bus_{nullptr};
    can::Clock* clock_{nullptr};
    OperationControl* control_{nullptr};
    std::optional<PeriodicPolicy> policy_;
};
class PeriodicTransmitPause final {
  public:
    explicit PeriodicTransmitPause(PeriodicService* service) : service_(service) {
        if (service_ != nullptr) {
            service_->begin_manual_transmit();
        }
    }
    PeriodicTransmitPause(const PeriodicTransmitPause&) = delete;
    PeriodicTransmitPause& operator=(const PeriodicTransmitPause&) = delete;
    PeriodicTransmitPause(PeriodicTransmitPause&&) = delete;
    PeriodicTransmitPause& operator=(PeriodicTransmitPause&&) = delete;
    ~PeriodicTransmitPause() {
        if (service_ != nullptr) {
            service_->end_manual_transmit();
        }
    }

  private:
    PeriodicService* service_;
};
}

#endif
