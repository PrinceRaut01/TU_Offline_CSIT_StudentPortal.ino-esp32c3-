/*
 * html_renderer.c
 *
 * UI matches the original Arduino (ESP8266) version exactly:
 *   - White background, Century Gothic font
 *   - Navy nav bar (#003366), red submit button (#cc0000)
 *   - Same form field order and labels
 *   - Same admin table columns: SN|Name|Contact|Email|Address|DOB|Symbol|College|Semester
 *   - Same 4-second auto-redirect after successful registration
 *   - Same footer credit line
 *
 * ESP-IDF extras kept: /dashboard, OLED/LED control, JSON API stats.
 */

#include "html_renderer.h"
#include "storage_manager.h"
#include "stats_manager.h"

#include "esp_timer.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <inttypes.h>

// ── CSS – matches original Arduino CSS exactly, with small extras for dashboard
#define CSS_COMMON \
"body{background:#fff;font-family:'Century Gothic',sans-serif;font-size:18px;margin:0;}" \
"nav{background:#003366;color:#fff;padding:1em;text-align:center;}" \
"nav img{height:55px;display:block;margin:0 auto 6px;}" \
"nav b{font-size:1.5em;}" \
"h1{color:#003366;text-align:center;}" \
"form{padding:1em;}" \
"label{display:block;font-weight:bold;margin-top:10px;}" \
"input,select{width:100%;padding:9px;margin:6px 0;border:1px solid #555;" \
"border-radius:8px;box-sizing:border-box;font-size:16px;}" \
"input[type=submit]{background:#cc0000;color:white;font-weight:bold;cursor:pointer;}" \
"table{border-collapse:collapse;width:100%;}" \
"th,td{border:1px solid #333;padding:8px;text-align:left;}" \
"a{color:#003366;}" \
".q{text-align:center;padding:1em;color:#888;font-size:.8em;}" \
/* extras for dashboard/buttons */ \
".btn{display:inline-block;padding:10px 15px;border:none;border-radius:8px;" \
"color:white;font-weight:bold;text-decoration:none;cursor:pointer;font-size:15px;margin:2px;}" \
".stat-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(130px,1fr));gap:10px;padding:1em;}" \
".stat-box{background:#f0f4ff;border:1px solid #003366;border-radius:6px;padding:12px;text-align:center;}" \
".stat-box .val{font-size:1.8em;font-weight:bold;color:#003366;}" \
".stat-box .lbl{font-size:.72em;color:#555;margin-top:4px;}" \
".ctrl{background:#f9f9f9;border:1px solid #ccc;border-radius:8px;padding:1em;margin:1em 0;}"

#define SUBTITLE "Tribhuvan University Registration Portal"
#define TITLE_REGISTER "BSc.CSIT Registration Form"
#define TITLE_ADMIN    "Registered Students"
#define TITLE_CLEARED  "Cleared"
#define TITLE_THANKYOU "Thank You!"

// ── Helpers ───────────────────────────────────────────────────────────────────

static void sappend(char *buf, size_t *pos, size_t cap, const char *str)
{
    size_t len = strlen(str);
    if (*pos + len + 1 > cap) return;
    memcpy(buf + *pos, str, len);
    *pos += len;
    buf[*pos] = '\0';
}

static void sappendf(char *buf, size_t *pos, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char tmp[512];
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    sappend(buf, pos, cap, tmp);
}

// Writes the opening HTML – nav bar + h1 title, matching Arduino header()
static void write_header(char *buf, size_t *pos, size_t cap, const char *title)
{
    sappend(buf, pos, cap,
        "<!DOCTYPE html><html><head>"
        "<meta charset='UTF-8'>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<style>" CSS_COMMON "</style>"
        "</head><body>"
        "<nav>"
        "<img src='/logo.png' alt='Tribhuvan University Logo'>"
        "<b>Tribhuvan University</b><br>" SUBTITLE
        "</nav>");
    sappendf(buf, pos, cap, "<h1>%s</h1><div>", title);
}

