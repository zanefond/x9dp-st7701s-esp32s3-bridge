#pragma once
#include <stdint.h>
#include <stdbool.h>

#define THEME_COUNT 5

// 所有坐标均为横屏逻辑坐标 960x320（左上角为原点）
void canvas_set_theme(int id);
int  canvas_get_theme(void);
const char *canvas_theme_name(int id);
void canvas_set_rainbow_palette(void);        // 测试：16 级 → 16 种纯色，用于检查 RGB 数据线

void canvas_clear(uint8_t level);
void canvas_fill(int x, int y, int w, int h, uint8_t level);
// 将 EdgeTX 212x64 4bpp 帧 4×4 放大后画到 (ox, oy)
void canvas_blit_x9(const uint8_t *frame, int ox, int oy);
// 画 4bpp alpha 位图（每行 stride 字节，左像素在高 4 位）
void canvas_glyph4(int x, int y, const uint8_t *bmp, int w, int h, int stride, bool invert, bool half);
// 内置 8x16 ASCII 字体，scale 倍放大，返回宽度
int  canvas_text8x16(int x, int y, const char *s, int scale, uint8_t level);
void canvas_test_pattern(void);
