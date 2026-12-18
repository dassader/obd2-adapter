#ifndef OBD2_TWAI_CAPTURE_HAL_H
#define OBD2_TWAI_CAPTURE_HAL_H

// Included only in ESP-IDF's twai_hal_v1.c. Its public error callback omits
// the direction and segment. Save the decoded fields before returning from
// the original read, which also rearms the hardware for the next error.
#include "hal/twai_ll.h"
#include "soc/soc_caps.h"

#include <stdint.h>

static_assert(SOC_TWAI_CONTROLLER_NUM == 2);
static uint32_t captures[SOC_TWAI_CONTROLLER_NUM];

static inline unsigned capture_index(const twai_dev_t* hw) {
    return hw == TWAI_LL_GET_HW(0) ? 0U : 1U;
}

uint32_t obd2_twai_hal_capture(const twai_dev_t* hw);
uint32_t obd2_twai_hal_capture(const twai_dev_t* hw) {
    return captures[capture_index(hw)];
}

static inline void capture_error(twai_dev_t* hw, twai_ll_err_type_t* type, twai_ll_err_dir_t* dir,
                                 twai_ll_err_seg_t* seg) {
    twai_ll_parse_err_code_cap(hw, type, dir, seg);
    captures[capture_index(hw)] = ((uint32_t)*type << 6U) | ((uint32_t)*dir << 5U) | (uint32_t)*seg;
}

#define twai_ll_parse_err_code_cap capture_error
#endif
