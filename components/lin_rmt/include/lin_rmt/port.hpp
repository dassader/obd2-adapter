#ifndef OBD2_LIN_RMT_PORT_HPP
#define OBD2_LIN_RMT_PORT_HPP
#include "lin_core/bus.hpp"

#include <cstddef>
namespace obd2::lin {
[[nodiscard]] Bus* rmt_bus(std::size_t slot, int tx, int rx);
}
#endif
