#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t bsp_display_init(void);
lv_display_t *bsp_display_get(void);
void bsp_display_backlight(bool on);

#ifdef __cplusplus
}
#endif
