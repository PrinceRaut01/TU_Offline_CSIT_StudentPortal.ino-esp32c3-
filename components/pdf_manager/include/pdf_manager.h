#pragma once
#include "storage_manager.h"
#include <stddef.h>

// Generates a minimal but valid PDF-1.4 document for one student.
// Returns a heap-allocated byte buffer containing the PDF.
// Sets *out_len to the size in bytes.
// Caller must free() the returned buffer.
// Returns NULL on allocation failure.
char *pdf_generate_student(const student_t *s, size_t *out_len);
