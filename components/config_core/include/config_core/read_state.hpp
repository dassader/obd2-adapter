#ifndef OBD2_CONFIG_CORE_READ_STATE_HPP
#define OBD2_CONFIG_CORE_READ_STATE_HPP
#include <cstdint>
namespace obd2::config {
enum class ReadState : std::uint8_t { kUnset, kPresent, kUnavailable };
}
#endif
