// bridge.c — 解析 X9D+ 主板 SPI burst（兼容原版 EdgeTX + X9S3 扩展协议）并渲染到画布
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "board_pins.h"
#include "protocol.h"
#include "st7701s.h"
#include "display.h"
#include "canvas.h"
#include "font.h"
#include "backlight.h"
#include "host_link.h"
#include "bridge.h"

static const char *TAG = "bridge";

#define MAX_OVERLAYS     32
#define MAX_TEXT_BYTES   96
#define NVS_NS           "x9bridge"

typedef enum { OV_FILL = 1, OV_TEXT = 2 } ov_kind_t;

typedef struct {
    ov_kind_t kind;
    int16_t   x, y, w, h;
    uint8_t   flags;
    uint8_t   level;
    uint8_t   text_len;
    char      text[MAX_TEXT_BYTES];
} overlay_item_t;

static SemaphoreHandle_t s_lock;
static overlay_item_t s_overlays[MAX_OVERLAYS];
static int s_overlay_count;
static bridge_status_t s_st = {
    .origin_x = CONFIG_BRIDGE_ORIGIN_X,
    .origin_y = CONFIG_BRIDGE_ORIGIN_Y,
    .last_contrast = -1,
    .mode = BRIDGE_MODE_LIVE,
};
static bool s_theme_locked;           // 扩展协议或控制台显式设过主题后，不再被 0x81 对比度覆盖
static volatile bool s_dirty = true;  // 非 LIVE 模式下需要重绘
static int64_t s_last_host_us;

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static uint16_t sum16(const uint8_t *p, size_t n)
{
    uint32_t s = 0;
    for (size_t i = 0; i < n; ++i) s += p[i];
    return (uint16_t)(s & 0xFFFF);
}

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int16_t rd_le16s(const uint8_t *p)
{
    return (int16_t)rd_le16(p);
}

static void apply_ext_record(uint8_t type, const uint8_t *d, uint8_t rlen)
{
    switch (type) {
    case X9S3_REC_THEME:
        if (rlen >= 1) {
            canvas_set_theme(d[0]);
            s_theme_locked = true;
        }
        break;
    case X9S3_REC_BACKLIGHT:
        if (rlen >= 1) {
            backlight_set(d[0]);
        }
        break;
    case X9S3_REC_OVERLAY_CLEAR:
        s_overlay_count = 0;
        break;
    case X9S3_REC_FILL:
        if (rlen >= sizeof(x9s3_fill_t) && s_overlay_count < MAX_OVERLAYS) {
            overlay_item_t *it = &s_overlays[s_overlay_count++];
            it->kind  = OV_FILL;
            it->x     = rd_le16s(d + 0);
            it->y     = rd_le16s(d + 2);
            it->w     = rd_le16s(d + 4);
            it->h     = rd_le16s(d + 6);
            it->flags = d[8];
            it->level = d[9] & 0x0F;
        }
        break;
    case X9S3_REC_TEXT:
        if (rlen >= sizeof(x9s3_text_t) && s_overlay_count < MAX_OVERLAYS) {
            overlay_item_t *it = &s_overlays[s_overlay_count++];
            it->kind  = OV_TEXT;
            it->x     = rd_le16s(d + 0);
            it->y     = rd_le16s(d + 2);
            it->flags = d[4];
            uint8_t tlen = rlen - sizeof(x9s3_text_t);
            if (tlen > MAX_TEXT_BYTES - 1) tlen = MAX_TEXT_BYTES - 1;
            memcpy(it->text, d + sizeof(x9s3_text_t), tlen);
            it->text[tlen] = '\0';
            it->text_len = tlen;
        }
        break;
    case X9S3_REC_ORIGIN:
        if (rlen >= 4) {
            s_st.origin_x = rd_le16s(d + 0);
            s_st.origin_y = rd_le16s(d + 2);
        }
        break;
    case X9S3_REC_PING:
        ESP_LOGI(TAG, "host PING received");
        break;
    default:
        break;
    }
}

