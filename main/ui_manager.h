#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_SCREEN_MAIN     = 0,
    UI_SCREEN_RADIO    = 1,
    UI_SCREEN_SETTINGS = 2,
    UI_SCREEN_COUNT
} ui_screen_id_t;

/* 调用方需持有 lvgl_port_lock()：创建三个常驻 screen、绑定手势、加载主屏 */
void ui_manager_create(void);

/* 当前活动屏 */
ui_screen_id_t ui_manager_active(void);

/* 手动切屏；animate=false 时立即加载，不做动画 */
void ui_manager_goto(ui_screen_id_t id, bool animate);

#ifdef __cplusplus
}
#endif
