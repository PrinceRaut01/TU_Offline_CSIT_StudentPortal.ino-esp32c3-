#pragma once
#include <stdint.h>

// Maximum number of events kept in the circular buffer
#define MAX_EVENTS      20
#define EVENT_MSG_LEN   64

// Every action the firmware can log
typedef enum {
    EVT_BOOT = 0,
    EVT_WIFI_STARTED,
    EVT_CLIENT_CONNECTED,
    EVT_CLIENT_DISCONNECTED,
    EVT_REGISTRATION,
    EVT_PDF_GENERATED,
    EVT_CSV_DOWNLOADED,
    EVT_ADMIN_VISITED,
    EVT_CLEAR_ALL,
    EVT_LED_CHANGED,
    EVT_FACE_SHOWN,
    EVT_MESSAGE_SENT,
} event_type_t;

// A single log entry
typedef struct {
    event_type_t type;
    char         message[EVENT_MSG_LEN];
    int64_t      timestamp_ms;  // milliseconds since boot (esp_timer_get_time / 1000)
} event_entry_t;

// Call once at startup
void event_logger_init(void);

// Log a new event (detail can be NULL)
void event_log(event_type_t type, const char *detail);

// Copy up to max_count recent events into buf; returns count copied
int  event_logger_get_recent(event_entry_t *buf, int max_count);

// Returns a pointer to the last logged message string (read-only, internally owned)
const char *event_logger_get_last_message(void);
