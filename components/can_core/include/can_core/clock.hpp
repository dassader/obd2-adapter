#ifndef OBD2_CAN_CORE_CLOCK_HPP
#define OBD2_CAN_CORE_CLOCK_HPP
#include <cstdint>
namespace obd2::can {
class Clock {
  public:
    Clock() = default;
    Clock(const Clock&) = delete;
    Clock& operator=(const Clock&) = delete;
    Clock(Clock&&) = delete;
    Clock& operator=(Clock&&) = delete;
    virtual ~Clock() = default;
    [[nodiscard]] virtual std::uint64_t now_us() const = 0;
};
}
#endif
