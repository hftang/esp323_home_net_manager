#include "motion_light.h"
#include "app_settings.h"
#include "app_config.h"

#include <time.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "esp_timer.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "motion";

/* ===== 板载 LED：GPIO42 单线 WS2812 =====
 * WS2812 不是普通电平 IO，得靠 RMT 发精确时序的串行波形。
 * 10MHz 分辨率 = 0.1us/tick：1 码 0.8us 高 + 0.4us 低，0 码 0.4us 高 + 0.8us 低。 */
static rmt_channel_handle_t s_tx;
static rmt_encoder_handle_t s_copy;

static void led_hw_init(void)
{
    /* 拓展口普通 IO：外接 LED 模块（高电平亮），与板载灯同步，方便验证 */
    gpio_config_t ext = {
        .pin_bit_mask = 1ULL << PIN_LED_EXT,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&ext);
    gpio_set_level(PIN_LED_EXT, 0);

    rmt_tx_channel_config_t tx_cfg = {
        .gpio_num = PIN_LED_WS2812,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = LED_RMT_RES_HZ,
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
    };
    esp_err_t e = rmt_new_tx_channel(&tx_cfg, &s_tx);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "rmt tx channel failed: %s (board LED off)", esp_err_to_name(e));
        return;
    }
    rmt_enable(s_tx);

    rmt_copy_encoder_config_t enc_cfg = { 0 };
    if (rmt_new_copy_encoder(&enc_cfg, &s_copy) != ESP_OK) {
        ESP_LOGE(TAG, "rmt copy encoder failed (board LED off)");
    }
}

static void led_set(bool on)
{
    /* 普通 IO 输出始终有效，即使 RMT 不可用也能点亮外接 LED */
    gpio_set_level(PIN_LED_EXT, on ? 1 : 0);

    if (s_tx == NULL || s_copy == NULL) return;

    rmt_symbol_word_t sym[25];
    uint32_t bits = on ? 0xFFFFFFu : 0u;   /* WS2812 顺序 GRB，全白 */
    for (int i = 0; i < 24; i++) {
        bool one = (bits >> (23 - i)) & 1u;
        sym[i].duration0 = one ? 8 : 4;
        sym[i].level0    = 1;
        sym[i].duration1 = one ? 4 : 8;
        sym[i].level1    = 0;
    }
    /* >50us 低电平让 WS2812 锁存 */
    sym[24].duration0 = 600;
    sym[24].level0    = 0;
    sym[24].duration1 = 1;
    sym[24].level1    = 0;

    rmt_transmit_config_t tcfg = { .loop_count = 0 };
    if (rmt_transmit(s_tx, s_copy, sym, sizeof(sym), &tcfg) == ESP_OK) {
        rmt_tx_wait_all_done(s_tx, 1000);
    }
    ESP_LOGI(TAG, "led %s", on ? "ON" : "OFF");
}

/* ===== 感应逻辑 ===== */
static motion_status_t s_st;
static SemaphoreHandle_t s_lock;
static uint32_t s_boot_ms;
static uint32_t s_deadline_ms;
static bool     s_lamp_on;
static uint32_t s_last_log_ms;
static int      s_last_pir = -1;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

/* 1.25mm 4P 串口座引出 RXD0(IO44) 与 TXD0(IO43)。控制台走原生
 * USB-Serial-JTAG，UART0 未占用，两脚都是干净普通 IO。用户可能把 PIR OUT
 * 插到任意一个针脚，这里两个都读，任一为高即视为有人，并在日志里分别打印，
 * 方便一眼看出插错脚 / 没供电。 */
static int read_pir(int *rx44, int *tx43)
{
    int a = gpio_get_level(PIN_PIR_OUT);
    int b = gpio_get_level(PIN_PIR_OUT_ALT);
    if (rx44) *rx44 = a;
    if (tx43) *tx43 = b;
    return (a == PIR_ACTIVE_LEVEL || b == PIR_ACTIVE_LEVEL) ? 1 : 0;
}

/* start == end 视为全天允许；start > end 表示跨午夜 */
static bool in_time_window(int now_min, int start, int end)
{
    if (start == end) return true;
    if (start < end)  return now_min >= start && now_min < end;
    return now_min >= start || now_min < end;
}

static void publish(const motion_status_t *st)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    s_st = *st;
    if (s_lock) xSemaphoreGive(s_lock);
}

