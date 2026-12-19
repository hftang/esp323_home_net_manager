#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool enabled;      /* 感应灯总开关 */
    bool lamp_on;      /* 当前 LED 是否点亮 */
    bool pir_high;     /* PIR OUT 当前是否高电平 */
    bool in_window;    /* 当前是否处于允许时段 */
    bool time_valid;   /* SNTP 是否已同步出有效时间 */
    bool warming;      /* 是否仍在 PIR 上电预热期 */
    int  remain_sec;   /* 亮灯剩余秒数 */
} motion_status_t;

/* 初始化 PIR 输入、LED 输出并启动感应任务 */
void motion_light_init(void);

motion_status_t motion_light_get_status(void);

#ifdef __cplusplus
}
#endif
