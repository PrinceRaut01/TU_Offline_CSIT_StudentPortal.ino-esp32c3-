/*
 * oled_manager.c
 *
 * Arduino equivalent: U8G2 library + loop() drawing calls.
 * ESP-IDF equivalent: custom SSD1306 driver (I2C) + FreeRTOS display task.
 *
 * Hardware: SSD1306 OLED, 72×40 pixels, I2C address 0x3C
 *   SDA → GPIO 5
 *   SCL → GPIO 6
 *
 * The 72×40 display is a non-standard variant of the SSD1306.
 * The controller internally has a 128-column memory but only 72 of those
 * columns are wired to physical pixels.  The visible columns start at
 * OLED_COL_OFFSET (28), so visible area = columns 28..99, pages 0..4.
 *
 * Framebuffer layout (page-addressed):
 *   framebuffer[page * OLED_WIDTH + col] = 8-bit column of pixels
 *   bit 0 = top row of page, bit 7 = bottom row of page
 *
 * Font: 6×8 (5 pixel data + 1 blank column, 1 page tall)
 *   → 12 chars × 5 lines on the 72×40 screen
 */

#include "oled_manager.h"
#include "stats_manager.h"
#include "event_logger.h"
#include "storage_manager.h"

#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include <string.h>
#include <stdio.h>
#include <math.h>
#include <inttypes.h>
#include <stdbool.h>

static const char *TAG = "oled";

// ── Framebuffer ───────────────────────────────────────────────────────────────
#define FB_SIZE (OLED_WIDTH * OLED_PAGES)   // 72 * 5 = 360 bytes
static uint8_t s_fb[FB_SIZE];

// ── I2C handles ───────────────────────────────────────────────────────────────
static i2c_master_bus_handle_t s_i2c_bus  = NULL;
static i2c_master_dev_handle_t s_oled_dev = NULL;

// ── LED state ─────────────────────────────────────────────────────────────────
static volatile led_mode_t s_led_mode    = LED_MODE_OFF;
static volatile bool       s_led_state   = false;
static int64_t             s_led_last_ms = 0;

// ── Display mode ──────────────────────────────────────────────────────────────
typedef enum {
    DISP_DASHBOARD,
    DISP_MESSAGE,
    DISP_FACE,
} disp_mode_t;

static volatile disp_mode_t s_disp_mode = DISP_DASHBOARD;

// Current message lines (for message scroll mode)
#define MSG_MAX_LINES  16
#define MSG_CHARS      13   // one extra for null
static char     s_msg_lines[MSG_MAX_LINES][MSG_CHARS];
static int      s_msg_line_count  = 0;
static int      s_scroll_y        = 0;
static uint32_t s_scroll_speed_ms = 150;

// Current face
static volatile face_type_t s_face = FACE_HAPPY;

// Dashboard screen rotation
static int  s_dash_screen = 0;
#define DASH_SCREENS  8
#define SCREEN_HOLD_MS 4000

static SemaphoreHandle_t s_mutex = NULL;

