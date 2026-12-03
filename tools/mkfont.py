#!/usr/bin/env python3
"""Generate ESP32-S3 X9FT 4-bpp anti-aliased CJK/ASCII bitmap font binary."""

from __future__ import annotations

import argparse
import math
import os
import struct
import sys
from PIL import Image, ImageDraw, ImageFont

DEFAULT_TTF = "/System/Library/Fonts/STHeiti Medium.ttc"
FALLBACK_TTF = "/Library/Fonts/Arial Unicode.ttf"
PARTITION_LIMIT = 0x200000  # 2 MiB
MAGIC = b"X9FT"
VERSION = 1
BPP = 4


def resolve_font_path(ttf_arg: str | None) -> str:
    if ttf_arg:
        if not os.path.isfile(ttf_arg):
            raise FileNotFoundError(f"Font file not found: {ttf_arg}")
        return ttf_arg
    if os.path.isfile(DEFAULT_TTF):
        return DEFAULT_TTF
    if os.path.isfile(FALLBACK_TTF):
        return FALLBACK_TTF
    raise FileNotFoundError(
        f"Neither default font ({DEFAULT_TTF}) nor fallback ({FALLBACK_TTF}) exists"
    )


def resolve_ttc_index(font_path: str, ttc_index: int | None) -> int:
    if ttc_index is not None:
        return ttc_index
    if font_path.lower().endswith(".ttc"):
        # Prefer Simplified Chinese face (e.g. Heiti SC in STHeiti Medium.ttc) if present.
        for idx in range(8):
            try:
                f = ImageFont.truetype(font_path, 16, index=idx)
                name = " ".join(f.getname())
                if "SC" in name or "Simplified" in name:
                    return idx
            except OSError:
                break
    return 0


def parse_size(size_str: str) -> tuple[int, int]:
    parts = size_str.lower().split("x")
    if len(parts) != 2:
        raise ValueError(f"Invalid --size '{size_str}', expected WxH (e.g. 28x32)")
    w, h = int(parts[0]), int(parts[1])
    if w <= 0 or h <= 0 or w > 255 or h > 255:
        raise ValueError(f"Cell size {w}x{h} out of u8 range (1..255)")
    return w, h


def build_charset(spec: str, extra: str) -> list[int]:
    chars: set[str] = set()

    def add_ascii() -> None:
        for cp in range(0x20, 0x7F):
            chars.add(chr(cp))

    def add_gb2312_rows(row_ranges: list[range]) -> None:
        for r in row_ranges:
            for b1 in r:
                for b2 in range(0xA1, 0xFF):
                    try:
                        chars.add(bytes([b1, b2]).decode("gb2312"))
                    except UnicodeDecodeError:
                        pass

    if spec == "gb2312-1":
        add_ascii()
        add_gb2312_rows([range(0xA1, 0xAA), range(0xB0, 0xD8)])
    elif spec == "gb2312":
        add_ascii()
        add_gb2312_rows([range(0xA1, 0xF8)])
    elif spec == "ascii":
        add_ascii()
    elif spec.startswith("file:"):
        path = spec[len("file:"):]
        with open(path, "r", encoding="utf-8") as fh:
            text = fh.read()
        for ch in text:
            if ch not in ("\r", "\n", "\ufeff"):
                chars.add(ch)
    else:
        raise ValueError(
            f"Unknown --charset '{spec}' (expected gb2312-1|gb2312|ascii|file:<path.txt>)"
        )

    for ch in extra:
        if ch not in ("\r", "\n"):
            chars.add(ch)

    return sorted(ord(ch) for ch in chars)


def measure_ink_bbox(
    font: ImageFont.FreeTypeFont, ch: str, cell_w: int, cell_h: int
) -> tuple[int, int, int, int] | None:
    """Return (left, top, right, bottom) ink bounds relative to (0, baseline)."""
    cw, ch_h = max(64, cell_w * 3), max(64, cell_h * 3)
    ox, oy = cw // 3, ch_h // 2
    im = Image.new("L", (cw, ch_h), 0)
    ImageDraw.Draw(im).text((ox, oy), ch, font=font, fill=255, anchor="ls")
    bb = im.getbbox()
    if bb is None:
        return None
    return (bb[0] - ox, bb[1] - oy, bb[2] - ox, bb[3] - oy)


