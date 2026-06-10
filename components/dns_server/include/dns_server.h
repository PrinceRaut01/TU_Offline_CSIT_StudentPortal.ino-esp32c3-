#pragma once
#include "esp_err.h"

// Starts a background FreeRTOS task that listens on UDP port 53.
// Every DNS query (A record or otherwise) is answered with the ESP32's AP IP,
// which causes the phone/laptop to open the captive portal browser automatically.
esp_err_t dns_server_start(void);

// Stop the DNS server task
void dns_server_stop(void);