// ── 5×7 Font table (96 printable ASCII chars, starting at 0x20 = space) ──────
// Each entry is 5 bytes (5 columns, 8 rows per column, bit 0 = top row).
static const uint8_t font5x7[][5] = {
/* ' '*/ {0x00,0x00,0x00,0x00,0x00}, /* '!'*/ {0x00,0x00,0x5F,0x00,0x00},
/* '"'*/ {0x00,0x07,0x00,0x07,0x00}, /* '#'*/ {0x14,0x7F,0x14,0x7F,0x14},
/* '$'*/ {0x24,0x2A,0x7F,0x2A,0x12}, /* '%'*/ {0x23,0x13,0x08,0x64,0x62},
/* '&'*/ {0x36,0x49,0x55,0x22,0x50}, /* '\''*/{0x00,0x05,0x03,0x00,0x00},
/* '('*/ {0x00,0x1C,0x22,0x41,0x00}, /* ')'*/ {0x00,0x41,0x22,0x1C,0x00},
/* '*'*/ {0x0A,0x04,0x1F,0x04,0x0A}, /* '+'*/ {0x08,0x08,0x3E,0x08,0x08},
/* ','*/ {0x00,0x50,0x30,0x00,0x00}, /* '-'*/ {0x08,0x08,0x08,0x08,0x08},
/* '.'*/ {0x00,0x60,0x60,0x00,0x00}, /* '/'*/ {0x20,0x10,0x08,0x04,0x02},
/* '0'*/ {0x3E,0x51,0x49,0x45,0x3E}, /* '1'*/ {0x00,0x42,0x7F,0x40,0x00},
/* '2'*/ {0x42,0x61,0x51,0x49,0x46}, /* '3'*/ {0x21,0x41,0x45,0x4B,0x31},
/* '4'*/ {0x18,0x14,0x12,0x7F,0x10}, /* '5'*/ {0x27,0x45,0x45,0x45,0x39},
/* '6'*/ {0x3C,0x4A,0x49,0x49,0x30}, /* '7'*/ {0x01,0x71,0x09,0x05,0x03},
/* '8'*/ {0x36,0x49,0x49,0x49,0x36}, /* '9'*/ {0x06,0x49,0x49,0x29,0x1E},
/* ':'*/ {0x00,0x36,0x36,0x00,0x00}, /* ';'*/ {0x00,0x56,0x36,0x00,0x00},
/* '<'*/ {0x08,0x14,0x22,0x41,0x00}, /* '='*/ {0x14,0x14,0x14,0x14,0x14},
/* '>'*/ {0x00,0x41,0x22,0x14,0x08}, /* '?'*/ {0x02,0x01,0x51,0x09,0x06},
/* '@'*/ {0x32,0x49,0x79,0x41,0x3E}, /* 'A'*/ {0x7E,0x11,0x11,0x11,0x7E},
/* 'B'*/ {0x7F,0x49,0x49,0x49,0x36}, /* 'C'*/ {0x3E,0x41,0x41,0x41,0x22},
/* 'D'*/ {0x7F,0x41,0x41,0x22,0x1C}, /* 'E'*/ {0x7F,0x49,0x49,0x49,0x41},
/* 'F'*/ {0x7F,0x09,0x09,0x09,0x01}, /* 'G'*/ {0x3E,0x41,0x49,0x49,0x7A},
/* 'H'*/ {0x7F,0x08,0x08,0x08,0x7F}, /* 'I'*/ {0x00,0x41,0x7F,0x41,0x00},
/* 'J'*/ {0x20,0x40,0x41,0x3F,0x01}, /* 'K'*/ {0x7F,0x08,0x14,0x22,0x41},
/* 'L'*/ {0x7F,0x40,0x40,0x40,0x40}, /* 'M'*/ {0x7F,0x02,0x0C,0x02,0x7F},
/* 'N'*/ {0x7F,0x04,0x08,0x10,0x7F}, /* 'O'*/ {0x3E,0x41,0x41,0x41,0x3E},
/* 'P'*/ {0x7F,0x09,0x09,0x09,0x06}, /* 'Q'*/ {0x3E,0x41,0x51,0x21,0x5E},
/* 'R'*/ {0x7F,0x09,0x19,0x29,0x46}, /* 'S'*/ {0x46,0x49,0x49,0x49,0x31},
/* 'T'*/ {0x01,0x01,0x7F,0x01,0x01}, /* 'U'*/ {0x3F,0x40,0x40,0x40,0x3F},
/* 'V'*/ {0x1F,0x20,0x40,0x20,0x1F}, /* 'W'*/ {0x3F,0x40,0x38,0x40,0x3F},
/* 'X'*/ {0x63,0x14,0x08,0x14,0x63}, /* 'Y'*/ {0x07,0x08,0x70,0x08,0x07},
/* 'Z'*/ {0x61,0x51,0x49,0x45,0x43}, /* '['*/ {0x00,0x7F,0x41,0x41,0x00},
/* '\\'*/{0x02,0x04,0x08,0x10,0x20}, /* ']'*/ {0x00,0x41,0x41,0x7F,0x00},
/* '^'*/ {0x04,0x02,0x01,0x02,0x04}, /* '_'*/ {0x40,0x40,0x40,0x40,0x40},
/* '`'*/ {0x00,0x01,0x02,0x04,0x00}, /* 'a'*/ {0x20,0x54,0x54,0x54,0x78},
/* 'b'*/ {0x7F,0x48,0x44,0x44,0x38}, /* 'c'*/ {0x38,0x44,0x44,0x44,0x20},
/* 'd'*/ {0x38,0x44,0x44,0x48,0x7F}, /* 'e'*/ {0x38,0x54,0x54,0x54,0x18},
/* 'f'*/ {0x08,0x7E,0x09,0x01,0x02}, /* 'g'*/ {0x0C,0x52,0x52,0x52,0x3E},
/* 'h'*/ {0x7F,0x08,0x04,0x04,0x78}, /* 'i'*/ {0x00,0x44,0x7D,0x40,0x00},
/* 'j'*/ {0x20,0x40,0x44,0x3D,0x00}, /* 'k'*/ {0x7F,0x10,0x28,0x44,0x00},
/* 'l'*/ {0x00,0x41,0x7F,0x40,0x00}, /* 'm'*/ {0x7C,0x04,0x18,0x04,0x78},
/* 'n'*/ {0x7C,0x08,0x04,0x04,0x78}, /* 'o'*/ {0x38,0x44,0x44,0x44,0x38},
/* 'p'*/ {0x7C,0x14,0x14,0x14,0x08}, /* 'q'*/ {0x08,0x14,0x14,0x18,0x7C},
/* 'r'*/ {0x7C,0x08,0x04,0x04,0x08}, /* 's'*/ {0x48,0x54,0x54,0x54,0x20},
/* 't'*/ {0x04,0x3F,0x44,0x40,0x20}, /* 'u'*/ {0x3C,0x40,0x40,0x20,0x7C},
/* 'v'*/ {0x1C,0x20,0x40,0x20,0x1C}, /* 'w'*/ {0x3C,0x40,0x30,0x40,0x3C},
/* 'x'*/ {0x44,0x28,0x10,0x28,0x44}, /* 'y'*/ {0x0C,0x50,0x50,0x50,0x3C},
/* 'z'*/ {0x44,0x64,0x54,0x4C,0x44}, /* '{'*/ {0x00,0x08,0x36,0x41,0x00},
/* '|'*/ {0x00,0x00,0x7F,0x00,0x00}, /* '}'*/ {0x00,0x41,0x36,0x08,0x00},
/* '~'*/ {0x10,0x08,0x08,0x10,0x08},
};

