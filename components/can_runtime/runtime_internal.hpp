#ifndef OBD2_CAN_RUNTIME_INTERNAL_HPP
#define OBD2_CAN_RUNTIME_INTERNAL_HPP

#include "can_core/bus.hpp"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace obd2::can {
constexpr std::size_t kPorts = 2;
constexpr std::size_t kRoutes = 64;
constexpr std::size_t kEndpointRoutes = 20;
constexpr UBaseType_t kReceiveDepth = 256;
constexpr std::uint64_t kMicrosPerMs = 1000;
enum class Operation : std::uint8_t {
    kSelect,
    kOpen,
    kClose,
    kAbort,
    kSend,
    kStatus,
    kDiscard,
    kClaim,
    kRelease,
    kAvailable,
    kCompatible,
    kSharing,
    kConfigure
};
struct Request {
    Operation operation{};
    unsigned physical_index{1};
    PhysicalSelection selection{PhysicalSelection::kIdleOnly};
    BusOptions options{};
    Frame frame{};
    TransmitOptions transmit{};
    Route route{};
    std::uint64_t until{};
    BusResult result{BusResult::kFailure};
    std::optional<BusStatus> status{std::nullopt};
    std::atomic<bool> cancelled{false};
    bool sharing{false};
    std::array<Route, kEndpointRoutes> routes{};
    std::size_t route_count{};
};
class Runtime;
class Endpoint final : public Bus {
  public:
    Endpoint(Runtime& runtime, std::size_t index) : runtime_(&runtime), kIndex(index) {}
    [[nodiscard]] unsigned physical_count() const override;
    BusResult select_physical(unsigned index, PhysicalSelection selection) override;
    [[nodiscard]] bool initialize();
    void release_resources();
    [[nodiscard]] std::uint32_t clock_hz() const override;
    [[nodiscard]] BusResult open(const BusOptions& options) override;
    [[nodiscard]] BusResult close() override;
    [[nodiscard]] BusResult abort_transmit() override;
    [[nodiscard]] std::uint32_t receive_timeout_quantum_us() const override {
        constexpr std::uint32_t kMicrosPerSecond = 1000000;
        return (kMicrosPerSecond + configTICK_RATE_HZ - 1) / configTICK_RATE_HZ;
    }
    [[nodiscard]] bool is_open() const override {
        return open_.load();
    }
    void allow_iso_sharing(bool enabled) override;
    [[nodiscard]] bool route_available(Route route) const override;
    [[nodiscard]] BusResult claim_route(Route route) override;
    void release_route(Route route, std::uint64_t quarantine_until) override;
    [[nodiscard]] bool compatible(const BusOptions& options) const override;
    [[nodiscard]] BusResult configure_routes(std::span<const Route> routes) override;
    [[nodiscard]] BusResult send(const Frame& frame, std::uint32_t timeout_ms,
                                 bool wait_confirmation, Cancellation* cancellation) override;
    [[nodiscard]] BusResult send_with_options(const Frame& frame, TransmitOptions options,
                                              Cancellation* cancellation) override;
    [[nodiscard]] BusResult receive(Frame& frame, std::uint32_t timeout_ms,
                                    Cancellation* cancellation) override;
    [[nodiscard]] std::optional<BusStatus> status() const override;
    void discard_received() override;
    void poll() override;
    [[nodiscard]] bool periodic_allowed() const override;
    [[nodiscard]] bool has_companion() const override;

  private:
    friend class Runtime;
    [[nodiscard]] BusResult exchange(Request& request, Cancellation* cancellation = nullptr) const;
    std::optional<BusResult> receive_readiness(Cancellation* cancellation);
    Runtime* runtime_;
    const std::size_t kIndex;
    mutable SemaphoreHandle_t mutex_{nullptr};
    mutable SemaphoreHandle_t replied_{nullptr};
    QueueHandle_t received_{nullptr};
    std::atomic<bool> open_{false};
    std::atomic<BusResult> receive_error_{BusResult::kOk};

