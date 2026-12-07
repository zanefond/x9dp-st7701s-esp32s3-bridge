// board_pins.h — ESP32-S3FH4R2 智能转接板 (Board_PlanB_NoLDO / PCB2_1) 引脚契约
// 与 live PCB2_1 镜像 J2 (1↔40) + U1 物理顺排重映射后引脚严格一致（2026-12-07 实屏核对）：
//   - TP2/TP3/R9 已删除：GPIO41 直连 MT9284 EN；GPIO39/40/42 显式 NC（GPIO42 用作内部虚拟 CS）
//   - 方案 B 无 USB：GPIO19/20 已复用为 LCD_SCK/LCD_SDA，控制台严格走 UART0 GPIO43/44（J3 6P 3.3V TTL）
//   - GPIO26..32 被合封 Flash/PSRAM 占用；GPIO45/46 Strapping 保持 NC
#pragma once

// ST7701S 3-Wire 9-bit SPI Init (J2 1↔40 镜像后物理顺排)
#define PIN_LCD_RST       21  // U1.27 -> J2.35 (LCD Pin 6  RESET)
#define PIN_LCD_SDA       20  // U1.26 -> J2.32 (LCD Pin 9  SDA)
#define PIN_LCD_SCK       19  // U1.25 -> J2.31 (LCD Pin 10 SCK)
#define PIN_LCD_CS        18  // U1.24 -> J2.30 (LCD Pin 11 CS)

// ST7701S 16-bit RGB565 Parallel (LCD_CAM) — 按 PCB2_1 J2 镜像后物理顺排真值
// J2.25 (LCD Pin 16 DB0/B0) 与 J2.13 (LCD Pin 28 DB12/R0) 在 PCB 上接 GND => 18-bit 模式 (0x3A=0x66)
#define PIN_RGB_PCLK      17  // U1.23 -> J2.29 (LCD Pin 12 PCLK)
#define PIN_RGB_DE        16  // U1.22 -> J2.28 (LCD Pin 13 DE)
#define PIN_RGB_VSYNC     15  // U1.21 -> J2.27 (LCD Pin 14 VSYNC)
#define PIN_RGB_HSYNC     48  // U1.36 -> J2.26 (LCD Pin 15 HSYNC)
#define PIN_RGB_B0        47  // U1.37 -> J2.24 (LCD Pin 17 DB1 / RGB_B1)
#define PIN_RGB_B1        33  // U1.38 -> J2.23 (LCD Pin 18 DB2 / RGB_B2)
#define PIN_RGB_B2        34  // U1.39 -> J2.22 (LCD Pin 19 DB3 / RGB_B3)
#define PIN_RGB_B3        35  // U1.40 -> J2.21 (LCD Pin 20 DB4 / RGB_B4)
#define PIN_RGB_B4        36  // U1.41 -> J2.20 (LCD Pin 21 DB5 / RGB_B5)
#define PIN_RGB_G0        37  // U1.42 -> J2.19 (LCD Pin 22 DB6 / RGB_G0)
#define PIN_RGB_G1        38  // U1.43 -> J2.18 (LCD Pin 23 DB7 / RGB_G1)
#define PIN_RGB_G2        9   // U1.14 -> J2.17 (LCD Pin 24 DB8 / RGB_G2)
#define PIN_RGB_G3        8   // U1.13 -> J2.16 (LCD Pin 25 DB9 / RGB_G3)
#define PIN_RGB_G4        7   // U1.12 -> J2.15 (LCD Pin 26 DB10 / RGB_G4)
#define PIN_RGB_G5        6   // U1.11 -> J2.14 (LCD Pin 27 DB11 / RGB_G5)
#define PIN_RGB_R0        5   // U1.10 -> J2.12 (LCD Pin 29 DB13 / RGB_R1)
#define PIN_RGB_R1        4   // U1.9  -> J2.11 (LCD Pin 30 DB14 / RGB_R2)
#define PIN_RGB_R2        3   // U1.8  -> J2.10 (LCD Pin 31 DB15 / RGB_R3)
#define PIN_RGB_R3        2   // U1.7  -> J2.9  (LCD Pin 32 DB16 / RGB_R4)
#define PIN_RGB_R4        1   // U1.6  -> J2.8  (LCD Pin 33 DB17 / RGB_R5)

// X9D+ Host LCD bus (J1, 20P 0.5mm B-type 反向 FFC 实测真值) -> ESP32-S3 SPI2 slave
#define PIN_HOST_CS       10  // J1.16 <- 主板 U1 R5  (PA15, U7 Pin 77)
#define PIN_HOST_MOSI     11  // J1.3  <- 主板 U1 R18 (PC12, U7 Pin 80)
#define PIN_HOST_CLK      12  // J1.11 <- 主板 U1 R10 (PC10, U7 Pin 78)
#define PIN_HOST_DC       13  // J1.15 <- 主板 U1 R6  (PC11, U7 Pin 79)
#define PIN_HOST_RST      14  // J1.9  <- 主板 U1 R12 (PD12, U7 Pin 59, 仅软监听)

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