// Writes the closing footer, matching Arduino footer()
static void write_footer(char *buf, size_t *pos, size_t cap)
{
    sappend(buf, pos, cap,
        "</div>"
        "<div class=q>"
        "<a>Vivek Kumar Chaudhary(79011406) Sushma Mandal(79011403) "
        "Swastika Kumari(79011404) | Tribhuvan University - CSIT</a>"
        "</div>"
        "</body></html>");
}

// ── render_index: Registration form ──────────────────────────────────────────
// Field order matches Arduino exactly:
//   Name → Contact → Email → Address → DOB → Symbol → College → Semester
char *render_index(void)
{
    const size_t CAP = 6 * 1024;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    write_header(buf, &pos, CAP, TITLE_REGISTER);

    sappend(buf, &pos, CAP,
        "<form action='/post' method='POST'>"

        "<label>Full Name:</label>"
        "<input type='text' name='name' required>"

        "<label>Contact Number:</label>"
        "<input type='number' name='contact' required>"

        "<label>Email:</label>"
        "<input type='email' name='email' required>"

        "<label>Address:</label>"
        "<input type='text' name='address' required>"

        "<label>Date of Birth:</label>"
        "<input type='date' name='dob' required>"

        "<label>Symbol Number:</label>"
        "<input type='text' name='symbol' required maxlength='19'>"

        "<label>College Name:</label>"
        "<input type='text' name='college' required>"

        "<label>Semester:</label>"
        "<select name='semester' required>"
        "<option value='1st'>1st Semester</option>"
        "<option value='2nd'>2nd Semester</option>"
        "<option value='3rd'>3rd Semester</option>"
        "<option value='4th'>4th Semester</option>"
        "<option value='5th'>5th Semester</option>"
        "<option value='6th'>6th Semester</option>"
        "<option value='7th'>7th Semester</option>"
        "<option value='8th'>8th Semester</option>"
        "</select>"

        "<br><br>"
        "<input type='submit' value='Register Now'>"
        "</form>"

        "<p style='padding:0 1em;font-size:.8em;color:#555'>"
        "&#128274; Visit <a href='/admin'>Admin Panel</a> to view all registrations "
        "| <a href='/dashboard'>Dashboard</a>"
        "</p>");

    write_footer(buf, &pos, CAP);
    return buf;
}

// ── render_admin: Admin panel ─────────────────────────────────────────────────
// Table columns match Arduino exactly:
//   SN | Name | Contact | Email | Address | DOB | Symbol* | College | Semester
// (*Symbol is a link to the student detail page)
char *render_admin(const char *search)
{
    const size_t CAP = 64 * 1024;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    write_header(buf, &pos, CAP, TITLE_ADMIN);

    // Search box
    sappendf(buf, &pos, CAP,
        "<form method='get' action='/admin' style='margin:1em;'>"
        "<input type='text' name='search' "
        "placeholder='Search by Name, Symbol...' value='%s' style='width:70%%'>"
        "<input type='submit' value='Search'>"
        "</form>",
        search ? search : "");

    // Load students into heap buffer (avoids large stack frame)
    student_t *students = malloc(MAX_STUDENTS * sizeof(student_t));
    if (!students) { free(buf); return NULL; }

    int count = (search && search[0])
              ? storage_search(search, students, MAX_STUDENTS)
              : storage_get_all(students, MAX_STUDENTS);

    // Student table
    sappend(buf, &pos, CAP,
        "<div style='overflow-x:auto'>"
        "<table><tr>"
        "<th>SN</th><th>Name</th><th>Contact</th><th>Email</th>"
        "<th>Address</th><th>DOB</th><th>Symbol</th><th>College</th><th>Semester</th>"
        "</tr>");

    for (int i = 0; i < count; i++) {
        sappendf(buf, &pos, CAP,
            "<tr>"
            "<td>%d</td>"
            "<td>%s</td>"
            "<td>%s</td>"
            "<td>%s</td>"
            "<td>%s</td>"
            "<td>%s</td>"
            "<td><a href='/student?symbol=%s'>%s</a></td>"
            "<td>%s</td>"
            "<td>%s</td>"
            "</tr>",
            i + 1,
            students[i].name,
            students[i].contact,
            students[i].email,
            students[i].address,
            students[i].dob,
            students[i].symbol, students[i].symbol,
            students[i].college,
            students[i].semester);
    }

    sappend(buf, &pos, CAP, "</table></div>");
    free(students);

    // Footer actions – matches Arduino layout
    sappend(buf, &pos, CAP,
        "<center style='margin:14px;'>"
        "<a href='/'>Back</a>"
        " | <a href='/clear' onclick=\"return confirm('Delete ALL records?')\">Clear All</a>"
        " | <a href='/download'>"
        "<button style='background:#0066cc;color:white;padding:10px 15px;"
        "border:none;border-radius:8px;cursor:pointer;'>Download CSV</button>"
        "</a>"
        " | <a href='/dashboard'>Dashboard</a>"
        "</center>");

    write_footer(buf, &pos, CAP);
    return buf;
}