    BusOptions options_{};
    BusStatus status_{};
    std::uint32_t epoch_{1};
    bool sharing_{false};
    std::array<Route, kEndpointRoutes> configured_{};
    std::size_t configured_count_{};
};
struct Envelope {
    std::size_t port{};
    Request* request{};
};
struct Reservation {
    Route route{};
    std::size_t port{};
    std::uint16_t references{};
    std::uint64_t until{};
};
struct Transmission {
    Request* request{};
    Frame frame{};
    TransmitOptions options{};
    std::uint64_t admitted_us{};
    std::uint32_t epoch{};
};
struct Pending {
    std::size_t port{};
    Transmission work{};
    bool answered{false};
};
class Runtime final {
  public:
    Runtime() = default;
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    Runtime(Runtime&&) = delete;
    Runtime& operator=(Runtime&&) = delete;
    ~Runtime() = default;
    [[nodiscard]] esp_err_t start(Bus& physical);
    [[nodiscard]] Bus& port(std::size_t index) {
        return ports_.at(index);
    }
    [[nodiscard]] bool post(Envelope envelope);
    void wake() const;
    [[nodiscard]] bool companion_active(std::size_t index) const {
        return ports_.at((index + 1) % kPorts).is_open();
    }
    [[nodiscard]] bool tp_active() const {
        return ports_.back().is_open();
    }
    [[nodiscard]] unsigned physical_count() const {
        return physical_->physical_count();
    }
    [[nodiscard]] std::uint32_t frequency() const {
        return frequency_.load();
    }

  private:
    static void run(void* argument);
    static void tick(void* argument);
    [[nodiscard]] esp_err_t initialize_resources();
    void release_startup();
    void loop();
    void dispatch(Envelope envelope);
    [[nodiscard]] BusResult apply(std::size_t port, Request& request);
    static void answer(Endpoint& endpoint, Request& request, BusResult result);
    [[nodiscard]] bool compatible(std::size_t port, const BusOptions& options) const;
    [[nodiscard]] BusResult open(std::size_t port, const BusOptions& options);
    [[nodiscard]] BusResult close(std::size_t port);
    [[nodiscard]] BusResult abort(std::size_t port);
    [[nodiscard]] bool available(std::size_t port, Route route) const;
    [[nodiscard]] BusResult claim(std::size_t port, Route route);
    void release(std::size_t port, Route route, std::uint64_t until);
    [[nodiscard]] BusResult configure(std::size_t port, std::span<const Route> routes);
    void route_receive();
    [[nodiscard]] bool receive_one();
    [[nodiscard]] BusResult claim_routes(std::size_t port, std::span<const Route> routes);
    void release_routes(std::size_t port, std::span<const Route> routes);
    void deliver(const Frame& frame);
    void receive_error(BusResult result);
    void publish_status();
    void read_status(std::size_t port, Request& request);
    void poll_transmit();
    void publish_access();
    void schedule();
    void expire_waiting();
    [[nodiscard]] bool waiting_cancelled(std::size_t port, const Transmission& work) const;
    [[nodiscard]] bool control_precedes(std::size_t port, const Transmission& work) const;
    [[nodiscard]] std::optional<BusResult> waiting_result(std::size_t port,
                                                          const Transmission& work) const;
    void submit(std::size_t port);
    void finish_transmit(BusResult result);
    void fault(BusResult result);
    [[nodiscard]] bool accepts(std::size_t port, const Frame& frame) const;
    [[nodiscard]] std::optional<std::size_t> owner(Route route) const;
    [[nodiscard]] BusResult select_physical(std::size_t port, const Request& request);
    [[nodiscard]] bool selection_routes_busy(std::size_t port, PhysicalSelection selection) const;
    [[nodiscard]] bool any_open() const;
    [[nodiscard]] static std::uint64_t now();
    Bus* physical_{nullptr};
    std::atomic<std::uint32_t> frequency_;
    QueueHandle_t commands_{nullptr};
    TaskHandle_t worker_{nullptr};
    esp_timer_handle_t timer_{nullptr};
    std::array<Endpoint, kPorts> ports_{Endpoint{*this, 0}, Endpoint{*this, 1}};
    std::array<Reservation, kRoutes> routes_{};
    std::array<std::optional<Transmission>, kPorts> waiting_{};
    std::optional<Pending> pending_;
    std::optional<BusOptions> physical_options_;
    bool faulted_{false};
    BusResult fault_result_{BusResult::kFailure};
    std::size_t next_port_{};
};
}
#endif
