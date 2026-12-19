#include "ui_screen_settings.h"
#include "app_settings.h"
#include "motion_light.h"
#include "app_config.h"

#include "esp_lvgl_port.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static void button_cb(lv_event_t *e);

LV_FONT_DECLARE(font_cn_16);
LV_FONT_DECLARE(font_cn_22);

/* 与第二屏完全一致的配色，保证三屏视觉统一 */
#define C_BG      0x0B1220
#define C_CARD    0x16213A
#define C_TEXT    0xE2E8F0
#define C_MUTED   0x94A3B8
#define C_CYAN    0x22D3EE
#define C_AMBER   0xFBBF24
#define C_BTN     0x1E293B
#define C_SEL     0x22D3EE   /* 选中态背景 */
#define C_SEL_TXT 0x0B1220   /* 选中态文字 */

typedef enum {
    BTN_MODE_ALWAYS = 0,
    BTN_MODE_TIMER,
    BTN_SLEEP_MINUS,
    BTN_SLEEP_PLUS,
    BTN_MOTION_TOGGLE,
    BTN_START_MINUS,
    BTN_START_PLUS,
    BTN_END_MINUS,
    BTN_END_PLUS
} btn_kind_t;

typedef struct {
    lv_obj_t *btn;
    lv_obj_t *lab;
} btn_t;

static btn_t b_mode_always, b_mode_timer, b_motion;
static lv_obj_t *l_sleep_val, *l_start_val, *l_end_val, *l_motion_state;
static bool s_created;

/* 息屏倒计时档位（秒），用 -/+ 切档，避免滑块受屏幕镜像影响 */
static const int s_sleep_steps[] = { 15, 30, 60, 120, 300, 600 };
#define SLEEP_STEP_COUNT ((int)(sizeof(s_sleep_steps) / sizeof(s_sleep_steps[0])))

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

static btn_t make_button(lv_obj_t *parent, int x, int y, int w, int h,
                         const char *text, btn_kind_t kind)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, lv_color_hex(C_BTN), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, 6, 0);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lab = lv_label_create(btn);
    lv_obj_set_style_text_font(lab, &font_cn_16, 0);
    lv_obj_set_style_text_color(lab, lv_color_hex(C_TEXT), 0);
    lv_label_set_text(lab, text);
    lv_obj_center(lab);

    lv_obj_add_event_cb(btn, button_cb, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)kind);
    btn_t r = { .btn = btn, .lab = lab };
    return r;
}

/* 卡片只是背景：所有控件挂在 screen 上、后创建所以盖在卡片上层 */
static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 8, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
    return c;
}

static void set_btn_selected(btn_t *b, bool sel)
{
    lv_obj_set_style_bg_color(b->btn, lv_color_hex(sel ? C_SEL : C_BTN), 0);
    lv_obj_set_style_text_color(b->lab, lv_color_hex(sel ? C_SEL_TXT : C_TEXT), 0);
}

static int step_index_of(int sec)
{
    int best = 0;
    for (int i = 1; i < SLEEP_STEP_COUNT; i++) {
        if (abs(s_sleep_steps[i] - sec) < abs(s_sleep_steps[best] - sec)) best = i;
    }
    return best;
}

static int shift_sleep(int sec, int dir)
{
    int i = step_index_of(sec) + dir;
    if (i < 0) i = 0;
    if (i >= SLEEP_STEP_COUNT) i = SLEEP_STEP_COUNT - 1;
    return s_sleep_steps[i];
}

/* 时间以 30 分钟为步进调整，跨 00:00 自动回绕 */
static int shift_minute(int m, int dir)
{
    m += dir * 30;
    m %= 1440;
    if (m < 0) m += 1440;
    return m;
}

static void button_cb(lv_event_t *e)
{
    btn_kind_t kind = (btn_kind_t)(uintptr_t)lv_event_get_user_data(e);
    app_settings_t s = app_settings_get();

    switch (kind) {
    case BTN_MODE_ALWAYS:   s.always_on = true;                    break;
    case BTN_MODE_TIMER:    s.always_on = false;                   break;
    case BTN_SLEEP_MINUS:   s.sleep_sec = shift_sleep(s.sleep_sec, -1); break;
    case BTN_SLEEP_PLUS:    s.sleep_sec = shift_sleep(s.sleep_sec, +1); break;
    case BTN_MOTION_TOGGLE: s.motion_on = !s.motion_on;            break;
    case BTN_START_MINUS:   s.start_min = shift_minute(s.start_min, -1); break;
    case BTN_START_PLUS:    s.start_min = shift_minute(s.start_min, +1); break;
    case BTN_END_MINUS:     s.end_min   = shift_minute(s.end_min, -1);   break;
    case BTN_END_PLUS:      s.end_min   = shift_minute(s.end_min, +1);   break;
    default: return;
    }

    app_settings_set(&s);   /* 立即写 NVS */
    ui_settings_update();
}

