/*
 * event_logger.c
 *
 * Arduino equivalent: just Serial.println() calls scattered everywhere.
 * ESP-IDF equivalent: a thread-safe circular buffer of structured events.
 *
 * We use a FreeRTOS mutex to protect the buffer because multiple tasks
 * (WiFi events, HTTP handlers, OLED task) can all call event_log() at once.
 */

#include "event_logger.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "event_logger";

// Circular buffer storage
static event_entry_t s_events[MAX_EVENTS];
static int           s_head  = 0;   // index of oldest event
static int           s_count = 0;   // how many valid entries exist (0..MAX_EVENTS)

// FreeRTOS mutex – created in event_logger_init()
static SemaphoreHandle_t s_mutex = NULL;

// Human-readable names for each event type
static const char *event_names[] = {
    [EVT_BOOT]                = "Device Booted",
    [EVT_WIFI_STARTED]        = "WiFi AP Started",
    [EVT_CLIENT_CONNECTED]    = "Client Connected",
    [EVT_CLIENT_DISCONNECTED] = "Client Disconnected",
    [EVT_REGISTRATION]        = "New Registration",
    [EVT_PDF_GENERATED]       = "PDF Generated",
    [EVT_CSV_DOWNLOADED]      = "CSV Downloaded",
    [EVT_ADMIN_VISITED]       = "Admin Visited",
    [EVT_CLEAR_ALL]           = "Records Cleared",
    [EVT_LED_CHANGED]         = "LED Changed",
    [EVT_FACE_SHOWN]          = "Face Shown",
    [EVT_MESSAGE_SENT]        = "Message Sent",
};

void event_logger_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex);
    memset(s_events, 0, sizeof(s_events));
    s_head  = 0;
    s_count = 0;
    ESP_LOGI(TAG, "Event logger ready");
}

void event_log(event_type_t type, const char *detail)
{
    if (!s_mutex) return;

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    // Write into the next slot (overwrites oldest when buffer is full)
    int idx = (s_head + s_count) % MAX_EVENTS;
    if (s_count == MAX_EVENTS) {
        // Buffer full: advance head to discard the oldest event
        s_head = (s_head + 1) % MAX_EVENTS;
    } else {
        s_count++;
    }

    s_events[idx].type         = type;
    s_events[idx].timestamp_ms = esp_timer_get_time() / 1000;  // µs → ms

    // Build message: "EventName: detail"  or just "EventName"
    const char *name = (type < sizeof(event_names)/sizeof(event_names[0]))
                       ? event_names[type] : "Unknown";
    if (detail && detail[0]) {
        snprintf(s_events[idx].message, EVENT_MSG_LEN, "%s: %s", name, detail);
    } else {
        snprintf(s_events[idx].message, EVENT_MSG_LEN, "%s", name);
    }

    xSemaphoreGive(s_mutex);

    // Also log to UART so you can see it in "idf.py monitor"
    ESP_LOGI(TAG, "%s", s_events[idx].message);
}

int event_logger_get_recent(event_entry_t *buf, int max_count)
{
    if (!s_mutex || !buf || max_count <= 0) return 0;

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    int copy = (s_count < max_count) ? s_count : max_count;
    // Newest events first: start from the most recently written slot
    for (int i = 0; i < copy; i++) {
        int src = (s_head + s_count - 1 - i) % MAX_EVENTS;
        buf[i]  = s_events[src];
    }

    xSemaphoreGive(s_mutex);
    return copy;
}

const char *event_logger_get_last_message(void)
{
    if (!s_mutex || s_count == 0) return "No events yet";

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int idx = (s_head + s_count - 1) % MAX_EVENTS;
    const char *msg = s_events[idx].message;
    xSemaphoreGive(s_mutex);
    return msg;
}