// 解析前导区（burst 中帧数据之前的字节）：提取 X9S3 扩展包 & 原版 ST7565/UC1608 命令
static void parse_preamble(const uint8_t *p, size_t n)
{
    size_t i = 0;
    while (i < n) {
        // 1) 检查是否命中 'X','9','S','3' 扩展包魔数
        if (i + X9S3_HDR_LEN <= n &&
            p[i] == X9S3_MAGIC0 && p[i + 1] == X9S3_MAGIC1 &&
            p[i + 2] == X9S3_MAGIC2 && p[i + 3] == X9S3_MAGIC3) {
            uint16_t plen = rd_le16(p + i + 4);
            uint16_t csum = rd_le16(p + i + 6);
            if (plen <= X9S3_MAX_PAYLOAD && i + X9S3_HDR_LEN + plen <= n) {
                const uint8_t *pay = p + i + X9S3_HDR_LEN;
                if (sum16(pay, plen) == csum) {
                    s_st.ext_packets++;
                    size_t off = 0;
                    while (off + 2 <= plen) {
                        uint8_t rtype = pay[off];
                        uint8_t rlen  = pay[off + 1];
                        if (off + 2 + rlen > plen) break;
                        apply_ext_record(rtype, pay + off + 2, rlen);
                        off += 2 + rlen;
                    }
                    i += X9S3_HDR_LEN + plen;
                    continue;
                } else {
                    s_st.ext_bad_crc++;
                }
            }
        }

        // 2) 原版 EdgeTX 单色屏命令解析（只在无扩展包前缀的短命令区有效）
        uint8_t cmd = p[i];
        if (cmd == 0x81 && i + 1 < n) {
            // Set Vop / Contrast: val = 160 + contrast (contrast 通常 10..45)
            int vop = p[i + 1];
            int contrast = vop - 160;
            if (contrast >= 0 && contrast <= 60) {
                s_st.last_contrast = contrast;
#if CONFIG_BRIDGE_THEME_FROM_CONTRAST
                if (!s_theme_locked) {
                    int tid = (contrast - 10) / 7;
                    if (tid < 0) tid = 0;
                    if (tid >= THEME_COUNT) tid = THEME_COUNT - 1;
                    if (tid != canvas_get_theme()) {
                        canvas_set_theme(tid);
                        ESP_LOGI(TAG, "contrast %d -> theme %d (%s)", contrast, tid, canvas_theme_name(tid));
                    }
                }
#endif
            }
            i += 2;
            continue;
        } else if (cmd == 0xAE && n <= 8) {
            if (!s_st.display_sleeping) {
                s_st.display_sleeping = true;
                backlight_set(0);
                st7701s_sleep(true);
            }
        } else if (cmd == 0xAF && n <= 8) {
            if (s_st.display_sleeping) {
                s_st.display_sleeping = false;
                st7701s_sleep(false);
                backlight_set(CONFIG_BRIDGE_BL_DEFAULT);
            }
        }
        i++;
    }
}

static void render_overlays(void)
{
    for (int i = 0; i < s_overlay_count; ++i) {
        const overlay_item_t *it = &s_overlays[i];
        int x = it->x, y = it->y, w = it->w, h = it->h;
        if (it->flags & X9S3_F_SRC_COORDS) {
            x = s_st.origin_x + x * 4;
            y = s_st.origin_y + y * 4;
            w *= 4;
            h *= 4;
        }
        if (it->kind == OV_FILL) {
            canvas_fill(x, y, w, h, it->level);
        } else if (it->kind == OV_TEXT) {
            font_draw_utf8(x, y, it->text, it->text_len, it->flags);
        }
    }
}

static inline void draw_str(int x, int y, const char *s, uint8_t flags)
{
    font_draw_utf8(x, y, s, strlen(s), flags);
}

static void draw_waiting_screen(void)
{
    canvas_set_theme(canvas_get_theme());
    canvas_clear(0);

    // 视窗安全区参考框 (X=56..904, Y=32..288 对应 4× 212×64)
    const int ox = s_st.origin_x, oy = s_st.origin_y;
    const int bw = X9_LCD_W * 4, bh = X9_LCD_H * 4;
    canvas_fill(ox, oy, bw, 3, 12);
    canvas_fill(ox, oy + bh - 3, bw, 3, 12);
    canvas_fill(ox, oy, 3, bh, 12);
    canvas_fill(ox + bw - 3, oy, 3, bh, 12);

    canvas_fill(ox + 16, oy + 16, bw - 32, 44, 15);
    if (font_available()) {
        draw_str(ox + 28, oy + 22, "X9D+ 智能彩屏桥接板  ST7701S 4.58\"", X9S3_F_INVERT);
        draw_str(ox + 28, oy + 82, "等待遥控器主板 SPI 信号 (212x64)...", 0);
    } else {
        canvas_text8x16(ox + 28, oy + 22, "X9D+ ST7701S 4.58\" BRIDGE", 2, 0);
        canvas_text8x16(ox + 28, oy + 82, "WAITING FOR X9D+ HOST SPI...", 2, 15);
    }

    host_link_stats_t hs;
    host_link_get_stats(&hs);
    char line[96];
    snprintf(line, sizeof(line), "Theme:%d(%s)  BL:%d%%  Font:%s",
             canvas_get_theme(), canvas_theme_name(canvas_get_theme()),
             backlight_get(), font_available() ? "X9FT 28x32" : "ASCII 8x16");
    canvas_text8x16(ox + 28, oy + 144, line, 2, 12);

    snprintf(line, sizeof(line), "Bursts:%lu  Frames:%lu  UART0:115200",
             (unsigned long)hs.bursts, (unsigned long)s_st.frames_ok);
    canvas_text8x16(ox + 28, oy + 190, line, 2, 9);
}

