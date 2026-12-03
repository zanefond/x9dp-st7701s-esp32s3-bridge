# 字体工具与烧录说明

本目录提供 ESP32-S3 固件的中文字库分区镜像与内置 ASCII 点阵字库生成工具。

## 1. 生成中文字库 (`fonts/font.bin`)

依赖：`Python 3` + `Pillow`（已测试 Pillow 11）。

```bash
python3 tools/mkfont.py -o fonts/font.bin --preview fonts/preview.png
```

常用参数：
- `--ttf <路径>`：指定 TTF/TTC 字体，默认 `/System/Library/Fonts/STHeiti Medium.ttc`（回退 `/Library/Fonts/Arial Unicode.ttf`）。
- `--ttc-index <N>`：TTC 字体索引（默认自动优先选择简体中文 `SC` 字面）。
- `--size <WxH>`：单元格尺寸，默认 `28x32`（4-bpp 抗锯齿，单字 448 字节）。
- `--px <像素>`：指定字号，默认自动适配最大不裁切字号。
- `--charset <模式>`：字符集，支持 `gb2312-1`（默认，ASCII + GB2312 符号与一级汉字 4532 字）、`gb2312`、`ascii`、`file:<path.txt>`。
- `--extra "<字符>"`：额外追加字符（如 `--extra "¥"` 补充半角 `U+00A5`）。
- `--preview <png>`：从生成的 `.bin` 独立解码并输出 2× 预览图用于核验。

生成的 `fonts/font.bin` 大小不得超过 `font` 分区上限 `0x200000`（2 MiB）。

## 2. 生成内置 8×16 ASCII 字库 (`main/font_builtin.c`)

```bash
python3 tools/mk_builtin_font.py
```

默认从 `/System/Library/Fonts/Menlo.ttc`（回退 `/System/Library/Fonts/Monaco.ttf`）生成 0x20–0x7E 共 95 个 8×16 1-bpp 字模到 `main/font_builtin.c`，并输出 4× 预览图 `fonts/builtin_preview.png`。

## 3. 烧录字库分区

`font` 分区起始地址为 `0x200000`，大小 `0x200000`（2 MiB）。使用 `esptool.py` 单独烧录字库分区：

```bash
esptool.py --chip esp32s3 -p <PORT> write_flash 0x200000 fonts/font.bin
```
