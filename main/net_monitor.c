#include "net_monitor.h"
#include "app_config.h"

#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netdb.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "esp_wifi.h"
#include "cJSON.h"

static const char *TAG = "netmon";

static net_stats_t s_stats;
static SemaphoreHandle_t s_lock;
static uint64_t s_prev_rx, s_prev_tx;
static int64_t s_prev_us;

/* ---------- 工具函数 ---------- */

static int http_get(const char *url, char *buf, size_t buflen)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 5000,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (cli == NULL) {
        return -1;
    }
    if (esp_http_client_open(cli, 0) != ESP_OK) {
        esp_http_client_cleanup(cli);
        return -1;
    }
    esp_http_client_fetch_headers(cli);

    int total = 0;
    while (total < (int)buflen - 1) {
        int r = esp_http_client_read(cli, buf + total, buflen - 1 - total);
        if (r <= 0) {
            break;
        }
        total += r;
    }
    buf[total] = '\0';

    int status = esp_http_client_get_status_code(cli);
    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);
    return (status == 200) ? total : -1;
}

/* TCP 握手耗时，作为延迟指标（不依赖 ICMP 权限） */
static int tcp_ping(const char *host, int port)
{
    char port_str[8];
    snprintf(port_str, sizeof(port_str), "%d", port);

    struct addrinfo hints = {
        .ai_family = AF_INET,
        .ai_socktype = SOCK_STREAM,
    };
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port_str, &hints, &res) != 0 || res == NULL) {
        return -1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int64_t t0 = esp_timer_get_time();
    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    if (rc < 0 && errno == EINPROGRESS) {
        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        struct timeval tv = { .tv_sec = 0, .tv_usec = 800000 };
        rc = select(fd + 1, NULL, &wset, NULL, &tv);
        if (rc > 0) {
            int so_err = 0;
            socklen_t len = sizeof(so_err);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &len);
            rc = (so_err == 0) ? 0 : -1;
        } else {
            rc = -1;
        }
    }
    int64_t elapsed_ms = (esp_timer_get_time() - t0) / 1000;

    close(fd);
    freeaddrinfo(res);
    return (rc == 0) ? (int)elapsed_ms : -1;
}

/* 若 AdGuard Home 拦截了 doubleclick.net，解析结果会是 0.0.0.0 */
static bool dns_block_active(void)
{
    struct addrinfo hints = {
        .ai_family = AF_INET,
        .ai_socktype = SOCK_STREAM,
    };
    struct addrinfo *res = NULL;
    if (getaddrinfo("doubleclick.net", "80", &hints, &res) != 0 || res == NULL) {
        return false;
    }
    struct sockaddr_in *sa = (struct sockaddr_in *)res->ai_addr;
    bool blocked = (sa->sin_addr.s_addr == 0);
    freeaddrinfo(res);
    return blocked;
}

/* ---------- 各数据源 ---------- */

static void poll_router(void)
{
    char body[640];
    if (http_get(ROUTER_STATS_URL, body, sizeof(body)) < 0) {
        s_stats.router_ok = false;
        return;
    }

    cJSON *root = cJSON_Parse(body);
    if (root == NULL) {
        s_stats.router_ok = false;
        return;
    }

    uint64_t rx = 0, tx = 0;
    cJSON *j;

    if ((j = cJSON_GetObjectItem(root, "rx")) && cJSON_IsNumber(j)) {
        rx = (uint64_t)j->valuedouble;
    }
    if ((j = cJSON_GetObjectItem(root, "tx")) && cJSON_IsNumber(j)) {
        tx = (uint64_t)j->valuedouble;
    }

    int64_t now = esp_timer_get_time();
    if (s_prev_us != 0 && now > s_prev_us && rx >= s_prev_rx && tx >= s_prev_tx) {
        double dt = (now - s_prev_us) / 1e6;
        s_stats.down_mbps = (float)((rx - s_prev_rx) * 8.0 / dt / 1e6);
        s_stats.up_mbps   = (float)((tx - s_prev_tx) * 8.0 / dt / 1e6);
    }
    s_prev_rx = rx;
    s_prev_tx = tx;
    s_prev_us = now;

    if ((j = cJSON_GetObjectItem(root, "load")) && cJSON_IsNumber(j)) {
        s_stats.load1 = (float)j->valuedouble;
    }
    if ((j = cJSON_GetObjectItem(root, "clients")) && cJSON_IsNumber(j)) {
        s_stats.clients = j->valueint;
    }
    if ((j = cJSON_GetObjectItem(root, "adguard")) && cJSON_IsNumber(j)) {
        s_stats.adguard_on = j->valueint;
    }
    if ((j = cJSON_GetObjectItem(root, "blocked")) && cJSON_IsNumber(j)) {
        s_stats.blocked_recent = j->valueint;
    }
    double mem_total = 0, mem_avail = 0;
    if ((j = cJSON_GetObjectItem(root, "mem_total")) && cJSON_IsNumber(j)) {
        mem_total = j->valuedouble;
    }
    if ((j = cJSON_GetObjectItem(root, "mem_avail")) && cJSON_IsNumber(j)) {
        mem_avail = j->valuedouble;
    }
    if (mem_total > 0) {
        s_stats.mem_used_pct = (int)((1.0 - mem_avail / mem_total) * 100.0 + 0.5);
    }
    if ((j = cJSON_GetObjectItem(root, "wan")) && cJSON_IsString(j)) {
        strlcpy(s_stats.wan_ip, j->valuestring, sizeof(s_stats.wan_ip));
    }

    s_stats.router_ok = true;
    cJSON_Delete(root);
}

