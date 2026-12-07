// main.c — FrSky Taranis X9D+ 4.58" ST7701S (ESP32-S3FH4R2) 智能彩屏转接板固件入口
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "st7701s.h"
#include "display.h"
#include "font.h"
#include "backlight.h"
#include "host_link.h"
#include "bridge.h"
#include "console.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "X9D+ 4.58\" ST7701S Bridge starting (Plan B PCB2_1 2026-12-07, UART0)...");

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    // 1. 先关闭背光（避免面板初始化前的白屏/杂波闪屏）
    backlight_init();

    // 2. 3-wire 9-bit SPI 初始化 ST7701S
    ESP_ERROR_CHECK(st7701s_init());

    // 3. 启动 LCD_CAM RGB565 输出（内部 SRAM 4bpp 画布 + bounce buffer 实时展开）
    ESP_ERROR_CHECK(display_init());

    // 4. 映射 "font" 分区中的 28x32 抗锯齿中文字库（若未烧录则自动降级 ASCII 8x16）
    font_init();

    // 5. 加载 NVS 主题/背光/坐标并点亮背光
    ESP_ERROR_CHECK(bridge_init());

    // 6. 启动 SPI2 从机监听 X9D+ 主板 LCD 总线
    ESP_ERROR_CHECK(host_link_start());

    // 7. 启动渲染桥接任务 & UART0 调试控制台
    bridge_start();
    console_start();
}
