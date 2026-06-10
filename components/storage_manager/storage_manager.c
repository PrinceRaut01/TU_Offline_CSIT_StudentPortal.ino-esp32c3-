/*
 * storage_manager.c
 *
 * Arduino equivalent: EEPROM.h for persistent storage.
 * ESP-IDF equivalent: LittleFS (a robust flash filesystem) + cJSON.
 *
 * Students are stored in /littlefs/students.json as a JSON array.
 * The entire array is kept in RAM for fast search/access.
 */

#include "storage_manager.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

static const char *TAG          = "storage";
static const char *STUDENTS_PATH = "/littlefs/students.json";

static student_t          s_students[MAX_STUDENTS];
static int                s_count  = 0;
static SemaphoreHandle_t  s_mutex  = NULL;

// ── Internal helpers ──────────────────────────────────────────────────────────

static void lock(void)   { xSemaphoreTake(s_mutex, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mutex); }

// URL-decode a string in-place (used to parse POST form data)
static void url_decode(char *dst, const char *src, size_t max_len)
{
    size_t i = 0;
    while (*src && i < max_len - 1) {
        if (*src == '%' && isxdigit((unsigned char)src[1]) && isxdigit((unsigned char)src[2])) {
            char hex[3] = {src[1], src[2], 0};
            *dst++ = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            *dst++ = ' ';
            src++;
        } else {
            *dst++ = *src++;
        }
        i++;
    }
    *dst = '\0';
}

// Remove HTML-dangerous characters to prevent XSS
static void sanitize(char *dst, const char *src, size_t max_len)
{
    size_t i = 0;
    while (*src && i < max_len - 1) {
        char c = *src++;
        if (c != '<' && c != '>' && c != '"' && c != '\'' && c != '\\') {
            *dst++ = c;
            i++;
        }
    }
    *dst = '\0';
}

// Helper: copy and sanitize one JSON string field into a fixed-size buffer
static void copy_json_str(char *dst, cJSON *obj, const char *key, size_t max_len)
{
    cJSON *item = cJSON_GetObjectItem(obj, key);
    if (item && cJSON_IsString(item) && item->valuestring) {
        sanitize(dst, item->valuestring, max_len);
    }
}

// Save the in-RAM array to /littlefs/students.json
static esp_err_t save_students(void)
{
    cJSON *root = cJSON_CreateArray();
    if (!root) return ESP_ERR_NO_MEM;

    for (int i = 0; i < s_count; i++) {
        cJSON *obj = cJSON_CreateObject();
        cJSON_AddStringToObject(obj, "name",     s_students[i].name);
        cJSON_AddStringToObject(obj, "symbol",   s_students[i].symbol);
        cJSON_AddStringToObject(obj, "college",  s_students[i].college);
        cJSON_AddStringToObject(obj, "semester", s_students[i].semester);
        cJSON_AddStringToObject(obj, "contact",  s_students[i].contact);
        cJSON_AddStringToObject(obj, "email",    s_students[i].email);
        cJSON_AddStringToObject(obj, "address",  s_students[i].address);
        cJSON_AddStringToObject(obj, "dob",      s_students[i].dob);
        cJSON_AddItemToArray(root, obj);
    }

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json_str) return ESP_ERR_NO_MEM;

    FILE *f = fopen(STUDENTS_PATH, "w");
    if (!f) { free(json_str); return ESP_FAIL; }
    fputs(json_str, f);
    fclose(f);
    free(json_str);

    ESP_LOGI(TAG, "Saved %d students", s_count);
    return ESP_OK;
}

// Load students.json into RAM on startup
static esp_err_t load_students(void)
{
    s_count = 0;
    FILE *f = fopen(STUDENTS_PATH, "r");
    if (!f) {
        ESP_LOGI(TAG, "No students file yet – starting empty");
        return ESP_OK;
    }

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 256 * 1024) { fclose(f); return ESP_FAIL; }

    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return ESP_ERR_NO_MEM; }
    fread(buf, 1, sz, f);
    buf[sz] = '\0';
    fclose(f);

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root || !cJSON_IsArray(root)) {
        cJSON_Delete(root);
        ESP_LOGW(TAG, "JSON parse failed, starting empty");
        return ESP_OK;
    }

    int total = cJSON_GetArraySize(root);
    for (int i = 0; i < total && s_count < MAX_STUDENTS; i++) {
        cJSON *item = cJSON_GetArrayItem(root, i);
        student_t *s = &s_students[s_count];
        memset(s, 0, sizeof(*s));
        copy_json_str(s->name,     item, "name",     FIELD_NAME);
        copy_json_str(s->symbol,   item, "symbol",   FIELD_SYMBOL);
        copy_json_str(s->college,  item, "college",  FIELD_COLLEGE);
        copy_json_str(s->semester, item, "semester", FIELD_SEMESTER);
        copy_json_str(s->contact,  item, "contact",  FIELD_CONTACT);
        copy_json_str(s->email,    item, "email",    FIELD_EMAIL);
        copy_json_str(s->address,  item, "address",  FIELD_ADDRESS);
        copy_json_str(s->dob,      item, "dob",      FIELD_DOB);
        s_count++;
    }

    cJSON_Delete(root);
    ESP_LOGI(TAG, "Loaded %d students from storage", s_count);
    return ESP_OK;
}