// ── SSD1306 low-level commands ────────────────────────────────────────────────

static esp_err_t oled_cmd(uint8_t cmd)
{
    uint8_t buf[2] = {0x00, cmd};   // 0x00 = command prefix
    return i2c_master_transmit(s_oled_dev, buf, 2, pdMS_TO_TICKS(100));
}

static esp_err_t oled_data(const uint8_t *data, size_t len)
{
    uint8_t *buf = malloc(len + 1);
    if (!buf) return ESP_ERR_NO_MEM;
    buf[0] = 0x40;                  // 0x40 = data prefix
    memcpy(buf + 1, data, len);
    esp_err_t r = i2c_master_transmit(s_oled_dev, buf, len + 1, pdMS_TO_TICKS(200));
    free(buf);
    return r;
}

// Flush the entire framebuffer to the display in one go
static void oled_flush(void)
{
    // Horizontal addressing mode: set column window then page window,
    // then stream all bytes.  The SSD1306 auto-increments column then page.
    oled_cmd(0x21); oled_cmd(OLED_COL_OFFSET); oled_cmd(OLED_COL_OFFSET + OLED_WIDTH - 1);
    oled_cmd(0x22); oled_cmd(0); oled_cmd(OLED_PAGES - 1);
    oled_data(s_fb, FB_SIZE);
}

// ── Framebuffer drawing helpers ───────────────────────────────────────────────

static void fb_clear(void) { memset(s_fb, 0, FB_SIZE); }

