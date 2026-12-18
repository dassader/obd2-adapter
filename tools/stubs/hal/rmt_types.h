#pragma once
#include <stdint.h>
// Host-side layout used by the pulse codec. Only the raw symbol is accessed.
struct rmt_symbol_word_t {
    uint32_t val;
};