static void draw_font_preview(void)
{
    canvas_set_theme(canvas_get_theme());
    canvas_clear(0);
    const int ox = s_st.origin_x, oy = s_st.origin_y;
    canvas_fill(ox, oy, X9_LCD_W * 4, 42, 15);
    draw_str(ox + 16, oy + 5, "模型设置  FrSky Taranis X9D+  7.8V", X9S3_F_INVERT);
    draw_str(ox + 16, oy + 56, "通道监视  油门 副翼 升降 方向  混控开关", 0);
    draw_str(ox + 16, oy + 100, "遥控器失控保护 接收机信号强度 RSSI 98dB", 0);
    draw_str(ox + 16, oy + 144, "半尺寸 14x16 字体预览：电池电压 7.82V  计时 05:30", X9S3_F_HALF);
    // 16 级灰阶条
    for (int i = 0; i < 16; ++i) {
        canvas_fill(ox + 16 + i * 50, oy + 188, 46, 48, (uint8_t)i);
    }
}

static void draw_demo_screen(void)
{
    canvas_set_theme(canvas_get_theme());
    canvas_clear(0);
    const int ox = s_st.origin_x, oy = s_st.origin_y;
    const int bw = X9_LCD_W * 4;
    // 顶部状态栏
    canvas_fill(ox, oy, bw, 40, 15);
    draw_str(ox + 14, oy + 4, "F450 四轴无人机", X9S3_F_INVERT);
    canvas_text8x16(ox + bw - 310, oy + 4, "7.8V  RSSI:96", 2, 0);

    // 计时器 + 8 通道模拟条
    draw_str(ox + 20, oy + 56, "计时1", 0);
    canvas_text8x16(ox + 20, oy + 96, "04:28", 4, 15);
    draw_str(ox + 20, oy + 178, "模式: 自稳", 0);
    draw_str(ox + 20, oy + 216, "油门: 42%", 0);

    static const int ch_pct[8] = { 12, -35, 42, 0, 100, -100, 60, -20 };
    for (int c = 0; c < 8; ++c) {
        int cy = oy + 54 + c * 25;
        int bx = ox + 420, bar_w = 400;
        char lbl[8];
        snprintf(lbl, sizeof(lbl), "CH%d", c + 1);
        canvas_text8x16(bx - 56, cy + 2, lbl, 1, 13);
        canvas_fill(bx, cy, bar_w, 18, 3);
        int mid = bx + bar_w / 2;
        canvas_fill(mid - 1, cy, 2, 18, 9);
        int len = ch_pct[c] * (bar_w / 2) / 100;
        if (len >= 0) canvas_fill(mid, cy + 2, len, 14, 14);
        else          canvas_fill(mid + len, cy + 2, -len, 14, 14);
    }
}

static void render_static_mode(bridge_mode_t mode)
{
    display_wait_vsync(40);
    switch (mode) {
    case BRIDGE_MODE_TEST_BARS:
        canvas_set_theme(canvas_get_theme());
        canvas_test_pattern();
        break;
    case BRIDGE_MODE_TEST_RAINBOW:
        canvas_set_rainbow_palette();
        canvas_test_pattern();
        break;
    case BRIDGE_MODE_TEST_FONT:
        draw_font_preview();
        break;
    case BRIDGE_MODE_TEST_DEMO:
        draw_demo_screen();
        break;
    case BRIDGE_MODE_LIVE:
    default:
        draw_waiting_screen();
        break;
    }
}

