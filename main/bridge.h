#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

typedef enum {
    BRIDGE_MODE_LIVE = 0,       // 正常接收 X9D+ 主板画面（超时后自动显示待机页）
    BRIDGE_MODE_TEST_BARS,      // 16 级灰阶条 + 棋盘格（当前主题配色）
    BRIDGE_MODE_TEST_RAINBOW,   // 16 纯色彩条（逐根检查 RGB 数据线）
    BRIDGE_MODE_TEST_FONT,      // 28x32 抗锯齿中文字库 & 主题预览
    BRIDGE_MODE_TEST_DEMO,      // 模拟 X9D+ 主界面（无主板也可单板演示）
} bridge_mode_t;

typedef struct {
    uint32_t frames_ok;         // 成功渲染的宿主帧数
    uint32_t ext_packets;       // 成功解析的 X9S3 扩展包数
    uint32_t ext_bad_crc;       // 校验失败的扩展包数
    uint32_t last_render_us;    // 最近一帧渲染耗时 (µs)
    int      origin_x;
    int      origin_y;
    int      last_contrast;     // 原版 EdgeTX 发来的 0x81 对比度 (-1 = 未收到)
    bool     host_online;
    bool     display_sleeping;
    bridge_mode_t mode;
} bridge_status_t;

esp_err_t bridge_init(void);
void bridge_start(void);

// 供控制台或上层实时调整（线程安全，下一次刷新生效）
void bridge_set_mode(bridge_mode_t mode);
void bridge_set_theme(int theme_id, bool lock_from_contrast);
void bridge_set_origin(int ox, int oy);
void bridge_set_backlight(int percent);
void bridge_set_sleep(bool sleep);
esp_err_t bridge_save_nvs(void);
void bridge_get_status(bridge_status_t *st);
