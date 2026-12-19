#include "ui_screen_radio.h"
#include "net_radio.h"

#include "esp_lvgl_port.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static void button_cb(lv_event_t *e);

LV_FONT_DECLARE(font_cn_16);
LV_FONT_DECLARE(font_cn_22);

#define C_BG      0x0B1220
#define C_CARD    0x16213A
#define C_TEXT    0xE2E8F0
#define C_MUTED   0x94A3B8
#define C_CYAN    0x22D3EE
#define C_AMBER   0xFBBF24
#define C_BTN     0x1E293B

typedef enum {
    BTN_PREV = 0,
    BTN_TOGGLE,
    BTN_NEXT
} btn_kind_t;

static lv_obj_t *l_index, *l_name, *l_state, *l_vol, *l_toggle;
static lv_obj_t *s_slider;
static bool s_created;
static bool s_updating;

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                            int x, int y, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, text);
    return l;
}

static lv_obj_t *make_button(lv_obj_t *parent, int x, int y, int w,
                             const char *text, btn_kind_t kind)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, 44);
    lv_obj_set_style_bg_color(btn, lv_color_hex(C_BTN), 0);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lab = lv_label_create(btn);
    lv_obj_set_style_text_font(lab, &font_cn_16, 0);
    lv_obj_set_style_text_color(lab, lv_color_hex(C_TEXT), 0);
    lv_label_set_text(lab, text);
    lv_obj_center(lab);

    lv_obj_add_event_cb(btn, button_cb, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)kind);
    return lab;   /* 返回 label，方便切台后改文字 */
}

static void button_cb(lv_event_t *e)
{
    btn_kind_t kind = (btn_kind_t)(uintptr_t)lv_event_get_user_data(e);

    switch (kind) {
    case BTN_PREV:   net_radio_prev();   break;
    case BTN_NEXT:   net_radio_next();   break;
    case BTN_TOGGLE: net_radio_toggle(); break;
    default: break;
    }

    ui_radio_update();
}

static void slider_cb(lv_event_t *e)
{
    if (s_updating) return;
    lv_obj_t *slider = lv_event_get_target(e);
    /* LCD 做了水平镜像（panel mirror + LVGL rotation mirror_x），触摸也做了镜像。
     * 按钮是矩形区域所以点击位置正确，但滑块的 knob 视觉方向与 LVGL value 相反：
     * 视觉往右拖 = value 减小。这里反转映射，让"往右拖 = 音量数字变大"符合直觉。 */
    int vol = 100 - (int)lv_slider_get_value(slider);
    net_radio_set_volume(vol);
    ui_radio_update();
}

void ui_screen_radio_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    make_label(parent, &font_cn_22, C_TEXT, 8, 6, "网络收音机");
    make_label(parent, &font_cn_16, C_MUTED, 8, 34, "副屏 · 阶段 A");

    /* 电台信息卡 */
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_pos(card, 8, 60);
    lv_obj_set_size(card, 224, 76);
    lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 8, 0);
    lv_obj_set_style_pad_all(card, 6, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    l_index = make_label(card, &font_cn_16, C_MUTED, 2, 2, "01 / 04");
    l_name  = make_label(card, &font_cn_22, C_TEXT,   2, 24, "中国之声");
    l_state = make_label(card, &font_cn_16, C_AMBER,  2, 54, "音频链路待接入");

    /* 控制按钮 */
    make_button(parent, 8,   148, 64, "上一台", BTN_PREV);
    l_toggle  = make_button(parent, 88,  148, 64, "播放",   BTN_TOGGLE);
    make_button(parent, 168, 148, 64, "下一台", BTN_NEXT);

    /* 音量 */
    make_label(parent, &font_cn_16, C_MUTED, 8, 206, "音量");
    s_slider = lv_slider_create(parent);
    lv_obj_set_pos(s_slider, 8, 228);
    lv_obj_set_size(s_slider, 180, 8);
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_pad_all(s_slider, 0, 0);
    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    l_vol = make_label(parent, &font_cn_16, C_CYAN, 196, 224, "60");

    make_label(parent, &font_cn_16, C_MUTED, 8, 282, "左右滑动切换页面");
    make_label(parent, &font_cn_16, C_MUTED, 8, 300, "HTTPS MP3 直流 · minimp3 解码");

    s_created = true;
    ui_radio_update();
}

void ui_radio_update(void)
{
    radio_status_t st;
    net_radio_get_status(&st);

    if (!s_created || !lvgl_port_lock(200)) return;

    char buf[64];
    snprintf(buf, sizeof(buf), "%02d / %02d", st.station + 1, RADIO_STATION_COUNT);
    lv_label_set_text(l_index, buf);

    lv_label_set_text(l_name, st.name);
    lv_label_set_text(l_state, st.state);

    /* 状态上色：播放中=青，失败/不可用=红，连接/缓冲=琥珀 */
    uint32_t state_color = C_AMBER;
    if (!st.audio_ready || strcmp(st.state, "音频不可用") == 0 ||
        strcmp(st.state, "连接失败") == 0 || strcmp(st.state, "内存不足") == 0) {
        state_color = 0xF87171;
    } else if (strcmp(st.state, "播放中") == 0) {
        state_color = C_CYAN;
    }
    lv_obj_set_style_text_color(l_state, lv_color_hex(state_color), 0);

    lv_label_set_text(l_toggle, st.playing ? "暂停" : "播放");

    snprintf(buf, sizeof(buf), "%d", st.volume);
    lv_label_set_text(l_vol, buf);

    /* 回写滑块时屏蔽事件，避免 VALUE_CHANGED 递归；同样反转映射，
     * 保证 knob 视觉位置与显示数字一致（右=大）。 */
    s_updating = true;
    lv_slider_set_value(s_slider, 100 - st.volume, LV_ANIM_OFF);
    s_updating = false;

    lvgl_port_unlock();
}
