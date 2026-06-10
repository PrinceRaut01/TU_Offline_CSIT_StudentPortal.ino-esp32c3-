idf_component_register(
    SRCS "html_renderer.c"
    INCLUDE_DIRS "include"
    REQUIRES storage_manager stats_manager esp_timer
)