def compute_baseline_and_check(
    font: ImageFont.FreeTypeFont, cell_w: int, cell_h: int
) -> tuple[bool, int]:
    """Compute baseline so CJK is vertically centered; verify reference glyphs fit."""
    cjk_refs = ["国", "永"]
    latin_refs = ["Ä", "g", "y"]

    cjk_tops: list[int] = []
    cjk_bots: list[int] = []
    cjk_widths: list[int] = []
    for ch in cjk_refs:
        bb = measure_ink_bbox(font, ch, cell_w, cell_h)
        if bb is not None:
            cjk_tops.append(bb[1])
            cjk_bots.append(bb[3])
            cjk_widths.append(bb[2] - bb[0])
            if font.getlength(ch) > cell_w + 0.01:
                return False, 0

    all_tops = list(cjk_tops)
    all_bots = list(cjk_bots)
    for ch in latin_refs:
        bb = measure_ink_bbox(font, ch, cell_w, cell_h)
        if bb is not None:
            all_tops.append(bb[1])
            all_bots.append(bb[3])
            if bb[2] - bb[0] > cell_w:
                return False, 0

    if cjk_tops and cjk_bots:
        cjk_center = (min(cjk_tops) + max(cjk_bots)) / 2.0
    else:
        ascent, descent = font.getmetrics()
        cjk_center = (-ascent + descent) / 2.0

    baseline = round(cell_h / 2.0 - cjk_center)

    if not all_tops or not all_bots:
        return True, max(0, min(cell_h - 1, baseline))

    min_top = min(all_tops)
    max_bot = max(all_bots)
    if max_bot - min_top > cell_h or (cjk_widths and max(cjk_widths) > cell_w):
        return False, baseline

    if baseline + min_top < 0:
        baseline = -min_top
    if baseline + max_bot > cell_h:
        baseline = cell_h - max_bot

    fits = (baseline + min_top >= 0) and (baseline + max_bot <= cell_h)
    return fits, baseline


def choose_px_and_baseline(
    font_path: str, ttc_index: int, cell_w: int, cell_h: int, forced_px: int | None
) -> tuple[ImageFont.FreeTypeFont, int, int]:
    if forced_px is not None:
        font = ImageFont.truetype(font_path, forced_px, index=ttc_index)
        _, baseline = compute_baseline_and_check(font, cell_w, cell_h)
        return font, forced_px, baseline

    for px in range(max(cell_w, cell_h), 7, -1):
        font = ImageFont.truetype(font_path, px, index=ttc_index)
        fits, baseline = compute_baseline_and_check(font, cell_w, cell_h)
        if fits:
            return font, px, baseline

    fallback_px = max(8, min(cell_w, cell_h) - 4)
    font = ImageFont.truetype(font_path, fallback_px, index=ttc_index)
    _, baseline = compute_baseline_and_check(font, cell_w, cell_h)
    return font, fallback_px, baseline


def render_glyph_4bpp(
    font: ImageFont.FreeTypeFont,
    cp: int,
    cell_w: int,
    cell_h: int,
    baseline: int,
) -> tuple[int, bytes]:
    ch = chr(cp)
    length = font.getlength(ch)
    if cp < 0x80:
        advance = max(1, min(cell_w, round(length)))
        x_pos = 0.0
    else:
        advance = cell_w
        x_pos = (cell_w - length) / 2.0

    im = Image.new("L", (cell_w, cell_h), 0)
    ImageDraw.Draw(im).text((x_pos, baseline), ch, font=font, fill=255, anchor="ls")
    pixels = im.tobytes()

    row_bytes = (cell_w + 1) // 2
    out = bytearray(row_bytes * cell_h)
    for y in range(cell_h):
        row_off = y * cell_w
        out_row = y * row_bytes
        for bx in range(row_bytes):
            px0 = row_off + bx * 2
            q0 = round(pixels[px0] * 15 / 255)
            if bx * 2 + 1 < cell_w:
                q1 = round(pixels[px0 + 1] * 15 / 255)
            else:
                q1 = 0
            out[out_row + bx] = (q0 << 4) | q1
    return advance, bytes(out)


