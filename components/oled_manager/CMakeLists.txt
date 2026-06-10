idf_component_register(
    SRCS "oled_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES freertos driver esp_timer stats_manager event_logger storage_manager
)
