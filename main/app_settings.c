#include "app_settings.h"
#include "app_config.h"

#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"

static const char *TAG = "settings";

static app_settings_t s_cfg;
static SemaphoreHandle_t s_lock;

static int wrap_minute(int m)
{
    m %= 1440;
    if (m < 0) m += 1440;
    return m;
}

static app_settings_t sanitize(app_settings_t c)
{
    if (c.sleep_sec < SCREEN_SLEEP_MIN_SEC) c.sleep_sec = SCREEN_SLEEP_MIN_SEC;
    if (c.sleep_sec > SCREEN_SLEEP_MAX_SEC) c.sleep_sec = SCREEN_SLEEP_MAX_SEC;
    c.start_min = wrap_minute(c.start_min);
    c.end_min   = wrap_minute(c.end_min);
    return c;
}

static app_settings_t defaults(void)
{
    app_settings_t d = {
        .always_on = true,
        .sleep_sec = SCREEN_SLEEP_DEFAULT_SEC,
        .motion_on = false,          /* 默认关，避免上电预热期乱亮 */
        .start_min = 18 * 60,        /* 18:00 */
        .end_min   = 6 * 60,         /* 次日 06:00，跨午夜 */
    };
    return d;
}

void app_settings_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_cfg = defaults();

    nvs_handle_t h;
    if (nvs_open(SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        uint8_t u8;
        int32_t i32;
        if (nvs_get_u8(h, "always", &u8) == ESP_OK) s_cfg.always_on = (u8 != 0);
        if (nvs_get_i32(h, "sleep", &i32) == ESP_OK) s_cfg.sleep_sec = (int)i32;
        if (nvs_get_u8(h, "motion", &u8) == ESP_OK) s_cfg.motion_on = (u8 != 0);
        if (nvs_get_i32(h, "start", &i32) == ESP_OK) s_cfg.start_min = (int)i32;
        if (nvs_get_i32(h, "end", &i32) == ESP_OK)   s_cfg.end_min   = (int)i32;
        nvs_close(h);
    } else {
        ESP_LOGW(TAG, "nvs open failed, using defaults");
    }

    s_cfg = sanitize(s_cfg);
    ESP_LOGI(TAG, "loaded: %s sleep=%ds motion=%s window=%02d:%02d-%02d:%02d",
             s_cfg.always_on ? "always-on" : "timer", s_cfg.sleep_sec,
             s_cfg.motion_on ? "on" : "off",
             s_cfg.start_min / 60, s_cfg.start_min % 60,
             s_cfg.end_min / 60, s_cfg.end_min % 60);
}

app_settings_t app_settings_get(void)
{
    app_settings_t out;
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    out = s_cfg;
    if (s_lock) xSemaphoreGive(s_lock);
    return out;
}

void app_settings_set(const app_settings_t *s)
{
    if (s == NULL) return;
    app_settings_t n = sanitize(*s);

    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_cfg = n;
    if (s_lock) xSemaphoreGive(s_lock);

    nvs_handle_t h;
    if (nvs_open(SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "always", n.always_on ? 1 : 0);
        nvs_set_i32(h, "sleep", (int32_t)n.sleep_sec);
        nvs_set_u8(h, "motion", n.motion_on ? 1 : 0);
        nvs_set_i32(h, "start", (int32_t)n.start_min);
        nvs_set_i32(h, "end", (int32_t)n.end_min);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "saved: %s sleep=%ds motion=%s window=%02d:%02d-%02d:%02d",
             n.always_on ? "always-on" : "timer", n.sleep_sec,
             n.motion_on ? "on" : "off",
             n.start_min / 60, n.start_min % 60,
             n.end_min / 60, n.end_min % 60);
}
