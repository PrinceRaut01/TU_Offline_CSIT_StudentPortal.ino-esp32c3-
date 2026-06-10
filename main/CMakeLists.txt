idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES
        wifi_manager
        dns_server
        storage_manager
        event_logger
        stats_manager
        oled_manager
        http_server
        nvs_flash
        esp_event
)