def build_font_bin(
    out_path: str,
    font: ImageFont.FreeTypeFont,
    codepoints: list[int],
    cell_w: int,
    cell_h: int,
    baseline: int,
) -> tuple[int, int]:
    count = len(codepoints)
    index_offset = 32
    raw_index_end = index_offset + count * 8
    bitmap_offset = ((raw_index_end + 3) // 4) * 4
    row_bytes = (cell_w + 1) // 2
    glyph_bytes = row_bytes * cell_h
    total_size = bitmap_offset + count * glyph_bytes

    if total_size > PARTITION_LIMIT:
        raise RuntimeError(
            f"Output size {total_size} bytes exceeds 2 MiB partition limit ({PARTITION_LIMIT} bytes)"
        )

    header = struct.pack(
        "<4sHBBBBHIIIII",
        MAGIC,
        VERSION,
        cell_w,
        cell_h,
        BPP,
        baseline,
        0,
        count,
        index_offset,
        bitmap_offset,
        glyph_bytes,
        0,
    )
    assert len(header) == 32

    index_buf = bytearray(count * 8)
    bitmap_buf = bytearray(count * glyph_bytes)

    for i, cp in enumerate(codepoints):
        advance, gdata = render_glyph_4bpp(font, cp, cell_w, cell_h, baseline)
        struct.pack_into("<IBBBB", index_buf, i * 8, cp, advance, 0, 0, 0)
        bitmap_buf[i * glyph_bytes : (i + 1) * glyph_bytes] = gdata

    out_dir = os.path.dirname(os.path.abspath(out_path))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)

    pad_len = bitmap_offset - raw_index_end
    with open(out_path, "wb") as fh:
        fh.write(header)
        fh.write(index_buf)
        if pad_len > 0:
            fh.write(b"\x00" * pad_len)
        fh.write(bitmap_buf)

    return count, total_size


def lookup_glyph_from_bin(
    data: bytes,
    count: int,
    index_offset: int,
    bitmap_offset: int,
    glyph_bytes: int,
    cp: int,
) -> tuple[int, bytes] | None:
    lo, hi = 0, count - 1
    while lo <= hi:
        mid = (lo + hi) // 2
        entry_cp, advance = struct.unpack_from("<IB", data, index_offset + mid * 8)
        if entry_cp == cp:
            start = bitmap_offset + mid * glyph_bytes
            return advance, data[start : start + glyph_bytes]
        if entry_cp < cp:
            lo = mid + 1
        else:
            hi = mid - 1
    return None


def blit_4bpp_glyph(
    canvas: Image.Image,
    x0: int,
    y0: int,
    w: int,
    h: int,
    gdata: bytes,
    fg: tuple[int, int, int] = (255, 255, 255),
) -> None:
    row_bytes = (w + 1) // 2
    px = canvas.load()
    cw, ch = canvas.size
    for y in range(h):
        cy = y0 + y
        if cy < 0 or cy >= ch:
            continue
        row_off = y * row_bytes
        for bx in range(row_bytes):
            byte = gdata[row_off + bx]
            for sub, q in ((0, (byte >> 4) & 0xF), (1, byte & 0xF)):
                gx = bx * 2 + sub
                if gx >= w or q == 0:
                    continue
                cx = x0 + gx
                if cx < 0 or cx >= cw:
                    continue
                bg_r, bg_g, bg_b = px[cx, cy]
                a = q / 15.0
                r = round(bg_r * (1.0 - a) + fg[0] * a)
                g = round(bg_g * (1.0 - a) + fg[1] * a)
                b = round(bg_b * (1.0 - a) + fg[2] * a)
                px[cx, cy] = (r, g, b)


