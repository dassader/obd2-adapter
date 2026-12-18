#ifndef OBD2_LIN_RUNTIME_RUNTIME_HPP
#define OBD2_LIN_RUNTIME_RUNTIME_HPP
#include "lin_core/bus.hpp"

#include <memory>
namespace obd2::lin {
struct Poll {
    Frame frame{};
    std::uint32_t period_ms{};
    std::optional<std::uint32_t> phase_ms;
};
struct PollResult {
    Frame frame{};
    Result status{Result::kError};
    std::uint64_t start_us{};
};
struct PollStats {
    std::uint64_t started{};
    std::uint64_t succeeded{};
    std::uint64_t skipped{};
    std::uint64_t max_late_us{};
};
inline constexpr std::size_t kBatchLimit = 16;
struct PollBatch {
    std::array<PollResult, kBatchLimit> items{};
    std::size_t size{};
    std::uint64_t lost{};
};

struct Scheduler;
class Runtime {
  public:
    Runtime();
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    Runtime(Runtime&&) = delete;
    Runtime& operator=(Runtime&&) = delete;
    void attach(Bus& driver) {
        driver_ = &driver;
    }
    [[nodiscard]] Role role() const {
        return role_;
    }
    [[nodiscard]] unsigned baud() const {
        return baud_;
    }
    [[nodiscard]] Bus& driver() const {
        return *driver_;
    }
    [[nodiscard]] std::string_view open(Role role, unsigned baud, Connection connection);
    void close();
    [[nodiscard]] bool polling() const;
    [[nodiscard]] std::string_view start_polling();
    void stop_polling();
    void clear_schedule();
    void set_poll(const Poll& entry);
    void remove_poll(std::uint8_t id);
    [[nodiscard]] Poll poll_for(std::uint8_t id) const;
    [[nodiscard]] PollStats poll_stats(std::uint8_t id) const;
    [[nodiscard]] bool update_poll(Frame frame);
    void drain_polls(PollBatch& batch, std::size_t limit);
    [[nodiscard]] std::optional<PollResult> pop_poll();

  private:
    Bus* driver_{};
    Role role_{Role::kClosed};
    unsigned baud_{};
    std::unique_ptr<Scheduler> scheduler_;
};
}
#endif
