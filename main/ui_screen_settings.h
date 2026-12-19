#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_screen_settings_create(lv_obj_t *parent);
void ui_settings_update(void);

#ifdef __cplusplus
}
#endif
