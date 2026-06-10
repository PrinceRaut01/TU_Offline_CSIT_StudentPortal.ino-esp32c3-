/*
 * http_server.c
 *
 * Arduino equivalent: WebServer library with server.on() handlers.
 * ESP-IDF equivalent: esp_http_server with httpd_register_uri_handler().
 *
 * All routes:
 *   GET  /               – registration form (captive portal landing)
 *   POST /post           – submit new student registration
 *   GET  /admin          – admin panel (optional ?search=)
 *   GET  /clear          – delete all students
 *   GET  /download       – download CSV file
 *   GET  /student        – student detail (?symbol=)
 *   GET  /studentpdf     – student PDF download (?symbol=)
 *   GET  /logo.png       – serve logo from LittleFS
 *   GET  /favicon.ico    – tiny 204 response
 *   GET  /dashboard      – live stats web page
 *   GET  /api/stats      – JSON stats (AJAX)
 *   GET  /message        – send message to OLED (?msg=)
 *   GET  /face           – show face on OLED (?type=Happy|Sad|Blink)
 *   GET  /led            – control LED (?mode=ON|OFF|BLINK)
 *   GET  /oled           – OLED mode (?mode=dashboard)
 *   GET  /speed          – set scroll speed (?value=ms)
 *   Captive portal detection URLs → redirect to /
 */

#include "http_server.h"
#include "storage_manager.h"
#include "html_renderer.h"
#include "pdf_manager.h"
#include "csv_manager.h"
#include "event_logger.h"
#include "stats_manager.h"
#include "oled_manager.h"

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "cJSON.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static const char *TAG = "http";
static httpd_handle_t s_server = NULL;

// ── Admin password ────────────────────────────────────────────────────────────
// Change ADMIN_PASSWORD to whatever you want before flashing.
#define ADMIN_PASSWORD   "admin9706991774"
#define ADMIN_COOKIE     "tu_admin"

// ── Utility helpers ───────────────────────────────────────────────────────────

// Extract a query parameter from a URI like /admin?search=foo
// dst must be at least max_len bytes; returns true if found.
static bool get_query_param(httpd_req_t *req, const char *key,
                            char *dst, size_t max_len)
{
    char buf[256];
    if (httpd_req_get_url_query_str(req, buf, sizeof(buf)) != ESP_OK) return false;
    if (httpd_query_key_value(buf, key, dst, max_len) != ESP_OK) return false;
    return true;
}

// Send an HTML page response (frees buf)
static esp_err_t send_html(httpd_req_t *req, char *buf, int status_code)
{
    if (!buf) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    // Set headers to prevent caching (important for captive portal pages)
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache, no-store, must-revalidate");

    if (status_code == 200) {
        httpd_resp_send(req, buf, strlen(buf));
    } else {
        // Set custom status code
        char status[16];
        snprintf(status, sizeof(status), "%d", status_code);
        httpd_resp_set_status(req, (status_code == 302) ? "302 Found" : "200 OK");
        httpd_resp_send(req, buf, strlen(buf));
    }
    free(buf);
    return ESP_OK;
}

// Redirect to another URL
static esp_err_t redirect_to(httpd_req_t *req, const char *url)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", url);
    httpd_resp_send(req, "", 0);
    return ESP_OK;
}

// Returns true if the request carries the valid admin session cookie.
static bool admin_authenticated(httpd_req_t *req)
{
    char cookies[128] = {0};
    if (httpd_req_get_hdr_value_str(req, "Cookie", cookies, sizeof(cookies)) != ESP_OK)
        return false;
    char needle[80];
    snprintf(needle, sizeof(needle), ADMIN_COOKIE "=" ADMIN_PASSWORD);
    return strstr(cookies, needle) != NULL;
}

// ── Route handlers ────────────────────────────────────────────────────────────

// GET /  →  Registration form (also handles captive portal detection)
static esp_err_t handler_index(httpd_req_t *req)
{
    // Some OS captive portal detectors hit this exact URL
    const char *uri = req->uri;
    if (strstr(uri, "generate_204") || strstr(uri, "hotspot-detect") ||
        strstr(uri, "connecttest") || strstr(uri, "ncsi")) {
        return redirect_to(req, "http://192.168.4.1/");
    }
    return send_html(req, render_index(), 200);
}