// ── Chunked admin helpers ─────────────────────────────────────────────────────
// These three functions let handler_admin stream the page in small pieces so
// it never needs a large heap allocation. Peak usage: ~3 KB per call.

char *render_admin_head(const char *search)
{
    const size_t CAP = 4 * 1024;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    write_header(buf, &pos, CAP, TITLE_ADMIN);

    sappendf(buf, &pos, CAP,
        "<form method='get' action='/admin' style='margin:1em;'>"
        "<input type='text' name='search' "
        "placeholder='Search by Name, Symbol...' value='%s' style='width:70%%'>"
        "<input type='submit' value='Search'>"
        "</form>"
        "<div style='overflow-x:auto'>"
        "<table><tr>"
        "<th>SN</th><th>Name</th><th>Contact</th><th>Email</th>"
        "<th>Address</th><th>DOB</th><th>Symbol</th><th>College</th><th>Semester</th>"
        "</tr>",
        search ? search : "");

    return buf;
}

char *render_admin_row(const student_t *s, int sn)
{
    // Max row size: SN(4) + fields (59+15+59+79+15+19*2+59+11) + HTML tags (~300) = ~650 bytes
    const size_t CAP = 768;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    sappendf(buf, &pos, CAP,
        "<tr>"
        "<td>%d</td>"
        "<td>%s</td>"
        "<td>%s</td>"
        "<td>%s</td>"
        "<td>%s</td>"
        "<td>%s</td>"
        "<td><a href='/student?symbol=%s'>%s</a></td>"
        "<td>%s</td>"
        "<td>%s</td>"
        "</tr>",
        sn,
        s->name, s->contact, s->email, s->address, s->dob,
        s->symbol, s->symbol,
        s->college, s->semester);

    return buf;
}

char *render_admin_tail(void)
{
    const size_t CAP = 640;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    sappend(buf, &pos, CAP,
        "</table></div>"
        "<center style='margin:14px;'>"
        "<a href='/'>Back</a>"
        " | <a href='/clear' onclick=\"return confirm('Delete ALL records?')\">Clear All</a>"
        " | <a href='/download'>"
        "<button style='background:#0066cc;color:white;padding:10px 15px;"
        "border:none;border-radius:8px;cursor:pointer;'>Download CSV</button>"
        "</a>"
        " | <a href='/dashboard'>Dashboard</a>"
        " | <a href='/admin-logout' style='color:#cc0000;'>Logout</a>"
        "</center>");
    write_footer(buf, &pos, CAP);
    return buf;
}

