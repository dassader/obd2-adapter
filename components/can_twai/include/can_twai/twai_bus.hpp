#ifndef OBD2_CAN_TWAI_TWAI_BUS_HPP
#define OBD2_CAN_TWAI_TWAI_BUS_HPP
#include "can_core/bus.hpp"

#include <cstddef>

namespace obd2::can {
// Construct one fixed-pin driver per physical connector at boot.
[[nodiscard]] Bus* twai_bus(std::size_t slot, int tx, int rx);
}
#endif