// POST /post  →  Submit registration form
static esp_err_t handler_post(httpd_req_t *req)
{
    // Read the entire POST body
    int body_len = req->content_len;
    if (body_len <= 0 || body_len > 4096) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }

    char *body = malloc(body_len + 1);
    if (!body) { httpd_resp_send_500(req); return ESP_FAIL; }
    int rx = httpd_req_recv(req, body, body_len);
    if (rx <= 0) { free(body); httpd_resp_send_500(req); return ESP_FAIL; }
    body[rx] = '\0';

    // Parse each student field from the POST body
    student_t s;
    memset(&s, 0, sizeof(s));

#define PARSE_FIELD(dst, key, sz) \
    httpd_query_key_value(body, key, dst, sz)

    PARSE_FIELD(s.name,     "name",     FIELD_NAME);
    PARSE_FIELD(s.symbol,   "symbol",   FIELD_SYMBOL);
    PARSE_FIELD(s.college,  "college",  FIELD_COLLEGE);
    PARSE_FIELD(s.semester, "semester", FIELD_SEMESTER);
    PARSE_FIELD(s.contact,  "contact",  FIELD_CONTACT);
    PARSE_FIELD(s.email,    "email",    FIELD_EMAIL);
    PARSE_FIELD(s.address,  "address",  FIELD_ADDRESS);
    PARSE_FIELD(s.dob,      "dob",      FIELD_DOB);
    free(body);

    // Validate required fields
    if (s.name[0] == '\0' || s.symbol[0] == '\0') {
        return send_html(req, render_error("Name and Symbol are required."), 200);
    }
    if (storage_symbol_exists(s.symbol)) {
        return send_html(req, render_error(
            "&#9888; Student with this Symbol Number already registered."), 200);
    }

    if (!storage_add(&s)) {
        return send_html(req, render_error("Registration failed. Storage full?"), 200);
    }

    stats_inc_registrations();
    event_log(EVT_REGISTRATION, s.name);

    return send_html(req, render_success(
        "Your registration has been submitted successfully.", "/"), 200);
}

// GET /admin  →  Admin panel
// GET /admin-login  →  Show password form
static esp_err_t handler_admin_login_get(httpd_req_t *req)
{
    return send_html(req, render_admin_login(NULL), 200);
}

// POST /admin-login  →  Check password; set cookie on success
static esp_err_t handler_admin_login_post(httpd_req_t *req)
{
    int total = req->content_len;
    if (total <= 0 || total > 256) {
        return send_html(req, render_admin_login("Invalid request."), 200);
    }
    char *body = malloc(total + 1);
    if (!body) { httpd_resp_send_500(req); return ESP_FAIL; }
    int got = httpd_req_recv(req, body, total);
    if (got <= 0) { free(body); httpd_resp_send_500(req); return ESP_FAIL; }
    body[got] = '\0';

    char pass[64] = {0};
    httpd_query_key_value(body, "pass", pass, sizeof(pass));
    free(body);

    if (strcmp(pass, ADMIN_PASSWORD) == 0) {
        char cookie[96];
        snprintf(cookie, sizeof(cookie),
                 ADMIN_COOKIE "=" ADMIN_PASSWORD "; Path=/; HttpOnly");
        httpd_resp_set_hdr(req, "Set-Cookie", cookie);
        return redirect_to(req, "/admin");
    }
    return send_html(req, render_admin_login("Wrong password. Try again."), 200);
}

// GET /admin-logout  →  Clear session cookie and redirect to login
static esp_err_t handler_admin_logout(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Set-Cookie",
                       ADMIN_COOKIE "=; Path=/; HttpOnly; Max-Age=0");
    return redirect_to(req, "/admin-login");
}

