idf_component_register(
    SRCS "stats_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES freertos esp_timer json
)
