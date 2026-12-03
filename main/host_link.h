#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    uint8_t *data;
    size_t   len;      // 字节数
} host_burst_t;

typedef struct {
    uint32_t bursts;          // 收到的 burst 数
    uint32_t bad_align;       // 位数不是 8 的倍数（起点错位）被丢弃
    uint32_t edge_mismatch;   // SPI 位数 != PCNT 时钟沿数
    uint32_t overflow;        // 超过接收缓冲
    uint32_t dropped;         // 渲染来不及而丢弃
    uint32_t last_len;
    uint32_t host_resets;     // 检测到 LCD_RST(PD12) 拉低次数
} host_link_stats_t;

esp_err_t host_link_start(void);
// 取一个完整 burst（阻塞 timeout_ms），用完必须 host_link_release()
bool host_link_receive(host_burst_t *out, uint32_t timeout_ms);
void host_link_release(host_burst_t *b);
void host_link_get_stats(host_link_stats_t *s);
bool host_link_rst_asserted(void);
