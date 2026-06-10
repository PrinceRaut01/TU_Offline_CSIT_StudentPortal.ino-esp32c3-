/*
 * stats_manager.c
 *
 * Keeps runtime statistics in RAM and persists them to LittleFS so they
 * survive a reboot.  Uses cJSON (built into ESP-IDF) for the JSON file.
 */

#include "stats_manager.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "cJSON.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>

static const char *TAG      = "stats_mgr";
static const char *STATS_PATH = "/littlefs/stats.json";

// The live stats struct and its mutex
static stats_t            s_stats  = {0};
static SemaphoreHandle_t  s_mutex  = NULL;

// ── helpers ──────────────────────────────────────────────────────────────────

static void lock(void)   { xSemaphoreTake(s_mutex, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mutex); }

// ── public API ────────────────────────────────────────────────────────────────

void stats_manager_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex);
    memset(&s_stats, 0, sizeof(s_stats));

    // Try to load previously saved stats
    FILE *f = fopen(STATS_PATH, "r");
    if (!f) {
        ESP_LOGI(TAG, "No saved stats, starting fresh");
        return;
    }

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (sz <= 0 || sz > 4096) { fclose(f); return; }

    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return; }
    fread(buf, 1, sz, f);
    buf[sz] = '\0';
    fclose(f);

    cJSON *root = cJSON_Parse(buf);
    free(buf);

    if (!root) { ESP_LOGW(TAG, "Stats JSON parse failed"); return; }

    // Load persisted counters (session_registrations is always reset to 0)
    cJSON *item;
    if ((item = cJSON_GetObjectItem(root, "total_registrations")))
        s_stats.total_registrations = (uint32_t)item->valueint;
    if ((item = cJSON_GetObjectItem(root, "pdf_downloads")))
        s_stats.pdf_downloads = (uint32_t)item->valueint;
    if ((item = cJSON_GetObjectItem(root, "csv_downloads")))
        s_stats.csv_downloads = (uint32_t)item->valueint;
    if ((item = cJSON_GetObjectItem(root, "admin_visits")))
        s_stats.admin_visits = (uint32_t)item->valueint;
    if ((item = cJSON_GetObjectItem(root, "total_messages_sent")))
        s_stats.total_messages_sent = (uint32_t)item->valueint;

    cJSON_Delete(root);
    ESP_LOGI(TAG, "Loaded stats: %"PRIu32" students, %"PRIu32" PDF, %"PRIu32" CSV",
             s_stats.total_registrations, s_stats.pdf_downloads, s_stats.csv_downloads);
}

void stats_save(void)
{
    lock();

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "total_registrations", s_stats.total_registrations);
    cJSON_AddNumberToObject(root, "pdf_downloads",       s_stats.pdf_downloads);
    cJSON_AddNumberToObject(root, "csv_downloads",       s_stats.csv_downloads);
    cJSON_AddNumberToObject(root, "admin_visits",        s_stats.admin_visits);
    cJSON_AddNumberToObject(root, "total_messages_sent", s_stats.total_messages_sent);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (json_str) {
        FILE *f = fopen(STATS_PATH, "w");
        if (f) { fputs(json_str, f); fclose(f); }
        free(json_str);
    }

    unlock();
}

const stats_t *stats_get(void) { return &s_stats; }

void stats_inc_registrations(void)
{
    lock();
    s_stats.total_registrations++;
    s_stats.session_registrations++;
    unlock();
    stats_save();
}

void stats_inc_pdf(void)
{
    lock(); s_stats.pdf_downloads++;   unlock();
    stats_save();
}

void stats_inc_csv(void)
{
    lock(); s_stats.csv_downloads++;   unlock();
    stats_save();
}

void stats_inc_admin(void)
{
    lock(); s_stats.admin_visits++;    unlock();
    // Admin visits are high-frequency; skip save to avoid LittleFS wear
}

void stats_inc_messages(void)
{
    lock(); s_stats.total_messages_sent++; unlock();
}

void stats_set_clients(uint32_t count)
{
    lock(); s_stats.connected_clients = count; unlock();
}
