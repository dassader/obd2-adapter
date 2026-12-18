#ifndef OBD2_LIN_RMT_DRIVER_HPP
#define OBD2_LIN_RMT_DRIVER_HPP
#include "driver/mcpwm_cap.h"
#include "driver/rmt_types.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "lin_core/bus.hpp"
#include "pulse.hpp"
#include "soc/gpio_num.h"

#include <atomic>
#include <mutex>
namespace obd2::lin::rmt {
struct Transmitter {
    rmt_channel_handle_t channel{};
    rmt_encoder_handle_t encoder{};
    bool enabled{};
    Symbols symbols{};
};
struct Receiver {
    rmt_channel_handle_t channel{};
    StaticSemaphore_t done_storage{};
    SemaphoreHandle_t done{};
    Symbols symbols{};
    std::size_t count{};
    gpio_num_t pin{};
    bool enabled{};
};
struct Capture {
    mcpwm_cap_timer_handle_t timer{};
    mcpwm_cap_channel_handle_t input{};
    esp_timer_handle_t wakeup{};
    QueueHandle_t queue{};
    unsigned epoch{};

    bool input_enabled{};
};
struct Slave {
    std::array<Frame, kResponse + 1U> registrations{};
    std::mutex lock;
    QueueHandle_t frames{};
    QueueHandle_t edges{};
    StaticSemaphore_t done_storage{};
    SemaphoreHandle_t done{};
    std::atomic<bool> running;
};
enum class EdgeType : std::uint8_t { kLow, kHigh, kWake };
struct Edge {
    std::uint32_t tick{};
    std::uint32_t wall{};
    EdgeType type{};
    unsigned epoch{};
};

class Driver final : public Bus {
  public:
    [[nodiscard]] bool configure(int tx, int rx);
    [[nodiscard]] Capabilities capabilities() const override;
    [[nodiscard]] bool open(Role role, unsigned baud, Connection connection) override;
    void close() override;
    [[nodiscard]] Result transfer(Frame& frame) override;
    void register_frame(const Frame& frame) override;
    [[nodiscard]] std::optional<Frame> dequeue() override;

  private:
    friend class SlaveReceiver;
    static void worker(void* argument);
    [[nodiscard]] bool start_transmitter();
    void stop_transmitter();
    [[nodiscard]] bool transmit(const Frame& frame, unsigned baud, bool header);
    [[nodiscard]] bool start_capture();
    void stop_capture();
    [[nodiscard]] bool arm_capture(unsigned baud);
    [[nodiscard]] Result finish_capture(Frame& frame, unsigned baud);
    void cancel_capture();
    [[nodiscard]] bool start_edges(QueueHandle_t queue);
    void stop_edges();
    [[nodiscard]] bool wake_after(unsigned us) const;
    [[nodiscard]] Frame registration(std::uint8_t id);
    void enqueue(const Frame& frame) const;
    [[nodiscard]] bool start_slave();
    void stop_slave();
    [[nodiscard]] bool idle() const;
    gpio_num_t tx_{GPIO_NUM_NC};
    gpio_num_t rx_{GPIO_NUM_NC};
    Role role_{Role::kClosed};
    unsigned baud_{};
    Connection connection_;
    Transmitter tx_state_{};
    Receiver rx_state_{};
    Slave slave_{};
    Capture capture_{};
};
class SlaveReceiver {
  public:
    explicit SlaveReceiver(Driver& driver) : driver_(&driver) {}
    void event(const Edge& edge);
    void elapsed();
    void reset();

  private:
    enum class Phase : std::uint8_t { kBreak, kDelimiter, kSyncField, kPid, kBody };
    void signal(const Edge& edge);
    void sync(const Edge& edge);
    void serial(const Edge& edge);
    void start_byte(const Edge& edge);
    bool sample(unsigned ticks);
    void complete();
    void identifier(std::uint8_t value);
    Driver* driver_;
    Phase phase_{};
    unsigned epoch_{};
    unsigned previous_{};
    bool low_{};
    bool seen_{};
    unsigned sync_runs_{};
    unsigned nine_ticks_{};
    unsigned baud_{};
    unsigned start_{};
    unsigned wall_{};
    unsigned sample_{};
    unsigned value_{};
    bool level_{};
    bool active_{};
    Frame frame_{};
    std::size_t offset_{};
};
}
#endif
