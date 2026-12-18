#ifndef OBD2_LIN_BUS_PULSE_HPP
#define OBD2_LIN_BUS_PULSE_HPP
#include "hal/rmt_types.h"
#include "lin_core/bus.hpp"
#include "lin_core/frame.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace obd2::lin::rmt {
inline constexpr std::size_t kSymbolCapacity = 64;
using Symbols = std::array<rmt_symbol_word_t, kSymbolCapacity>;
[[nodiscard]] unsigned pulse_clock(unsigned baud);
struct Timing {
    unsigned clock;
    unsigned baud;
};
[[nodiscard]] std::size_t encode(Symbols& symbols, const Frame& frame, Timing timing, bool header);
[[nodiscard]] Result decode(std::span<const rmt_symbol_word_t> symbols, Frame& frame,
                            unsigned baud);
}
#endif
