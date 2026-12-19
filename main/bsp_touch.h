#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t bsp_touch_init(void);

/* ES8311 与触摸屏共用同一条 I2C 总线，音频驱动从这里取句柄 */
i2c_master_bus_handle_t bsp_i2c_bus_get(void);

/* 最近一次触摸的原始坐标（LVGL indev 事件回调里 act_point 不可靠，滑动判定从这里取） */
void bsp_touch_last_point(int *x, int *y, bool *pressed);

/* 最近一次检测到按下的毫秒时间戳，供息屏倒计时判断「有无操作」 */
unsigned int bsp_touch_last_activity_ms(void);

#ifdef __cplusplus
}
#endif
