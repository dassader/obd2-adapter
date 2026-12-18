idf_component_register(SRCS "port.cpp" "master.cpp" "slave.cpp" "header.cpp" "slave_receiver.cpp"
    "pulse_encoder.cpp" "pulse_decoder.cpp" "pulse_tx.cpp" "pulse_rx.cpp"
    INCLUDE_DIRS "include" REQUIRES lin_core
    PRIV_REQUIRES esp_driver_rmt esp_driver_mcpwm esp_driver_gpio esp_timer freertos)