static void motion_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t now = now_ms();
        app_settings_t cfg = app_settings_get();

        time_t t = time(NULL);
        struct tm tm_info = { 0 };
        bool time_valid = (t > MOTION_TIME_MIN_VALID) &&
                          (localtime_r(&t, &tm_info) != NULL);
        int now_min = time_valid ? (tm_info.tm_hour * 60 + tm_info.tm_min) : 0;

        /* SNTP 还没同步时不让功能失效：暂时按全天允许处理，UI 会明确提示 */
        bool in_window = time_valid
                         ? in_time_window(now_min, cfg.start_min, cfg.end_min)
                         : true;
        bool warming = (now - s_boot_ms) < (uint32_t)PIR_WARMUP_SEC * 1000U;
        int  rx44 = 0, tx43 = 0;
        bool pir_high = (read_pir(&rx44, &tx43) == 1);
        bool allow = cfg.motion_on && in_window && !warming;

        /* 诊断日志：电平跳变立刻打，平时 5 秒一次心跳。
         * 用来区分「PIR 没插对/没供电」与「逻辑没放行」以及 brownout 前的最后状态。 */
        if (pir_high != s_last_pir || (now - s_last_log_ms) >= 5000U) {
            ESP_LOGI(TAG, "pir=%d rx44=%d tx43=%d time=%s %02d:%02d win=%d warm=%d allow=%d lamp=%d heap=%u",
                     (int)pir_high, rx44, tx43,
                     time_valid ? "sync" : "unsync",
                     tm_info.tm_hour, tm_info.tm_min,
                     (int)in_window, (int)warming, (int)allow, (int)s_lamp_on,
                     (unsigned)esp_get_free_heap_size());
            s_last_log_ms = now;
            s_last_pir = (int)pir_high;
        }

        if (allow && pir_high) {
            /* 每次检测到人都刷新 2 分钟计时：持续有人就一直亮 */
            s_deadline_ms = now + MOTION_HOLD_MS;
            if (!s_lamp_on) {
                led_set(true);
                s_lamp_on = true;
            }
        }

        if (s_lamp_on && (now >= s_deadline_ms || !allow)) {
            led_set(false);
            s_lamp_on = false;
        }

        motion_status_t st = {
            .enabled    = cfg.motion_on,
            .lamp_on    = s_lamp_on,
            .pir_high   = pir_high,
            .in_window  = in_window,
            .time_valid = time_valid,
            .warming    = warming,
            .remain_sec = (s_lamp_on && now < s_deadline_ms)
                          ? (int)((s_deadline_ms - now) / 1000U) : 0,
        };
        publish(&st);

        vTaskDelay(pdMS_TO_TICKS(MOTION_POLL_MS));
    }
}

void motion_light_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_boot_ms = now_ms();
    s_lamp_on = false;
    s_deadline_ms = 0;

    /* PIR OUT 是纯数字电平：普通 GPIO 输入 + 内部下拉，不启用 UART 驱动。
     * 串口座 RXD0/TXD0 两脚都配成输入，兼容 OUT 插到任意针脚。 */
    gpio_config_t pir = {
        .pin_bit_mask = (1ULL << PIN_PIR_OUT) | (1ULL << PIN_PIR_OUT_ALT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&pir);

    led_hw_init();
    led_set(false);

    /* 优先级低于 LVGL 任务(prio 4)，避免 200ms 轮询抢占触摸 I2C 读取时序。
     * 栈给 8192：任务里有 localtime_r + 多参数日志格式化 + RMT 发送，
     * 4096 在格式化长日志时偏紧（此前 radio 任务就栽在栈溢出上）。 */
    xTaskCreate(motion_task, "motion", 8192, NULL, 3, NULL);
    ESP_LOGI(TAG, "PIR GPIO%d/GPIO%d (digital level), LED ws2812 GPIO%d + ext GPIO%d, "
                  "warmup %ds, hold %dms",
             PIN_PIR_OUT, PIN_PIR_OUT_ALT, PIN_LED_WS2812, PIN_LED_EXT,
             PIR_WARMUP_SEC, MOTION_HOLD_MS);
}

motion_status_t motion_light_get_status(void)
{
    motion_status_t out;
    memset(&out, 0, sizeof(out));
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    out = s_st;
    if (s_lock) xSemaphoreGive(s_lock);
    return out;
}
