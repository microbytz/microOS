#!/usr/bin/env python3
"""Generate the SDK's compact 8x8 font from the kernel's ASCII font table."""
import argparse
import ast
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "gui.c"
OUTPUT = ROOT / "sdk" / "include" / "gemini" / "canvas_font8x8.h"
FIRST_CHAR = 32
GLYPH_COUNT = 95


def generate():
    source = SOURCE.read_text(encoding="utf-8")
    start = source.index("static const uint8_t font[256][8]")
    end = source.index("\n};", start) + 3
    table = source[start:end]
    entries = {}
    pattern = re.compile(
        r"\[(?P<char>'(?:\\.|[^'\\])')\]\s*=\s*\{(?P<bytes>[^{}]*)\}",
        re.S,
    )
    for match in pattern.finditer(table):
        char = ast.literal_eval(match.group("char"))
        values = [int(value, 0) for value in re.findall(
            r"0[xX][0-9a-fA-F]+|\b\d+\b", match.group("bytes"))]
        if len(char) == 1 and len(values) == 8:
            entries[ord(char)] = values

    missing = [code for code in range(FIRST_CHAR, FIRST_CHAR + GLYPH_COUNT)
               if code not in entries]
    if missing:
        raise ValueError("kernel ASCII font is missing code points: " +
                         ", ".join(str(code) for code in missing))

    lines = [
        "#ifndef GEMINI_CANVAS_FONT8X8_H",
        "#define GEMINI_CANVAS_FONT8X8_H",
        "",
        "#include <stdint.h>",
        "",
        "/* Generated from gui.c; use tools/generate_canvas_font.py to refresh. */",
        "static const uint8_t gk_canvas_font8x8[95][8] = {",
    ]
    for code in range(FIRST_CHAR, FIRST_CHAR + GLYPH_COUNT):
        row = ", ".join("0x%02Xu" % byte for byte in entries[code])
        lines.append("    {%s}, /* %u */" % (row, code))
    lines.extend(["};", "", "#endif", ""])
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    generated = generate()
    if args.check:
        if not OUTPUT.exists() or OUTPUT.read_text(encoding="utf-8") != generated:
            print("canvas font header is stale; run python tools/generate_canvas_font.py",
                  file=sys.stderr)
            return 1
        print("canvas font header is up to date")
        return 0
    OUTPUT.write_text(generated, encoding="utf-8", newline="\n")
    print("Generated", OUTPUT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
