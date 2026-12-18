#ifndef OBD2_ISOTP_CORE_TRANSMITTER_HPP
#define OBD2_ISOTP_CORE_TRANSMITTER_HPP
#include "can_core/bus.hpp"
#include "isotp_core/address.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
namespace obd2::isotp {
enum class TransmitState : std::uint8_t { kReady, kPending, kWaitingFlow, kComplete, kAborted };
enum class TransmitError : std::uint8_t {
    kNone,
    kInvalidRequest,
    kFlowTimeout,
    kInvalidFlowStatus,
    kPeerOverflow,
    kCancelled,
    kSendFailure
};
struct TransmitOptions {
    Address transmit;
    Address flow_control;
    std::uint64_t flow_timeout_us{};
    std::optional<std::uint8_t> filler;
    std::uint32_t separation_adjustment_us{};
    std::uint32_t separation_limit_us{std::numeric_limits<std::uint32_t>::max()};
    bool functional{false};
};

class Transmitter final {
  public:
    Transmitter(std::span<const std::uint8_t> payload, TransmitOptions options);
    [[nodiscard]] std::optional<can::Frame> prepare(std::uint64_t now_us);

    void confirmed(std::uint64_t at_us, bool actual_completion = true);
    void accept_flow(const can::Frame& frame, std::uint64_t arrival_us);
    void expire(std::uint64_t now_us);
    void abort(TransmitError reason);
    [[nodiscard]] TransmitState state() const {
        return state_;
    }
    [[nodiscard]] TransmitError error() const {
        return error_;
    }
    [[nodiscard]] std::size_t confirmed_size() const {
        return confirmed_;
    }
    [[nodiscard]] bool prepared_final() const {
        return state_ == TransmitState::kPending && confirmed_ + pending_size_ == payload_.size();
    }
    [[nodiscard]] std::uint64_t ready_at() const {
        return ready_at_;
    }
    [[nodiscard]] std::optional<std::uint64_t> flow_deadline() const {
        return state_ == TransmitState::kWaitingFlow ? std::optional{flow_deadline_} : std::nullopt;
    }

  private:
    [[nodiscard]] std::uint8_t first_header(can::Frame& frame) const;
    [[nodiscard]] can::Frame next_frame();
    void begin_flow_wait(std::uint64_t at_us, bool actual_completion);
    void restart_flow_wait(std::uint64_t at_us);
    void continue_flow(const can::Frame& frame, std::uint64_t arrival_us);
    [[nodiscard]] std::uint32_t separation(std::uint8_t encoded);
    std::span<const std::uint8_t> payload_;
    TransmitOptions options_;
    TransmitState state_{TransmitState::kReady};
    TransmitError error_{TransmitError::kNone};
    std::size_t confirmed_{};
    std::size_t pending_size_{};
    std::uint64_t flow_deadline_{};
    std::optional<std::uint64_t> flow_lower_bound_us_;
    std::uint64_t ready_at_{};
    std::uint64_t last_consecutive_us_{};
    std::uint32_t separation_us_{};
    std::uint8_t sequence_{1};
    std::uint8_t block_size_{};
    std::uint8_t block_sent_{};
    bool has_consecutive_{false};
    bool reserved_separation_{false};
};
}
#endif
