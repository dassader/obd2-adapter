#ifndef OBD2_CAN_TWAI_ACCESS_H
#define OBD2_CAN_TWAI_ACCESS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint32_t obd2_twai_error_capture(int tx_gpio);

bool obd2_twai_access_available(int tx_gpio);

bool obd2_twai_abort_pending(int tx_gpio);
#ifdef __cplusplus
}
#endif
#endif
