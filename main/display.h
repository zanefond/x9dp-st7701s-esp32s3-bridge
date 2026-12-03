#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "board_pins.h"

// 4bpp 画布：面板原生方向，960 行 × 320 像素，每行 160 字节；偶数列在低 4 位。
#define CANVAS_STRIDE     (PANEL_H_RES / 2)

esp_err_t display_init(void);

// 返回面板第 line 行（0..959）的 4bpp 数据指针
uint8_t *display_line(int line);

// 16 级调色板（RGB565），索引 0 = 背景，15 = 前景
void display_set_palette(const uint16_t pal[16]);

// 等待下一次 VSYNC（帧结束）；在 VSYNC 后立即写画布可避免撕裂
bool display_wait_vsync(uint32_t timeout_ms);

// 统计：已输出帧数
uint32_t display_frame_count(void);
