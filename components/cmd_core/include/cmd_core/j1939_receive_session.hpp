#ifndef OBD2_J1939_RECEIVE_SESSION_HPP
#define OBD2_J1939_RECEIVE_SESSION_HPP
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
struct ReceiveOptions {
    std::uint8_t local_address{};
    std::uint8_t peer_address{};
    std::uint8_t max_packets_per_cts{kMaximumPackets};

    bool passive{false};

    bool controls_enabled{true};
    ReceiveTiming timing{};
};

using ReceiveAllocate = void* (*)(std::size_t);

enum class ReceiveState : std::uint8_t {
    kIdle,
    kReceivingBam,
    kReceivingCmdt,
    kComplete,
    kAborted
};

enum class ReceiveEvent : std::uint8_t {
    kIgnored,
    kStarted,
    kProgress,
    kComplete,
    kAborted,
    kOverflow,
    kSequenceError,
    kMalformed,
    kTimeout
};

class ReceiveSession final {
  public:
    explicit ReceiveSession(ReceiveOptions options, ReceiveAllocate allocate = std::malloc);
    ReceiveSession(const ReceiveSession&) = delete;
    ReceiveSession& operator=(const ReceiveSession&) = delete;
    ReceiveSession(ReceiveSession&&) = delete;
    ReceiveSession& operator=(ReceiveSession&&) = delete;
    ~ReceiveSession();

    [[nodiscard]] ReceiveEvent accept(const can::Frame& frame, std::uint64_t arrival_us);

    void response_confirmed(std::uint64_t at_us);
    [[nodiscard]] std::optional<can::Frame> take_response();
    [[nodiscard]] std::optional<std::uint64_t> next_deadline_us() const;
    [[nodiscard]] ReceiveEvent expire(std::uint64_t now_us);
    void cancel(std::uint8_t abort_reason, std::uint64_t at_us);

    [[nodiscard]] bool release();

    [[nodiscard]] ReceiveState state() const {
        return state_;
    }

    [[nodiscard]] bool occupied() const noexcept;
    [[nodiscard]] Pgn pgn() const {
        return pgn_;
    }
    [[nodiscard]] std::uint8_t priority() const {
        return priority_;
    }
    [[nodiscard]] std::span<const std::uint8_t> payload() const;

  private:
    struct FreeDeleter {
        void operator()(std::uint8_t* data) const noexcept;
    };
    using Buffer = std::unique_ptr<std::uint8_t, FreeDeleter>;
    struct PendingControl;
    struct PendingControlDeleter {
        void operator()(PendingControl* control) const;
    };
    using OwnedPendingControl = std::unique_ptr<PendingControl, PendingControlDeleter>;
    struct ResponsePolicy {
        std::uint64_t deadline{};
        bool advances_deadline{};
        bool affects_session{};
    };
    struct AbortTrigger {
        std::uint8_t reason{};
        std::uint64_t at_us{};
    };
    struct PendingControl {
        can::Frame frame;
        ResponsePolicy policy;
        OwnedPendingControl next;
    };

    [[nodiscard]] bool valid_reception(const ControlFrame& frame, bool bam,
                                       std::uint32_t timeout) const;
    [[nodiscard]] ReceiveEvent allocation_failed(const ControlFrame& frame, bool bam,
                                                 std::uint64_t arrival_us);
    [[nodiscard]] bool accepts_source(const CanIdFields& id,
                                      const std::optional<ControlFrame>& control) const noexcept;
    [[nodiscard]] ReceiveEvent control(const can::Frame& frame, std::uint64_t arrival_us);
    [[nodiscard]] bool accepts_control_source(const ControlFrame& control,
                                              bool reverse) const noexcept;
    [[nodiscard]] ReceiveEvent begin_announcement(const ControlFrame& control,
                                                  std::uint64_t arrival_us);
    [[nodiscard]] ReceiveEvent handle_abort(const ControlFrame& control, bool reverse,
                                            std::uint64_t arrival_us);
    [[nodiscard]] ReceiveEvent data(const can::Frame& frame, const CanIdFields& id,
                                    std::uint64_t arrival_us);
    [[nodiscard]] bool enqueue_response(can::Frame frame, const ResponsePolicy& policy);
    [[nodiscard]] bool
    accepts_control_destination(const std::optional<ControlFrame>& control) const noexcept;
    [[nodiscard]] bool accepts_reverse_control(const ControlFrame& control) const noexcept;
    [[nodiscard]] bool accepts_data_destination(const CanIdFields& id) const noexcept;
    [[nodiscard]] ReceiveEvent observe_cts(const ControlFrame& control, std::uint64_t arrival_us);
    [[nodiscard]] std::optional<ReceiveEvent> reject_announcement(const ControlFrame& control,
                                                                  std::uint64_t arrival_us);
    [[nodiscard]] bool queue_rejection(const ControlFrame& requested, std::uint64_t arrival_us);
    [[nodiscard]] bool expire_pending_controls(std::uint64_t now_us);
    [[nodiscard]] bool expire_current_response(std::uint64_t now_us);
    void clear_session_responses();
    void clear_pending_controls();
    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] bool has_session_response() const noexcept;
    [[nodiscard]] bool sends_controls() const noexcept;
    [[nodiscard]] std::uint8_t expected_sequence() const noexcept;
    [[nodiscard]] ReceiveEvent sequence_error(std::uint64_t arrival_us);
    [[nodiscard]] ReceiveEvent append_data(const DataFrame& data, std::uint64_t arrival_us);
    [[nodiscard]] ReceiveEvent complete(std::uint64_t arrival_us);
    [[nodiscard]] bool advance_block(std::uint64_t arrival_us);
    [[nodiscard]] ReceiveEvent begin(const ControlFrame& frame, bool bam, std::uint64_t arrival_us);
    [[nodiscard]] SessionAddress response_address() const;
    [[nodiscard]] std::uint32_t data_timeout_ms() const noexcept;
    [[nodiscard]] bool queue_cts(std::uint64_t at_us);
    [[nodiscard]] bool queue_eoma(std::uint64_t at_us);
    void queue_abort(const AbortTrigger& trigger);
    void abort_receive(std::optional<std::uint8_t> reason, std::uint64_t at_us);
    void reset();

    ReceiveOptions options_;
    ReceiveAllocate allocate_;
    Buffer buffer_;
    std::size_t buffer_size_{};
    std::size_t received_bytes_{};
    std::uint16_t total_packets_{};
    std::uint16_t received_packets_{};
    std::uint16_t block_remaining_{};
    std::uint8_t peer_max_packets_{kMaximumPackets};
    ObservedCtsWindow passive_window_;
    Pgn pgn_{};
    std::uint8_t priority_{};
    ReceiveState state_{ReceiveState::kIdle};
    std::optional<std::uint64_t> deadline_;
    std::optional<can::Frame> response_;
    OwnedPendingControl pending_controls_;
    std::optional<std::uint64_t> response_deadline_;
    bool response_awaiting_confirmation_{};
    bool response_taken_{};
    bool response_advances_deadline_{};
    bool response_affects_session_{true};
    bool cmdt_{};
};
}
#endif
