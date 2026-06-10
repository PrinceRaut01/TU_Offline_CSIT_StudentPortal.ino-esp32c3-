#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

// Maximum number of students stored
#define MAX_STUDENTS    200

// Field size limits (includes null terminator)
#define FIELD_NAME      60
#define FIELD_SYMBOL    20   // Symbol number is the unique key
#define FIELD_COLLEGE   60
#define FIELD_SEMESTER  12
#define FIELD_CONTACT   16
#define FIELD_EMAIL     60
#define FIELD_ADDRESS   80
#define FIELD_DOB       16

// A single student record – matches the original Arduino struct fields
typedef struct {
    char name[FIELD_NAME];
    char symbol[FIELD_SYMBOL];
    char college[FIELD_COLLEGE];
    char semester[FIELD_SEMESTER];
    char contact[FIELD_CONTACT];
    char email[FIELD_EMAIL];
    char address[FIELD_ADDRESS];
    char dob[FIELD_DOB];
} student_t;

// --- Lifecycle ---
// Mounts LittleFS and loads existing students from /littlefs/students.json
esp_err_t storage_init(void);

// --- CRUD operations ---
int   storage_count(void);                                      // current student count
bool  storage_add(const student_t *s);                          // add (fails if symbol duplicate)
bool  storage_get_at(int index, student_t *out);                // get student by index (no malloc)
bool  storage_find(const char *symbol, student_t *out);         // find by symbol number
int   storage_get_all(student_t *buf, int max);                 // copy all into caller buffer
int   storage_search(const char *query, student_t *buf, int max); // search by name or symbol
bool  storage_clear(void);                                      // delete all records
bool  storage_symbol_exists(const char *symbol);

// --- LittleFS helpers ---
// Returns used/total bytes of the LittleFS partition
void  storage_fs_info(size_t *used, size_t *total);
