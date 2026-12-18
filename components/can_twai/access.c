#include "can_twai/access.h"

#include "hal/gpio_ll.h"
#include "hal/gpio_types.h"
#include "hal/twai_ll.h"
#include "hal/twai_periph.h"
#include "soc/gpio_struct.h"
#include "soc/soc_caps.h"
#include "soc/twai_struct.h"

#include <stdint.h>

static twai_dev_t* hardware_for_gpio(int tx_gpio) {
    if (tx_gpio < 0 || tx_gpio >= SOC_GPIO_PIN_COUNT) {
        return nullptr;
    }
    gpio_io_config_t config = {0};
    gpio_ll_get_io_config(&GPIO, (uint32_t)tx_gpio, &config);
    for (int index = 0; index < SOC_TWAI_CONTROLLER_NUM; ++index) {
        if (config.sig_out != (uint32_t)twai_periph_signals[index].tx_sig) {
            continue;
        }
        return TWAI_LL_GET_HW(index);
    }
    return nullptr;
}

uint32_t obd2_twai_hal_capture(const twai_dev_t* hw);

uint32_t obd2_twai_error_capture(int tx_gpio) {
    const twai_dev_t* hardware = hardware_for_gpio(tx_gpio);
    return hardware == nullptr ? 0U : obd2_twai_hal_capture(hardware);
}

bool obd2_twai_access_available(int tx_gpio) {
    twai_dev_t* hardware = hardware_for_gpio(tx_gpio);
    if (hardware == nullptr) {
        return false;
    }
    if (twai_ll_is_in_reset_mode(hardware)) {
        return false;
    }
    const uint32_t kStatus = twai_ll_get_status(hardware);
    return (bool)((kStatus & TWAI_LL_STATUS_BS) == 0 &&
                  ((kStatus & TWAI_LL_STATUS_TS) != 0 || (kStatus & TWAI_LL_STATUS_RS) == 0));
}

bool obd2_twai_abort_pending(int tx_gpio) {
    twai_dev_t* hardware = hardware_for_gpio(tx_gpio);
    if (hardware == nullptr) {
        return false;
    }
    if (twai_ll_is_in_reset_mode(hardware)) {
        return false;
    }

    twai_ll_set_cmd_abort_tx(hardware);
    return true;
}
