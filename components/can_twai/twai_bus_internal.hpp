#ifndef OBD2_TWAI_BUS_INTERNAL_HPP
#define OBD2_TWAI_BUS_INTERNAL_HPP
#include "can_core/bus.hpp"
#include "can_core/cancellation.hpp"
#include "can_core/transmit_window.hpp"
#include "can_twai/transmit_guard.hpp"
#include "esp_err.h"
#include "esp_twai.h"
#include "esp_twai_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <portmacro.h>
namespace obd2::can::twai_detail {
constexpr UBaseType_t kReceiveQueueDepth = 256;
constexpr std::uint32_t kInitialBitrate = 500000;
constexpr std::uint32_t kMillisecondsPerSecond = 1000;
constexpr std::uint32_t kMicrosecondsPerMillisecond = 1000;
constexpr std::uint32_t kDlcMask = 0xF;
constexpr std::uint32_t kRecoveryPollMs = 10;
struct TransmitCompletion {
    bool success{false};
    std::uint64_t at_us{};
};

TickType_t ticks(std::uint32_t milliseconds);
class Deadline {
  public:
    explicit Deadline(std::uint32_t milliseconds)
        : started_(xTaskGetTickCount()), budget_(ticks(milliseconds)) {}
    [[nodiscard]] TickType_t remaining() const {
        const auto kElapsed = xTaskGetTickCount() - started_;
        return kElapsed >= budget_ ? 0 : budget_ - kElapsed;
    }

  private:
    TickType_t started_;
    TickType_t budget_;
};

struct Pins {
    int tx;
    int rx;
};
class TwaiBus final : public Bus {
  public:
    TwaiBus() = default;
    [[nodiscard]] bool configure(int tx, int rx);
    [[nodiscard]] std::optional<BusCounters> counters() const override {
        return BusCounters{.received = received_frames_.load(),
                           .transmitted = transmitted_frames_.load(),
                           .ack_errors = ack_error_events_.load(),
                           .bit_errors = bit_error_events_.load(),
                           .bus_off = bus_off_events_.load(),
                           .submitted = submitted_frames_.load(),
                           .tx_error_capture = tx_error_capture_.load()};
    }
    [[nodiscard]] std::uint32_t receive_timeout_quantum_us() const override {
        constexpr std::uint32_t kMicrosPerSecond = 1000000;
        return (kMicrosPerSecond + configTICK_RATE_HZ - 1) / configTICK_RATE_HZ;
    }
    [[nodiscard]] std::uint32_t clock_hz() const override;
    BusResult open(const BusOptions& options) override;
    BusResult close() override;
    BusResult abort_transmit() override;
    [[nodiscard]] bool is_open() const override {
        return enabled_ && !close_failed_;
    }
    BusResult send(const Frame& frame, std::uint32_t timeout_ms, bool wait_confirmation,
                   Cancellation* cancellation) override;
    BusResult send_with_options(const Frame& frame, TransmitOptions options,
                                Cancellation* cancellation) override;
    BusResult submit_transmit(const Frame& frame, TransmitOptions options) override;
    std::optional<BusResult> poll_transmit(bool confirmed) override {

        if (!tx_busy_.load() && last_completed_us_ != 0) {
            return BusResult::kOk;
        }
        return transmission_result(confirmed, std::nullopt);
    }
    BusResult receive(Frame& frame, std::uint32_t timeout_ms, Cancellation* cancellation) override;
    [[nodiscard]] std::optional<BusStatus> status() const override;
    void discard_received() override;
    void poll() override;

  private:
    static bool on_error(twai_node_handle_t node, const twai_error_event_data_t* event,
                         void* argument);
    static bool on_state(twai_node_handle_t node, const twai_state_change_event_data_t* event,
                         void* argument);
    bool allocate_queues();
    BusResult wait(QueueHandle_t queue, void* destination, const Deadline& deadline,
                   Cancellation* cancellation);
    BusResult await_transmission(bool confirmation, Cancellation* cancellation,
                                 std::optional<std::uint64_t> stop_at = std::nullopt);
    bool request_abort();
    bool cancel_pending();
    void observe_access(bool confirmation);
    BusResult complete_transmission(const TransmitCompletion& completion);
    std::optional<BusResult> transmission_result(bool confirmation,
                                                 std::optional<std::uint64_t> stop_at);
    [[nodiscard]] std::uint64_t transmit_remaining(std::optional<std::uint64_t> stop_at) const;
    BusResult create_node(const BusOptions& options);
    BusResult configure_node(const BusOptions& options);
    [[nodiscard]] bool idle_tx() const;
    void reset_closed_node();
    static bool on_rx(twai_node_handle_t node, const twai_rx_done_event_data_t* event,
                      void* argument);
    static bool on_tx(twai_node_handle_t node, const twai_tx_done_event_data_t* event,
                      void* argument);
    Pins pins_{.tx = -1, .rx = -1};
    twai_node_handle_t node_{nullptr};
    QueueHandle_t received_{nullptr};
    QueueHandle_t completed_{nullptr};
    Frame tx_storage_{};
    twai_frame_t tx_frame_{};
    std::optional<TransmitWindow> tx_window_;
    std::optional<BusStatus> retained_status_;
    TransmitGuard guard_{};
    std::atomic<bool> tx_busy_{false};
    std::atomic<std::uint32_t> received_frames_{0};
    std::atomic<std::uint32_t> submitted_frames_{0};
    std::atomic<std::uint32_t> tx_error_capture_{0};
    std::atomic<std::uint32_t> transmitted_frames_{0};
    std::atomic<std::uint32_t> ack_error_events_{0};
    std::atomic<bool> tx_fault_{false};
    std::atomic<bool> receive_fault_{false};
    std::atomic<std::uint32_t> bus_off_events_{0};
    std::atomic<std::uint32_t> bit_error_events_{0};

    std::uint64_t tx_attempt_us_{};
    std::atomic<bool> tx_attempted_{false};
    std::atomic<std::uint32_t> lost_frames_;
    std::uint64_t last_completed_us_{};

    bool acceptance_isr_enabled_{false};
    std::uint32_t acceptance_pattern_{};
    std::uint32_t acceptance_mask_{};
    can::ReceiveIdWidth receive_id_width_{can::ReceiveIdWidth::kBoth};
    bool enabled_{false};

    bool close_failed_{false};
    bool recovering_{false};
};

BusResult result(esp_err_t error);
std::optional<std::uint64_t> stop_time(std::uint64_t now, std::optional<std::uint32_t> duration_ms);
std::uint64_t remaining_until(std::optional<std::uint64_t> until, std::uint64_t now);
bool cancelled(Cancellation* cancellation);
}
#endif
