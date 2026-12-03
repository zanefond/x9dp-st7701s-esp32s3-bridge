// canvas.c — 4bpp 画布绘制（逻辑横屏 960x320 → 面板原生竖屏 320x960）
#include <string.h>
#include "sdkconfig.h"
#include "board_pins.h"
#include "display.h"
#include "canvas.h"
#include "protocol.h"

extern const uint8_t g_font8x16[95][16];

typedef struct { const char *name; uint32_t bg, fg; } theme_t;

static const theme_t s_themes[THEME_COUNT] = {
    { "classic", 0xE6EAE4, 0x101418 },   // 0 经典：仿原厂单色屏白底黑字
    { "dark",    0x000000, 0xF2F4F8 },   // 1 深色夜间：黑底白字（IPS 常黑，最省电）
    { "blue",    0x2F86FF, 0x050A24 },   // 2 原厂蓝白背光风格
    { "amber",   0x000000, 0xFFB020 },   // 3 琥珀
    { "green",   0x000A00, 0x40FF70 },   // 4 绿色终端
};

static int s_theme = 0;
static uint8_t s_blend[16][16];   // s_blend[old][alpha] = old 向 15 混合
static bool s_blend_ready;

static inline uint16_t rgb565(uint32_t c)
{
    return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F);
}

static void build_blend(void)
{
    for (int o = 0; o < 16; ++o)
        for (int a = 0; a < 16; ++a)
            s_blend[o][a] = (uint8_t)(o + ((15 - o) * a + 7) / 15);
    s_blend_ready = true;
}

void canvas_set_theme(int id)
{
    if (id < 0 || id >= THEME_COUNT) id = 0;
    s_theme = id;
    const theme_t *t = &s_themes[id];
    uint16_t pal[16];
    for (int i = 0; i < 16; ++i) {
        uint32_t c = 0;
        for (int sh = 0; sh <= 16; sh += 8) {
            int b = (t->bg >> sh) & 0xFF, f = (t->fg >> sh) & 0xFF;
            c |= (uint32_t)((b * (15 - i) + f * i + 7) / 15) << sh;
        }
        pal[i] = rgb565(c);
    }
    display_set_palette(pal);
}

int canvas_get_theme(void) { return s_theme; }
const char *canvas_theme_name(int id) { return (id >= 0 && id < THEME_COUNT) ? s_themes[id].name : "?"; }

void canvas_set_rainbow_palette(void)
{
    static const uint32_t c[16] = {
        0x000000, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0x00FFFF, 0xFF00FF, 0xFFFFFF,
        0x800000, 0x008000, 0x000080, 0x808080, 0x080808, 0x101010, 0x404040, 0xC0C0C0,
    };
    uint16_t pal[16];
    for (int i = 0; i < 16; ++i) pal[i] = rgb565(c[i]);
    display_set_palette(pal);
}

// ---- 坐标映射 ----
static inline int map_line(int x)
{
#if CONFIG_BRIDGE_ROTATE_180
    int l = (LOGICAL_W - 1) - x;
#else
    int l = x;
#endif
#if CONFIG_BRIDGE_MIRROR
    l = (PANEL_V_RES - 1) - l;
#endif
    return l;
}

static inline int map_col(int y)
{
#if CONFIG_BRIDGE_ROTATE_180
    return y;
#else
    return (PANEL_H_RES - 1) - y;
#endif
}

static inline void put_px(int x, int y, uint8_t v)
{
    if ((unsigned)x >= LOGICAL_W || (unsigned)y >= LOGICAL_H) return;
    int col = map_col(y);
    uint8_t *p = display_line(map_line(x)) + (col >> 1);
    if (col & 1) *p = (*p & 0x0F) | (uint8_t)(v << 4);
    else         *p = (*p & 0xF0) | v;
}

static inline uint8_t get_px(int x, int y)
{
    int col = map_col(y);
    uint8_t b = display_line(map_line(x))[col >> 1];
    return (col & 1) ? (b >> 4) : (b & 0x0F);
}

void canvas_clear(uint8_t level)
{
    uint8_t v = (level & 0x0F) * 0x11;
    for (int l = 0; l < PANEL_V_RES; ++l) memset(display_line(l), v, CANVAS_STRIDE);
}

void canvas_fill(int x, int y, int w, int h, uint8_t level)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > LOGICAL_W ? LOGICAL_W : x + w;
    int y1 = y + h > LOGICAL_H ? LOGICAL_H : y + h;
    for (int xx = x0; xx < x1; ++xx)
        for (int yy = y0; yy < y1; ++yy) put_px(xx, yy, level & 0x0F);
}

