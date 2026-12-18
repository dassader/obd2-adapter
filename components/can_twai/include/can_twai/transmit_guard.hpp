#ifndef OBD2_TWAI_TRANSMIT_GUARD_HPP
#define OBD2_TWAI_TRANSMIT_GUARD_HPP

#include <atomic>

namespace obd2::can::twai_detail {
// An abort or error overrides a late hardware completion for this submission.
class TransmitGuard {
  public:
    void begin() {
        cancelled_ = false;
    }
    void cancel() {
        cancelled_ = true;
    }
    [[nodiscard]] bool completed(bool hardware_success) const {
        return hardware_success && !cancelled_.load();
    }

  private:
    std::atomic<bool> cancelled_{false};
};
}
#endif
