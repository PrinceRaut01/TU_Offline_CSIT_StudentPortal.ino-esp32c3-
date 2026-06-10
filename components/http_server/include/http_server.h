#pragma once
#include "esp_err.h"

// Starts the ESP-IDF HTTP server and registers all route handlers.
// Call after wifi_manager_init() and storage_init().
esp_err_t http_server_start(void);

// Gracefully stop the server
void http_server_stop(void);