static esp_err_t handler_admin(httpd_req_t *req)
{
    if (!admin_authenticated(req)) {
        return redirect_to(req, "/admin-login");
    }

    char search[64] = {0};
    get_query_param(req, "search", search, sizeof(search));
    stats_inc_admin();
    event_log(EVT_ADMIN_VISITED, NULL);

    // Chunked response: send page in small pieces so we never need a large
    // malloc. Peak heap usage ~3 KB instead of the previous ~129 KB.
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache, no-store, must-revalidate");

    // 1. Page header + search form + table column headers (~3 KB)
    char *head = render_admin_head(search);
    if (!head) { httpd_resp_send_500(req); return ESP_FAIL; }
    httpd_resp_sendstr_chunk(req, head);
    free(head);

    // 2. Student rows — one at a time (no large allocation)
    int sn = 1;
    if (search[0]) {
        // Search: bounded result buffer — max 50 matches = ~16 KB
        student_t *results = malloc(50 * sizeof(student_t));
        if (results) {
            int found = storage_search(search, results, 50);
            for (int i = 0; i < found; i++) {
                char *row = render_admin_row(&results[i], sn++);
                if (row) { httpd_resp_sendstr_chunk(req, row); free(row); }
            }
            free(results);
        }
    } else {
        // No search: read one student at a time from the static array (0 heap)
        int total = storage_count();
        for (int i = 0; i < total; i++) {
            student_t s;
            if (storage_get_at(i, &s)) {
                char *row = render_admin_row(&s, sn++);
                if (row) { httpd_resp_sendstr_chunk(req, row); free(row); }
            }
        }
    }

    // 3. Close table + footer links (~500 B)
    char *tail = render_admin_tail();
    if (tail) { httpd_resp_sendstr_chunk(req, tail); free(tail); }

    // Signal end of chunked response
    httpd_resp_sendstr_chunk(req, NULL);
    return ESP_OK;
}

// GET /clear  →  Delete all records
static esp_err_t handler_clear(httpd_req_t *req)
{
    storage_clear();
    stats_save();
    event_log(EVT_CLEAR_ALL, NULL);
    return send_html(req, render_success("All data cleared.", "/"), 200);
}

// GET /download  →  CSV file
static esp_err_t handler_download(httpd_req_t *req)
{
    char *csv = csv_generate_all();
    if (!csv) { httpd_resp_send_500(req); return ESP_FAIL; }

    httpd_resp_set_type(req, "text/csv; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Disposition",
                       "attachment; filename=\"Registrations.csv\"");
    httpd_resp_send(req, csv, strlen(csv));
    free(csv);

    stats_inc_csv();
    event_log(EVT_CSV_DOWNLOADED, NULL);
    return ESP_OK;
}

// GET /student?symbol=  →  Student detail page
static esp_err_t handler_student(httpd_req_t *req)
{
    char symbol[FIELD_SYMBOL] = {0};
    if (!get_query_param(req, "symbol", symbol, sizeof(symbol))) {
        return send_html(req, render_error("Missing symbol parameter."), 200);
    }
    return send_html(req, render_student(symbol), 200);
}

// GET /studentpdf?symbol=  →  Student PDF download
static esp_err_t handler_studentpdf(httpd_req_t *req)
{
    char symbol[FIELD_SYMBOL] = {0};
    if (!get_query_param(req, "symbol", symbol, sizeof(symbol))) {
        return send_html(req, render_error("Missing symbol parameter."), 200);
    }

    student_t s;
    if (!storage_find(symbol, &s)) {
        return send_html(req, render_error("Student not found."), 200);
    }

    size_t pdf_len = 0;
    char *pdf = pdf_generate_student(&s, &pdf_len);
    if (!pdf) { httpd_resp_send_500(req); return ESP_FAIL; }

    httpd_resp_set_type(req, "application/pdf");
    char cd[64];
    snprintf(cd, sizeof(cd), "attachment; filename=\"%s.pdf\"", s.symbol);
    httpd_resp_set_hdr(req, "Content-Disposition", cd);
    httpd_resp_send(req, pdf, pdf_len);
    free(pdf);

    stats_inc_pdf();
    event_log(EVT_PDF_GENERATED, s.name);
    return ESP_OK;
}

