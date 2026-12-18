idf_component_register(SRCS "physical_selection.cpp" "runtime.cpp" "bus_lifecycle.cpp" "dispatch.cpp" "endpoint.cpp" "routing.cpp" "transmit.cpp"
    INCLUDE_DIRS "include" REQUIRES can_core esp_common
    PRIV_REQUIRES esp_timer freertos)
