#ifndef OBD2_COMMAND_SERVICE_HPP
#define OBD2_COMMAND_SERVICE_HPP

#include "bus_manager/manager.hpp"
#include "esp_err.h"

namespace obd2 {
namespace cmd {
struct PeriodicPolicy;
}

[[nodiscard]] esp_err_t start_command_service(bus::Manager& manager,
                                              const cmd::PeriodicPolicy* periodic_policy);
}

#endif