// ── render_admin_login: Password gate for admin panel ─────────────────────────
char *render_admin_login(const char *error)
{
    const size_t CAP = 2 * 1024;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    write_header(buf, &pos, CAP, "Admin Login");

    sappend(buf, &pos, CAP,
        "<div style='max-width:320px;margin:0 auto;padding:1em;'>"
        "<form action='/admin-login' method='POST'>"
        "<label>Admin Password:</label>"
        "<input type='password' name='pass' required autofocus "
        "placeholder='Enter password'>"
        "<br><br>"
        "<input type='submit' value='Login'>"
        "</form>");

    if (error && error[0]) {
        sappendf(buf, &pos, CAP,
            "<p style='color:#cc0000;font-weight:bold;margin-top:12px;'>%s</p>",
            error);
    }

    sappend(buf, &pos, CAP, "</div>");
    write_footer(buf, &pos, CAP);
    return buf;
}

// ── render_student: Student detail page ──────────────────────────────────────
// Matches Arduino studentDetails(): field/value table + PDF button + back link
char *render_student(const char *symbol)
{
    student_t s;
    if (!storage_find(symbol, &s)) {
        return render_error("&#9888; Student not found!");
    }

    const size_t CAP = 4 * 1024;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    write_header(buf, &pos, CAP, "Student Details");

    sappend(buf, &pos, CAP,
        "<table>"
        "<tr><th>Field</th><th>Value</th></tr>");

    sappendf(buf, &pos, CAP,
        "<tr><td>Name</td><td>%s</td></tr>"
        "<tr><td>Contact</td><td>%s</td></tr>"
        "<tr><td>Email</td><td>%s</td></tr>"
        "<tr><td>Address</td><td>%s</td></tr>"
        "<tr><td>Date of Birth</td><td>%s</td></tr>"
        "<tr><td>Symbol Number</td><td>%s</td></tr>"
        "<tr><td>College</td><td>%s</td></tr>"
        "<tr><td>Semester</td><td>%s</td></tr>",
        s.name, s.contact, s.email, s.address,
        s.dob, s.symbol, s.college, s.semester);

    sappend(buf, &pos, CAP, "</table><br>");

    sappendf(buf, &pos, CAP,
        "<center>"
        "<a href='/studentpdf?symbol=%s'>"
        "<button style='background:#0066cc;color:white;padding:10px 15px;"
        "border:none;border-radius:8px;cursor:pointer;'>Download PDF</button>"
        "</a><br><br>"
        "<a href='/admin'>Back to Students List</a>"
        "</center>",
        s.symbol);

    write_footer(buf, &pos, CAP);
    return buf;
}

// ── render_success: Registration accepted ─────────────────────────────────────
// Matches Arduino posted(): shows message, redirects to / after 4 seconds
char *render_success(const char *msg, const char *redirect_url)
{
    const size_t CAP = 1024;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    write_header(buf, &pos, CAP, TITLE_THANKYOU);
    sappendf(buf, &pos, CAP,
        "<p>%s</p>"
        "<script>setTimeout(function(){window.location.href='%s'},4000);</script>",
        msg,
        redirect_url ? redirect_url : "/");
    write_footer(buf, &pos, CAP);
    return buf;
}

// ── render_error ──────────────────────────────────────────────────────────────
char *render_error(const char *msg)
{
    const size_t CAP = 1024;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    write_header(buf, &pos, CAP, "Error");
    sappendf(buf, &pos, CAP, "<p>%s</p><a href='/'>Back</a>", msg);
    write_footer(buf, &pos, CAP);
    return buf;
}

