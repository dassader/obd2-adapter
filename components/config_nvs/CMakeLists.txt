idf_component_register(SRCS "app_list.cpp" "protocol_store.cpp" "nvs_store.cpp" "user_byte.cpp" "initialize.cpp" "settings_namespace.cpp" INCLUDE_DIRS "include"
    REQUIRES config_core esp_common PRIV_REQUIRES nvs_flash)
