// display.c — ESP32-S3 LCD_CAM RGB 输出（无帧缓冲 + bounce buffer 实时展开 4bpp 画布）
//
// 为什么不用 PSRAM 帧缓冲：320x960x2B = 600 KB，20 MHz PCLK 需要 40 MB/s 持续带宽，
// Quad PSRAM 吃不消（会花屏/抖动）。这里画布只有 4bpp（150 KB，放内部 SRAM），
// 由 bounce 回调每次把 10 行 4bpp 通过 256 项 LUT 展开为 RGB565，PSRAM 完全不参与。
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_check.h"
#include "sdkconfig.h"
#include "display.h"

static const char *TAG = "display";

#define CHUNK_LINES   120                       // 画布分块（避免单块 150 KB 连续内存）
#define NUM_CHUNKS    (PANEL_V_RES / CHUNK_LINES)
#define BOUNCE_LINES  CONFIG_BRIDGE_BOUNCE_LINES

_Static_assert(PANEL_V_RES % CHUNK_LINES == 0, "chunk");
_Static_assert(CHUNK_LINES % BOUNCE_LINES == 0, "BOUNCE_LINES must divide 120");

static uint8_t *s_chunks[NUM_CHUNKS];
static DRAM_ATTR uint32_t s_lut[256];           // 1 字节(2 像素) -> 2×RGB565
static SemaphoreHandle_t s_vsync_sem;
static volatile uint32_t s_frames;
static esp_lcd_panel_handle_t s_panel;

uint8_t *display_line(int line)
{
    return s_chunks[line / CHUNK_LINES] + (line % CHUNK_LINES) * CANVAS_STRIDE;
}

void display_set_palette(const uint16_t pal[16])
{
    for (int b = 0; b < 256; ++b) {
        s_lut[b] = (uint32_t)pal[b & 0x0F] | ((uint32_t)pal[b >> 4] << 16);
    }
}

static IRAM_ATTR bool on_bounce_empty(esp_lcd_panel_handle_t panel, void *bounce_buf,
                                      int pos_px, int len_bytes, void *user_ctx)
{
    int line = pos_px / PANEL_H_RES;
    int n = (len_bytes / 2 / PANEL_H_RES) * CANVAS_STRIDE;   // 源字节数
    const uint8_t *src = s_chunks[line / CHUNK_LINES] + (line % CHUNK_LINES) * CANVAS_STRIDE;
    uint32_t *dst = (uint32_t *)bounce_buf;
    const uint32_t *lut = s_lut;
    for (int i = 0; i < n; i += 4) {
        uint32_t w = *(const uint32_t *)(src + i);
        dst[0] = lut[w & 0xFF];
        dst[1] = lut[(w >> 8) & 0xFF];
        dst[2] = lut[(w >> 16) & 0xFF];
        dst[3] = lut[w >> 24];
        dst += 4;
    }
    return false;
}

static IRAM_ATTR bool on_vsync(esp_lcd_panel_handle_t panel,
                               const esp_lcd_rgb_panel_event_data_t *edata, void *user_ctx)
{
    BaseType_t woken = pdFALSE;
    s_frames++;
    xSemaphoreGiveFromISR(s_vsync_sem, &woken);
    return woken == pdTRUE;
}

bool display_wait_vsync(uint32_t timeout_ms)
{
    xSemaphoreTake(s_vsync_sem, 0);   // 丢弃陈旧信号
    return xSemaphoreTake(s_vsync_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

uint32_t display_frame_count(void) { return s_frames; }

esp_err_t display_init(void)
{
    for (int i = 0; i < NUM_CHUNKS; ++i) {
        s_chunks[i] = heap_caps_calloc(1, CHUNK_LINES * CANVAS_STRIDE,
                                       MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_32BIT);
        ESP_RETURN_ON_FALSE(s_chunks[i], ESP_ERR_NO_MEM, TAG, "canvas alloc failed");
    }
    s_vsync_sem = xSemaphoreCreateBinary();

    esp_lcd_rgb_panel_config_t cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = CONFIG_BRIDGE_PCLK_HZ,
            .h_res = PANEL_H_RES,
            .v_res = PANEL_V_RES,
            .hsync_pulse_width = CONFIG_BRIDGE_HSYNC_PW,
            .hsync_back_porch = CONFIG_BRIDGE_HBP,
            .hsync_front_porch = CONFIG_BRIDGE_HFP,
            .vsync_pulse_width = CONFIG_BRIDGE_VSYNC_PW,
            .vsync_back_porch = CONFIG_BRIDGE_VBP,
            .vsync_front_porch = CONFIG_BRIDGE_VFP,
            .flags = {
                .hsync_idle_low = 0,        // HSYNC 低有效
                .vsync_idle_low = 0,        // VSYNC 低有效
                .de_idle_high = 0,          // DE 高有效
#if CONFIG_BRIDGE_PCLK_ACTIVE_NEG
                .pclk_active_neg = 1,
#else
                .pclk_active_neg = 0,
#endif
                .pclk_idle_high = 0,
            },
        },
        .data_width = 16,
        .bits_per_pixel = 16,
        .num_fbs = 0,
        .bounce_buffer_size_px = PANEL_H_RES * BOUNCE_LINES,
        .hsync_gpio_num = PIN_RGB_HSYNC,
        .vsync_gpio_num = PIN_RGB_VSYNC,
        .de_gpio_num = PIN_RGB_DE,
        .pclk_gpio_num = PIN_RGB_PCLK,
        .disp_gpio_num = -1,
        .data_gpio_nums = {
            PIN_RGB_B0, PIN_RGB_B1, PIN_RGB_B2, PIN_RGB_B3, PIN_RGB_B4,
            PIN_RGB_G0, PIN_RGB_G1, PIN_RGB_G2, PIN_RGB_G3, PIN_RGB_G4, PIN_RGB_G5,
            PIN_RGB_R0, PIN_RGB_R1, PIN_RGB_R2, PIN_RGB_R3, PIN_RGB_R4,
        },
        .flags = {
            .no_fb = 1,
        },
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_rgb_panel(&cfg, &s_panel), TAG, "new rgb panel");

    esp_lcd_rgb_panel_event_callbacks_t cbs = {
        .on_vsync = on_vsync,
        .on_bounce_empty = on_bounce_empty,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_rgb_panel_register_event_callbacks(s_panel, &cbs, NULL), TAG, "cbs");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "init");

    ESP_LOGI(TAG, "RGB %dx%d @ %d Hz PCLK, bounce %d lines, canvas %d KB internal",
             PANEL_H_RES, PANEL_V_RES, CONFIG_BRIDGE_PCLK_HZ, BOUNCE_LINES,
             NUM_CHUNKS * CHUNK_LINES * CANVAS_STRIDE / 1024);
    return ESP_OK;
}