// GET /logo.png  →  Serve logo from LittleFS
static esp_err_t handler_logo(httpd_req_t *req)
{
    FILE *f = fopen("/littlefs/logo.png", "r");
    if (!f) {
        // If no logo, return a 1×1 transparent PNG placeholder
        static const uint8_t tiny_png[] = {
            0x89,0x50,0x4E,0x47,0x0D,0x0A,0x1A,0x0A,
            0x00,0x00,0x00,0x0D,0x49,0x48,0x44,0x52,
            0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01,
            0x08,0x06,0x00,0x00,0x00,0x1F,0x15,0xC4,
            0x89,0x00,0x00,0x00,0x0A,0x49,0x44,0x41,
            0x54,0x78,0x9C,0x62,0x00,0x01,0x00,0x00,
            0x05,0x00,0x01,0x0D,0x0A,0x2D,0xB4,0x00,
            0x00,0x00,0x00,0x49,0x45,0x4E,0x44,0xAE,
            0x42,0x60,0x82
        };
        httpd_resp_set_type(req, "image/png");
        httpd_resp_send(req, (const char *)tiny_png, sizeof(tiny_png));
        return ESP_OK;
    }

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    char *buf = malloc(sz);
    if (!buf) { fclose(f); httpd_resp_send_500(req); return ESP_FAIL; }
    fread(buf, 1, sz, f);
    fclose(f);

    httpd_resp_set_type(req, "image/png");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=3600");
    httpd_resp_send(req, buf, sz);
    free(buf);
    return ESP_OK;
}

// GET /favicon.ico  →  No content (saves bandwidth)
static esp_err_t handler_favicon(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

// GET /dashboard  →  Live stats page
static esp_err_t handler_dashboard(httpd_req_t *req)
{
    if (!admin_authenticated(req)) {
        return redirect_to(req, "/admin-login");
    }
    return send_html(req, render_dashboard(), 200);
}

// GET /api/stats  →  JSON stats for AJAX
static esp_err_t handler_api_stats(httpd_req_t *req)
{
    const stats_t *st = stats_get();
    size_t fs_used = 0, fs_total = 1;
    storage_fs_info(&fs_used, &fs_total);
    uint32_t uptime_s = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    uint32_t heap_kb  = esp_get_free_heap_size() / 1024;

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "total_registrations",  st->total_registrations);
    cJSON_AddNumberToObject(root, "session_registrations",st->session_registrations);
    cJSON_AddNumberToObject(root, "pdf_downloads",        st->pdf_downloads);
    cJSON_AddNumberToObject(root, "csv_downloads",        st->csv_downloads);
    cJSON_AddNumberToObject(root, "admin_visits",         st->admin_visits);
    cJSON_AddNumberToObject(root, "connected_clients",    st->connected_clients);
    cJSON_AddNumberToObject(root, "free_heap_kb",         heap_kb);
    cJSON_AddNumberToObject(root, "uptime_s",             uptime_s);
    cJSON_AddNumberToObject(root, "fs_used_kb",           fs_used / 1024);
    cJSON_AddNumberToObject(root, "fs_total_kb",          fs_total / 1024);
    cJSON_AddStringToObject(root, "last_event",
                            event_logger_get_last_message());

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_send(req, json_str, strlen(json_str));
    free(json_str);
    return ESP_OK;
}

// GET /message?msg=  →  Display text on OLED
static esp_err_t handler_message(httpd_req_t *req)
{
    char msg[128] = {0};
    if (get_query_param(req, "msg", msg, sizeof(msg)) && msg[0]) {
        oled_show_message(msg);
        stats_inc_messages();
        event_log(EVT_MESSAGE_SENT, msg);
    }
    return redirect_to(req, "/dashboard");
}

// GET /face?type=Happy|Sad|Blink  →  Show face on OLED
static esp_err_t handler_face(httpd_req_t *req)
{
    char type[16] = {0};
    if (get_query_param(req, "type", type, sizeof(type))) {
        face_type_t face = FACE_HAPPY;
        if      (strcmp(type, "Sad")   == 0) face = FACE_SAD;
        else if (strcmp(type, "Blink") == 0) face = FACE_BLINK;
        oled_show_face(face);
        event_log(EVT_FACE_SHOWN, type);
    }
    return redirect_to(req, "/dashboard");
}

// GET /led?mode=ON|OFF|BLINK  →  Control blue LED
static esp_err_t handler_led(httpd_req_t *req)
{
    char mode[8] = {0};
    if (get_query_param(req, "mode", mode, sizeof(mode))) {
        led_mode_t m = LED_MODE_OFF;
        if      (strcmp(mode, "ON")    == 0) m = LED_MODE_ON;
        else if (strcmp(mode, "BLINK") == 0) m = LED_MODE_BLINK;
        oled_set_led(m);
        event_log(EVT_LED_CHANGED, mode);
    }
    return redirect_to(req, "/dashboard");
}

