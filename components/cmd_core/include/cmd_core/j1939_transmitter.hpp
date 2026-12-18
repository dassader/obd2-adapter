#ifndef OBD2_J1939_TRANSMITTER_HPP
#define OBD2_J1939_TRANSMITTER_HPP
#include "can_core/bus.hpp"
#include "cmd_core/j1939_pgn.hpp"
#include "cmd_core/j1939_transport_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>

namespace obd2::j1939 {
struct TransmitTiming {

    std::uint32_t bam_interval_ms{kDefaultBamIntervalMs};

    std::uint32_t tr_timeout_ms{kDefaultTrTimeoutMs};

    std::uint32_t cts_ack_timeout_ms{kDefaultCtsAckTimeoutMs};

    std::uint32_t cts_zero_timeout_ms{kDefaultCtsZeroTimeoutMs};
};

struct TransmitOptions {
    std::uint8_t source{};
    std::uint8_t destination{kBroadcastAddress};
    std::uint8_t priority{};
    Pgn pgn{};
    std::uint8_t max_packets_per_cts{kMaximumPackets};
    TransmitTiming timing{};
};

enum class TransmitState : std::uint8_t {
    kReady,
    kPending,
    kWaitingCts,
    kWaitingEoma,
    kComplete,
    kAborted
};

enum class TransmitError : std::uint8_t {
    kNone,
    kInvalidRequest,
    kTimeout,
    kPeerAbort,
    kProtocolError,
    kCancelled
};

class Transmitter final {
  public:
    Transmitter(std::span<const std::uint8_t> payload, TransmitOptions options);
    Transmitter(const Transmitter&) = delete;
    Transmitter& operator=(const Transmitter&) = delete;
    Transmitter(Transmitter&&) = delete;
    Transmitter& operator=(Transmitter&&) = delete;
    ~Transmitter() = default;

    [[nodiscard]] std::optional<can::Frame> prepare(std::uint64_t now_us);
    void confirmed(std::uint64_t at_us, bool actual_completion = true);

    void final_confirmation(std::uint64_t at_us, bool actual_completion);
    void accept_control(const ControlFrame& frame, std::uint64_t arrival_us);
    void expire(std::uint64_t now_us);

    void abort(TransmitError reason);

    void cancel(std::uint8_t abort_reason = kAbortResource);
    [[nodiscard]] std::optional<can::Frame> take_abort_frame();

    [[nodiscard]] TransmitState state() const {
        return state_;
    }
    [[nodiscard]] TransmitError error() const {
        return error_;
    }
    [[nodiscard]] std::optional<std::uint64_t> next_deadline_us() const;
    [[nodiscard]] std::uint64_t ready_at() const {
        return ready_at_;
    }
    [[nodiscard]] bool prepared_final() const {
        return state_ == TransmitState::kPending && !pending_announcement_ &&
               next_packet_ == total_packets_;
    }

  private:
    [[nodiscard]] bool valid_request() const;
    [[nodiscard]] SessionAddress transport_address() const;
    [[nodiscard]] std::optional<can::Frame> announcement() const;
    [[nodiscard]] std::optional<can::Frame> data_frame() const;
    [[nodiscard]] std::optional<can::Frame> abort_frame(std::uint8_t reason) const;
    void finish_announcement(std::uint64_t at_us);
    void finish_data(std::uint64_t at_us);
    [[nodiscard]] bool accept_cts_sequence(std::uint8_t next);
    void handle_cts(const ControlFrame& frame, std::uint64_t arrival_us);
    void handle_eoma(const ControlFrame& frame);
    void abort_session(TransmitError error, std::optional<std::uint8_t> reason);

    std::span<const std::uint8_t> payload_;
    TransmitOptions options_;
    TransmitState state_{TransmitState::kReady};
    TransmitError error_{TransmitError::kNone};
    std::optional<can::Frame> abort_frame_;
    std::optional<std::uint64_t> deadline_;
    std::uint64_t ready_at_{};
    std::optional<std::uint64_t> pending_deadline_;
    std::optional<std::uint64_t> gap_deadline_;
    std::optional<std::uint64_t> control_lower_bound_us_;
    std::uint16_t message_size_{};
    std::uint16_t total_packets_{};
    std::uint16_t next_packet_{1};
    std::uint16_t highest_transmitted_packet_{};
    std::uint16_t retry_window_start_{1};
    std::uint8_t cts_retries_{};
    std::uint16_t block_remaining_{};
    bool announced_{};
    bool bam_{};
    bool pending_announcement_{};
};

}
#endif
