#pragma once
#include <stdint.h>

// All runtime statistics for the device
typedef struct {
    uint32_t total_registrations;
    uint32_t session_registrations;  // since last boot
    uint32_t pdf_downloads;
    uint32_t csv_downloads;
    uint32_t admin_visits;
    uint32_t connected_clients;
    uint32_t total_messages_sent;    // OLED messages
} stats_t;

// Call once at startup (loads saved stats from LittleFS)
void stats_manager_init(void);

// Returns pointer to the live stats struct (read-only for external callers)
const stats_t *stats_get(void);

// Increment helpers – each one also triggers a background save
void stats_inc_registrations(void);
void stats_inc_pdf(void);
void stats_inc_csv(void);
void stats_inc_admin(void);
void stats_inc_messages(void);

// Set current WiFi client count
void stats_set_clients(uint32_t count);

// Persist stats to /littlefs/stats.json
void stats_save(void);