// Draw one pixel at (x, y) where x = 0..71, y = 0..39
static void fb_pixel(int x, int y, bool on)
{
    if (x < 0 || x >= OLED_WIDTH || y < 0 || y >= OLED_HEIGHT) return;
    int  page = y / 8;
    int  bit  = y % 8;
    if (on) s_fb[page * OLED_WIDTH + x] |=  (1 << bit);
    else    s_fb[page * OLED_WIDTH + x] &= ~(1 << bit);
}

// Draw a character at text column (0-11) and text row (0-4)
static void fb_char(int col, int row, char c)
{
    if (c < 0x20 || c > 0x7E) c = '?';
    const uint8_t *g = font5x7[c - 0x20];
    int x = col * 6;
    if (row < 0 || row >= OLED_PAGES) return;
    for (int i = 0; i < 5; i++) {
        s_fb[row * OLED_WIDTH + x + i] = g[i];
    }
    s_fb[row * OLED_WIDTH + x + 5] = 0x00; // 1-pixel space
}

// Draw a null-terminated string starting at (col, row)
static void fb_text(int col, int row, const char *str)
{
    while (*str && col < 12) {
        fb_char(col++, row, *str++);
    }
}

// Draw a string clipped and padded to exactly 'width' chars
static void fb_text_w(int col, int row, const char *str, int width)
{
    char tmp[14] = {0};
    snprintf(tmp, sizeof(tmp), "%-*.*s", width, width, str);
    fb_text(col, row, tmp);
}

// Draw a horizontal progress bar at (0, row), percent = 0-100
// Uses 4 middle bits of each column byte (0x3C = 0b00111100)
static void fb_bar(int row, int percent)
{
    int fill = (percent * OLED_WIDTH) / 100;
    for (int x = 0; x < OLED_WIDTH; x++) {
        s_fb[row * OLED_WIDTH + x] = (x < fill) ? 0x3C : 0x24;
    }
}

// Draw horizontal line across full width at pixel row y
static void fb_hline(int y)
{
    fb_bar(y / 8, 0);   // reuse bar at 0% fills just the border
    // Actually draw a thin line using bit manipulation
    int page = y / 8, bit = y % 8;
    for (int x = 0; x < OLED_WIDTH; x++) {
        s_fb[page * OLED_WIDTH + x] |= (1 << bit);
    }
}

// ── Face animations ────────────────────────────────────────────────────────────
// Drawn with pixel-level fb_pixel calls, same as original U8G2 code

static void draw_face(face_type_t type)
{
    fb_clear();
    // Face circle: centre (36, 20), radius 16
    int cx = 36, cy = 20, r = 16;
    for (int deg = 0; deg < 360; deg += 3) {
        double rad = deg * 3.14159 / 180.0;
        fb_pixel((int)(cx + r * cos(rad)), (int)(cy + r * sin(rad)), true);
    }

    if (type == FACE_HAPPY) {
        // Eyes
        fb_pixel(cx - 6, cy - 5, true); fb_pixel(cx - 5, cy - 5, true);
        fb_pixel(cx + 5, cy - 5, true); fb_pixel(cx + 6, cy - 5, true);
        // Smile arc
        for (int i = 0; i <= 12; i++) {
            double th = (i / 12.0 * 180.0 - 90.0) * 3.14159 / 180.0;
            fb_pixel(cx - 6 + i, cy + 6 - (int)(sin(th) * 4), true);
        }
    } else if (type == FACE_SAD) {
        // Eyes
        fb_pixel(cx - 6, cy - 5, true); fb_pixel(cx - 5, cy - 5, true);
        fb_pixel(cx + 5, cy - 5, true); fb_pixel(cx + 6, cy - 5, true);
        // Frown arc
        for (int i = 0; i <= 12; i++) {
            double th = (i / 12.0 * 180.0 - 90.0) * 3.14159 / 180.0;
            fb_pixel(cx - 6 + i, cy + 9 + (int)(sin(th) * 4), true);
        }
    } else { // BLINK
        // Closed/blink eyes
        for (int x = cx - 8; x <= cx - 4; x++) fb_pixel(x, cy - 5, true);
        for (int x = cx + 4; x <= cx + 8; x++) fb_pixel(x, cy - 5, true);
        fb_pixel(cx, cy + 4, true);
    }
}

// ── Dashboard screens ─────────────────────────────────────────────────────────