// GET /oled?mode=dashboard  →  Return to dashboard mode
static esp_err_t handler_oled(httpd_req_t *req)
{
    char mode[16] = {0};
    if (get_query_param(req, "mode", mode, sizeof(mode))) {
        if (strcmp(mode, "dashboard") == 0) oled_show_dashboard();
    }
    return redirect_to(req, "/dashboard");
}

// GET /speed?value=ms  →  Set OLED scroll speed
static esp_err_t handler_speed(httpd_req_t *req)
{
    char val[8] = {0};
    if (get_query_param(req, "value", val, sizeof(val))) {
        int ms = atoi(val);
        oled_set_scroll_speed((uint32_t)ms);
    }
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_send(req, "OK", 2);
    return ESP_OK;
}

// Catch-all: redirect everything else to / (for captive portal)
static esp_err_t handler_catchall(httpd_req_t *req, httpd_err_code_t err)
{
    return redirect_to(req, "http://192.168.4.1/");
}

// ── Register all routes ───────────────────────────────────────────────────────

// Rename macro params so they don't collide with the httpd_uri_t field names
// (.uri, .method, .handler are struct fields; if param names match, the C
//  preprocessor expands them inside the initializer and breaks compilation).
#define REGISTER(req_method, uri_path, req_handler) \
    do { \
        httpd_uri_t _h = { \
            .uri     = (uri_path), \
            .method  = (req_method), \
            .handler = (req_handler) \
        }; \
        httpd_register_uri_handler(s_server, &_h); \
    } while(0)

esp_err_t http_server_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets  = 7;
    cfg.lru_purge_enable  = true;
    cfg.uri_match_fn      = httpd_uri_match_wildcard;
    cfg.stack_size        = 16384;
    cfg.max_uri_handlers  = 30;  // we register 24 routes; default is only 8

    esp_err_t ret = httpd_start(&s_server, &cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server: %s", esp_err_to_name(ret));
        return ret;
    }

    // Registration portal routes
    REGISTER(HTTP_GET,  "/",            handler_index);
    REGISTER(HTTP_POST, "/post",        handler_post);
    REGISTER(HTTP_GET,  "/admin",          handler_admin);
    REGISTER(HTTP_GET,  "/admin-login",    handler_admin_login_get);
    REGISTER(HTTP_POST, "/admin-login",    handler_admin_login_post);
    REGISTER(HTTP_GET,  "/admin-logout",   handler_admin_logout);
    REGISTER(HTTP_GET,  "/clear",       handler_clear);
    REGISTER(HTTP_GET,  "/download",    handler_download);
    REGISTER(HTTP_GET,  "/student",     handler_student);
    REGISTER(HTTP_GET,  "/studentpdf",  handler_studentpdf);

    // Assets
    REGISTER(HTTP_GET,  "/logo.png",    handler_logo);
    REGISTER(HTTP_GET,  "/favicon.ico", handler_favicon);

    // Dashboard and API
    REGISTER(HTTP_GET,  "/dashboard",   handler_dashboard);
    REGISTER(HTTP_GET,  "/api/stats",   handler_api_stats);

    // OLED and LED control
    REGISTER(HTTP_GET,  "/message",     handler_message);
    REGISTER(HTTP_GET,  "/send",        handler_message);   // alias for /send?msg=
    REGISTER(HTTP_GET,  "/face",        handler_face);
    REGISTER(HTTP_GET,  "/button",      handler_face);      // alias for /button?type=
    REGISTER(HTTP_GET,  "/led",         handler_led);
    REGISTER(HTTP_GET,  "/oled",        handler_oled);
    REGISTER(HTTP_GET,  "/speed",       handler_speed);

    // Captive portal detection endpoints
    REGISTER(HTTP_GET,  "/generate_204",        handler_index);
    REGISTER(HTTP_GET,  "/hotspot-detect.html", handler_index);
    REGISTER(HTTP_GET,  "/connecttest.txt",     handler_index);
    REGISTER(HTTP_GET,  "/ncsi.txt",            handler_index);
    REGISTER(HTTP_GET,  "/redirect",            handler_index);

    // Catch-all: redirect any unregistered URL → captive portal
    httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, handler_catchall);

    ESP_LOGI(TAG, "HTTP server started on port 80");
    return ESP_OK;
}

void http_server_stop(void)
{
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
    }
}
