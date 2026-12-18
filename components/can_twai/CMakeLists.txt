idf_component_register(SRCS "twai_bus.cpp" "physical_ports.cpp" "twai_send.cpp" "twai_transmission.cpp" "twai_receive.cpp" "twai_callbacks.cpp" "lifecycle.cpp" "hardware_limits.c" "access.c" INCLUDE_DIRS "include"
    REQUIRES can_core PRIV_REQUIRES esp_driver_gpio esp_driver_twai esp_hal_twai esp_hal_gpio esp_hw_support esp_timer freertos)
