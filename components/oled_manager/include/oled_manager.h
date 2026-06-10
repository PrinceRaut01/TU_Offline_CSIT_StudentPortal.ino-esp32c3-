#pragma once
#include "esp_err.h"
#include <stdbool.h>

// ── Hardware pin definitions ──────────────────────────────────────────────────
#define OLED_SDA_PIN    5
#define OLED_SCL_PIN    6
#define OLED_I2C_ADDR   0x3C
#define LED_GPIO        8   // Active LOW on ESP32-C3 Super Mini

// ── Display geometry (72 x 40 SSD1306) ───────────────────────────────────────
#define OLED_WIDTH      72
#define OLED_HEIGHT     40
#define OLED_PAGES      5          // ceil(40/8) = 5 pages of 8 rows each
#define OLED_COL_OFFSET 28         // 72-wide panel sits at col 28 on 128-wide controller

// ── Face animation types ──────────────────────────────────────────────────────
typedef enum { FACE_HAPPY, FACE_SAD, FACE_BLINK } face_type_t;

// ── LED modes ─────────────────────────────────────────────────────────────────
typedef enum { LED_MODE_OFF, LED_MODE_ON, LED_MODE_BLINK } led_mode_t;

// ── Init / control ────────────────────────────────────────────────────────────
esp_err_t oled_manager_init(void);   // init I2C, SSD1306, start dashboard task

// Queue a message to display on the OLED (text scrolling mode)
void oled_show_message(const char *msg);

// Show a face animation immediately
void oled_show_face(face_type_t face);

// Return to auto-rotating dashboard screens
void oled_show_dashboard(void);

// Control the blue LED on GPIO8
void oled_set_led(led_mode_t mode);

// Set scroll speed (ms between scroll steps, 50-1000)
void oled_set_scroll_speed(uint32_t ms);
