#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 第三屏所有设置的快照。时间统一用「从 00:00 起的分钟数」0..1439 表示，
 * 便于比较，也天然支持跨午夜时间段（start > end）。 */
typedef struct {
    bool always_on;    /* true=屏幕常亮，false=倒计时后息屏 */
    int  sleep_sec;    /* 息屏倒计时秒数 */
    bool motion_on;    /* 感应灯总开关 */
    int  start_min;    /* 允许感应开始时刻 */
    int  end_min;      /* 允许感应结束时刻 */
} app_settings_t;

/* 开机时从 NVS 读回设置（读不到就用默认值） */
void app_settings_init(void);

app_settings_t app_settings_get(void);

/* 更新设置并立即写入 NVS，掉电不丢 */
void app_settings_set(const app_settings_t *s);

#ifdef __cplusplus
}
#endif
