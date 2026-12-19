#pragma once

#include "net_monitor.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_dashboard_create(lv_obj_t *parent);
void ui_update(const net_stats_t *s);

#ifdef __cplusplus
}
#endif
