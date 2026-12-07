# X9D+ 4.58" ST7701S 智能彩屏转接板固件 (`esp32s3_st7701_bridge`)

适用于 FrSky Taranis X9D+（老款）4.58 寸 `046AQV8855ANT`（`ST7701S`, `320×960` RGB）+ **`ESP32-S3FH4R2`**（4MB Flash + 2MB Quad PSRAM）转接板（默认适配 **方案 B `Board_PlanB_NoLDO` / `PCB2_1`**）。

## 核心架构特性

1. **零 PSRAM 带宽瓶颈（4bpp 内部 SRAM 画布 + Bounce Buffer 实时展开）**：
   - 原生 `320×960` RGB565 全帧占 600 KB，20 MHz PCLK 需要 40 MB/s 持续带宽，Quad PSRAM 容易花屏。
   - 本固件将 4bpp 画布（仅 `150 KB`）全部放在内部 SRAM，`LCD_CAM` 通过 10 行 Bounce Buffer + 256 项 32-bit LUT 在 ISR 中实时展开为 RGB565，完全不依赖 PSRAM 带宽，60 Hz 稳定无闪烁。
2. **开箱即用兼容原版 EdgeTX 固件**：
   - 自动捕获 X9D+ 主板 `SPI3`（Mode 3）发出的 `212×64` 4bpp 显存（`6784 B/帧`），通过内部虚拟 CS（`GPIO42 = NC`）+ `PCNT` 总线静默检测彻底规避原版 EdgeTX 逐字节拉 CS 导致的从机丢帧错位问题。
   - 自动将 `212×64` 整数倍 4×4 放大为 `848×256` 并旋转 90° 居中输出到 `960×320` 逻辑横屏的 `(X=56, Y=32)`。
   - 支持直接通过原版 EdgeTX 的「屏幕对比度」调节（`0x81` 命令）实时切换 5 套配色主题（经典白底 / 深色夜间 / 原厂蓝白 / 琥珀 / 绿色终端）。
3. **支持 `X9S3` 扩展协议与 28×32 抗锯齿中文字库**：
   - 预留 [main/protocol.h](main/protocol.h) 供后续 EdgeTX 主机端 `-DST7701_S3_LCD=ON` 驱动叠加 `28×32` / `14×16` 抗锯齿中文文本、控制背光与主题。
   - 字库存放在独立 `font` 分区（`0x200000`, 2 MB），由 [tools/mkfont.py](tools/mkfont.py) 生成（已预生成 [fonts/font.bin](fonts/font.bin)，含 4532 字符：ASCII + GB2312 符号 + GB2312 一级汉字）。
4. **单板独立点亮 & UART0 调试控制台**：
   - 无需连接 X9D+ 主板即可单独上电，通过 `J3` 6P **3.3V TTL**（`UART0: GPIO43 TX / GPIO44 RX`, `115200 8N1`）输入命令测试屏幕：
     - `test demo`：显示 X9D+ 模拟主界面（含 28×32 中文 + 8 通道条）
     - `test rainbow`：16 纯色彩条（逐根排查 RGB565 数据线虚焊/错位）
     - `test font`：28×32 与 14×16 抗锯齿中文字库预览
     - `theme <0..4>` / `bl <0..100>` / `origin <x> <y>` / `save` / `status`

## 硬件引脚契约（方案 B `Board_PlanB_NoLDO` / `PCB2_1` 2026-12-07 实屏核对版）

全部定义见 [main/board_pins.h](main/board_pins.h)（`J2` 40P 已按实屏 180° 折弯镜像 1↔40，`U1` 24 路 LCD/RGB 物理顺排直连）：
- **ST7701S 3-Wire 9-bit SPI**：`RST=21, SDA=20, SCK=19, CS=18`（`GPIO19/20` 已在 `sdkconfig.defaults` 关闭 USB_SERIAL_JTAG 次级控制台并显式释放为普通 GPIO）
- **ST7701S 16-bit RGB565**：`PCLK=17, DE=16, VSYNC=15, HSYNC=48`；`B[0..4]=47,33,34,35,36`、`G[0..5]=37,38,9,8,7,6`、`R[0..4]=5,4,3,2,1`（`J2.25/DB0` 与 `J2.13/DB12` 板上接地，`0x3A=0x66`）
- **X9D+ 主板 SPI2 从机 (`J1`, 20P 0.5mm B-type 反向 FFC)**：`CS=10, MOSI=11, CLK=12, DC=13, RST=14`；内部虚拟 CS 使用空置脚 `GPIO42`
- **背光 PWM**：`GPIO41`（`U1.47`）直连 `MT9284 EN`（LEDC 1 kHz PWM）
- **烧录与日志 (`J3` 6P 3.3V TTL，严禁接 5V)**：`UART0 TX=GPIO43 / RX=GPIO44`，`BOOT0=GPIO0`，`EN_RST`（板载 `R11/R12` 保持 DNP 悬空）

> 历史方案 A (`Board2` / `PCB2`) 未包含 `J1` 实测与 `J2` 1↔40 镜像修正，已冻结停用，请仅用于 `PCB2_1`。

## 编译与烧录

```bash
# 1. 加载 ESP-IDF 环境（ESP-IDF v5.3+）
source ~/esp/esp-idf/export.sh

# 2. 进入固件工程目录并编译
cd esp32s3_st7701_bridge
idf.py set-target esp32s3
idf.py build

# 3. 接 3.3V USB-TTL 到 J3，将 BOOT0 拉低后短拉 EN_RST 进入下载模式（R11/R12 为 DNP，勿焊死）
#    CMakeLists.txt 已自动关联 fonts/font.bin，一条命令同时烧录固件 + 中文字库：
idf.py -p /dev/cu.usbserial-XXXX flash monitor
```

### 常用微调项 (`idf.py menuconfig` → `X9D+ ST7701S Bridge`)
- 装机后画面上下倒置：开启 `Rotate landscape image 180 degrees`
- 画面左右镜像：开启 `Mirror image`
- 微调前壳视窗居中偏移：先用串口 `origin <x> <y>` 实测，再用 `save` 保存到 NVS
- 如需重新生成中文字库，参考 [tools/README_fonts.md](tools/README_fonts.md)
