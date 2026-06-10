idf_component_register(
    SRCS "http_server.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_http_server
        storage_manager
        html_renderer
        pdf_manager
        csv_manager
        event_logger
        stats_manager
        oled_manager
)
