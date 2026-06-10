idf_component_register(
    SRCS "event_logger.c"
    INCLUDE_DIRS "include"
    REQUIRES freertos esp_timer
)
