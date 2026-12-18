#ifndef OBD2_HOST_DISCOVERY_HPP
#define OBD2_HOST_DISCOVERY_HPP
namespace obd2::link {
[[nodiscard]] bool take_hostname_change();
void refresh_discovery();
void stop_discovery();
}
#endif
