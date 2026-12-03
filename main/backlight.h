#pragma once
#include <stdint.h>
void backlight_init(void);
void backlight_set(int percent);   // 0..100，0 = 关
int  backlight_get(void);
