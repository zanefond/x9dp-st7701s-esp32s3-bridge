// host_link.c — 接收 X9D+ 主板 LCD SPI 数据流（SPI2 从机 + 内部虚拟 CS + PCNT 静默检测）
//
// 难点：原版 EdgeTX 每个命令字节都单独拉一次 CS（间隔 < 1 µs），帧数据紧跟其后。
// ESP-IDF SPI 从机每次 CS 上升沿后需要数 µs~十几 µs 在 ISR 里重装事务，直接用主机 CS
// 会必然丢掉帧头导致错位。
//
// 方案：
//   * 从机的 CS 输入不接主机 CS，而接一个空置焊盘 GPIO42（U1.48 = NC），由固件输出驱动，
//     即“虚拟 CS”。只在总线静默期（两次刷新之间，毫秒级）拉低/拉高，因此不会切在字节中间，
//     每个 burst 都从字节边界开始，比特对齐天然恢复。
//   * PCNT 同时计数 SCK 上升沿（= 位数），用于 1 ms 粒度的“总线静默”检测与错位校验。
//   * 一个 burst = 一次刷新（命令 + 6784 字节帧 [+ 扩展包]），交给 bridge.c 解析。
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/spi_slave.h"
#include "driver/gpio.h"
#include "driver/pulse_cnt.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_check.h"
#include "sdkconfig.h"
#include "board_pins.h"
#include "host_link.h"

static const char *TAG = "host";

#define RX_BUF_SIZE   12288          // 4 命令 + 6784 帧 + 扩展包(≤4 KB) 余量
#define NUM_BUFS      3
#define HOST_SPI      SPI2_HOST

static QueueHandle_t s_free_q, s_full_q;
static pcnt_unit_handle_t s_pcnt;
static host_link_stats_t s_stats;
static volatile bool s_rst_low;

static int sck_edges(void)
{
    int v = 0;
    pcnt_unit_get_count(s_pcnt, &v);
    return v;
}

static inline void vcs(int level) { gpio_set_level(PIN_VCS, level); }

static void poll_host_rst(void)
{
    bool low = gpio_get_level(PIN_HOST_RST) == 0;
    if (low && !s_rst_low) s_stats.host_resets++;
    s_rst_low = low;
}

// 等待总线连续静默 CONFIG_BRIDGE_QUIET_MS
static void wait_bus_quiet(void)
{
    int quiet = 0, last = sck_edges();
    while (quiet < CONFIG_BRIDGE_QUIET_MS) {
        vTaskDelay(1);
        int c = sck_edges();
        if (c == last) quiet++;
        else { quiet = 0; last = c; }
    }
}

static void host_task(void *arg)
{
    spi_slave_transaction_t trans;
    int ref = sck_edges();

    for (;;) {
        uint8_t *buf;
        xQueueReceive(s_free_q, &buf, portMAX_DELAY);

        memset(&trans, 0, sizeof(trans));
        trans.length = RX_BUF_SIZE * 8;
        trans.rx_buffer = buf;
        ESP_ERROR_CHECK(spi_slave_queue_trans(HOST_SPI, &trans, portMAX_DELAY));

        // 只在静默期拉低虚拟 CS；若装填期间主机已开始新一轮发送，则放弃这一轮
        if (sck_edges() != ref) wait_bus_quiet();
        pcnt_unit_clear_count(s_pcnt);
        vcs(0);

        int last = 0, quiet = 0;
        bool active = false;
        for (;;) {
            vTaskDelay(1);
            poll_host_rst();
            int c = sck_edges();
            if (c != last) { last = c; active = true; quiet = 0; }
            else if (active && ++quiet >= CONFIG_BRIDGE_QUIET_MS) break;
            if (c >= RX_BUF_SIZE * 8) break;    // 已满
        }
        vcs(1);                                  // 结束事务（静默期，不会切到字节中间）

        spi_slave_transaction_t *rt = NULL;
        if (spi_slave_get_trans_result(HOST_SPI, &rt, pdMS_TO_TICKS(100)) != ESP_OK) {
            ESP_LOGE(TAG, "slave result timeout");
            xQueueSend(s_free_q, &buf, 0);
            continue;
        }
        ref = sck_edges();
        size_t bits = rt->trans_len;
        s_stats.bursts++;
        s_stats.last_len = bits / 8;

        bool ok = true;
        if (bits % 8) { s_stats.bad_align++; ok = false; }
        if (bits >= RX_BUF_SIZE * 8) { s_stats.overflow++; ok = false; }
        if ((int)bits != last) {
            s_stats.edge_mismatch++;
#if CONFIG_BRIDGE_STRICT_EDGE_CHECK
            ok = false;
#endif
        }
        if (!ok || bits == 0) {
            xQueueSend(s_free_q, &buf, 0);
            continue;
        }

        host_burst_t b = { .data = buf, .len = bits / 8 };
        if (xQueueSend(s_full_q, &b, 0) != pdTRUE) {
            // 渲染端积压：丢弃最旧的一个，放入最新的
            host_burst_t old;
            if (xQueueReceive(s_full_q, &old, 0) == pdTRUE) {
                xQueueSend(s_free_q, &old.data, 0);
                s_stats.dropped++;
            }
            xQueueSend(s_full_q, &b, 0);
        }
    }
}