static void screen_system_status(void)
{
    fb_clear();
    fb_text(0, 0, "ESP32-C3");
    fb_text(0, 1, "** ONLINE **");
    fb_text(0, 2, "WiFi AP:ACTIVE");
    fb_text(0, 3, "Web:ACTIVE");
    fb_text(0, 4, "TU-CSIT-REG");
}

static void screen_network(void)
{
    const stats_t *st = stats_get();
    fb_clear();
    fb_text(0, 0, "NETWORK");
    fb_hline(9);
    fb_text(0, 1, "SSID:TU-CSIT");
    fb_text(0, 2, "IP:192.168.4.1");
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "Clients: %"PRIu32, st->connected_clients);
    fb_text(0, 3, tmp);
    fb_text(0, 4, "CH:6 OPEN");
}

static void screen_registrations(void)
{
    const stats_t *st = stats_get();
    fb_clear();
    fb_text(0, 0, "REGISTRATIONS");
    fb_hline(9);
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "Total:%"PRIu32, st->total_registrations);
    fb_text(0, 1, tmp);
    snprintf(tmp, sizeof(tmp), "Session:%"PRIu32, st->session_registrations);
    fb_text(0, 2, tmp);
    snprintf(tmp, sizeof(tmp), "PDF:%"PRIu32, st->pdf_downloads);
    fb_text(0, 3, tmp);
    snprintf(tmp, sizeof(tmp), "CSV:%"PRIu32, st->csv_downloads);
    fb_text(0, 4, tmp);
}

static void screen_storage(void)
{
    size_t used = 0, total = 1;
    storage_fs_info(&used, &total);
    uint32_t used_kb  = (uint32_t)(used  / 1024);
    uint32_t total_kb = (uint32_t)(total / 1024);
    uint32_t pct      = (uint32_t)((used * 100) / total);

    fb_clear();
    fb_text(0, 0, "STORAGE");
    fb_hline(9);
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "Used:%"PRIu32"KB", used_kb);
    fb_text(0, 1, tmp);
    snprintf(tmp, sizeof(tmp), "Free:%"PRIu32"KB", total_kb - used_kb);
    fb_text(0, 2, tmp);
    snprintf(tmp, sizeof(tmp), "%"PRIu32"%%", pct);
    fb_text(0, 3, tmp);
    fb_bar(4, (int)pct);
}

static void screen_downloads(void)
{
    const stats_t *st = stats_get();
    fb_clear();
    fb_text(0, 0, "DOWNLOADS");
    fb_hline(9);
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "PDF:%"PRIu32, st->pdf_downloads);
    fb_text(0, 1, tmp);
    snprintf(tmp, sizeof(tmp), "CSV:%"PRIu32, st->csv_downloads);
    fb_text(0, 2, tmp);
    snprintf(tmp, sizeof(tmp), "Admin:%"PRIu32, st->admin_visits);
    fb_text(0, 3, tmp);
    snprintf(tmp, sizeof(tmp), "Msg:%"PRIu32, st->total_messages_sent);
    fb_text(0, 4, tmp);
}

static void screen_device_health(void)
{
    uint32_t heap_kb = esp_get_free_heap_size() / 1024;
    uint32_t uptime_s = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    uint32_t days = uptime_s / 86400;
    uint32_t hours = (uptime_s % 86400) / 3600;
    uint32_t mins  = (uptime_s % 3600) / 60;

    fb_clear();
    fb_text(0, 0, "DEVICE HEALTH");
    fb_hline(9);
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "Heap:%"PRIu32"KB", heap_kb);
    fb_text(0, 1, tmp);
    if (days > 0)
        snprintf(tmp, sizeof(tmp), "Up:%"PRIu32"d%"PRIu32"h", days, hours);
    else
        snprintf(tmp, sizeof(tmp), "Up:%"PRIu32"h%"PRIu32"m", hours, mins);
    fb_text(0, 2, tmp);
    // Heap bar: assume 400KB total for ESP32-C3
    int heap_pct = (int)((heap_kb * 100) / 400);
    fb_text(0, 3, "Heap%:");
    fb_bar(4, heap_pct);
}

