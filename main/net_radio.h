#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RADIO_STATION_COUNT 4

typedef struct {
    bool playing;
    int  station;              /* 0 .. RADIO_STATION_COUNT-1 */
    int  volume;               /* 0 .. 100 */
    bool audio_ready;          /* ES8311 是否初始化成功 */
    char name[40];
    char state[32];            /* 待机 / 连接中 / 播放中 / 缓冲中 / 连接失败 */
} radio_status_t;

/* 初始化状态机并启动播放任务（需先 bsp_touch_init 且网络就绪） */
void net_radio_init(void);
void net_radio_play(void);
void net_radio_pause(void);
void net_radio_toggle(void);
void net_radio_next(void);
void net_radio_prev(void);
void net_radio_set_volume(int vol);
void net_radio_get_status(radio_status_t *out);

#ifdef __cplusplus
}
#endif
