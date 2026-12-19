#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 开机初始化：点亮背光，记录起始活动时间 */
void screen_sleep_init(void);

/* 主循环每 500ms 调用一次：常亮模式下保证背光亮；
 * 倒计时模式下无操作到时关背光，任意触摸唤醒并重新计时 */
void screen_sleep_tick(void);

bool screen_sleep_is_off(void);

#ifdef __cplusplus
}
#endif
