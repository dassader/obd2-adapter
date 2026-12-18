idf_component_register(SRCS "schedule.cpp" "schedule_results.cpp" INCLUDE_DIRS "include"
    REQUIRES lin_core PRIV_REQUIRES esp_timer freertos)