def generate_preview(bin_path: str, preview_path: str) -> list[str]:
    """Independently decode bin_path and render verification PNG (2x scaled)."""
    with open(bin_path, "rb") as fh:
        data = fh.read()

    (
        magic,
        version,
        w,
        h,
        bpp,
        baseline,
        _res0,
        count,
        index_offset,
        bitmap_offset,
        glyph_bytes,
        _res1,
    ) = struct.unpack_from("<4sHBBBBHIIIII", data, 0)

    if magic != MAGIC or version != VERSION or bpp != BPP:
        raise ValueError(f"Unexpected font header in {bin_path}")
    if glyph_bytes != math.ceil(w / 2) * h:
        raise ValueError("Header glyph_bytes mismatch")

    sample_str = "遥控器 X9D+ 通道 Throttle 油门 123 ¥%"
    missing_chars: list[str] = []

    # Prepare 40-glyph grid across ASCII, symbols, and CJK
    preferred_grid = (
        "ABCDabcdg yÄ0129"
        "国永遥控器通道油门"
        "，。、《》“”℃±￥%"
        "电飞航模信号电池高"
    )
    grid_cps: list[int] = []
    seen: set[int] = set()
    for ch in preferred_grid:
        cp = ord(ch)
        if cp not in seen and lookup_glyph_from_bin(
            data, count, index_offset, bitmap_offset, glyph_bytes, cp
        ):
            seen.add(cp)
            grid_cps.append(cp)
        if len(grid_cps) >= 40:
            break
    # Fill remaining slots evenly from the font table if fewer than 40 matched
    step = max(1, count // max(1, 40 - len(grid_cps)))
    idx = 0
    while len(grid_cps) < min(40, count) and idx < count:
        cp, _ = struct.unpack_from("<IB", data, index_offset + idx * 8)
        if cp not in seen:
            seen.add(cp)
            grid_cps.append(cp)
        idx += step

    cols, rows = 10, 4
    pad = 12
    cell_gap = 6
    text_width = len(sample_str) * w + pad * 2
    grid_width = cols * (w + cell_gap) - cell_gap + pad * 2
    canvas_w = max(text_width, grid_width)
    row_y_text = pad
    row_y_grid = pad + h + 16
    canvas_h = row_y_grid + rows * (h + cell_gap) - cell_gap + pad

    bg_color = (14, 34, 78)
    canvas = Image.new("RGB", (canvas_w, canvas_h), bg_color)
    draw = ImageDraw.Draw(canvas)

    # Draw baseline guide on the text row
    draw.line(
        [(pad, row_y_text + baseline), (canvas_w - pad, row_y_text + baseline)],
        fill=(34, 66, 120),
        width=1,
    )

    x_cursor = pad
    for ch in sample_str:
        res = lookup_glyph_from_bin(
            data, count, index_offset, bitmap_offset, glyph_bytes, ord(ch)
        )
        if res is None:
            missing_chars.append(ch)
            draw.rectangle(
                [x_cursor + 2, row_y_text + 4, x_cursor + w - 4, row_y_text + h - 4],
                outline=(255, 160, 80),
                width=1,
            )
            x_cursor += w
        else:
            adv, gdata = res
            blit_4bpp_glyph(canvas, x_cursor, row_y_text, w, h, gdata)
            x_cursor += adv

    # Draw 40-glyph grid with faint cell boxes
    for i, cp in enumerate(grid_cps[:40]):
        r, c = divmod(i, cols)
        gx = pad + c * (w + cell_gap)
        gy = row_y_grid + r * (h + cell_gap)
        draw.rectangle([gx - 1, gy - 1, gx + w, gy + h], outline=(28, 56, 110), width=1)
        res = lookup_glyph_from_bin(
            data, count, index_offset, bitmap_offset, glyph_bytes, cp
        )
        if res is not None:
            _adv, gdata = res
            blit_4bpp_glyph(canvas, gx, gy, w, h, gdata)

    scaled = canvas.resize((canvas_w * 2, canvas_h * 2), Image.Resampling.NEAREST)
    out_dir = os.path.dirname(os.path.abspath(preview_path))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    scaled.save(preview_path)
    return missing_chars


def main() -> int:
    parser = argparse.ArgumentParser(description="Build X9FT 4-bpp font partition binary")
    parser.add_argument("--ttf", default=None, help="Path to TTF/TTC font")
    parser.add_argument("--ttc-index", type=int, default=None, help="TTC face index")
    parser.add_argument("--size", default="28x32", help="Cell size WxH (default 28x32)")
    parser.add_argument("--px", type=int, default=None, help="Font pixel size (default auto-fit)")
    parser.add_argument(
        "--charset",
        default="gb2312-1",
        help="Charset: gb2312-1|gb2312|ascii|file:<path.txt>",
    )
    parser.add_argument("--extra", default="", help="Extra characters to include")
    parser.add_argument("-o", "--output", default="fonts/font.bin", help="Output .bin path")
    parser.add_argument("--preview", default=None, help="Optional preview PNG output path")
    args = parser.parse_args()

    font_path = resolve_font_path(args.ttf)
    ttc_index = resolve_ttc_index(font_path, args.ttc_index)
    cell_w, cell_h = parse_size(args.size)
    codepoints = build_charset(args.charset, args.extra)
    if not codepoints:
        print("Error: empty charset", file=sys.stderr)
        return 1

    font, px_used, baseline = choose_px_and_baseline(
        font_path, ttc_index, cell_w, cell_h, args.px
    )
    count, total_size = build_font_bin(
        args.output, font, codepoints, cell_w, cell_h, baseline
    )

    print(
        f"Generated {args.output}: count={count}, size={total_size} bytes "
        f"({total_size / 1024:.1f} KiB / {PARTITION_LIMIT} max), "
        f"cell={cell_w}x{cell_h}, px={px_used}, baseline={baseline}, "
        f"font={os.path.basename(font_path)}[{ttc_index}]"
    )

    if args.preview:
        missing = generate_preview(args.output, args.preview)
        msg = f"Preview written to {args.preview}"
        if missing:
            msg += f" (missing in font.bin: {''.join(missing)})"
        print(msg)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
