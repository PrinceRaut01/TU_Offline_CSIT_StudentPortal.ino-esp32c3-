#pragma once
#include "esp_err.h"
#include "esp_netif.h"

// SoftAP settings – change these to customise the network
#define WIFI_SSID      "TU-CSIT-REG"
#define WIFI_PASS      ""            // empty = open network (best for captive portal)
#define WIFI_CHANNEL   6
#define WIFI_MAX_STA   10

// The IP address of the ESP32 on the AP network
#define AP_IP_STR      "192.168.4.1"

// Start the SoftAP and configure DHCP
esp_err_t wifi_manager_init(void);

// Returns the AP's IP as a 32-bit integer (for DNS reply packets)
uint32_t  wifi_manager_get_ip(void);