static void poll_public_ip(void)
{
    char body[768];
    if (http_get(PUBLIC_IP_URL, body, sizeof(body)) < 0) {
        return;
    }
    cJSON *root = cJSON_Parse(body);
    if (root == NULL) {
        return;
    }
    cJSON *j;
    if ((j = cJSON_GetObjectItem(root, "query")) && cJSON_IsString(j)) {
        strlcpy(s_stats.wan_ip, j->valuestring, sizeof(s_stats.wan_ip));
    }
    const char *city = NULL, *region = NULL, *isp = NULL;
    if ((j = cJSON_GetObjectItem(root, "city")) && cJSON_IsString(j))          city = j->valuestring;
    if ((j = cJSON_GetObjectItem(root, "regionName")) && cJSON_IsString(j))    region = j->valuestring;
    if ((j = cJSON_GetObjectItem(root, "isp")) && cJSON_IsString(j))           isp = j->valuestring;

    if (region || city) {
        snprintf(s_stats.location, sizeof(s_stats.location), "%s %s", region ? region : "", city ? city : "");
    }
    if (isp) {
        strlcpy(s_stats.isp, isp, sizeof(s_stats.isp));
    }
    cJSON_Delete(root);
}

static void poll_wifi(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        s_stats.wifi_up = true;
        s_stats.rssi = ap.rssi;
        strlcpy(s_stats.ssid, (const char *)ap.ssid, sizeof(s_stats.ssid));
    } else {
        s_stats.wifi_up = false;
        s_stats.rssi = 0;
    }
}

/* ---------- 采集任务 ---------- */

static void netmon_task(void *arg)
{
    int64_t last_ping = 0, last_pub = 0, last_dns = 0;
    bool have_ip = false;

    for (;;) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        poll_wifi();
        poll_router();
        if (s_stats.wan_ip[0] != '\0') {
            have_ip = true;
        }
        xSemaphoreGive(s_lock);

        int64_t now = esp_timer_get_time();

        if (have_ip && (now - last_ping > POLL_PING_MS * 1000LL)) {
            last_ping = now;
            int gw = tcp_ping(PING_GW_HOST, PING_GW_PORT);
            int inet = tcp_ping(PING_INET_HOST, PING_INET_PORT);
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_stats.rtt_gw_ms = gw;
            s_stats.rtt_inet_ms = inet;
            xSemaphoreGive(s_lock);
        }

        if (have_ip && (now - last_dns > POLL_DNS_MS * 1000LL)) {
            last_dns = now;
            bool on = dns_block_active();
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_stats.dns_block_on = on;
            xSemaphoreGive(s_lock);
        }

        if (have_ip && (now - last_pub > POLL_PUBLIC_MS * 1000LL)) {
            last_pub = now;
            poll_public_ip();
        }

        vTaskDelay(pdMS_TO_TICKS(POLL_ROUTER_MS));
    }
}

void net_monitor_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    memset(&s_stats, 0, sizeof(s_stats));
    s_stats.rtt_gw_ms = -1;
    s_stats.rtt_inet_ms = -1;

    xTaskCreate(netmon_task, "netmon", 8192, NULL, 5, NULL);
    ESP_LOGI(TAG, "monitor started");
}

void net_stats_snapshot(net_stats_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_stats;
    xSemaphoreGive(s_lock);
}
