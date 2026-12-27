#!/usr/bin/env python3
"""Generate the SDK's compact Latin-1 8x8 font from the kernel ASCII font."""
import argparse
import ast
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "gui.c"
OUTPUT = ROOT / "sdk" / "include" / "gemini" / "canvas_font8x8.h"
FIRST_CHAR = 32
LAST_CHAR = 255
GLYPH_COUNT = LAST_CHAR - FIRST_CHAR + 1

ACCENTED = {
    0x00C0: ("A", "grave"), 0x00C1: ("A", "acute"),
    0x00C2: ("A", "circumflex"), 0x00C3: ("A", "tilde"),
    0x00C4: ("A", "diaeresis"), 0x00C5: ("A", "ring"),
    0x00C7: ("C", "cedilla"),
    0x00C8: ("E", "grave"), 0x00C9: ("E", "acute"),
    0x00CA: ("E", "circumflex"), 0x00CB: ("E", "diaeresis"),
    0x00CC: ("I", "grave"), 0x00CD: ("I", "acute"),
    0x00CE: ("I", "circumflex"), 0x00CF: ("I", "diaeresis"),
    0x00D1: ("N", "tilde"),
    0x00D2: ("O", "grave"), 0x00D3: ("O", "acute"),
    0x00D4: ("O", "circumflex"), 0x00D5: ("O", "tilde"),
    0x00D6: ("O", "diaeresis"),
    0x00D9: ("U", "grave"), 0x00DA: ("U", "acute"),
    0x00DB: ("U", "circumflex"), 0x00DC: ("U", "diaeresis"),
    0x00DD: ("Y", "acute"),
    0x00E0: ("a", "grave"), 0x00E1: ("a", "acute"),
    0x00E2: ("a", "circumflex"), 0x00E3: ("a", "tilde"),
    0x00E4: ("a", "diaeresis"), 0x00E5: ("a", "ring"),
    0x00E7: ("c", "cedilla"),
    0x00E8: ("e", "grave"), 0x00E9: ("e", "acute"),
    0x00EA: ("e", "circumflex"), 0x00EB: ("e", "diaeresis"),
    0x00EC: ("i", "grave"), 0x00ED: ("i", "acute"),
    0x00EE: ("i", "circumflex"), 0x00EF: ("i", "diaeresis"),
    0x00F1: ("n", "tilde"),
    0x00F2: ("o", "grave"), 0x00F3: ("o", "acute"),
    0x00F4: ("o", "circumflex"), 0x00F5: ("o", "tilde"),
    0x00F6: ("o", "diaeresis"),
    0x00F9: ("u", "grave"), 0x00FA: ("u", "acute"),
    0x00FB: ("u", "circumflex"), 0x00FC: ("u", "diaeresis"),
    0x00FD: ("y", "acute"), 0x00FF: ("y", "diaeresis"),
}

ACCENT_ROWS = {
    "grave": (0x10, 0x08),
    "acute": (0x08, 0x10),
    "circumflex": (0x10, 0x28),
    "tilde": (0x14, 0x28),
    "diaeresis": (0x24, 0x00),
    "ring": (0x18, 0x24),
}

LATIN1_ALIASES = {
    0x00A0: " ", 0x00A1: "!", 0x00A2: "c", 0x00A3: "L",
    0x00A4: "$", 0x00A5: "Y", 0x00A6: "|", 0x00A7: "S",
    0x00A8: '"', 0x00A9: "C", 0x00AA: "a", 0x00AB: "<",
    0x00AC: "-", 0x00AD: "-", 0x00AE: "R", 0x00AF: "-",
    0x00B0: "o", 0x00B1: "+", 0x00B2: "2", 0x00B3: "3",
    0x00B4: "'", 0x00B5: "u", 0x00B6: "P", 0x00B7: ".",
    0x00B8: ",", 0x00B9: "1", 0x00BA: "o", 0x00BB: ">",
    0x00BC: "1", 0x00BD: "1", 0x00BE: "3", 0x00BF: "?",
    0x00C6: "A", 0x00D0: "D", 0x00D7: "x", 0x00D8: "O",
    0x00DE: "P", 0x00DF: "b", 0x00E6: "a", 0x00F0: "d",
    0x00F7: "/", 0x00F8: "o", 0x00FE: "p",
}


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

    missing = [code for code in range(FIRST_CHAR, 127) if code not in entries]
    if missing:
        raise ValueError("kernel ASCII font is missing code points: " +
                         ", ".join(str(code) for code in missing))
    glyphs = {code: entries[code] for code in range(FIRST_CHAR, 127)}
    fallback = entries[ord("?")]
    for code in range(127, LAST_CHAR + 1):
        glyphs[code] = fallback
    for code, (base, accent) in ACCENTED.items():
        rows = list(entries[ord(base)])
        if accent == "cedilla":
            rows[6] |= 0x10
            rows[7] |= 0x08
        else:
            top, second = ACCENT_ROWS[accent]
            rows[0] |= top
            rows[1] |= second
        glyphs[code] = rows
    for code, base in LATIN1_ALIASES.items():
        rows = list(entries[ord(base)])
        if code in (0x00D0, 0x00D8, 0x00F0, 0x00F8):
            slash = (0x00, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x00)
            rows = [row | mark for row, mark in zip(rows, slash)]
        glyphs[code] = rows

    lines = [
        "#ifndef GEMINI_CANVAS_FONT8X8_H",
        "#define GEMINI_CANVAS_FONT8X8_H",
        "",
        "#include <stdint.h>",
        "",
        "/* Generated from gui.c; use tools/generate_canvas_font.py to refresh. */",
        "static const uint8_t gk_canvas_font8x8[%u][8] = {" % GLYPH_COUNT,
    ]
    for code in range(FIRST_CHAR, LAST_CHAR + 1):
        row = ", ".join("0x%02Xu" % byte for byte in glyphs[code])
        lines.append("    {%s}, /* %u U+%04X */" % (row, code, code))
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