static void screen_activity_log(void)
{
    event_entry_t events[4];
    int count = event_logger_get_recent(events, 4);

    fb_clear();
    fb_text(0, 0, "ACTIVITY LOG");
    fb_hline(9);

    for (int i = 0; i < 4; i++) {
        if (i < count) {
            // Truncate message to 12 chars
            fb_text_w(0, i + 1, events[i].message, 12);
        }
    }
}

static void screen_live_monitor(void)
{
    event_entry_t events[4];
    int count = event_logger_get_recent(events, 4);

    fb_clear();
    fb_text(0, 0, "[LIVE MONITOR]");
    fb_hline(9);

    for (int i = 0; i < 4 && i < count; i++) {
        // Show time offset in seconds + short message
        uint32_t secs = (uint32_t)(events[i].timestamp_ms / 1000);
        char tmp[32];
        snprintf(tmp, sizeof(tmp), "%5"PRIu32"s %.8s", secs, events[i].message);
        fb_text_w(0, i + 1, tmp, 12);
    }
}

// ── Message scroll mode ───────────────────────────────────────────────────────
// Splits a long message into 12-char lines (same logic as Arduino splitMessage)

static void split_message(const char *msg)
{
    s_msg_line_count = 0;
    s_scroll_y = 0;
    int pos = 0;
    int len = (int)strlen(msg);

    while (pos < len && s_msg_line_count < MSG_MAX_LINES) {
        int take = 12;
        if (pos + take > len) take = len - pos;
        // Try not to cut in the middle of a word
        if (pos + take < len && msg[pos + take] != ' ') {
            int space = take - 1;
            while (space > 0 && msg[pos + space] != ' ') space--;
            if (space > 0) take = space;
        }
        memcpy(s_msg_lines[s_msg_line_count], msg + pos, take);
        s_msg_lines[s_msg_line_count][take] = '\0';
        s_msg_line_count++;
        pos += take;
        if (pos < len && msg[pos] == ' ') pos++; // skip space
    }
}

static void draw_message_scroll(int64_t now_ms)
{
    fb_clear();
    // Draw 5 visible lines from current scroll position
    int start_line = s_scroll_y;
    for (int row = 0; row < 5; row++) {
        int line_idx = start_line + row;
        if (line_idx < s_msg_line_count) {
            fb_text(0, row, s_msg_lines[line_idx]);
        }
    }

    // Advance scroll every s_scroll_speed_ms
    static int64_t last_scroll = 0;
    if (now_ms - last_scroll >= s_scroll_speed_ms) {
        last_scroll = now_ms;
        if (s_msg_line_count > 5) {
            s_scroll_y++;
            if (s_scroll_y > s_msg_line_count - 5) s_scroll_y = 0;
        }
    }
}

// ── LED control ───────────────────────────────────────────────────────────────

static void update_led(int64_t now_ms)
{
    switch (s_led_mode) {
        case LED_MODE_OFF:
            gpio_set_level(LED_GPIO, 1);   // active LOW → HIGH = off
            break;
        case LED_MODE_ON:
            gpio_set_level(LED_GPIO, 0);   // active LOW → LOW = on
            break;
        case LED_MODE_BLINK:
            if (now_ms - s_led_last_ms >= 250) {
                s_led_last_ms = now_ms;
                s_led_state = !s_led_state;
                gpio_set_level(LED_GPIO, s_led_state ? 0 : 1);
            }
            break;
    }
}

// ── Main display task ─────────────────────────────────────────────────────────
// Runs every 50 ms (same refresh rate as the original Arduino loop delay(50))

static int64_t s_screen_start_ms = 0;

