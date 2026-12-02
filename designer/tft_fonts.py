"""Expose the exact glyphs from the locally installed TFT_eSPI version."""
import json
import re
from functools import lru_cache

from compiler import ROOT


@lru_cache(maxsize=1)
def load_fonts(directory):
    fonts = {}
    if directory is None:
        return fonts
    hex_byte = re.compile(r"0x([0-9A-Fa-f]{2})\b")
    classic = (directory / "glcdfont.c").read_text().split("font[] PROGMEM = {", 1)[1]
    fonts["Classic"] = {"bytes": [int(v, 16) for v in hex_byte.findall(classic)][:127 * 5]}
    for size in (12, 18, 24):
        source = (directory / f"GFXFF/FreeSansBold{size}pt7b.h").read_text()
        bitmap, metrics = source.split("};", 1)
        glyphs = [list(map(int, row.split(","))) for row in
                  re.findall(r"\{\s*((?:-?\d+\s*,\s*){5}-?\d+)\s*\}", metrics)]
        fonts[f"Sans{size}"] = {"bytes": [int(v, 16) for v in hex_byte.findall(bitmap)], "glyphs": glyphs,
                                "ascent": max(-row[5] for row in glyphs),
                                "descent": max(row[2] + row[5] for row in glyphs)}
    return fonts


def tft_fonts():
    candidates = sorted((ROOT / ".pio/libdeps").glob("*/TFT_eSPI/Fonts"))
    custom = json.loads((ROOT / "designer/fonts/bitmap.json").read_text())
    return {**load_fonts(candidates[0] if candidates else None), **custom}
