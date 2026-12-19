#pragma once

#include <stdbool.h>

typedef enum {
    BATT_DISCHARGING = 0,
    BATT_CHARGING,
    BATT_FULL,
} batt_state_t;

typedef struct {
    int voltage_mv;          /* 电池电压 mV（已乘分压系数） */
    int percent;             /* 0~100 */
    batt_state_t state;
} battery_status_t;

void bsp_battery_init(void);
void bsp_battery_tick(void);             /* 主循环调用，内部 1s 节流 */
battery_status_t bsp_battery_get(void);