void ui_screen_settings_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    make_label(parent, &font_cn_22, C_TEXT, 8, 4, "系统设置");
    make_label(parent, &font_cn_16, C_MUTED, 8, 32, "第三屏 · 显示与感应");

    /* ===== 卡片 A：屏幕显示 ===== */
    make_card(parent, 8, 54, 224, 92);
    make_label(parent, &font_cn_16, C_MUTED, 14, 60, "屏幕显示");

    b_mode_always = make_button(parent, 14,  80, 100, 32, "常亮",       BTN_MODE_ALWAYS);
    b_mode_timer  = make_button(parent, 122, 80, 100, 32, "倒计时息屏", BTN_MODE_TIMER);

    make_label(parent, &font_cn_16, C_MUTED, 14, 120, "息屏倒计时");
    make_button(parent, 112, 118, 28, 26, "-", BTN_SLEEP_MINUS);
    l_sleep_val = make_label(parent, &font_cn_16, C_CYAN, 146, 120, "60 秒");
    make_button(parent, 200, 118, 28, 26, "+", BTN_SLEEP_PLUS);

    /* ===== 卡片 B：感应灯 ===== */
    make_card(parent, 8, 152, 224, 128);
    make_label(parent, &font_cn_16, C_MUTED, 14, 156, "感应灯");
    l_motion_state = make_label(parent, &font_cn_16, C_MUTED, 88, 156, "已关闭");

    b_motion = make_button(parent, 14, 178, 100, 28, "已关闭", BTN_MOTION_TOGGLE);
    make_label(parent, &font_cn_16, C_MUTED, 120, 183, "亮灯约2分钟");

    make_label(parent, &font_cn_16, C_MUTED, 14, 210, "允许感应时段");

    make_label(parent, &font_cn_16, C_MUTED, 14, 234, "开始");
    make_button(parent, 60, 230, 28, 26, "-", BTN_START_MINUS);
    l_start_val = make_label(parent, &font_cn_16, C_CYAN, 96, 234, "18:00");
    make_button(parent, 160, 230, 28, 26, "+", BTN_START_PLUS);

    make_label(parent, &font_cn_16, C_MUTED, 14, 258, "结束");
    make_button(parent, 60, 254, 28, 26, "-", BTN_END_MINUS);
    l_end_val = make_label(parent, &font_cn_16, C_CYAN, 96, 258, "06:00");
    make_button(parent, 160, 254, 28, 26, "+", BTN_END_PLUS);

    make_label(parent, &font_cn_16, C_MUTED, 8, 282, "左右滑动切换页面");
    make_label(parent, &font_cn_16, C_MUTED, 8, 300, "PIR 电平输入 · 板载 RGB 灯");

    s_created = true;
    ui_settings_update();
}

void ui_settings_update(void)
{
    app_settings_t s = app_settings_get();
    motion_status_t m = motion_light_get_status();

    if (!s_created || !lvgl_port_lock(200)) return;

    /* 屏幕模式：选中态高亮 */
    set_btn_selected(&b_mode_always, s.always_on);
    set_btn_selected(&b_mode_timer, !s.always_on);

    char buf[64];
    if (s.sleep_sec < 60) {
        snprintf(buf, sizeof(buf), "%d 秒", s.sleep_sec);
    } else {
        snprintf(buf, sizeof(buf), "%d 分钟", s.sleep_sec / 60);
    }
    lv_label_set_text(l_sleep_val, buf);

    snprintf(buf, sizeof(buf), "%02d:%02d", s.start_min / 60, s.start_min % 60);
    lv_label_set_text(l_start_val, buf);
    snprintf(buf, sizeof(buf), "%02d:%02d", s.end_min / 60, s.end_min % 60);
    lv_label_set_text(l_end_val, buf);

    /* 感应灯开关：按钮直接显示当前状态，点一下切换 */
    lv_label_set_text(b_motion.lab, s.motion_on ? "已开启" : "已关闭");
    set_btn_selected(&b_motion, s.motion_on);

    /* 实时状态：预热 / 时间未同步 / 非允许时段 / 亮灯倒计时 / 待机 */
    const char *txt = "待机 PIR=0";
    uint32_t color = C_MUTED;
    if (!s.motion_on) {
        txt = "已关闭";
    } else if (m.warming) {
        txt = "模块预热中";  color = C_AMBER;
    } else if (!m.time_valid) {
        txt = "时间未同步";  color = C_AMBER;
    } else if (!m.in_window) {
        txt = "非允许时段";
    } else if (m.lamp_on) {
        snprintf(buf, sizeof(buf), "亮灯 %ds", m.remain_sec);
        txt = buf;           color = C_CYAN;
    } else if (m.pir_high) {
        txt = "检测到人 PIR=1"; color = C_CYAN;
    }
    lv_label_set_text(l_motion_state, txt);
    lv_obj_set_style_text_color(l_motion_state, lv_color_hex(color), 0);

    lvgl_port_unlock();
}
