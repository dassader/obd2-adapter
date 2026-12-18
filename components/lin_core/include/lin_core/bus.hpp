#ifndef OBD2_LIN_CORE_BUS_HPP
#define OBD2_LIN_CORE_BUS_HPP
#include "lin_core/frame.hpp"
namespace obd2::lin {
struct Capabilities {
    unsigned min_baud{};
    unsigned max_baud{};
    bool master{};
    bool slave{};
};
class Connection {
  public:
    using Current = std::uint32_t (*)();
    Connection() = default;
    Connection(std::uint32_t epoch, Current current) : epoch_(epoch), current_(current) {}
    [[nodiscard]] bool valid() const {
        return epoch_ != 0 && current_ != nullptr && current_() == epoch_;
    }

  private:
    std::uint32_t epoch_{};
    Current current_{};
};
enum class Result : std::uint8_t { kOk, kError, kNoData, kPartial, kChecksum, kOverflow };
class Bus {
  public:
    Bus() = default;
    virtual ~Bus() = default;
    Bus(const Bus&) = delete;
    Bus& operator=(const Bus&) = delete;
    Bus(Bus&&) = delete;
    Bus& operator=(Bus&&) = delete;
    [[nodiscard]] virtual Capabilities capabilities() const = 0;
    [[nodiscard]] virtual bool open(Role role, unsigned baud, Connection connection) = 0;
    virtual void close() = 0;
    [[nodiscard]] virtual Result transfer(Frame& frame) = 0;
    virtual void register_frame(const Frame& frame) = 0;
    [[nodiscard]] virtual std::optional<Frame> dequeue() = 0;
};
}
#endif
