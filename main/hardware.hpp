#ifndef OBD2_HARDWARE_HPP
#define OBD2_HARDWARE_HPP
#include "bus_manager/manager.hpp"
namespace obd2::board {
[[nodiscard]] bus::Manager* initialize_hardware();
}
#endif
