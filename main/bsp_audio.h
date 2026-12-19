#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ES8311 codec 经 I2C 配置（与触摸共用 IO15/16）；
 * I2S: IO4=MCLK, IO5=BCLK, IO7=LRCK, IO8=DOUT, IO6=DIN；
 * 功放使能 IO1，低电平有效。
 */
esp_err_t bsp_audio_init(void);
int       bsp_audio_write(const void *data, int len);   /* 返回写入字节数 */
esp_err_t bsp_audio_set_volume(int vol);                /* 0..100 */
esp_err_t bsp_audio_set_sample_rate(int hz);            /* 44100 / 48000 */
esp_err_t bsp_audio_mute(bool mute);
bool      bsp_audio_ready(void);

#ifdef __cplusplus
}
#endif
