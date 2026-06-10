/*
 * csv_manager.c
 *
 * Generates a comma-separated values file from all registered students.
 * Each field is wrapped in double quotes to handle commas in names/addresses.
 */

#include "csv_manager.h"
#include "storage_manager.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "csv_mgr";

char *csv_generate_all(void)
{
    int count = storage_count();

    // Estimate buffer size: header + count * (max 300 bytes per row)
    size_t cap = 256 + (size_t)count * 350;
    char *buf = malloc(cap);
    if (!buf) {
        ESP_LOGE(TAG, "malloc failed");
        return NULL;
    }

    // CSV header row (BOM for Excel compatibility with UTF-8)
    size_t pos = 0;
    pos += snprintf(buf + pos, cap - pos,
        "\xEF\xBB\xBF"   // UTF-8 BOM so Excel opens correctly
        "SN,Name,Symbol,College,Semester,Contact,Email,Address,DOB\r\n");

    if (count == 0) {
        buf[pos] = '\0';
        return buf;
    }

    student_t *students = malloc(count * sizeof(student_t));
    if (!students) { free(buf); return NULL; }

    count = storage_get_all(students, count);

    for (int i = 0; i < count && pos < cap - 350; i++) {
        const student_t *s = &students[i];
        pos += snprintf(buf + pos, cap - pos,
            "%d,"
            "\"%s\","
            "\"%s\","
            "\"%s\","
            "\"%s\","
            "\"%s\","
            "\"%s\","
            "\"%s\","
            "\"%s\"\r\n",
            i + 1,
            s->name, s->symbol, s->college, s->semester,
            s->contact, s->email, s->address, s->dob);
    }

    free(students);
    buf[pos] = '\0';
    ESP_LOGI(TAG, "CSV generated: %zu bytes for %d students", pos, count);
    return buf;
}
