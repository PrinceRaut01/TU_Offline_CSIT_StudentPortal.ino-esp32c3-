/*
 * wifi_manager.c
 *
 * Arduino equivalent: WiFi.softAP(ssid, password)
 * ESP-IDF equivalent: esp_wifi_* API + event loop
 *
 * Key differences from Arduino:
 *  - ESP-IDF uses a global event loop (esp_event) to notify when clients
 *    connect or disconnect.  We register handlers for those events here.
 *  - We must initialise the network interface (esp_netif) before WiFi.
 */

#include "wifi_manager.h"
#include "event_logger.h"
#include "stats_manager.h"

#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "lwip/ip4_addr.h"

#include <string.h>

static const char *TAG = "wifi_mgr";

// We store the AP IP address so dns_server can use it
static uint32_t s_ap_ip = 0;

// Track client count (updated in event handler)
static int s_client_count = 0;

// ── Event handler ─────────────────────────────────────────────────────────────
// This function is called automatically by the ESP-IDF event loop whenever a
// WiFi event fires.  It replaces the callback you'd use in Arduino-WiFi.
static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    if (event_id == WIFI_EVENT_AP_STACONNECTED) {
        // A device joined our network
        s_client_count++;
        stats_set_clients(s_client_count);
        char msg[32];
        snprintf(msg, sizeof(msg), "Clients: %d", s_client_count);
        event_log(EVT_CLIENT_CONNECTED, msg);

    } else if (event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        // A device left our network
        if (s_client_count > 0) s_client_count--;
        stats_set_clients(s_client_count);
        char msg[32];
        snprintf(msg, sizeof(msg), "Clients: %d", s_client_count);
        event_log(EVT_CLIENT_DISCONNECTED, msg);
    }
}

// ── Public API ────────────────────────────────────────────────────────────────

esp_err_t wifi_manager_init(void)
{
    // Step 1: Initialise the TCP/IP stack (must be done once per boot)
    ESP_ERROR_CHECK(esp_netif_init());

    // Step 2: Create the default event loop
    //         (required for WiFi events, DHCP events, etc.)
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // Step 3: Create a "netif" (network interface) for the SoftAP
    //         This is the ESP-IDF equivalent of "I want an AP interface"
    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();
    (void)ap_netif;

    // Step 4: Initialise WiFi with default config
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    // Step 5: Register our event handler for AP connect/disconnect events
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID,
        &wifi_event_handler, NULL, NULL));

    // Step 6: Build the AP configuration struct
    wifi_config_t ap_config = {
        .ap = {
            .ssid            = WIFI_SSID,
            .ssid_len        = strlen(WIFI_SSID),
            .channel         = WIFI_CHANNEL,
            .max_connection  = WIFI_MAX_STA,
            .authmode        = WIFI_AUTH_OPEN,  // open = no password (best for captive portal)
            .pmf_cfg.required = false,
        },
    };

    // If a password was set, switch to WPA2
    if (strlen(WIFI_PASS) > 0) {
        ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
        strlcpy((char *)ap_config.ap.password, WIFI_PASS,
                sizeof(ap_config.ap.password));
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    // Step 7: Read back the AP IP address (default: 192.168.4.1)
    esp_netif_ip_info_t ip_info;
    esp_netif_get_ip_info(ap_netif, &ip_info);
    s_ap_ip = ip_info.ip.addr;

    ESP_LOGI(TAG, "SoftAP started. SSID: %s  IP: " IPSTR,
             WIFI_SSID, IP2STR(&ip_info.ip));

    event_log(EVT_WIFI_STARTED, WIFI_SSID);
    return ESP_OK;
}

uint32_t wifi_manager_get_ip(void)
{
    return s_ap_ip;
}
