idf_component_register(
    SRCS
        "command_service.cpp"
        "bus_commands.cpp"
        "identity_settings.cpp"
        "app_settings.cpp"
        "can2_session.cpp"
        "command_transport.cpp"
        "wireless_commands.cpp"
        "wifi_scan_command.cpp"
        "ota_commands.cpp"
        "command_stream.cpp"
        "device_clock.cpp"
        "tp_service.cpp"
        "tp_service_startup.cpp"
        "tp_service_runtime.cpp"
        "tp_reply.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_common can_core bus_manager
    PRIV_REQUIRES lin_commands lwip ota_update esp_system host_link can_runtime cmd_core config_nvs esp_timer esp_rom freertos log tp20_core
)