// ── Public API ────────────────────────────────────────────────────────────────

esp_err_t storage_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex);

    // Mount LittleFS – format_if_mount_failed=true means it auto-formats on first boot
    esp_vfs_littlefs_conf_t conf = {
        .base_path              = "/littlefs",
        .partition_label        = "littlefs",
        .format_if_mount_failed = true,
        .dont_mount             = false,
    };

    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "LittleFS mount failed: %s", esp_err_to_name(ret));
        return ret;
    }

    size_t total = 0, used = 0;
    esp_littlefs_info("littlefs", &total, &used);
    ESP_LOGI(TAG, "LittleFS mounted: %zu KB used / %zu KB total",
             used / 1024, total / 1024);

    return load_students();
}

int storage_count(void)
{
    lock();
    int c = s_count;
    unlock();
    return c;
}

bool storage_symbol_exists(const char *symbol)
{
    lock();
    bool found = false;
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_students[i].symbol, symbol) == 0) { found = true; break; }
    }
    unlock();
    return found;
}

bool storage_add(const student_t *s)
{
    if (!s || s->symbol[0] == '\0') return false;
    if (storage_symbol_exists(s->symbol)) return false;  // duplicate

    lock();
    if (s_count >= MAX_STUDENTS) { unlock(); return false; }

    // URL-decode all fields coming from the HTTP POST form
    student_t clean;
    memset(&clean, 0, sizeof(clean));
    url_decode(clean.name,     s->name,     FIELD_NAME);
    url_decode(clean.symbol,   s->symbol,   FIELD_SYMBOL);
    url_decode(clean.college,  s->college,  FIELD_COLLEGE);
    url_decode(clean.semester, s->semester, FIELD_SEMESTER);
    url_decode(clean.contact,  s->contact,  FIELD_CONTACT);
    url_decode(clean.email,    s->email,    FIELD_EMAIL);
    url_decode(clean.address,  s->address,  FIELD_ADDRESS);
    url_decode(clean.dob,      s->dob,      FIELD_DOB);

    // Sanitize after decode
    student_t final;
    memset(&final, 0, sizeof(final));
    sanitize(final.name,     clean.name,     FIELD_NAME);
    sanitize(final.symbol,   clean.symbol,   FIELD_SYMBOL);
    sanitize(final.college,  clean.college,  FIELD_COLLEGE);
    sanitize(final.semester, clean.semester, FIELD_SEMESTER);
    sanitize(final.contact,  clean.contact,  FIELD_CONTACT);
    sanitize(final.email,    clean.email,    FIELD_EMAIL);
    sanitize(final.address,  clean.address,  FIELD_ADDRESS);
    sanitize(final.dob,      clean.dob,      FIELD_DOB);

    s_students[s_count++] = final;
    save_students();
    unlock();
    return true;
}

bool storage_get_at(int index, student_t *out)
{
    lock();
    bool ok = (index >= 0 && index < s_count);
    if (ok && out) *out = s_students[index];
    unlock();
    return ok;
}

bool storage_find(const char *symbol, student_t *out)
{
    lock();
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_students[i].symbol, symbol) == 0) {
            if (out) *out = s_students[i];
            unlock();
            return true;
        }
    }
    unlock();
    return false;
}

int storage_get_all(student_t *buf, int max)
{
    lock();
    int copy = (s_count < max) ? s_count : max;
    memcpy(buf, s_students, copy * sizeof(student_t));
    unlock();
    return copy;
}

int storage_search(const char *query, student_t *buf, int max)
{
    if (!query || query[0] == '\0') return storage_get_all(buf, max);

    lock();
    int found = 0;
    // Case-insensitive substring search on name or symbol
    for (int i = 0; i < s_count && found < max; i++) {
        // Simple case-insensitive check
        char lname[FIELD_NAME], lsymbol[FIELD_SYMBOL], lquery[FIELD_NAME];
        int j;
        for (j = 0; j < (int)sizeof(lname)-1 && s_students[i].name[j]; j++)
            lname[j] = (char)tolower((unsigned char)s_students[i].name[j]);
        lname[j] = '\0';
        for (j = 0; j < (int)sizeof(lsymbol)-1 && s_students[i].symbol[j]; j++)
            lsymbol[j] = (char)tolower((unsigned char)s_students[i].symbol[j]);
        lsymbol[j] = '\0';
        for (j = 0; j < (int)sizeof(lquery)-1 && query[j]; j++)
            lquery[j] = (char)tolower((unsigned char)query[j]);
        lquery[j] = '\0';

        if (strstr(lname, lquery) || strstr(lsymbol, lquery)) {
            buf[found++] = s_students[i];
        }
    }
    unlock();
    return found;
}

bool storage_clear(void)
{
    lock();
    s_count = 0;
    save_students();
    unlock();
    return true;
}

void storage_fs_info(size_t *used, size_t *total)
{
    size_t u = 0, t = 0;
    esp_littlefs_info("littlefs", &t, &u);
    if (used)  *used  = u;
    if (total) *total = t;
}
