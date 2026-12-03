#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// 从 "font" 分区 mmap 加载 X9FT 字库（tools/mkfont.py 生成）
bool font_init(void);
bool font_available(void);
int  font_height(void);
// 绘制 UTF-8 字符串（逻辑坐标 960x320），flags 见 protocol.h X9S3_F_*；返回绘制宽度
int  font_draw_utf8(int x, int y, const char *s, size_t len, uint8_t flags);
