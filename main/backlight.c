// backlight.c — GPIO41 直连 MT9284 EN，LEDC PWM 调光（12V 4S2P 背光，~39 mA 满亮）
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "sdkconfig.h"
#include "board_pins.h"
#include "backlight.h"

#define BL_RES   LEDC_TIMER_10_BIT
#define BL_MAX   ((1 << 10) - 1)

static int s_pct;

void backlight_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BL_RES,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = CONFIG_BRIDGE_BL_PWM_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&t));
    ledc_channel_config_t c = {
        .gpio_num = PIN_BL_EN,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&c));
    s_pct = 0;
}

void backlight_set(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    s_pct = percent;
    // 简单感知校正（平方），低亮度更细腻
    uint32_t duty = (uint32_t)(percent * percent) * BL_MAX / 10000;
    if (percent > 0 && duty == 0) duty = 1;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

int backlight_get(void) { return s_pct; }
