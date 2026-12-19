#include "screen_sleep.h"
#include "app_settings.h"
#include "bsp_display.h"
#include "bsp_touch.h"

#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "scr_sleep";

static bool     s_backlight_on = true;
static uint32_t s_last_act_ms;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

void screen_sleep_init(void)
{
    s_backlight_on = true;
    s_last_act_ms = now_ms();
    bsp_display_backlight(true);
    ESP_LOGI(TAG, "init, backlight on");
}

bool screen_sleep_is_off(void)
{
    return !s_backlight_on;
}

void screen_sleep_tick(void)
{
    app_settings_t cfg = app_settings_get();
    uint32_t now = now_ms();
    uint32_t act = bsp_touch_last_activity_ms();

    /* 触摸回调里记录的时间戳比本任务更新得快，取较新者 */
    if (act > s_last_act_ms) s_last_act_ms = act;

    if (cfg.always_on) {
        if (!s_backlight_on) {
            bsp_display_backlight(true);
            s_backlight_on = true;
            ESP_LOGI(TAG, "always-on mode, backlight restored");
        }
        return;
    }

    if (!s_backlight_on) {
        /* 已息屏：只要最近 1.5s 内有新的按下动作就唤醒并重新开始计时 */
        if (act > 0 && (now - act) < 1500U) {
            bsp_display_backlight(true);
            s_backlight_on = true;
            s_last_act_ms = now;
            ESP_LOGI(TAG, "wake by touch");
        }
        return;
    }

    if (now - s_last_act_ms >= (uint32_t)cfg.sleep_sec * 1000U) {
        bsp_display_backlight(false);
        s_backlight_on = false;
        ESP_LOGI(TAG, "backlight off after %ds idle", cfg.sleep_sec);
    }
}
