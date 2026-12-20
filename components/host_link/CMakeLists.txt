idf_component_register(
    SRCS "remote_settings.cpp" "remote_client.cpp" "web_server.cpp" "disconnect.cpp" "access_point.cpp" "wifi_tcp.cpp" "wifi_clients.cpp" "wifi_scan.cpp" "wifi_radio.cpp" "wifi_lifecycle.cpp" "wifi_state.cpp" "wireless.cpp" "credentials.cpp" "discovery.cpp" "hostname.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES tcp_transport mbedtls config_nvs esp_rom heap espressif__mdns esp_hw_support esp_http_server esp_wifi esp_netif esp_event esp_timer freertos nvs_flash lwip)

# Static gzip for the Apps and Settings iframe.
set(packer "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/pack_web.sh")
set(SETTINGS_URL "https://dassader.github.io/obd2-adapter-settings/" CACHE STRING "Public directory containing settings.js")
if(NOT SETTINGS_URL MATCHES "^https?://[^?#]+/$")
    message(FATAL_ERROR "SETTINGS_URL must be an HTTP(S) directory URL ending with /")
endif()
set(OFFLINE_SETTINGS "" CACHE FILEPATH "Optional local settings.js to embed for offline setup")
set(app "${CMAKE_CURRENT_BINARY_DIR}/app.html.pack")
add_custom_command(OUTPUT "${app}"
    COMMAND bash "${packer}" "${CMAKE_CURRENT_SOURCE_DIR}/index.html" "${app}" "${SETTINGS_URL}" "${OFFLINE_SETTINGS}"
    DEPENDS index.html "${packer}" "${OFFLINE_SETTINGS}"
    VERBATIM)
target_add_binary_data(${COMPONENT_LIB} "${app}" BINARY)
