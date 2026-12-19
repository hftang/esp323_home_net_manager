#include "bsp_audio.h"
#include "bsp_touch.h"
#include "app_config.h"

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_codec_dev_vol.h"
#include "esp_log.h"

/* ES3C28P 板载音频引脚 */
#define PIN_PA_EN     1    /* 音频功放使能，低电平有效 */
#define PIN_I2S_MCLK  4
#define PIN_I2S_BCLK  5
#define PIN_I2S_DIN   6    /* codec -> ESP32 */
#define PIN_I2S_LRCK  7
#define PIN_I2S_DOUT  8    /* ESP32 -> codec */

#define AUDIO_SAMPLE_RATE  44100
#define AUDIO_MCLK_MULT    I2S_MCLK_MULTIPLE_256

static const char *TAG = "bsp_audio";

static i2s_chan_handle_t s_tx_chan = NULL;
static esp_codec_dev_handle_t s_codec = NULL;
static bool s_ready = false;
static int s_sample_rate = AUDIO_SAMPLE_RATE;

static esp_err_t i2s_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx_chan, NULL));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                       I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = PIN_I2S_MCLK,
            .bclk = PIN_I2S_BCLK,
            .ws   = PIN_I2S_LRCK,
            .dout = PIN_I2S_DOUT,
            .din  = PIN_I2S_DIN,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv   = false,
            },
        },
    };
    std_cfg.clk_cfg.mclk_multiple = AUDIO_MCLK_MULT;

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx_chan));
    return ESP_OK;
}

/* 部分电台是 48kHz，需要重配 I2S，否则播放会变调 */
esp_err_t bsp_audio_set_sample_rate(int hz)
{
    if (hz == s_sample_rate) return ESP_OK;
    if (hz != 44100 && hz != 48000) return ESP_ERR_INVALID_ARG;

    if (!s_ready) {
        s_sample_rate = hz;
        return ESP_OK;
    }

    ESP_ERROR_CHECK(i2s_channel_disable(s_tx_chan));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(hz),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                       I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = PIN_I2S_MCLK,
            .bclk = PIN_I2S_BCLK,
            .ws   = PIN_I2S_LRCK,
            .dout = PIN_I2S_DOUT,
            .din  = PIN_I2S_DIN,
        },
    };
    std_cfg.clk_cfg.mclk_multiple = AUDIO_MCLK_MULT;

    esp_err_t err = i2s_channel_init_std_mode(s_tx_chan, &std_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "reconfig i2s failed: %s", esp_err_to_name(err));
        i2s_channel_enable(s_tx_chan);
        return err;
    }
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx_chan));
    s_sample_rate = hz;
    ESP_LOGI(TAG, "sample rate -> %d Hz", hz);
    return ESP_OK;
}

static esp_err_t es8311_init(void)
{
    i2c_master_bus_handle_t bus = bsp_i2c_bus_get();
    if (bus == NULL) {
        ESP_LOGE(TAG, "I2C bus not ready, call bsp_touch_init() first");
        return ESP_ERR_INVALID_STATE;
    }

    audio_codec_i2c_cfg_t i2c_cfg = {
        .port = I2C_NUM_0,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = bus,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (ctrl_if == NULL) return ESP_ERR_NO_MEM;

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port = I2S_NUM_0,
        .tx_handle = s_tx_chan,
        .rx_handle = NULL,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    if (data_if == NULL) return ESP_ERR_NO_MEM;

    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    if (gpio_if == NULL) return ESP_ERR_NO_MEM;

    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,   /* 仅播放，不用 MIC */
        .master_mode = false,
        .use_mclk = true,
        .pa_pin = PIN_PA_EN,
        .pa_reverted = true,        /* 低电平使能功放 */
        .hw_gain = {
            .pa_voltage = 5.0,
            .codec_dac_voltage = 3.3,
        },
        .mclk_div = AUDIO_MCLK_MULT,
    };
    const audio_codec_if_t *codec_if = es8311_codec_new(&es8311_cfg);
    if (codec_if == NULL) return ESP_ERR_NO_MEM;

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = codec_if,
        .data_if = data_if,
    };
    s_codec = esp_codec_dev_new(&dev_cfg);
    if (s_codec == NULL) return ESP_ERR_NO_MEM;

    esp_codec_dev_sample_info_t fs = {
        .sample_rate = AUDIO_SAMPLE_RATE,
        .channel = 2,
        .bits_per_sample = 16,
    };
    if (esp_codec_dev_open(s_codec, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "open codec failed");
        return ESP_FAIL;
    }
    esp_codec_dev_set_out_vol(s_codec, 60.0);
    return ESP_OK;
}

esp_err_t bsp_audio_init(void)
{
    esp_err_t err = i2s_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = es8311_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "es8311 init failed: %s", esp_err_to_name(err));
        return err;
    }
    s_ready = true;
    ESP_LOGI(TAG, "audio ready: ES8311 + I2S %dHz, PA=%d(low active)",
             AUDIO_SAMPLE_RATE, PIN_PA_EN);
    return ESP_OK;
}

int bsp_audio_write(const void *data, int len)
{
    if (!s_ready || s_tx_chan == NULL || data == NULL || len <= 0) return 0;

    /* 直接写 I2S，绕开 esp_codec_dev_write 的软件音量处理。
     * 实测 esp_codec_dev 的 sw_vol->process 原地读写 PSRAM 缓冲时崩溃
     * (LoadProhibited, EXCVADDR=wild)。ES8311 已初始化，直接推 PCM 到 TX 通道即可，
     * 音量走硬件寄存器(bsp_audio_set_volume / set_out_vol)，不碰 DMA 数据。 */
    size_t written = 0;
    esp_err_t err = i2s_channel_write(s_tx_chan, data, (size_t)len,
                                      &written, portMAX_DELAY);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "i2s write err=%s", esp_err_to_name(err));
        return 0;
    }
    return (int)written;
}

esp_err_t bsp_audio_set_volume(int vol)
{
    if (!s_ready || s_codec == NULL) return ESP_ERR_INVALID_STATE;
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    return (esp_codec_dev_set_out_vol(s_codec, (float)vol) == ESP_CODEC_DEV_OK)
           ? ESP_OK : ESP_FAIL;
}

esp_err_t bsp_audio_mute(bool mute)
{
    return bsp_audio_set_volume(mute ? 0 : 60);
}

bool bsp_audio_ready(void)
{
    return s_ready;
}
