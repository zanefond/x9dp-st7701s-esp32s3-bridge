#pragma once
#include "esp_err.h"

// 硬复位 + 通过 3 线 9-bit SPI 下发 046AQV8855ANT 厂家初始化序列（RGB DE 模式，18-bit）
esp_err_t st7701s_init(void);
// 0x28/0x10 (display off + sleep in) 或 0x11/0x29
void st7701s_sleep(bool sleep);
