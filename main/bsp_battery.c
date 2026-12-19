#include "bsp_battery.h"
#include "app_config.h"

#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "battery";

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali = NULL;
static bool s_cali_ok = false;
static battery_status_t s_status;
static int64_t s_last_ms;
static int s_prev_mv;

/* 电压→百分比：3.7V 锂电放电曲线分段线性插值 */
static int voltage_to_percent(int mv)
{
    static const int v_pts[] = { 3000, 3300, 3500, 3600, 3700, 3800, 3900, 4000, 4100, 4200 };
    static const int p_pts[] = { 0,    10,   30,   45,   60,   72,   84,   93,   98,   100 };
    const int n = sizeof(v_pts) / sizeof(v_pts[0]);

    if (mv <= v_pts[0]) return 0;
    if (mv >= v_pts[n - 1]) return 100;

    for (int i = 0; i < n - 1; i++) {
        if (mv >= v_pts[i] && mv < v_pts[i + 1]) {
            int pct = p_pts[i] + (mv - v_pts[i]) * (p_pts[i + 1] - p_pts[i])
                      / (v_pts[i + 1] - v_pts[i]);
            return pct;
        }
    }
    return 100;
}

static bool adc_cali_init(adc_atten_t atten)
{
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cfg = {
        .unit_id = ADC_UNIT_1,
        .atten = atten,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    return adc_cali_create_scheme_curve_fitting(&cfg, &s_cali) == ESP_OK;
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t cfg = {
        .unit_id = ADC_UNIT_1,
        .atten = atten,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    return adc_cali_create_scheme_line_fitting(&cfg, &s_cali) == ESP_OK;
#else
    return false;
#endif
}

void bsp_battery_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &s_adc));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, BATTERY_ADC_CH, &chan_cfg));
    s_cali_ok = adc_cali_init(ADC_ATTEN_DB_12);

    s_prev_mv = 0;
    s_last_ms = 0;
    s_status.voltage_mv = 0;
    s_status.percent = 0;
    s_status.state = BATT_DISCHARGING;

    ESP_LOGI(TAG, "battery ADC ready, GPIO%d/ADC1_CH%d, cali=%s, div=%.1f",
             BATTERY_ADC_GPIO, BATTERY_ADC_CH, s_cali_ok ? "on" : "off",
             BATTERY_DIV_RATIO);
}

void bsp_battery_tick(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    if (now - s_last_ms < BATTERY_POLL_MS) return;
    s_last_ms = now;

    int raw = 0;
    if (adc_oneshot_read(s_adc, BATTERY_ADC_CH, &raw) != ESP_OK) return;

    /* 8 次均值，抑制毛刺 */
    int sum = 0;
    for (int i = 0; i < 8; i++) {
        int r = 0;
        if (adc_oneshot_read(s_adc, BATTERY_ADC_CH, &r) == ESP_OK) sum += r;
    }
    raw = sum / 8;

    int adc_mv = 0;
    if (s_cali_ok) {
        if (adc_cali_raw_to_voltage(s_cali, raw, &adc_mv) != ESP_OK) adc_mv = 0;
    } else {
        /* 无校准时的粗略换算：12bit / 3.3V 满量程，11dB 衰减 */
        adc_mv = raw * 3300 / 4095;
    }

    int mv = (int)(adc_mv * BATTERY_DIV_RATIO);
    if (s_status.voltage_mv == 0) s_prev_mv = mv;   /* 首帧不做趋势判断 */
    s_status.voltage_mv = mv;
    s_status.percent = voltage_to_percent(mv);

    /* 充电状态近似：电压爬升超过 20mV 视为充电；贴近满电压视为充满 */
    if (mv >= BATTERY_FULL_MV) {
        s_status.state = BATT_FULL;
    } else if (mv >= BATTERY_CHARGING_MV && (mv - s_prev_mv) >= 1) {
        s_status.state = BATT_CHARGING;
    } else if (mv >= BATTERY_CHARGING_MV && s_status.state == BATT_CHARGING) {
        /* 保持充电态直到电压明显回落 */
        s_status.state = BATT_CHARGING;
    } else {
        s_status.state = BATT_DISCHARGING;
    }

    if ((now / 1000) % 10 == 0) {
        ESP_LOGI(TAG, "raw=%d adc_mv=%d batt_mv=%d pct=%d state=%d",
                 raw, adc_mv, mv, s_status.percent, (int)s_status.state);
    }
    s_prev_mv = mv;
}

battery_status_t bsp_battery_get(void)
{
    return s_status;
}
