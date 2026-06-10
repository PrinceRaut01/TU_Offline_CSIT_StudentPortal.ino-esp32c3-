#pragma once
#include <stddef.h>

// Generates a UTF-8 CSV string containing all student records.
// Returns a heap-allocated null-terminated string.
// Caller must free() the returned buffer.
// Returns NULL on allocation failure or if there are no students.
char *csv_generate_all(void);
