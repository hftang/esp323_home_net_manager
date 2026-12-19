#include "net_radio.h"
#include "app_config.h"
#include "bsp_audio.h"
#include "minimp3.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "net_radio";

static const char *const s_urls[RADIO_STATION_COUNT] = {
    RADIO_STREAM_1, RADIO_STREAM_2, RADIO_STREAM_3, RADIO_STREAM_4,
};
static const char *const s_names[RADIO_STATION_COUNT] = {
    "中国之声", "怀集音乐之声", "国际新闻", "雨声轻音乐",
};

static radio_status_t s_status;
static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_play_sem;

/* 播放任务的私有数据 */
static uint8_t  *s_mp3_pool;      /* PSRAM: 跨事件拼接 MP3 帧 */
static size_t    s_pool_len;
static int16_t  *s_pcm;           /* PSRAM: 单帧 PCM 输出 */
static mp3dec_t  s_dec;
static int       s_current_hz;
static volatile bool s_station_changed;

#define PCM_SAMPLES_MAX   MINIMP3_MAX_SAMPLES_PER_FRAME   /* 2304 = 1152 * 2ch */

static void status_lock(void)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void status_unlock(void)
{
    if (s_lock) xSemaphoreGive(s_lock);
}

static void set_state(const char *text)
{
    status_lock();
    strlcpy(s_status.state, text, sizeof(s_status.state));
    status_unlock();
}

static void on_station_changed(void)
{
    status_lock();
    int idx = s_status.station;
    strlcpy(s_status.name, s_names[idx], sizeof(s_status.name));
    status_unlock();
    s_station_changed = true;
    bsp_audio_set_volume(s_status.volume);
}

/* 把解码出的 PCM 写到 I2S；samples 为每声道采样数
 * 重要：绝不在播放中调用 bsp_audio_set_sample_rate() 去 disable/enable I2S。
 * 那会注销 GDMA 通道描述符，残留 TX 中断访问已置 NULL 的通道指针 -> LoadProhibited
 * 崩溃（实测 EXCVADDR=0，崩在 gdma_default_tx_isr）。I2S 固定初始化时的 44100Hz，
 * 48kHz 电台会略有变调，但换来稳定不崩。 */
static void play_pcm(const int16_t *pcm, int samples, int channels, int hz)
{
    (void)hz;   /* 忽略解码出的采样率，见上 */
    if (samples <= 0 || channels <= 0) return;

    /* 防御：单帧最多 1152 采样/声道，最多 2 声道，绝不能超出 s_pcm 容量 */
    if (samples > 1152) samples = 1152;
    if (channels > 2) channels = 2;

    int bytes = samples * channels * (int)sizeof(int16_t);
    int written = bsp_audio_write(pcm, bytes);
    if (written < bytes) {
        ESP_LOGW(TAG, "i2s underrun: %d/%d", written, bytes);
    }
}

