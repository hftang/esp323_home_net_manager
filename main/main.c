#include <stdio.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "nvs_flash.h"
#include "esp_lvgl_port.h"

#include "app_config.h"
#include "bsp_display.h"
#include "bsp_touch.h"
#include "bsp_audio.h"
#include "net_monitor.h"
#include "ui_dashboard.h"
#include "ui_manager.h"
#include "ui_screen_radio.h"
#include "ui_screen_settings.h"
#include "net_radio.h"
#include "app_settings.h"
#include "screen_sleep.h"
#include "motion_light.h"
#include "bsp_battery.h"

static const char *TAG = "app";

/* 崩溃/掉电/看门狗复位时，ROM 的 rst: 行常被抓日志脚本漏掉，
 * 这里在 app_main 里再打一次，便于区分 PANIC / BROWNOUT / TASK_WDT。 */
static const char *reset_reason_str(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT_PIN";
    case ESP_RST_SW:        return "SW_RESET";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "OTHER";
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *e = (wifi_event_sta_disconnected_t *)data;
        ESP_LOGW(TAG, "wifi disconnected (reason=%d), reconnecting", e->reason);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&e->ip_info.ip));
    }
}

static void wifi_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        &wifi_event_handler, NULL, NULL));

    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, WIFI_SSID, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, WIFI_PASS, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);

    ESP_LOGI(TAG, "wifi station started, ssid=%s", WIFI_SSID);
}

static void time_init(void)
{
    setenv("TZ", TZ_STRING, 1);
    tzset();

    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, NTP_SERVER);
    esp_sntp_init();
}

void app_main(void)
{
    ESP_LOGI(TAG, "ESP32-S3 home network dashboard booting, reset=%s heap=%u",
             reset_reason_str(), (unsigned)esp_get_free_heap_size());

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    ESP_ERROR_CHECK(bsp_display_init());
    ESP_ERROR_CHECK(bsp_touch_init());

    /* 音频驱动失败不阻塞主仪表盘（不同批次板子可能有差异） */
    if (bsp_audio_init() != ESP_OK) {
        ESP_LOGW(TAG, "audio init failed, radio UI will show unavailable");
    }

    /* 电池 ADC 初始化，首屏创建时要读初始状态 */
    bsp_battery_init();

    /* 收音机状态机先初始化，副屏创建时要读初始状态 */
    net_radio_init();

    /* 第三屏依赖的两个状态源必须先于 UI 创建 */
    app_settings_init();
    screen_sleep_init();
    motion_light_init();

    if (lvgl_port_lock(0)) {
        ui_manager_create();
        lvgl_port_unlock();
    }

    wifi_init();
    time_init();
    net_monitor_start();

    net_stats_t stats;
    for (;;) {
        net_stats_snapshot(&stats);
        /* 只在当前可见的屏上刷新，别白刷另外两屏的对象 */
        switch (ui_manager_active()) {
        case UI_SCREEN_MAIN:     ui_update(&stats);      break;
        case UI_SCREEN_RADIO:    ui_radio_update();      break;
        case UI_SCREEN_SETTINGS: ui_settings_update();   break;
        default: break;
        }
        bsp_battery_tick();
        screen_sleep_tick();
        vTaskDelay(pdMS_TO_TICKS(REFRESH_FAST_MS));
    }
}
