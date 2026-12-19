#include "bsp_touch.h"
#include "bsp_display.h"

#include "driver/i2c_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_ft5x06.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "esp_log.h"

/* ES3C28P 触摸引脚：FT6336G */
#define PIN_TP_SDA   16
#define PIN_TP_SCL   15
#define PIN_TP_RST   18
#define PIN_TP_INT   17

#define LCD_H_RES    240
#define LCD_V_RES    320

static const char *TAG = "bsp_touch";

/* 保存 I2C 总线句柄，供 ES8311 复用（同一条总线上不同从机地址） */
static i2c_master_bus_handle_t s_i2c_bus = NULL;

/* 最近一次触摸原始坐标，供滑动判定使用 */
static int  s_last_x = -1;
static int  s_last_y = -1;
static bool s_last_pressed = false;

/* 最近一次按下时间戳（ms），供息屏倒计时使用 */
static unsigned int s_last_activity_ms;

void bsp_touch_last_point(int *x, int *y, bool *pressed)
{
    if (x) *x = s_last_x;
    if (y) *y = s_last_y;
    if (pressed) *pressed = s_last_pressed;
}

/* 包装 LVGL port 的 read_cb：先让原回调填充 data，再缓存坐标。
 * 这样滑动判定拿到的是触摸控制器上报的原始坐标，不依赖 indev->act_point。 */
static lv_indev_read_cb_t s_orig_read_cb = NULL;
static void bsp_touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    if (s_orig_read_cb) s_orig_read_cb(indev, data);

    s_last_pressed = (data->state == LV_INDEV_STATE_PRESSED);
    if (s_last_pressed) {
        s_last_x = (int)data->point.x;
        s_last_y = (int)data->point.y;
        s_last_activity_ms = (unsigned int)(esp_timer_get_time() / 1000ULL);
    }
}

unsigned int bsp_touch_last_activity_ms(void)
{
    return s_last_activity_ms;
}

i2c_master_bus_handle_t bsp_i2c_bus_get(void)
{
    return s_i2c_bus;
}

esp_err_t bsp_touch_init(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_TP_SDA,
        .scl_io_num = PIN_TP_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &s_i2c_bus));

    esp_lcd_panel_io_handle_t tp_io = NULL;
    esp_lcd_panel_io_i2c_config_t tp_io_cfg = ESP_LCD_TOUCH_IO_I2C_FT5x06_CONFIG();
    tp_io_cfg.scl_speed_hz = 400 * 1000;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(s_i2c_bus, &tp_io_cfg, &tp_io));

    esp_lcd_touch_config_t tp_cfg = {
        .x_max = LCD_H_RES,
        .y_max = LCD_V_RES,
        .rst_gpio_num = PIN_TP_RST,
        .int_gpio_num = PIN_TP_INT,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = 0,
            .mirror_x = 1,
            .mirror_y = 0,
        },
    };
    esp_lcd_touch_handle_t tp = NULL;
    ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_ft5x06(tp_io, &tp_cfg, &tp));

    const lvgl_port_touch_cfg_t touch_cfg = {
        .disp = bsp_display_get(),
        .handle = tp,
    };
    lv_indev_t *indev = lvgl_port_add_touch(&touch_cfg);
    if (indev == NULL) {
        ESP_LOGE(TAG, "lvgl_port_add_touch failed");
        return ESP_FAIL;
    }

    /* 包装 read_cb 以缓存原始坐标；失败不影响触摸本身 */
    s_orig_read_cb = lv_indev_get_read_cb(indev);
    if (s_orig_read_cb != NULL && s_orig_read_cb != bsp_touch_read_cb) {
        lv_indev_set_read_cb(indev, bsp_touch_read_cb);
        ESP_LOGI(TAG, "read_cb wrapped for swipe coordinate cache");
    }

    /* 开机即认为「刚有过操作」，避免上电瞬间就息屏 */
    s_last_activity_ms = (unsigned int)(esp_timer_get_time() / 1000ULL);

    ESP_LOGI(TAG, "touch ready (FT6336G @0x38)");
    return ESP_OK;
}