/* 解码输入缓冲中的完整 MP3 帧 */
static void decode_available(void)
{
    int offset = 0;
    while (offset + 4 <= (int)s_pool_len) {
        mp3dec_frame_info_t info;
        int samples = mp3dec_decode_frame(&s_dec, s_mp3_pool + offset,
                                          (int)s_pool_len - offset, s_pcm, &info);
        if (info.frame_bytes <= 0) break;   /* 数据不足一帧，等下次 */

        offset += info.frame_bytes;
        play_pcm(s_pcm, samples, info.channels, info.hz);
    }

    if (offset > 0) {
        /* 丢弃已消费的字节，保留残帧供下次拼接 */
        s_pool_len -= offset;
        memmove(s_mp3_pool, s_mp3_pool + offset, s_pool_len);
    }
}

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    switch (evt->event_id) {
        case HTTP_EVENT_ON_CONNECTED:
            ESP_LOGI(TAG, "HTTP_EVENT_ON_CONNECTED");
            break;
        case HTTP_EVENT_ON_HEADER:
            ESP_LOGD(TAG, "HTTP header: %s: %s", evt->header_key, evt->header_value);
            break;
        case HTTP_EVENT_ERROR:
            ESP_LOGE(TAG, "HTTP_EVENT_ERROR");
            break;
        case HTTP_EVENT_ON_FINISH:
            ESP_LOGI(TAG, "HTTP_EVENT_ON_FINISH");
            break;
        case HTTP_EVENT_DISCONNECTED:
            ESP_LOGI(TAG, "HTTP_EVENT_DISCONNECTED");
            break;
        default:
            break;
    }

    if (evt->event_id == HTTP_EVENT_ON_DATA) {
        /* 暂停或切台时跳过解码，音频立即停止；
         * 注意 esp_http_client 会忽略本回调的返回值，连接由读取循环退出关闭 */
        if (!s_status.playing || s_station_changed) {
            return ESP_OK;
        }

        size_t len = (size_t)evt->data_len;
        if (len == 0) return ESP_OK;

        if (s_pool_len + len > RADIO_MP3_POOL_BYTES) {
            /* 缓冲溢出：丢弃旧数据，避免死等 */
            size_t drop = s_pool_len + len - RADIO_MP3_POOL_BYTES;
            s_pool_len -= drop;
            memmove(s_mp3_pool, s_mp3_pool + drop, s_pool_len);
        }
        memcpy(s_mp3_pool + s_pool_len, evt->data, len);
        s_pool_len += len;

        set_state("播放中");
        /* 不在此处解码：HTTP 事件回调运行在 http_parser 栈上，
         * 在其中做 I2S DMA 写入容易与 GDMA 中断嵌套出问题。
         * 解码统一放到 radio_task 主循环里做。 */
    }
    return ESP_OK;
}

