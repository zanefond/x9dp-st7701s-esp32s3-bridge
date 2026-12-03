// console.c — UART0 (J3 6P 3.3V TTL) 轻量串口调试控制台
// 无主板单板点亮测试时，直接用串口工具 (115200 8N1) 输入命令即可切换画面、调亮度、换主题、查状态
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "display.h"
#include "canvas.h"
#include "font.h"
#include "backlight.h"
#include "host_link.h"
#include "bridge.h"
#include "console.h"

static void print_help(void)
{
    printf(
        "\n--- X9D+ ST7701S Bridge Console ---\n"
        "  status              显示帧率/SPI/内存/主题状态\n"
        "  test <mode>         off | bars | rainbow | font | demo\n"
        "  theme <0..4>        0:classic 1:dark 2:blue 3:amber 4:green\n"
        "  bl <0..100>         设置背光亮度百分比\n"
        "  origin <x> <y>      设置 4x 画面在 960x320 中的左上角坐标\n"
        "  sleep <0|1>         屏幕休眠/唤醒\n"
        "  save                保存 theme/bl/origin 到 NVS\n"
        "  reboot              重启 ESP32-S3\n"
        "  help                显示本帮助\n\n"
    );
}

static void print_status(void)
{
    bridge_status_t bs;
    host_link_stats_t hs;
    bridge_get_status(&bs);
    host_link_get_stats(&hs);

    printf(
        "Display : vsync_frames=%lu  sleeping=%d  font=%s\n"
        "Bridge  : mode=%d  host_online=%d  frames_ok=%lu  render=%luus\n"
        "          ext_ok=%lu  ext_bad_crc=%lu  contrast=%d\n"
        "          theme=%d(%s)  bl=%d%%  origin=(%d,%d)\n"
        "HostSPI : bursts=%lu  last_len=%lu  bad_align=%lu  edge_mis=%lu  ovf=%lu  drop=%lu  rst=%lu\n"
        "Heap    : internal_free=%u B  psram_free=%u B\n",
        (unsigned long)display_frame_count(), bs.display_sleeping,
        font_available() ? "X9FT" : "none",
        (int)bs.mode, bs.host_online, (unsigned long)bs.frames_ok, (unsigned long)bs.last_render_us,
        (unsigned long)bs.ext_packets, (unsigned long)bs.ext_bad_crc, bs.last_contrast,
        canvas_get_theme(), canvas_theme_name(canvas_get_theme()),
        backlight_get(), bs.origin_x, bs.origin_y,
        (unsigned long)hs.bursts, (unsigned long)hs.last_len, (unsigned long)hs.bad_align,
        (unsigned long)hs.edge_mismatch, (unsigned long)hs.overflow, (unsigned long)hs.dropped,
        (unsigned long)hs.host_resets,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM)
    );
}

static void handle_line(char *line)
{
    char *cmd = strtok(line, " \t\r\n");
    if (!cmd) return;

    if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) {
        print_help();
    } else if (!strcmp(cmd, "status") || !strcmp(cmd, "st")) {
        print_status();
    } else if (!strcmp(cmd, "theme")) {
        char *a = strtok(NULL, " \t\r\n");
        if (!a) { printf("usage: theme <0..%d>\n", THEME_COUNT - 1); return; }
        int id = atoi(a);
        bridge_set_theme(id, true);
        printf("theme -> %d (%s)\n", canvas_get_theme(), canvas_theme_name(canvas_get_theme()));
    } else if (!strcmp(cmd, "bl")) {
        char *a = strtok(NULL, " \t\r\n");
        if (!a) { printf("usage: bl <0..100>\n"); return; }
        bridge_set_backlight(atoi(a));
        printf("backlight -> %d%%\n", backlight_get());
    } else if (!strcmp(cmd, "test")) {
        char *a = strtok(NULL, " \t\r\n");
        if (!a || !strcmp(a, "off") || !strcmp(a, "live")) {
            bridge_set_mode(BRIDGE_MODE_LIVE);
            printf("mode -> LIVE\n");
        } else if (!strcmp(a, "bars")) {
            bridge_set_mode(BRIDGE_MODE_TEST_BARS);
            printf("mode -> TEST_BARS\n");
        } else if (!strcmp(a, "rainbow")) {
            bridge_set_mode(BRIDGE_MODE_TEST_RAINBOW);
            printf("mode -> TEST_RAINBOW\n");
        } else if (!strcmp(a, "font")) {
            bridge_set_mode(BRIDGE_MODE_TEST_FONT);
            printf("mode -> TEST_FONT\n");
        } else if (!strcmp(a, "demo")) {
            bridge_set_mode(BRIDGE_MODE_TEST_DEMO);
            printf("mode -> TEST_DEMO\n");
        } else {
            printf("unknown test mode: %s (off|bars|rainbow|font|demo)\n", a);
        }
    } else if (!strcmp(cmd, "origin")) {
        char *ax = strtok(NULL, " \t\r\n");
        char *ay = strtok(NULL, " \t\r\n");
        if (!ax || !ay) { printf("usage: origin <x> <y>\n"); return; }
        bridge_set_origin(atoi(ax), atoi(ay));
        printf("origin -> (%d, %d)\n", atoi(ax), atoi(ay));
    } else if (!strcmp(cmd, "sleep")) {
        char *a = strtok(NULL, " \t\r\n");
        bridge_set_sleep(a && atoi(a) != 0);
        printf("sleep -> %d\n", a ? atoi(a) : 0);
    } else if (!strcmp(cmd, "save")) {
        esp_err_t err = bridge_save_nvs();
        printf("NVS save: %s\n", esp_err_to_name(err));
    } else if (!strcmp(cmd, "reboot")) {
        printf("rebooting...\n");
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_restart();
    } else {
        printf("unknown cmd '%s' (type 'help')\n", cmd);
    }
}

static void console_task(void *arg)
{
    char buf[128];
    size_t pos = 0;
    printf("\nX9D+ ST7701S Bridge ready. Type 'help' for commands.\n> ");
    fflush(stdout);

    for (;;) {
        int ch = getchar();
        if (ch == EOF) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            putchar('\n');
            buf[pos] = '\0';
            handle_line(buf);
            pos = 0;
            printf("> ");
            fflush(stdout);
        } else if ((ch == '\b' || ch == 127) && pos > 0) {
            pos--;
            printf("\b \b");
            fflush(stdout);
        } else if (ch >= 0x20 && ch < 0x7F && pos < sizeof(buf) - 1) {
            buf[pos++] = (char)ch;
            putchar(ch);
            fflush(stdout);
        }
    }
}

void console_start(void)
{
    xTaskCreatePinnedToCore(console_task, "console", 3072, NULL, 2, NULL, 0);
}
