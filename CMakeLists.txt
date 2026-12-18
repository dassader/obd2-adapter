cmake_minimum_required(VERSION 3.22)

set(IDF_TARGET "esp32c6" CACHE STRING "Target chip")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(obd2_adapter VERSION 0.1.0)

if(NOT IDF_TARGET STREQUAL "esp32c6")
    message(FATAL_ERROR "This project targets ESP32-C6")
endif()
if(NOT IDF_VERSION_MAJOR EQUAL 6 OR NOT IDF_VERSION_MINOR EQUAL 1)
    message(FATAL_ERROR "Use the pinned ESP-IDF v6.1; run make setup")
endif()

if(NOT CONFIG_ESPTOOLPY_FLASHSIZE_4MB OR NOT CONFIG_PARTITION_TABLE_CUSTOM OR
   NOT CONFIG_PARTITION_TABLE_CUSTOM_FILENAME STREQUAL "partitions.csv")
    message(FATAL_ERROR
        "Use 4 MiB flash and the custom partitions.csv OTA table; update the cached sdkconfig or configure a fresh build")
endif()

if(CONFIG_HEAP_ABORT_WHEN_ALLOCATION_FAILS)
    message(FATAL_ERROR "Disable heap allocation aborts: filter commands must return OUT OF MEMORY")
endif()

if(NOT CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE)
    message(FATAL_ERROR "Enable CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE for OTA recovery")
endif()

include(cmake/EspIdfTsens.cmake)
obd2_bound_tsens_settling_delay()

# Only the HAL's first read sees the original error code on ESP32-C6.
idf_component_get_property(twai_dir esp_hal_twai COMPONENT_DIR)
idf_component_get_property(twai_lib esp_hal_twai COMPONENT_LIB)
set_property(SOURCE "${twai_dir}/twai_hal_v1.c" TARGET_DIRECTORY ${twai_lib}
    APPEND PROPERTY COMPILE_OPTIONS
    "-include${PROJECT_DIR}/components/can_twai/capture_hal.h")

# Only the SoftAP runs a DHCP server. Leave the station DHCP client untouched.
idf_component_get_property(lwip_dir lwip COMPONENT_DIR)
idf_component_get_property(lwip_lib lwip COMPONENT_LIB)
set_property(SOURCE "${lwip_dir}/apps/dhcpserver/dhcpserver.c" TARGET_DIRECTORY ${lwip_lib}
    APPEND PROPERTY COMPILE_DEFINITIONS
    "ESP_IDF_LWIP_HOOK_FILENAME=\"${PROJECT_DIR}/components/host_link/ap_dhcp.h\"")

# Apply project policy to every local component, including future components.
# Vendor SDK and managed components keep their own compiler policy.
include(cmake/StrictWarnings.cmake)
idf_build_get_property(obd2_components BUILD_COMPONENTS)
foreach(component IN LISTS obd2_components)
    idf_component_get_property(component_dir ${component} COMPONENT_DIR)
    idf_component_get_property(component_lib ${component} COMPONENT_LIB)
    cmake_path(IS_PREFIX PROJECT_DIR "${component_dir}" NORMALIZE is_local)
    if(is_local AND NOT component_dir MATCHES "/managed_components/")
        get_target_property(component_type ${component_lib} TYPE)
        if(NOT component_type STREQUAL "INTERFACE_LIBRARY")
            obd2_strict_warnings(${component_lib})
            set_property(TARGET ${component_lib} PROPERTY OBD2_STRICT_CODE ON)
        endif()
    else()
        # Evaluate the condition in the consuming target's context. Only our
        # code treats SDK headers as system headers; SDK include_next order
        # and declared component dependencies remain intact.
        get_target_property(vendor_includes ${component_lib} INTERFACE_INCLUDE_DIRECTORIES)
        if(vendor_includes)
            set_property(TARGET ${component_lib} APPEND PROPERTY
                INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
                "$<$<BOOL:$<TARGET_PROPERTY:OBD2_STRICT_CODE>>:${vendor_includes}>")
        endif()
    endif()
endforeach()
