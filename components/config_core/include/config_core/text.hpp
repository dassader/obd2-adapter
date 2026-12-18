#ifndef OBD2_CONFIG_CORE_TEXT_HPP
#define OBD2_CONFIG_CORE_TEXT_HPP

#include <string_view>

namespace obd2::config {
[[nodiscard]] bool printable_utf8(std::string_view bytes) noexcept;
}
#endif
