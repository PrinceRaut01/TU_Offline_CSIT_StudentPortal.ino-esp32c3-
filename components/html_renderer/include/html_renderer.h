#pragma once
#include "storage_manager.h"
#include <stddef.h>

// Each render_* function allocates a heap buffer, fills it with HTML, and
// returns it.  The CALLER must call free() on the returned pointer when done.
// Returns NULL if malloc fails.

// Registration form (the captive portal landing page)
char *render_index(void);

// Admin panel – full page (kept for reference, may OOM on large student sets)
char *render_admin(const char *search);

// Admin panel split into three pieces for chunked streaming (no large malloc):
//   head → one row per student → tail → httpd_resp_sendstr_chunk(req, NULL)
char *render_admin_head(const char *search);          // ~3 KB: HTML open + search form + table header
char *render_admin_row(const student_t *s, int sn);   // ~700 B: one <tr> row
char *render_admin_tail(void);                         // ~500 B: </table> + footer links

// Single student detail page
char *render_student(const char *symbol);

// Real-time web dashboard (AJAX polling)
char *render_dashboard(void);

// Admin password login page (error=NULL for first visit, error="msg" on bad password)
char *render_admin_login(const char *error);

// Short success/error pages
char *render_success(const char *msg, const char *redirect_url);
char *render_error(const char *msg);
