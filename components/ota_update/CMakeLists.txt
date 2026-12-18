idf_component_register(SRCS "update.cpp" "verify.cpp"
    INCLUDE_DIRS "include"
    REQUIRES app_update esp_partition
    PRIV_REQUIRES mbedtls esp_app_format)
target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE
    "$<TARGET_PROPERTY:tfpsacrypto,INTERFACE_INCLUDE_DIRECTORIES>"
    "$<TARGET_PROPERTY:builtin,INTERFACE_INCLUDE_DIRECTORIES>")
