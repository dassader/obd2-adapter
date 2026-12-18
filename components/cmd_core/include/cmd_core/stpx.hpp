#ifndef OBD2_CMD_CORE_STPX_HPP
#define OBD2_CMD_CORE_STPX_HPP

#include "can_core/bus.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace obd2::cmd {
struct StpxParameters {
    std::optional<can::Route> header;
    std::optional<std::uint32_t> length;
    std::optional<std::uint16_t> timeout_ms;
    std::optional<std::uint8_t> responses;
    std::optional<std::uint8_t> extension;
    std::string_view data;
};
[[nodiscard]] std::optional<StpxParameters> parse_stpx(std::string_view token);
}
#endif