// ── render_dashboard: Live stats + OLED/LED control (ESP-IDF extra) ──────────
// Styled consistently with the portal theme (white bg, navy accents).
char *render_dashboard(void)
{
    const size_t CAP = 8 * 1024;
    char *buf = malloc(CAP);
    if (!buf) return NULL;
    size_t pos = 0;

    const stats_t *st = stats_get();
    size_t fs_used = 0, fs_total = 1;
    storage_fs_info(&fs_used, &fs_total);
    uint32_t uptime_s = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    uint32_t heap_kb  = heap_caps_get_free_size(MALLOC_CAP_DEFAULT) / 1024;

    write_header(buf, &pos, CAP, "Live Dashboard");

    sappend(buf, &pos, CAP,
        "<p id='ts' style='text-align:right;font-size:.8em;color:#888'>"
        "Auto-refreshes every 3 seconds</p>"
        "<div class='stat-grid'>");

    sappendf(buf, &pos, CAP,
        "<div class='stat-box'><div class='val'>%"PRIu32"</div>"
        "<div class='lbl'>Total Students</div></div>",
        st->total_registrations);

    sappendf(buf, &pos, CAP,
        "<div class='stat-box'><div class='val'>%"PRIu32"</div>"
        "<div class='lbl'>This Session</div></div>",
        st->session_registrations);

    sappendf(buf, &pos, CAP,
        "<div class='stat-box'><div class='val'>%"PRIu32"</div>"
        "<div class='lbl'>PDF Downloads</div></div>",
        st->pdf_downloads);

    sappendf(buf, &pos, CAP,
        "<div class='stat-box'><div class='val'>%"PRIu32"</div>"
        "<div class='lbl'>CSV Downloads</div></div>",
        st->csv_downloads);

    sappendf(buf, &pos, CAP,
        "<div class='stat-box'><div class='val'>%"PRIu32"</div>"
        "<div class='lbl'>WiFi Clients</div></div>",
        st->connected_clients);

    sappendf(buf, &pos, CAP,
        "<div class='stat-box'><div class='val'>%"PRIu32"KB</div>"
        "<div class='lbl'>Free Heap</div></div>",
        heap_kb);

    sappendf(buf, &pos, CAP,
        "<div class='stat-box'><div class='val'>%"PRIu32"s</div>"
        "<div class='lbl'>Uptime</div></div>",
        uptime_s);

    sappendf(buf, &pos, CAP,
        "<div class='stat-box'><div class='val'>%"PRIu32"%%</div>"
        "<div class='lbl'>Storage</div></div>",
        (uint32_t)((fs_used * 100) / fs_total));

    sappend(buf, &pos, CAP, "</div>");

    // OLED control
    sappend(buf, &pos, CAP,
        "<div class='ctrl'>"
        "<b>Send message to OLED:</b><br>"
        "<form action='/message' method='GET' style='display:flex;gap:8px;margin-top:8px;'>"
        "<input name='msg' placeholder='Type message...' style='flex:1'>"
        "<input type='submit' value='Send' style='width:auto'>"
        "</form>"
        "<div style='margin-top:10px;'>"
        "<b>Face:</b> "
        "<a class='btn' style='background:#27ae60' href='/face?type=Happy'>&#128522; Happy</a>"
        "<a class='btn' style='background:#2980b9' href='/face?type=Sad'>&#128542; Sad</a>"
        "<a class='btn' style='background:#e91e63' href='/face?type=Blink'>&#128521; Blink</a>"
        "<a class='btn' style='background:#555' href='/oled?mode=dashboard'>Dashboard</a>"
        "</div>"
        "<div style='margin-top:10px;'>"
        "<b>LED:</b> "
        "<a class='btn' style='background:#27ae60' href='/led?mode=ON'>ON</a>"
        "<a class='btn' style='background:#cc0000' href='/led?mode=OFF'>OFF</a>"
        "<a class='btn' style='background:#f57c00' href='/led?mode=BLINK'>BLINK</a>"
        "</div>"
        "</div>");

    // Navigation
    sappend(buf, &pos, CAP,
        "<center style='margin:14px;'>"
        "<a href='/'>New Registration</a>"
        " | <a href='/admin'>Admin Panel</a>"
        " | <a href='/download'>Download CSV</a>"
        "</center>");

    // AJAX refresh script
    sappend(buf, &pos, CAP,
        "<script>"
        "setInterval(()=>fetch('/api/stats').then(r=>r.json()).then(d=>{"
        "document.getElementById('ts').textContent="
        "'Last update: '+new Date().toLocaleTimeString();"
        "}),3000);"
        "</script>");

    write_footer(buf, &pos, CAP);
    return buf;
}
