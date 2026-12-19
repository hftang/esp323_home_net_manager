#include "ui_manager.h"
#include "ui_dashboard.h"
#include "ui_screen_radio.h"
#include "ui_screen_settings.h"
#include "bsp_touch.h"
#include "app_config.h"

#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "ui_mgr";

/* 两个 screen 常驻，绝不 auto_del —— ui_dashboard.c 的全局 label 指针依赖它们 */
static lv_obj_t *s_screens[UI_SCREEN_COUNT];
static lv_obj_t *s_dots[UI_SCREEN_COUNT];
static ui_screen_id_t s_active = UI_SCREEN_MAIN;
static uint32_t s_last_switch_ms;

#define C_DOT_ON   0x22D3EE
#define C_DOT_OFF  0x475569
#define DOT_W      12
#define DOT_H      3
#define DOT_Y      316
#define DOT_X0     86      /* 3 个点总宽 68px，居中于 240 宽屏幕 */
#define DOT_GAP    16

static void refresh_dots(void)
{
    for (int i = 0; i < UI_SCREEN_COUNT; i++) {
        if (s_dots[i] == NULL) continue;
        lv_obj_set_style_bg_color(s_dots[i],
            lv_color_hex(i == (int)s_active ? C_DOT_ON : C_DOT_OFF), 0);
    }
}

/* 指示点挂在 layer_top，不随切屏动画移动，也几乎不占屏幕空间 */
static void create_dots(void)
{
    lv_obj_t *layer = lv_layer_top();
    for (int i = 0; i < UI_SCREEN_COUNT; i++) {
        lv_obj_t *d = lv_obj_create(layer);
        lv_obj_remove_style_all(d);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(d, DOT_X0 + i * DOT_GAP, DOT_Y);
        lv_obj_set_size(d, DOT_W, DOT_H);
        lv_obj_set_style_radius(d, 2, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(C_DOT_OFF), 0);
        s_dots[i] = d;
    }
    refresh_dots();
}

/* 自己跟踪按下/抬起坐标差判定左右滑动。
 * 不用 LV_EVENT_GESTURE 的原因（实测踩坑）：
 *  1) LVGL 9 手势要求每帧位移 > gesture_min_velocity(3px)，慢速滑动会被清零累积值；
 *  2) 手指落在默认可滚动的 label 上时 scroll_obj 非空，indev_gesture() 直接 return。
 * 用 PRESSED/RELEASED 拿绝对坐标差，既不受速度影响也不受 scrollable 标志影响。 */
static lv_point_t s_press_pt;
static bool       s_pressing;
static uint32_t   s_press_ms;

static void swipe_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_event_get_indev(e);
    if (indev == NULL) indev = lv_indev_get_next(NULL);
    if (indev == NULL) return;

    int px, py;
    bool pressed;

    if (code == LV_EVENT_PRESSED) {
        bsp_touch_last_point(&px, &py, &pressed);
        s_press_pt.x = px;
        s_press_pt.y = py;
        s_press_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);
        s_pressing = true;
        ESP_LOGI(TAG, "DOWN (%d,%d)", px, py);
        return;
    }

    if (code != LV_EVENT_RELEASED) return;
    if (!s_pressing) return;
    s_pressing = false;

    /* RELEASED 时坐标已清空，用缓存的最后一次按下坐标 */
    bsp_touch_last_point(&px, &py, &pressed);
    int dx = px - s_press_pt.x;
    int dy = py - s_press_pt.y;

    ESP_LOGI(TAG, "UP (%d,%d) dx=%d dy=%d", px, py, dx, dy);

    /* 横向为主：水平位移够大，且明显大于垂直位移（避免竖滑误判） */
    if (abs(dx) < UI_SWIPE_MIN_PX) return;
    if (abs(dx) < abs(dy) * 2) return;

    /* 太慢的拖动（超过 1.5s）不算滑动，避免按住按钮慢慢挪误切 */
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_press_ms > 1500U) return;

    /* 动画期间忽略连续滑动，避免动画叠加把对象树搞乱 */
    if (now - s_last_switch_ms < (UI_SWIPE_ANIM_MS + 120U)) return;

#if UI_SWIPE_INVERT_DIR
    dx = -dx;
#endif

    int target = (int)s_active + (dx < 0 ? 1 : -1);
    if (target < 0 || target >= UI_SCREEN_COUNT) return;

    s_last_switch_ms = now;
    ESP_LOGI(TAG, "swipe dx=%d -> screen %d", dx, target);
    ui_manager_goto((ui_screen_id_t)target, true);
}

void ui_manager_create(void)
{
    for (int i = 0; i < UI_SCREEN_COUNT; i++) {
        lv_obj_t *scr = lv_obj_create(NULL);   /* parent=NULL 即创建 screen */
        lv_obj_remove_style_all(scr);
        lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(scr, lv_color_hex(0x0B1220), 0);
        lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
        s_screens[i] = scr;
    }

    ui_dashboard_create(s_screens[UI_SCREEN_MAIN]);
    ui_screen_radio_create(s_screens[UI_SCREEN_RADIO]);
    ui_screen_settings_create(s_screens[UI_SCREEN_SETTINGS]);
    create_dots();

    lv_indev_t *indev = lv_indev_get_next(NULL);
    if (indev != NULL) {
        lv_indev_add_event_cb(indev, swipe_cb, LV_EVENT_PRESSED, NULL);
        lv_indev_add_event_cb(indev, swipe_cb, LV_EVENT_RELEASED, NULL);
        lv_indev_add_event_cb(indev, swipe_cb, LV_EVENT_PRESS_LOST, NULL);
    } else {
        ESP_LOGW(TAG, "no indev found, swipe disabled");
    }

    s_active = UI_SCREEN_MAIN;
    s_last_switch_ms = (uint32_t)(esp_timer_get_time() / 1000ULL);
    lv_screen_load(s_screens[UI_SCREEN_MAIN]);
    refresh_dots();

    ESP_LOGI(TAG, "%d screens ready, swipe=%dpx anim=%dms invert=%d",
             (int)UI_SCREEN_COUNT, UI_SWIPE_MIN_PX,
             UI_SWIPE_ANIM_MS, UI_SWIPE_INVERT_DIR);
}

ui_screen_id_t ui_manager_active(void)
{
    return s_active;
}

void ui_manager_goto(ui_screen_id_t id, bool animate)
{
    if (id >= UI_SCREEN_COUNT || id == s_active) return;

    /* lvgl_port_lock 是递归锁，手势回调里重复获取是安全的 */
    if (!lvgl_port_lock(200)) {
        ESP_LOGW(TAG, "lvgl lock timeout, skip switch");
        return;
    }

    if (animate) {
        /* MOVE_LEFT: 新屏从右侧进场、旧屏向左退场 —— 对应手指左滑看下一页 */
        lv_screen_load_anim_t anim = (id > s_active)
            ? LV_SCREEN_LOAD_ANIM_MOVE_LEFT
            : LV_SCREEN_LOAD_ANIM_MOVE_RIGHT;
        lv_screen_load_anim(s_screens[id], anim, UI_SWIPE_ANIM_MS, 0, false);
    } else {
        lv_screen_load(s_screens[id]);
    }

    s_active = id;
    refresh_dots();
    lvgl_port_unlock();
}