static void radio_task(void *arg)
{
    (void)arg;

    /* MP3 输入池放 PSRAM（大）；PCM 输出放内部 RAM：
     * I2S DMA 直接读这块缓冲，放 PSRAM 时与 sw_vol/cache 交互易踩内存崩溃。 */
    s_mp3_pool = heap_caps_malloc(RADIO_MP3_POOL_BYTES, MALLOC_CAP_SPIRAM);
    s_pcm = heap_caps_malloc(PCM_SAMPLES_MAX * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (s_mp3_pool == NULL || s_pcm == NULL) {
        ESP_LOGE(TAG, "alloc buffer failed (pool=%p pcm=%p)", s_mp3_pool, s_pcm);
        set_state("内存不足");
        vTaskDelete(NULL);
    }
    mp3dec_init(&s_dec);
    s_pool_len = 0;
    s_current_hz = 44100;

    uint8_t *chunk = heap_caps_malloc(RADIO_HTTP_CHUNK, MALLOC_CAP_SPIRAM);
    if (chunk == NULL) {
        ESP_LOGE(TAG, "alloc chunk failed");
        vTaskDelete(NULL);
    }

    int reconnect_ms = 1000;
    for (;;) {
        /* 等待用户点播放 */
        xSemaphoreTake(s_play_sem, portMAX_DELAY);

        while (s_status.playing) {
            int idx = s_status.station;
            s_station_changed = false;
            set_state("连接中");

            esp_http_client_config_t cfg = {
                .url = s_urls[idx],
                .event_handler = http_event_handler,
                .timeout_ms = RADIO_HTTP_TIMEOUT_MS,
                .keep_alive_enable = true,
                .disable_auto_redirect = false,
            };
            esp_http_client_handle_t client = esp_http_client_init(&cfg);
            if (client == NULL) {
                set_state("连接失败");
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }

            esp_err_t err = esp_http_client_open(client, 0);
            if (err == ESP_OK) {
                int content_len = esp_http_client_fetch_headers(client);
                /* fetch_headers 返回的是 Content-Length；chunked 直流返回 0 属正常，
                 * 不能当状态码用。真实 HTTP 状态码必须用 get_status_code() 取。 */
                int http_status = esp_http_client_get_status_code(client);
                ESP_LOGI(TAG, "fetch_headers=%d, status_code=%d, chunked=%d",
                         content_len, http_status,
                         esp_http_client_is_chunked_response(client));
                if (content_len < 0) {
                    ESP_LOGE(TAG, "fetch_headers failed: %d", content_len);
                    set_state("连接失败");
                } else if (http_status >= 200 && http_status < 300) {
                    ESP_LOGI(TAG, "connected to %s (HTTP %d)", s_names[idx], http_status);
                    while (s_status.playing && !s_station_changed) {
                        /* 只负责拉流填池；解码+I2S 写入在本任务上下文做，
                         * 不放在 HTTP 事件回调里，避免 DMA 与 http_parser 栈嵌套 */
                        int r = esp_http_client_read(client, (char *)chunk, RADIO_HTTP_CHUNK);
                        if (r <= 0) break;
                        decode_available();
                    }
                } else {
                    ESP_LOGE(TAG, "HTTP status %d", http_status);
                    set_state("连接失败");
                }
            } else {
                ESP_LOGE(TAG, "open failed: %s (0x%x)", esp_err_to_name(err), (int)err);
                set_state("连接失败");
            }

            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            s_pool_len = 0;

            if (!s_status.playing) break;

            /* 区分两种重连：
             * 1) 用户切台：旧流主动丢弃，短暂缓冲后用新 URL 重连；
             * 2) 流断开/连接失败：递增退避，避免对 CDN 密集重试触发限流。 */
            int delay_ms;
            if (s_station_changed) {
                set_state("切换电台");
                delay_ms = 800;
                reconnect_ms = 1000;
            } else {
                set_state("重连中");
                delay_ms = reconnect_ms;
                if (reconnect_ms < 8000) reconnect_ms += 1000;
            }
            ESP_LOGI(TAG, "reconnect in %d ms, station=%d", delay_ms, idx);
            vTaskDelay(pdMS_TO_TICKS(delay_ms));
        }
        set_state("已暂停");
    }
}

void net_radio_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_play_sem = xSemaphoreCreateBinary();

    memset(&s_status, 0, sizeof(s_status));
    s_status.station = 0;
    s_status.volume = 60;
    s_status.playing = false;
    s_status.audio_ready = bsp_audio_ready();
    strlcpy(s_status.name, s_names[0], sizeof(s_status.name));
    strlcpy(s_status.state, s_status.audio_ready ? "待机" : "音频不可用",
            sizeof(s_status.state));

    xTaskCreate(radio_task, "radio", RADIO_TASK_STACK, NULL, RADIO_TASK_PRIO, NULL);
    ESP_LOGI(TAG, "engine started, audio_ready=%d", s_status.audio_ready);
}

void net_radio_play(void)
{
    status_lock();
    if (s_status.audio_ready && !s_status.playing) {
        s_status.playing = true;
        xSemaphoreGive(s_play_sem);
    }
    status_unlock();
}

void net_radio_pause(void)
{
    status_lock();
    s_status.playing = false;
    status_unlock();
}

void net_radio_toggle(void)
{
    status_lock();
    bool to_play = !s_status.playing;
    status_unlock();

    if (to_play) net_radio_play();
    else         net_radio_pause();
}

static void shift_station(int delta)
{
    status_lock();
    s_status.station += delta;
    if (s_status.station < 0) s_status.station = RADIO_STATION_COUNT - 1;
    if (s_status.station >= RADIO_STATION_COUNT) s_status.station = 0;
    status_unlock();
    on_station_changed();
}

void net_radio_next(void)
{
    shift_station(+1);
}

void net_radio_prev(void)
{
    shift_station(-1);
}

void net_radio_set_volume(int vol)
{
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    status_lock();
    s_status.volume = vol;
    status_unlock();
    bsp_audio_set_volume(vol);
}

void net_radio_get_status(radio_status_t *out)
{
    if (out == NULL) return;
    status_lock();
    *out = s_status;
    status_unlock();
}
