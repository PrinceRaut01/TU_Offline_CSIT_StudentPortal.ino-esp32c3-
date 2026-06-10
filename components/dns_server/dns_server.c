/*
 * dns_server.c
 *
 * Arduino equivalent: DNSServer library  →  dnsServer.processNextRequest()
 * ESP-IDF equivalent: a FreeRTOS task listening on a raw UDP socket (port 53).
 *
 * How captive portal detection works:
 *  1. Phone connects to our WiFi AP.
 *  2. Phone sends a DNS query for some random domain to find out if it has
 *     real internet.
 *  3. Our DNS server catches that query and replies with OUR IP (192.168.4.1).
 *  4. Phone tries HTTP to that IP, sees our registration page, and shows
 *     the "Sign in to network" popup automatically.
 */

#include "dns_server.h"
#include "wifi_manager.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"

#include <string.h>
#include <stdint.h>
#include <stdbool.h>

static const char *TAG = "dns_server";
static TaskHandle_t s_dns_task = NULL;
static volatile bool s_running = false;

// ── DNS packet header (RFC 1035) ──────────────────────────────────────────────
// All multi-byte fields are big-endian in DNS packets.
// htons() converts host byte order → network byte order.
typedef struct __attribute__((packed)) {
    uint16_t id;
    uint16_t flags;
    uint16_t qdcount;
    uint16_t ancount;
    uint16_t nscount;
    uint16_t arcount;
} dns_header_t;

// Build a DNS response packet that answers every A-record query with our IP
static int build_response(const uint8_t *req, int req_len,
                          uint8_t *resp, int resp_size,
                          uint32_t reply_ip)
{
    if (req_len < (int)sizeof(dns_header_t)) return -1;

    // Copy the original query into our response buffer
    if (req_len > resp_size - 16) return -1;
    memcpy(resp, req, req_len);

    // Modify the header flags: QR=1 (response), AA=1 (authoritative), RA=1
    dns_header_t *hdr = (dns_header_t *)resp;
    hdr->flags   = htons(0x8400);  // QR|AA|RCODE=0
    hdr->ancount = htons(1);       // one answer

    // Append an A-record answer
    // Name: pointer back to the question name at offset 12 (0xC00C)
    uint8_t *p = resp + req_len;
    *p++ = 0xC0; *p++ = 0x0C;  // pointer to question name
    *p++ = 0x00; *p++ = 0x01;  // type A
    *p++ = 0x00; *p++ = 0x01;  // class IN
    *p++ = 0x00; *p++ = 0x00;
    *p++ = 0x00; *p++ = 0x3C;  // TTL = 60 seconds
    *p++ = 0x00; *p++ = 0x04;  // RDLENGTH = 4 bytes
    // RDATA = IP address (already in network byte order from wifi_manager_get_ip())
    memcpy(p, &reply_ip, 4);
    p += 4;

    return (int)(p - resp);
}

static void dns_task(void *arg)
{
    uint32_t reply_ip = wifi_manager_get_ip();

    // Create a UDP socket on port 53
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "socket() failed");
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_port        = htons(53),
        .sin_addr.s_addr = INADDR_ANY,
    };
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind() failed on port 53");
        close(sock);
        vTaskDelete(NULL);
        return;
    }

    // Set a receive timeout so the task can be stopped cleanly
    struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    ESP_LOGI(TAG, "DNS captive portal listening on port 53");

    static uint8_t req_buf[512];
    static uint8_t resp_buf[512];
    struct sockaddr_in client;
    socklen_t client_len = sizeof(client);

    while (s_running) {
        int len = recvfrom(sock, req_buf, sizeof(req_buf), 0,
                           (struct sockaddr *)&client, &client_len);
        if (len < 0) continue;  // timeout or error – loop again

        int resp_len = build_response(req_buf, len, resp_buf, sizeof(resp_buf), reply_ip);
        if (resp_len > 0) {
            sendto(sock, resp_buf, resp_len, 0,
                   (struct sockaddr *)&client, client_len);
        }
    }

    close(sock);
    vTaskDelete(NULL);
}

esp_err_t dns_server_start(void)
{
    s_running = true;
    BaseType_t ret = xTaskCreate(dns_task, "dns_task", 4096, NULL, 5, &s_dns_task);
    return (ret == pdPASS) ? ESP_OK : ESP_FAIL;
}

void dns_server_stop(void)
{
    s_running = false;
    // Task will exit on its own after the next recv timeout
}
