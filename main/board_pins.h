// board_pins.h — ESP32-S3FH4R2 智能转接板 (Board_PlanB_NoLDO / PCB2_1) 引脚契约
// 与 HANDOFF.md §3.4 及 TASK_PLANB_L3GND_ROUTING.md 严格一致：
//   - TP2/TP3/R9 已删除：GPIO41 直连 MT9284 EN；GPIO42 显式 NC（本固件用作内部虚拟 CS）
//   - GPIO19/20 = NC（无 USB），控制台 = UART0 GPIO43/44（J3 6P 3.3V TTL）
//   - GPIO26..32 被合封 Flash/PSRAM 占用；GPIO45/46 Strapping 保持 NC
#pragma once

// ST7701S 3-Wire 9-bit SPI Init
#define PIN_LCD_RST       1
#define PIN_LCD_SDA       2
#define PIN_LCD_CS        3
#define PIN_LCD_SCK       4

// ST7701S 16-bit RGB565 Parallel (LCD_CAM)
// J2.16 (DB0/B0) 与 J2.28 (DB12/R0) 在 PCB 上接 GND => 面板工作在 18-bit 模式 (0x3A=0x66)
#define PIN_RGB_PCLK      5
#define PIN_RGB_DE        6
#define PIN_RGB_VSYNC     7
#define PIN_RGB_HSYNC     8
#define PIN_RGB_B0        9   // -> J2.17 (DB1)
#define PIN_RGB_B1        15  // -> J2.18 (DB2)
#define PIN_RGB_B2        16  // -> J2.19 (DB3)
#define PIN_RGB_B3        17  // -> J2.20 (DB4)
#define PIN_RGB_B4        18  // -> J2.21 (DB5)
#define PIN_RGB_G0        21  // -> J2.22 (DB6)
#define PIN_RGB_G1        48  // -> J2.23 (DB7)
#define PIN_RGB_G2        47  // -> J2.24 (DB8)
#define PIN_RGB_G3        33  // -> J2.25 (DB9)
#define PIN_RGB_G4        34  // -> J2.26 (DB10)
#define PIN_RGB_G5        35  // -> J2.27 (DB11)
#define PIN_RGB_R0        36  // -> J2.29 (DB13)
#define PIN_RGB_R1        37  // -> J2.30 (DB14)
#define PIN_RGB_R2        38  // -> J2.31 (DB15)
#define PIN_RGB_R3        39  // -> J2.32 (DB16)
#define PIN_RGB_R4        40  // -> J2.33 (DB17)

// X9D+ Host LCD bus (J1) -> ESP32-S3 SPI2 slave (IOMUX native pins for CLK/MOSI)
#define PIN_HOST_CS       10  // J1.20 (PA15)  —— 仅监视；EdgeTX 每个命令字节都拉一次 CS，故不直接用作从机 CS
#define PIN_HOST_MOSI     11  // J1.16 (PC12)
#define PIN_HOST_CLK      12  // J1.15 (PC10)
#define PIN_HOST_DC       13  // J1.18 (PC11)  —— A0：0=命令 1=数据
#define PIN_HOST_RST      14  // J1.19 (PD12, 仅软监听，不硬复位 S3)

// Backlight
#define PIN_BL_EN         41  // 直连 MT9284 EN（LEDC PWM 调光）

// Internal virtual chip-select for the SPI slave (unconnected pad, driven by firmware)
#define PIN_VCS           CONFIG_BRIDGE_VCS_GPIO

// Console (方案 B): UART0 = GPIO43 (TX), GPIO44 (RX), BOOT0 = GPIO0, EN_RST (J3)

// Panel geometry
#define PANEL_H_RES       320   // 原生竖屏宽（每行像素）
#define PANEL_V_RES       960   // 原生竖屏行数
#define LOGICAL_W         960   // 横屏逻辑坐标
#define LOGICAL_H         320
