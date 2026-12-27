#!/usr/bin/env python3
"""Generate Lua/PHP canvas default-font payloads from the SDK's 8x8 font."""
import argparse
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "sdk" / "include" / "gemini" / "canvas_font8x8.h"
LUA_OUTPUT = ROOT / "posix" / "gemcanvasfont.lua"
PHP_OUTPUT = ROOT / "posix" / "gemcanvasfont.php"


def font_bytes():
    source = SOURCE.read_text(encoding="utf-8")
    entries = []
    for match in re.finditer(r"\{([^{}]+)\}\s*,\s*/\*\s*(\d+)", source):
        code = int(match.group(2))
        values = [int(value, 16) for value in
                  re.findall(r"0x([0-9A-Fa-f]+)u", match.group(1))]
        if 32 <= code <= 255 and len(values) == 8:
            entries.append((code, values))
    entries.sort(key=lambda item: item[0])
    if [code for code, _ in entries] != list(range(32, 256)):
        raise ValueError("SDK font table must contain Latin-1 code points 32..255")
    return [value for _, glyph in entries for value in glyph]


def generate_lua(data):
    values = ", ".join("0x%02X" % value for value in data)
    return (
        "-- Generated from canvas_font8x8.h; run tools/generate_language_canvas_font.py.\n"
        "return { firstChar = 32, glyphCount = 224, glyphWidth = 8,\n"
        "    glyphHeight = 8, advanceX = 8, lineHeight = 8,\n"
        "    rowStrideBytes = 1, glyphStrideBytes = 8, format = 1,\n"
        "    data = {" + values + "} }\n"
    )


def generate_php(data):
    values = ", ".join("0x%02X" % value for value in data)
    return (
        "<?php\n"
        "// Generated from canvas_font8x8.h; run tools/generate_language_canvas_font.py.\n"
        "return [\n"
        "    'firstChar' => 32, 'glyphCount' => 224, 'glyphWidth' => 8,\n"
        "    'glyphHeight' => 8, 'advanceX' => 8, 'lineHeight' => 8,\n"
        "    'rowStrideBytes' => 1, 'glyphStrideBytes' => 8, 'format' => 1,\n"
        "    'data' => [" + values + "],\n"
        "];\n"
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    generated = {
        LUA_OUTPUT: generate_lua(font_bytes()),
        PHP_OUTPUT: generate_php(font_bytes()),
    }
    if args.check:
        stale = [path for path, text in generated.items()
                 if not path.exists() or path.read_text(encoding="utf-8") != text]
        if stale:
            print("language canvas font payloads are stale; run "
                  "python tools/generate_language_canvas_font.py", file=sys.stderr)
            return 1
        print("language canvas font payloads are up to date")
        return 0
    for path, text in generated.items():
        path.write_text(text, encoding="utf-8", newline="\n")
        print("Generated", path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