esp_err_t host_link_start(void)
{
    // 监视引脚：主机真实 CS / A0 / RST（仅输入）
    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_HOST_CS) | (1ULL << PIN_HOST_DC) | (1ULL << PIN_HOST_RST),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&in));

    // PCNT：计数 SCK 上升沿。必须在 SPI 初始化之前配置（gpio_config 会把焊盘切回 GPIO 功能，
    // 随后 spi_slave_initialize 再切到 IOMUX 直连 FSPICLK，PCNT 仍可经 GPIO 矩阵读到焊盘电平）
    pcnt_unit_config_t ucfg = {
        .low_limit = -32767,
        .high_limit = 32767,
        .flags.accum_count = 1,
    };
    ESP_RETURN_ON_ERROR(pcnt_new_unit(&ucfg, &s_pcnt), TAG, "pcnt unit");
    pcnt_chan_config_t ccfg = {
        .edge_gpio_num = PIN_HOST_CLK,
        .level_gpio_num = -1,
    };
    pcnt_channel_handle_t ch;
    ESP_RETURN_ON_ERROR(pcnt_new_channel(s_pcnt, &ccfg, &ch), TAG, "pcnt chan");
    pcnt_channel_set_edge_action(ch, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_HOLD);
    pcnt_unit_add_watch_point(s_pcnt, 32767);
    pcnt_unit_add_watch_point(s_pcnt, -32767);
    ESP_RETURN_ON_ERROR(pcnt_unit_enable(s_pcnt), TAG, "pcnt en");
    pcnt_unit_clear_count(s_pcnt);
    ESP_RETURN_ON_ERROR(pcnt_unit_start(s_pcnt), TAG, "pcnt start");

    spi_bus_config_t bus = {
        .mosi_io_num = PIN_HOST_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_HOST_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = RX_BUF_SIZE,
    };
    spi_slave_interface_config_t slv = {
        .spics_io_num = PIN_VCS,
        .flags = 0,
        .queue_size = 2,
        .mode = CONFIG_BRIDGE_HOST_SPI_MODE,
    };
    ESP_RETURN_ON_ERROR(spi_slave_initialize(HOST_SPI, &bus, &slv, SPI_DMA_CH_AUTO), TAG, "spi slave");

    // 虚拟 CS：输入+输出模式，焊盘电平即我们的输出，SPI 从机经 GPIO 矩阵读取
    gpio_set_level(PIN_VCS, 1);
    gpio_set_direction(PIN_VCS, GPIO_MODE_INPUT_OUTPUT);

    s_free_q = xQueueCreate(NUM_BUFS, sizeof(uint8_t *));
    s_full_q = xQueueCreate(NUM_BUFS, sizeof(host_burst_t));
    for (int i = 0; i < NUM_BUFS; ++i) {
        uint8_t *b = heap_caps_aligned_alloc(4, RX_BUF_SIZE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        ESP_RETURN_ON_FALSE(b, ESP_ERR_NO_MEM, TAG, "rx buf");
        xQueueSend(s_free_q, &b, 0);
    }

    xTaskCreatePinnedToCore(host_task, "host_link", 4096, NULL, configMAX_PRIORITIES - 2, NULL, 1);
    ESP_LOGI(TAG, "SPI2 slave mode %d on CLK=%d MOSI=%d, vCS=GPIO%d, quiet=%d ms",
             CONFIG_BRIDGE_HOST_SPI_MODE, PIN_HOST_CLK, PIN_HOST_MOSI, PIN_VCS, CONFIG_BRIDGE_QUIET_MS);
    return ESP_OK;
}

bool host_link_receive(host_burst_t *out, uint32_t timeout_ms)
{
    return xQueueReceive(s_full_q, out, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void host_link_release(host_burst_t *b)
{
    if (b && b->data) xQueueSend(s_free_q, &b->data, 0);
    b->data = NULL;
}

void host_link_get_stats(host_link_stats_t *s) { *s = s_stats; }
bool host_link_rst_asserted(void) { return s_rst_low; }
