# Gemini Forth

Run `run FORTH.ELF` in the Gemini terminal for the interactive console.
Run `run FORTH.ELF /APPS/FORTHTST.TXT` to execute the example script.
Type `BYE` to leave the console.

The native interpreter uses 32-bit cells. It supports decimal integers,
colon definitions, `IF ELSE THEN`, `BEGIN UNTIL`, comments beginning with
backslash or enclosed in parentheses, and `." text"` output.
Words are case-insensitive.

Available words include arithmetic `+ - * / MOD`, stack operations
`DUP DROP SWAP OVER ROT DEPTH`, comparisons `= < > 0=`, bitwise
operations `AND OR XOR INVERT`, and output `. CR EMIT`.
Use `VARIABLE name`, `@`, `!` and `value CONSTANT name` for storage.

```forth
: SQUARE DUP * ;
7 SQUARE . CR
VARIABLE COUNT
42 COUNT ! COUNT @ . CR
```

Gemini extensions include `TICKS` (system ticks), `BEEP` (frequency in Hz,
150 ms), `WINDOW` (width height → handle) and `RECT`
(handle x y width height color →). For example

```forth
200 100 WINDOW CONSTANT WIN
WIN 0 0 40 40 16711680 RECT
440 BEEP
```

This is a small Forth dialect. It has fixed dictionary and stack limits and
does not implement the complete ANS Forth standard.

The normal OS build compiles `posix/forth.c` and packages the ELF and test
script. After building the OS, run `python tools/test_nim_boot.py --forth`
to check the interpreter in a disposable QEMU image.
