#ifndef OBD2_HOST_RECOVERY_HPP
#define OBD2_HOST_RECOVERY_HPP

#include <chrono>
#include <cstdint>
#include <string_view>

namespace obd2::link::detail {
// Give the redirected launcher a head start over reconnecting tabs.
// This is a routing hint, not an authentication mechanism.
class RecoveryWindow {
  public:
    void reserve(std::uint32_t ticket, std::chrono::microseconds now) {
        constexpr std::chrono::seconds kDuration{10};
        ticket_ = ticket;
        until_ = now + kDuration;
    }
    [[nodiscard]] bool allows(std::uint32_t ticket, std::chrono::microseconds now) const {
        return now >= until_ || ticket == ticket_;
    }
    void clear() {
        until_ = {};
    }

  private:
    std::uint32_t ticket_{};
    std::chrono::microseconds until_{};
};

inline bool recovery_navigation(std::string_view destination, std::string_view purpose,
                                std::string_view mode) {
    return (destination.empty() || destination == "document") && purpose.empty() &&
           (mode.empty() || mode == "navigate");
}
}
#endif