static void oled_task(void *arg)
{
    s_screen_start_ms = esp_timer_get_time() / 1000;

    while (1) {
        int64_t now_ms = esp_timer_get_time() / 1000;

        xSemaphoreTake(s_mutex, portMAX_DELAY);

        update_led(now_ms);

        switch (s_disp_mode) {
            case DISP_FACE:
                draw_face(s_face);
                break;

            case DISP_MESSAGE:
                draw_message_scroll(now_ms);
                break;

            case DISP_DASHBOARD:
            default: {
                // Rotate screen every SCREEN_HOLD_MS
                if (now_ms - s_screen_start_ms >= SCREEN_HOLD_MS) {
                    s_screen_start_ms = now_ms;
                    s_dash_screen = (s_dash_screen + 1) % DASH_SCREENS;
                }
                switch (s_dash_screen) {
                    case 0: screen_system_status();   break;
                    case 1: screen_network();         break;
                    case 2: screen_registrations();   break;
                    case 3: screen_storage();         break;
                    case 4: screen_downloads();       break;
                    case 5: screen_device_health();   break;
                    case 6: screen_activity_log();    break;
                    case 7: screen_live_monitor();    break;
                }
                break;
            }
        }

        oled_flush();
        xSemaphoreGive(s_mutex);

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// ── Init ──────────────────────────────────────────────────────────────────────

esp_err_t oled_manager_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex);

    // --- GPIO for LED ---
    gpio_config_t led_cfg = {
        .pin_bit_mask = (1ULL << LED_GPIO),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&led_cfg);
    gpio_set_level(LED_GPIO, 1); // start OFF

    // --- I2C master bus ---
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port             = I2C_NUM_0,
        .sda_io_num           = OLED_SDA_PIN,
        .scl_io_num           = OLED_SCL_PIN,
        .clk_source           = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt    = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t ret = i2c_new_master_bus(&bus_cfg, &s_i2c_bus);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = OLED_I2C_ADDR,
        .scl_speed_hz    = 400000,
    };
    ret = i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_oled_dev);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SSD1306 device add failed: %s", esp_err_to_name(ret));
        return ret;
    }

    // --- SSD1306 initialisation sequence for 72×40 display ---
    vTaskDelay(pdMS_TO_TICKS(100));   // wait for OLED power-up

    oled_cmd(0xAE);         // Display OFF
    oled_cmd(0xD5); oled_cmd(0x80); // Clock: divide ratio 1, osc freq 8
    oled_cmd(0xA8); oled_cmd(0x27); // MUX ratio = 39 (= 40 rows − 1)
    oled_cmd(0xD3); oled_cmd(0x00); // Display offset = 0
    oled_cmd(0x40);                 // Display start line = 0
    oled_cmd(0x8D); oled_cmd(0x14); // Charge pump ON
    oled_cmd(0x20); oled_cmd(0x00); // Horizontal addressing mode
    oled_cmd(0xA1);                 // Segment remap: col 127 → SEG0
    oled_cmd(0xC8);                 // COM scan direction: remapped (top to bottom)
    oled_cmd(0xDA); oled_cmd(0x12); // COM pins hardware config: alternative
    oled_cmd(0x81); oled_cmd(0xCF); // Contrast
    oled_cmd(0xD9); oled_cmd(0xF1); // Pre-charge period
    oled_cmd(0xDB); oled_cmd(0x40); // VCOMH deselect level
    oled_cmd(0xA4);                 // Entire display ON (output RAM)
    oled_cmd(0xA6);                 // Normal display (not inverted)
    oled_cmd(0xAF);                 // Display ON

    fb_clear();
    oled_flush();

    // --- Start the display task ---
    xTaskCreate(oled_task, "oled_task", 4096, NULL, 4, NULL);

    ESP_LOGI(TAG, "OLED 72x40 initialised, dashboard running");
    return ESP_OK;
}

// ── Public control functions ──────────────────────────────────────────────────

void oled_show_message(const char *msg)
{
    if (!msg) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    split_message(msg);
    s_disp_mode = DISP_MESSAGE;
    xSemaphoreGive(s_mutex);
}

void oled_show_face(face_type_t face)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_face      = face;
    s_disp_mode = DISP_FACE;
    xSemaphoreGive(s_mutex);
}

void oled_show_dashboard(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_disp_mode = DISP_DASHBOARD;
    xSemaphoreGive(s_mutex);
}

void oled_set_led(led_mode_t mode)
{
    s_led_mode = mode;
}

void oled_set_scroll_speed(uint32_t ms)
{
    if (ms < 50)  ms = 50;
    if (ms > 1000) ms = 1000;
    s_scroll_speed_ms = ms;
}
