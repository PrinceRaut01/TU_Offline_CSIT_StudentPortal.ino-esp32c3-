/*
 * main.c  –  TU CSIT Registration Portal + OLED Monitor
 *
 * Arduino equivalent: setup() + loop()
 * ESP-IDF equivalent: app_main() – called once by the RTOS after boot.
 *
 * Startup sequence (order matters!):
 *   1. NVS flash init      – required by WiFi driver
 *   2. event_logger_init   – so we can log the very first events
 *   3. storage_init        – mounts LittleFS (needed by stats_manager)
 *   4. stats_manager_init  – loads saved stats from LittleFS
 *   5. wifi_manager_init   – starts the SoftAP
 *   6. dns_server_start    – captive portal DNS redirect
 *   7. http_server_start   – web server with all routes
 *   8. oled_manager_init   – I2C, SSD1306, starts display task
 *   9. event_log(BOOT)     – first log entry
 *
 * After app_main() returns the FreeRTOS tasks keep running forever.
 */

#include "nvs_flash.h"
#include "esp_log.h"

#include "event_logger.h"
#include "stats_manager.h"
#include "storage_manager.h"
#include "wifi_manager.h"
#include "dns_server.h"
#include "http_server.h"
#include "oled_manager.h"

static const char *TAG = "main";

void app_main(void)
{
    // ── 1. NVS (Non-Volatile Storage) init ───────────────────────────────────
    // ESP-IDF WiFi driver stores calibration data in NVS.
    // This is the ESP-IDF equivalent of "EEPROM.begin()" in Arduino.
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        // NVS partition was truncated – erase and retry
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // ── 2. Event logger ───────────────────────────────────────────────────────
    event_logger_init();

    // ── 3. LittleFS + student storage ────────────────────────────────────────
    ESP_ERROR_CHECK(storage_init());

    // ── 4. Stats (loads from LittleFS) ───────────────────────────────────────
    stats_manager_init();

    // ── 5. WiFi SoftAP ───────────────────────────────────────────────────────
    ESP_ERROR_CHECK(wifi_manager_init());

    // ── 6. DNS captive portal ────────────────────────────────────────────────
    ESP_ERROR_CHECK(dns_server_start());

    // ── 7. HTTP web server ────────────────────────────────────────────────────
    ESP_ERROR_CHECK(http_server_start());

    // ── 8. OLED dashboard ─────────────────────────────────────────────────────
    ret = oled_manager_init();
    if (ret != ESP_OK) {
        // OLED init failure is non-fatal – continue without display
        ESP_LOGW(TAG, "OLED init failed (%s) – continuing without display",
                 esp_err_to_name(ret));
    }

    // ── 9. First log entry ────────────────────────────────────────────────────
    event_log(EVT_BOOT, "TU-CSIT Portal Ready");

    ESP_LOGI(TAG, "=================================");
    ESP_LOGI(TAG, "  TU CSIT Registration Portal");
    ESP_LOGI(TAG, "  SSID   : TU-CSIT-REG");
    ESP_LOGI(TAG, "  IP     : 192.168.4.1");
    ESP_LOGI(TAG, "  Admin  : http://192.168.4.1/admin");
    ESP_LOGI(TAG, "  Dash   : http://192.168.4.1/dashboard");
    ESP_LOGI(TAG, "=================================");

    // app_main() can now return – the OLED task, DNS task, and HTTP server
    // tasks will keep running in the background.
}
