#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float down_mbps;
    float up_mbps;
    int   rtt_gw_ms;
    int   rtt_inet_ms;
    int   clients;
    float load1;
    int   mem_used_pct;
    int   adguard_on;
    int   blocked_recent;
    char  wan_ip[24];
    char  isp[48];
    char  location[48];
    bool  router_ok;
    bool  dns_block_on;
    char  ssid[33];
    int   rssi;
    bool  wifi_up;
} net_stats_t;

void net_monitor_start(void);
void net_stats_snapshot(net_stats_t *out);

#ifdef __cplusplus
}
#endif