void canvas_blit_x9(const uint8_t *frame, int ox, int oy)
{
    const int dw = X9_LCD_W * 4, dh = X9_LCD_H * 4;     // 848 x 256
    if (ox < 0) ox = 0;
    if (ox > LOGICAL_W - dw) ox = LOGICAL_W - dw;
    if (oy < 0) oy = 0;
    if (oy > LOGICAL_H - dh) oy = LOGICAL_H - dh;
    oy &= ~1;                                          // 保证列起点字节对齐

#if CONFIG_BRIDGE_ROTATE_180
    const int col0 = oy;                               // col = y
    const bool rev = false;
#else
    const int col0 = (PANEL_H_RES - 1) - (oy + dh - 1); // col = 319 - y
    const bool rev = true;
#endif
    uint8_t col_bytes[X9_LCD_H * 2];                   // 256 像素 = 128 字节
    uint8_t vv[X9_LCD_H];

    for (int sx = 0; sx < X9_LCD_W; ++sx) {
        for (int sy2 = 0; sy2 < X9_LCD_H / 2; ++sy2) {
            uint8_t b = frame[sy2 * X9_LCD_W + sx];
            vv[sy2 * 2]     = (b & 0x0F) * 0x11;        // 偶数行 = 低 4 位
            vv[sy2 * 2 + 1] = (b >> 4) * 0x11;          // 奇数行 = 高 4 位
        }
        // 每个源像素在列方向占 4 个像素 = 2 字节
        for (int j = 0; j < X9_LCD_H * 2; ++j) {
            int sy = j >> 1;
            col_bytes[j] = vv[rev ? (X9_LCD_H - 1 - sy) : sy];
        }
        for (int k = 0; k < 4; ++k) {
            uint8_t *dst = display_line(map_line(ox + sx * 4 + k)) + (col0 >> 1);
            memcpy(dst, col_bytes, sizeof(col_bytes));
        }
    }
}

void canvas_glyph4(int x, int y, const uint8_t *bmp, int w, int h, int stride, bool invert, bool half)
{
    if (!s_blend_ready) build_blend();
    int step = half ? 2 : 1;
    for (int gy = 0; gy + step <= h; gy += step) {
        int py = y + gy / step;
        if ((unsigned)py >= LOGICAL_H) continue;
        for (int gx = 0; gx + step <= w; gx += step) {
            int px = x + gx / step;
            if ((unsigned)px >= LOGICAL_W) continue;
            int a;
            if (!half) {
                uint8_t b = bmp[gy * stride + (gx >> 1)];
                a = (gx & 1) ? (b & 0x0F) : (b >> 4);
            } else {
                a = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) {
                        uint8_t b = bmp[(gy + dy) * stride + ((gx + dx) >> 1)];
                        a += ((gx + dx) & 1) ? (b & 0x0F) : (b >> 4);
                    }
                a = (a + 2) >> 2;
            }
            if (!a) continue;
            uint8_t o = get_px(px, py);
            uint8_t n = invert ? (uint8_t)(15 - s_blend[15 - o][a]) : s_blend[o][a];
            put_px(px, py, n);
        }
    }
}

int canvas_text8x16(int x, int y, const char *s, int scale, uint8_t level)
{
    int x0 = x;
    for (; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c > 0x7E) c = '?';
        const uint8_t *g = g_font8x16[c - 0x20];
        for (int r = 0; r < 16; ++r) {
            uint8_t bits = g[r];
            if (!bits) continue;
            for (int b = 0; b < 8; ++b) {
                if (bits & (0x80 >> b)) canvas_fill(x + b * scale, y + r * scale, scale, scale, level);
            }
        }
        x += 8 * scale;
    }
    return x - x0;
}

void canvas_test_pattern(void)
{
    // 16 条竖带（每条 60 px）+ 下方棋盘格；配合 rainbow 调色板可逐根检查 RGB 数据线
    for (int i = 0; i < 16; ++i) canvas_fill(i * 60, 0, 60, 200, (uint8_t)i);
    for (int x = 0; x < LOGICAL_W; x += 20)
        for (int y = 200; y < LOGICAL_H; y += 20)
            canvas_fill(x, y, 20, 20, (((x + y) / 20) & 1) ? 15 : 0);
    // 四角定位标记（检查方向/裁切）
    canvas_fill(0, 0, 8, 8, 7);
    canvas_fill(LOGICAL_W - 8, 0, 8, 8, 1);
    canvas_fill(0, LOGICAL_H - 8, 8, 8, 2);
    canvas_fill(LOGICAL_W - 8, LOGICAL_H - 8, 8, 8, 3);
}
