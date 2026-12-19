#pragma once

/* ===== 网络与数据源配置 ===== */

// 2.4G SSID（ESP32-S3 只支持 2.4G；5G 的 Red-5G 无法连接）
#define WIFI_SSID      "Red"
#define WIFI_PASS      "tangfengmp9"

// iStoreOS 上的只读统计接口
#define ROUTER_STATS_URL   "http://192.168.100.1/cgi-bin/netstat"

// 公网 IP / 归属地查询（纯 HTTP，避免证书问题）
#define PUBLIC_IP_URL      "http://ip-api.com/json/?lang=en&fields=status,country,regionName,city,isp,query"

#define PING_GW_HOST       "192.168.100.1"
#define PING_GW_PORT       80
#define PING_INET_HOST     "223.5.5.5"
#define PING_INET_PORT     53

#define NTP_SERVER         "ntp.aliyun.com"
#define TZ_STRING          "CST-8"

#define REFRESH_FAST_MS    500      // UI 刷新
#define POLL_ROUTER_MS     2000     // 拉取路由统计
#define POLL_PUBLIC_MS     60000    // 公网 IP
#define POLL_PING_MS       8000     // 延迟探测
#define POLL_DNS_MS        60000    // 广告过滤检查

/* ===== 副屏与手势（阶段 A） ===== */
#define UI_SWIPE_ANIM_MS     300    // 切屏动画时长 ms
#define UI_SWIPE_INVERT_DIR  0      // 实测左右方向相反时改为 1
#define UI_SWIPE_MIN_PX      55     // 左右滑动最小位移（px），按屏幕宽 240 校准

/* ===== 网络收音机（阶段 C） =====
 * 实测 HTTPS 电台流会在 TLS 握手阶段被 CDN 偶发提前断连（-0x7280 =
 * MBEDTLS_ERR_SSL_CONN_EOF），重连时反复失败 ~35s 导致切台后长时间无声。
 * 蜻蜓/qtfm 的 HTTP 同源直流实测 200 且持续有数据，改用 HTTP 彻底绕开 TLS。
 */
#define RADIO_STREAM_1   "http://lhttp.qtfm.cn/live/15318317/64k.mp3"   // 中国之声
#define RADIO_STREAM_2   "http://lhttp.qingting.fm/live/4804/64k.mp3"    // 怀集音乐之声
#define RADIO_STREAM_3   "http://lhttp.qtfm.cn/live/20500172/64k.mp3"    // 国际新闻
#define RADIO_STREAM_4   "http://lhttp.qtfm.cn/live/15318316/64k.mp3"    // 备用电台（原 zeno.fm 本网络不可达）

#define RADIO_HTTP_TIMEOUT_MS   8000
#define RADIO_HTTP_CHUNK        2048    // 每次读取字节数
#define RADIO_MP3_POOL_BYTES    (48 * 1024)  // MP3 输入缓冲（PSRAM）
/* minimp3 的 mp3dec_decode_frame 是深度递归解码，栈消耗很大（L3_decode 内有大局部结构），
 * 8192 会在解码首帧时直接 stack overflow。实测 32768 稳定。 */
#define RADIO_TASK_STACK        32768
#define RADIO_TASK_PRIO         6

/* ===== 第三屏：显示设置 + 感应灯 =====
 * LCDWiki ES3C28P 引脚（官方 Wiki）：
 *  - 串口座 RXD0 = GPIO44、TXD0 = GPIO43，不用串口时可作普通 IO
 *  - 板载 RGB 三色灯 = GPIO42（单线 WS2812）
 *  - 拓展接口空闲 IO2 / IO3 / IO14 / IO21
 * PIR 模块 OUT 接在 RXD0(GPIO44)，但它是纯数字电平输出（有人=高、无人=低），
 * 没有 UART/I2C 协议：软件把 GPIO44 当普通输入读电平即可，绝不能启用 UART 驱动。
 */
#define SETTINGS_NVS_NAMESPACE   "esp32_cfg"

#define SCREEN_SLEEP_DEFAULT_SEC   60
#define SCREEN_SLEEP_MIN_SEC       5
#define SCREEN_SLEEP_MAX_SEC       3600

#define PIN_PIR_OUT        44   /* 串口座 RXD0 */
#define PIN_PIR_OUT_ALT    43   /* 串口座 TXD0，兼容 OUT 插到相邻针脚的情况 */
#define PIR_ACTIVE_LEVEL   1    /* 控制台走 USB-Serial-JTAG，UART0 空闲，两脚均可作普通输入 */
#define PIR_WARMUP_SEC     45      /* PIR 上电初始化延时，期间不响应 */
#define MOTION_HOLD_MS     (120 * 1000)   /* 检测到人后亮灯 2 分钟 */
#define MOTION_POLL_MS     200
#define MOTION_TIME_MIN_VALID  1600000000L /* 早于 2020-09 视为 SNTP 未同步 */

#define PIN_LED_WS2812     42     /* 板载 WS2812 RGB 灯 */
#define PIN_LED_EXT        21     /* 拓展口，外接 LED 模块（高电平亮），与板载灯同步 */
#define LED_RMT_RES_HZ     (10 * 1000 * 1000)

/* ===== 电池检测（IO9 = ADC1_CH8）
 * LCDWiki 官方：IO9 电池电压 ADC 输入，板载 TP4054 充电管理。
 * 电池经板载电阻分压后进入 ADC，分压比故先按 2.0（1/2）估算，
 * 启动日志会同时打印 ADC 端原始电压，方便拿万用表实测后校准此系数。
 * TP4054 的 CHRG/STDBY 状态脚没有引到 MCU，充电状态只能用电压+趋势近似。 */
#define BATTERY_ADC_GPIO    9
#define BATTERY_ADC_CH      8      /* GPIO9 = ADC1_CH8 */
#define BATTERY_DIV_RATIO   2.0f
#define BATTERY_POLL_MS     1000
#define BATTERY_FULL_MV     4180   /* 满电 */
#define BATTERY_CHARGING_MV 4130   /* 高于此值且呈上升趋势判为充电中 */
