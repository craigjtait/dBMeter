#!/usr/bin/env python3
"""Rasterize Inter into firmware/dbmeter/oled_font.h (1-bit, proportional).

SIL Open Font License bitmaps from Inter. Regenerates the header only.
"""
from __future__ import annotations

import os
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT = os.path.join(ROOT, "firmware", "dbmeter", "oled_font.h")
INTER_MED = "/usr/share/fonts/truetype/macos/Inter-SemiBold.ttf"
INTER_BOLD = "/usr/share/fonts/truetype/macos/Inter-Bold.ttf"
SCALE = 4
THRESH = 100  # after 4× AA downsample; lower = heavier


def render_glyph(font_path: str, px: int, ch: str) -> tuple[int, int, int, int, int, list[int]]:
    font = ImageFont.truetype(font_path, px * SCALE)
    pad = 8 * SCALE
    canvas = Image.new("L", (px * SCALE * 3 + pad * 2, px * SCALE * 3 + pad * 2), 0)
    draw = ImageDraw.Draw(canvas)
    origin = (pad, pad + px * SCALE)
    draw.text(origin, ch, font=font, fill=255)
    # Downsample with AA, then hard-threshold (smooth stems, 1-bit OLED).
    small = canvas.resize(
        (canvas.size[0] // SCALE, canvas.size[1] // SCALE), Image.Resampling.LANCZOS
    )
    origin_s = (pad // SCALE, pad // SCALE + px)
    pixels = small.load()
    w, h = small.size
    ink = []
    for y in range(h):
        for x in range(w):
            if pixels[x, y] >= THRESH:
                ink.append((x, y))
    if not ink:
        adv = max(1, int(round(font.getlength(ch) / SCALE)))
        return 0, 0, 0, 0, adv, []
    xs = [p[0] for p in ink]
    ys = [p[1] for p in ink]
    x0, x1 = min(xs), max(xs)
    y0, y1 = min(ys), max(ys)
    gw, gh = x1 - x0 + 1, y1 - y0 + 1
    bits = []
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            bits.append(1 if pixels[x, y] >= THRESH else 0)
    xoff = x0 - origin_s[0]
    yoff = y0 - origin_s[1]
    adv = int(round(font.getlength(ch) / SCALE))
    if adv < 1:
        adv = gw + 1
    return gw, gh, xoff, yoff, adv, bits


def pack_bits(bits: list[int]) -> list[int]:
    out = []
    acc = 0
    n = 0
    for b in bits:
        acc = (acc << 1) | (b & 1)
        n += 1
        if n == 8:
            out.append(acc)
            acc = 0
            n = 0
    if n:
        acc <<= 8 - n
        out.append(acc)
    return out


def emit_face(name: str, font_path: str, px: int, first: int, last: int) -> tuple[str, str, int, int]:
    glyphs = []
    bitmaps = []
    off = 0
    for cp in range(first, last + 1):
        gw, gh, xoff, yoff, adv, bits = render_glyph(font_path, px, chr(cp))
        packed = pack_bits(bits)
        glyphs.append((gw, gh, xoff, yoff, adv, off, packed))
        bitmaps.extend(packed)
        off += len(packed)
    font = ImageFont.truetype(font_path, px)
    ascent, descent = font.getmetrics()
    g_lines = []
    for gw, gh, xoff, yoff, adv, goff, packed in glyphs:
        g_lines.append(
            f"    {{{gw}, {gh}, {int(xoff)}, {int(yoff)}, {adv}, {goff}}},"
        )
    b_lines = []
    row = []
    for b in bitmaps:
        row.append(f"0x{b:02X}")
        if len(row) == 16:
            b_lines.append("    " + ", ".join(row) + ",")
            row = []
    if row:
        b_lines.append("    " + ", ".join(row) + ",")
    if not b_lines:
        b_lines.append("    0x00,")
    g_c = f"static const OledGlyph k{name}Glyphs[] = {{\n" + "\n".join(g_lines) + "\n};\n"
    b_c = (
        f"static const uint8_t k{name}Bits[] = {{\n"
        + "\n".join(b_lines)
        + "\n};\n"
    )
    return g_c + "\n" + b_c, name, ascent, descent


def main() -> int:
    small_c, _, sa, sd = emit_face("Small", INTER_MED, 12, 0x20, 0x7E)
    db_c, _, da, dd = emit_face("Db", INTER_BOLD, 32, ord("-"), ord("9"))
    hdr = f"""#pragma once

#include <stdint.h>

// Proportional 1-bit glyphs rasterized from Inter (SIL Open Font License 1.1)
// at 4× with grayscale AA, then thresholded for SSD1309. Not a 5×7/8×8 block font.
// Small: Inter SemiBold 12px, U+0020..U+007E. Db: Inter Bold 32px, '-' .. '9'.

struct OledGlyph {{
  uint8_t w;
  uint8_t h;
  int8_t xoff;
  int8_t yoff;
  uint8_t adv;
  uint16_t off;
}};

struct OledFont {{
  uint8_t first;
  uint8_t last;
  int8_t ascent;
  int8_t descent;
  const OledGlyph* glyphs;
  const uint8_t* bits;
}};

{small_c}
{db_c}
static const OledFont kFontSmall = {{0x20, 0x7E, {sa}, {sd}, kSmallGlyphs, kSmallBits}};
static const OledFont kFontDb = {{0x2D, 0x39, {da}, {dd}, kDbGlyphs, kDbBits}};
"""
    # C++ static_cast in a header included from .cpp is fine. Keep it C++.
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(hdr)
    print("wrote", OUT, "small ascent/descent", sa, sd, "db", da, dd)
    return 0


if __name__ == "__main__":
    sys.exit(main())