static void bridge_task(void *arg)
{
    bool showed_waiting = false;
    s_last_host_us = esp_timer_get_time();

    // 开机短显待机画面（若主板很快发来第一帧，会被立即覆盖）
    lock();
    draw_waiting_screen();
    showed_waiting = true;
    unlock();

    for (;;) {
        host_burst_t b;
        bool got = host_link_receive(&b, 100);

        lock();
        bridge_mode_t mode = s_st.mode;
        if (mode != BRIDGE_MODE_LIVE) {
            if (got) host_link_release(&b);
            if (s_dirty) {
                s_dirty = false;
                render_static_mode(mode);
            }
            unlock();
            continue;
        }

        if (got) {
            s_last_host_us = esp_timer_get_time();
            s_st.host_online = true;
            showed_waiting = false;

            if (b.len >= X9_FRAME_BYTES) {
                size_t pre_len = b.len - X9_FRAME_BYTES;
                if (pre_len > 0) parse_preamble(b.data, pre_len);

                int64_t t0 = esp_timer_get_time();
                display_wait_vsync(25);
                if (s_st.frames_ok == 0) canvas_clear(0);   // 首帧清掉外圈边栏
                canvas_blit_x9(b.data + pre_len, s_st.origin_x, s_st.origin_y);
                render_overlays();
                s_st.last_render_us = (uint32_t)(esp_timer_get_time() - t0);
                s_st.frames_ok++;
            } else if (b.len > 0) {
                // 纯命令 burst（如初始化序列、单独调节对比度 0x81、睡眠 0xAE/0xAF）
                parse_preamble(b.data, b.len);
            }
            host_link_release(&b);
        } else {
            int64_t idle_ms = (esp_timer_get_time() - s_last_host_us) / 1000;
            if (idle_ms >= CONFIG_BRIDGE_HOST_TIMEOUT_MS) {
                s_st.host_online = false;
                if (!showed_waiting || s_dirty) {
                    s_dirty = false;
                    showed_waiting = true;
                    render_static_mode(BRIDGE_MODE_LIVE);
                }
            }
        }
        unlock();
    }
}

esp_err_t bridge_init(void)
{
    s_lock = xSemaphoreCreateMutex();

    // 从 NVS 读取用户保存的配置（如有）
    nvs_handle_t h;
    int theme = CONFIG_BRIDGE_DEFAULT_THEME;
    int bl = CONFIG_BRIDGE_BL_DEFAULT;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        int32_t v;
        if (nvs_get_i32(h, "theme", &v) == ESP_OK && v >= 0 && v < THEME_COUNT) theme = v;
        if (nvs_get_i32(h, "bl", &v) == ESP_OK && v >= 5 && v <= 100) bl = v;
        if (nvs_get_i32(h, "ox", &v) == ESP_OK) s_st.origin_x = v;
        if (nvs_get_i32(h, "oy", &v) == ESP_OK) s_st.origin_y = v;
        nvs_close(h);
        ESP_LOGI(TAG, "NVS loaded: theme=%d bl=%d%% origin=(%d,%d)", theme, bl, s_st.origin_x, s_st.origin_y);
    }

    canvas_set_theme(theme);
    backlight_set(bl);
    return ESP_OK;
}

void bridge_start(void)
{
    // 固定在 Core 0（与 Core 1 的 host_link 分离，避免 SPI 轮询与渲染互相抢占）
    xTaskCreatePinnedToCore(bridge_task, "bridge", 4096, NULL, 5, NULL, 0);
}

void bridge_set_mode(bridge_mode_t mode)
{
    lock();
    s_st.mode = mode;
    s_dirty = true;
    unlock();
}

void bridge_set_theme(int theme_id, bool lock_from_contrast)
{
    lock();
    canvas_set_theme(theme_id);
    if (lock_from_contrast) s_theme_locked = true;
    s_dirty = true;
    unlock();
}

void bridge_set_origin(int ox, int oy)
{
    lock();
    s_st.origin_x = ox;
    s_st.origin_y = oy;
    s_dirty = true;
    unlock();
}

void bridge_set_backlight(int percent)
{
    lock();
    backlight_set(percent);
    s_dirty = true;
    unlock();
}

void bridge_set_sleep(bool sleep)
{
    lock();
    s_st.display_sleeping = sleep;
    if (sleep) {
        backlight_set(0);
        st7701s_sleep(true);
    } else {
        st7701s_sleep(false);
        backlight_set(CONFIG_BRIDGE_BL_DEFAULT);
    }
    unlock();
}

esp_err_t bridge_save_nvs(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    lock();
    nvs_set_i32(h, "theme", canvas_get_theme());
    nvs_set_i32(h, "bl", backlight_get());
    nvs_set_i32(h, "ox", s_st.origin_x);
    nvs_set_i32(h, "oy", s_st.origin_y);
    unlock();
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void bridge_get_status(bridge_status_t *st)
{
    lock();
    *st = s_st;
    unlock();
}
