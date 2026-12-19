#include "ui_dashboard.h"
#include "bsp_display.h"
#include "bsp_battery.h"

#include "esp_lvgl_port.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(font_cn_16);
LV_FONT_DECLARE(font_cn_22);

#define C_BG      0x0B1220
#define C_CARD    0x16213A
#define C_TEXT    0xE2E8F0
#define C_MUTED   0x94A3B8
#define C_GREEN   0x34D399
#define C_CYAN    0x22D3EE
#define C_AMBER   0xFBBF24
#define C_RED     0xF87171

static lv_obj_t *l_time, *l_rssi, *l_batt;
static lv_obj_t *l_down, *l_up;
static lv_obj_t *l_gw, *l_inet, *l_clients, *l_load, *l_mem, *l_ads;
static lv_obj_t *l_wan, *l_loc;

static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 8, 0);
    lv_obj_set_style_pad_all(o, 6, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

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

void ui_dashboard_create(lv_obj_t *parent)
{
    lv_obj_t *scr = parent;
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* 顶部：时间 | 电池（正中） | WiFi */
    l_time = make_label(scr, &lv_font_montserrat_22, C_TEXT, 8, 2, "--:--");
    /* 用 ASCII 文案，避免为电池图标/汉字重新生成字体；B 前缀=电池 */
    l_batt = make_label(scr, &lv_font_montserrat_14, C_MUTED, 84, 8, "B --%");
    l_rssi = make_label(scr, &font_cn_16, C_MUTED, 150, 8, "无线中");

    /* 速率卡片 */
    lv_obj_t *sp = make_card(scr, 8, 30, 224, 84);
    make_label(sp, &font_cn_16, C_MUTED, 2, 0, "下载");
    l_down = make_label(sp, &lv_font_montserrat_28, C_GREEN, 2, 18, "0.0");
    make_label(sp, &lv_font_montserrat_14, C_MUTED, 2, 56, "Mbps");
    make_label(sp, &font_cn_16, C_MUTED, 116, 0, "上传");
    l_up = make_label(sp, &lv_font_montserrat_28, C_CYAN, 116, 18, "0.0");
    make_label(sp, &lv_font_montserrat_14, C_MUTED, 116, 56, "Mbps");

    /* 6 个状态格 */
    const int col_x[2] = { 8, 124 };
    lv_obj_t *c;

    c = make_card(scr, col_x[0], 120, 108, 50);
    make_label(c, &font_cn_16, C_MUTED, 2, 0, "网关");
    l_gw = make_label(c, &lv_font_montserrat_22, C_TEXT, 2, 16, "--");

    c = make_card(scr, col_x[1], 120, 108, 50);
    make_label(c, &font_cn_16, C_MUTED, 2, 0, "外网");
    l_inet = make_label(c, &lv_font_montserrat_22, C_TEXT, 2, 16, "--");

    c = make_card(scr, col_x[0], 174, 108, 50);
    make_label(c, &font_cn_16, C_MUTED, 2, 0, "在线设备");
    l_clients = make_label(c, &lv_font_montserrat_22, C_TEXT, 2, 16, "--");

    c = make_card(scr, col_x[1], 174, 108, 50);
    make_label(c, &font_cn_16, C_MUTED, 2, 0, "系统负载");
    l_load = make_label(c, &lv_font_montserrat_22, C_TEXT, 2, 16, "--");

    c = make_card(scr, col_x[0], 228, 108, 50);
    make_label(c, &font_cn_16, C_MUTED, 2, 0, "内存");
    l_mem = make_label(c, &lv_font_montserrat_22, C_TEXT, 2, 16, "--");

    c = make_card(scr, col_x[1], 228, 108, 50);
    make_label(c, &font_cn_16, C_MUTED, 2, 0, "广告拦截");
    l_ads = make_label(c, &font_cn_22, C_AMBER, 2, 16, "--");

    /* 底部 */
    l_wan = make_label(scr, &font_cn_16, C_MUTED, 8, 282, "公网 --");
    l_loc = make_label(scr, &font_cn_16, C_MUTED, 8, 300, "定位中");
}

static void set_speed(lv_obj_t *label, float mbps)
{
    char buf[16];
    if (mbps >= 100.0f) {
        snprintf(buf, sizeof(buf), "%.0f", mbps);
    } else if (mbps >= 10.0f) {
        snprintf(buf, sizeof(buf), "%.1f", mbps);
    } else {
        snprintf(buf, sizeof(buf), "%.2f", mbps);
    }
    lv_label_set_text(label, buf);
}

static uint32_t latency_color(int ms)
{
    if (ms < 0)   return C_MUTED;
    if (ms < 15)  return C_GREEN;
    if (ms < 60)  return C_AMBER;
    return C_RED;
}

void ui_update(const net_stats_t *s)
{
    if (!lvgl_port_lock(200)) {
        return;
    }

    char buf[128];

    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    strftime(buf, sizeof(buf), "%H:%M", &tm_now);
    lv_label_set_text(l_time, buf);

    if (s->wifi_up) {
        snprintf(buf, sizeof(buf), "%s %ddBm", s->ssid, s->rssi);
    } else {
        snprintf(buf, sizeof(buf), "无线未连接");
    }
    lv_label_set_text(l_rssi, buf);

    /* 电池：B 前缀 + 百分比；充电/满/低电用颜色区分 */
    battery_status_t bat = bsp_battery_get();
    if (bat.voltage_mv > 0) {
        const char *mark;
        uint32_t bcolor;
        if (bat.state == BATT_FULL) {
            mark = "F";  bcolor = C_GREEN;
        } else if (bat.state == BATT_CHARGING) {
            mark = "+";  bcolor = C_AMBER;
        } else {
            mark = "B";  bcolor = (bat.percent <= 20) ? C_RED : C_TEXT;
        }
        snprintf(buf, sizeof(buf), "%s %d%%", mark, bat.percent);
        lv_obj_set_style_text_color(l_batt, lv_color_hex(bcolor), 0);
    } else {
        snprintf(buf, sizeof(buf), "B --%%");
        lv_obj_set_style_text_color(l_batt, lv_color_hex(C_MUTED), 0);
    }
    lv_label_set_text(l_batt, buf);

    set_speed(l_down, s->down_mbps);
    set_speed(l_up, s->up_mbps);

    if (s->rtt_gw_ms >= 0) {
        snprintf(buf, sizeof(buf), "%dms", s->rtt_gw_ms);
    } else {
        snprintf(buf, sizeof(buf), "--");
    }
    lv_label_set_text(l_gw, buf);
    lv_obj_set_style_text_color(l_gw, lv_color_hex(latency_color(s->rtt_gw_ms)), 0);

    if (s->rtt_inet_ms >= 0) {
        snprintf(buf, sizeof(buf), "%dms", s->rtt_inet_ms);
    } else {
        snprintf(buf, sizeof(buf), "--");
    }
    lv_label_set_text(l_inet, buf);
    lv_obj_set_style_text_color(l_inet, lv_color_hex(latency_color(s->rtt_inet_ms)), 0);

    if (s->router_ok) {
        snprintf(buf, sizeof(buf), "%d", s->clients);
        lv_label_set_text(l_clients, buf);

        snprintf(buf, sizeof(buf), "%.2f", s->load1);
        lv_label_set_text(l_load, buf);

        snprintf(buf, sizeof(buf), "%d%%", s->mem_used_pct);
        lv_label_set_text(l_mem, buf);

        if (s->adguard_on && s->dns_block_on) {
            lv_label_set_text(l_ads, "正常");
            lv_obj_set_style_text_color(l_ads, lv_color_hex(C_GREEN), 0);
        } else if (s->adguard_on) {
            lv_label_set_text(l_ads, "检测中");
            lv_obj_set_style_text_color(l_ads, lv_color_hex(C_AMBER), 0);
        } else {
            lv_label_set_text(l_ads, "关闭");
            lv_obj_set_style_text_color(l_ads, lv_color_hex(C_RED), 0);
        }
    } else {
        lv_label_set_text(l_clients, "--");
        lv_label_set_text(l_load, "--");
        lv_label_set_text(l_mem, "--");
        lv_label_set_text(l_ads, "--");
        lv_obj_set_style_text_color(l_ads, lv_color_hex(C_MUTED), 0);
    }

    if (s->wan_ip[0]) {
        snprintf(buf, sizeof(buf), "公网 %s", s->wan_ip);
    } else {
        snprintf(buf, sizeof(buf), "公网 --");
    }
    lv_label_set_text(l_wan, buf);

    if (s->location[0] || s->isp[0]) {
        snprintf(buf, sizeof(buf), "%s %s", s->location, s->isp);
    } else {
        snprintf(buf, sizeof(buf), "定位中");
    }
    lv_label_set_text(l_loc, buf);

    lvgl_port_unlock();
}
