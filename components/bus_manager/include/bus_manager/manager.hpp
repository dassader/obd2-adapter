#ifndef OBD2_BUS_MANAGER_MANAGER_HPP
#define OBD2_BUS_MANAGER_MANAGER_HPP

#include "bus_manager/can_session.hpp"
#include "lin_runtime/runtime.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace obd2::bus {
struct LinPort {
    lin::Runtime runtime;
    std::string_view name;
};
struct Board {
    std::string_view active;
    std::string_view defaults;
    std::string_view pins;
    std::string_view drivers;
    std::string_view (*saved)(){};
    bool (*save)(std::string_view){};
    std::optional<std::uint32_t> (*led_duty)(std::size_t){};
};
class Manager {
  public:
    Manager(std::span<CanPort> can, std::span<LinPort> lin, Board board)
        : can_(can), lin_(lin), board_(board), primary_(can), parallel_(can) {}
    [[nodiscard]] can::Bus& primary() {
        return primary_;
    }
    [[nodiscard]] can::Bus* parallel();
    [[nodiscard]] std::span<const CanPort> can_ports() const {
        return can_;
    }
    [[nodiscard]] std::span<const LinPort> lin_ports() const {
        return lin_;
    }
    [[nodiscard]] const Board& board() const {
        return board_;
    }
    [[nodiscard]] unsigned selected_lin() const {
        return lin_.empty() ? 0 : selected_;
    }
    [[nodiscard]] bool select_lin(unsigned index);
    [[nodiscard]] lin::Runtime* current_lin();
    [[nodiscard]] bool lin_active() const;
    void detach();

  private:
    std::span<CanPort> can_;
    std::span<LinPort> lin_;
    Board board_;
    CanSession primary_;
    CanSession parallel_;
    unsigned selected_{1};
};
}
#endif
