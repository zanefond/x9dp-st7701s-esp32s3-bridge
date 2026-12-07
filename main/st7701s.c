// st7701s.c — ST7701S 3-wire 9-bit SPI (bit-bang) 初始化
// 序列来源：思迈微 "4.58寸---8466A初始化 ST7701S_+_4.58_ V1.0.INI"（逐字移植）
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_log.h"
#include "board_pins.h"
#include "st7701s.h"

static const char *TAG = "st7701s";

// 表格编码：{cmd, nparam, params...}；cmd=0xFE 表示延时 param0*10ms；表尾 0xFD
#define DLY 0xFE
#define END 0xFD

static const uint8_t s_init_seq[] = {
    // ---- Command2 BK3 ----
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x13,
    0xEF, 1, 0x08,
    // ---- Command2 BK0 ----
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x10,
    0xC0, 2, 0x77, 0x00,              // 960 lines
    0xC1, 2, 0x09, 0x08,              // VBP=9, VFP=8 (RGB 时序必须一致)
    0xC2, 2, 0x07, 0x02,
    0xCC, 1, 0x10,
    0xB0, 16, 0x40, 0x14, 0x59, 0x10, 0x12, 0x08, 0x03, 0x09,
              0x05, 0x1E, 0x05, 0x14, 0x10, 0x68, 0x33, 0x15,   // +Gamma
    0xB1, 16, 0x40, 0x08, 0x53, 0x09, 0x11, 0x09, 0x02, 0x07,
              0x09, 0x1A, 0x04, 0x12, 0x12, 0x64, 0x29, 0x29,   // -Gamma
    // ---- Command2 BK1 ----
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x11,
    0xB0, 1, 0x6D,
    0xB1, 1, 0x1D,
    0xB2, 1, 0x87,
    0xB3, 1, 0x80,
    0xB5, 1, 0x49,
    0xB7, 1, 0x85,
    0xB8, 1, 0x20,
    0xC1, 1, 0x78,
    0xC2, 1, 0x78,
    0xD0, 1, 0x88,
    0xE0, 3, 0x00, 0x00, 0x02,
    0xE1, 11, 0x02, 0x8C, 0x00, 0x00, 0x03, 0x8C, 0x00, 0x00, 0x00, 0x33, 0x33,
    0xE2, 13, 0x33, 0x33, 0x33, 0x33, 0xC9, 0x3C, 0x00, 0x00, 0xCA, 0x3C, 0x00, 0x00, 0x00,
    0xE3, 4, 0x00, 0x00, 0x33, 0x33,
    0xE4, 2, 0x44, 0x44,
    0xE5, 16, 0x05, 0xCD, 0x82, 0x82, 0x01, 0xC9, 0x82, 0x82,
              0x07, 0xCF, 0x82, 0x82, 0x03, 0xCB, 0x82, 0x82,
    0xE6, 4, 0x00, 0x00, 0x33, 0x33,
    0xE7, 2, 0x44, 0x44,
    0xE8, 16, 0x06, 0xCE, 0x82, 0x82, 0x02, 0xCA, 0x82, 0x82,
              0x08, 0xD0, 0x82, 0x82, 0x04, 0xCC, 0x82, 0x82,
    0xEB, 7, 0x08, 0x01, 0xE4, 0xE4, 0x88, 0x00, 0x40,
    0xEC, 3, 0x00, 0x00, 0x00,
    0xED, 16, 0xFF, 0xF0, 0x07, 0x65, 0x4F, 0xFC, 0xC2, 0x2F,
              0xF2, 0x2C, 0xCF, 0xF4, 0x56, 0x70, 0x0F, 0xFF,
    0xEF, 6, 0x10, 0x0D, 0x04, 0x08, 0x3F, 0x1F,
    // ---- 退出 Command2 ----
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x00,
    0x11, 0,                          // Sleep Out
    DLY, 12,                          // 120 ms
    0x35, 1, 0x00,                    // TE on
    0x3A, 1, 0x66,                    // 18-bit RGB666（DB0/DB12 板上接地，ESP 输出 RGB565）
    0x29, 0,                          // Display On
    DLY, 2,
    END,
};

static inline void spi_delay(void) { esp_rom_delay_us(1); }

static void spi9_write(bool is_data, uint8_t v)
{
    uint16_t word = ((uint16_t)is_data << 8) | v;
    for (int i = 8; i >= 0; --i) {
        gpio_set_level(PIN_LCD_SCK, 0);
        gpio_set_level(PIN_LCD_SDA, (word >> i) & 1);
        spi_delay();
        gpio_set_level(PIN_LCD_SCK, 1);   // ST7701S 在 SCL 上升沿采样
        spi_delay();
    }
}

static void lcd_cmd(uint8_t cmd, const uint8_t *p, int n)
{
    gpio_set_level(PIN_LCD_CS, 0);
    spi_delay();
    spi9_write(false, cmd);
    for (int i = 0; i < n; ++i) spi9_write(true, p[i]);
    gpio_set_level(PIN_LCD_SCK, 0);
    spi_delay();
    gpio_set_level(PIN_LCD_CS, 1);
    spi_delay();
}

esp_err_t st7701s_init(void)
{
    // GPIO19/20 上电默认复用为 USB_D-/D+ (USB_SERIAL_JTAG)，先 reset 确保干净切回普通 GPIO
    gpio_reset_pin(PIN_LCD_RST);
    gpio_reset_pin(PIN_LCD_SDA);
    gpio_reset_pin(PIN_LCD_CS);
    gpio_reset_pin(PIN_LCD_SCK);

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << PIN_LCD_RST) | (1ULL << PIN_LCD_SDA) |
                        (1ULL << PIN_LCD_CS) | (1ULL << PIN_LCD_SCK),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    gpio_set_level(PIN_LCD_CS, 1);
    gpio_set_level(PIN_LCD_SCK, 0);
    gpio_set_level(PIN_LCD_SDA, 0);

    // 硬复位：T_RW ≥ 10 µs，复位后 ≤ 120 ms 才能发命令
    gpio_set_level(PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(PIN_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    const uint8_t *p = s_init_seq;
    int ncmd = 0;
    while (*p != END) {
        uint8_t cmd = *p++;
        uint8_t n = *p++;
        if (cmd == DLY) {
            vTaskDelay(pdMS_TO_TICKS(n * 10));
            continue;
        }
        lcd_cmd(cmd, p, n);
        p += n;
        ncmd++;
    }
    ESP_LOGI(TAG, "init sequence sent (%d commands)", ncmd);
    return ESP_OK;
}

void st7701s_sleep(bool sleep)
{
    if (sleep) {
        lcd_cmd(0x28, NULL, 0);
        lcd_cmd(0x10, NULL, 0);
    } else {
        lcd_cmd(0x11, NULL, 0);
        vTaskDelay(pdMS_TO_TICKS(120));
        lcd_cmd(0x29, NULL, 0);
    }
}
