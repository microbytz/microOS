# Idiomatic Nim GUI bindings over the small C shim in gemini_nim_runtime.c.
# Constants come from the generated ABI surface in gemini_abi.nim.

import gemini_abi
export gemini_abi

type
  GeminiEvent* = object
    kind*: uint32
    d0*: uint32
    d1*: uint32
    d2*: uint32

  GeminiWindow* = distinct uint32

proc gemnim_win_create(x, y: int32, width, height: uint32, title: cstring): int32
  {.importc, cdecl.}
proc gemnim_win_create_content(x, y: int32, width, height: uint32, title: cstring): int32
  {.importc, cdecl.}
proc gemnim_fill_rect(win: uint32, x, y: int32, width, height, color: uint32): int32
  {.importc, cdecl.}
proc gemnim_draw_string(win: uint32, x, y: int32, text: cstring, color: uint32): int32
  {.importc, cdecl.}
proc gemnim_set_pixel(win: uint32, x, y: int32, color: uint32): int32
  {.importc, cdecl.}
proc gemnim_blit(win: uint32, x, y: int32, width, height: uint32, pixels: ptr uint32): int32
  {.importc, cdecl.}
proc gemnim_read_pixels(win: uint32, x, y: int32, width, height: uint32, pixels: ptr uint32): int32
  {.importc, cdecl.}
proc gemnim_poll_event(win: uint32, event: ptr GeminiEvent): int32
  {.importc, cdecl.}
proc gemnim_set_title(win: uint32, title: cstring): int32
  {.importc, cdecl.}
proc gemnim_win_set_geometry(win: uint32, x, y: int32, width, height: uint32): int32
  {.importc, cdecl.}
proc gemnim_win_set_content_geometry(win: uint32, x, y: int32, width, height: uint32): int32
  {.importc, cdecl.}
proc gemnim_win_state(win, operation: uint32): int32
  {.importc, cdecl.}
proc gemnim_ticks(): uint32 {.importc, cdecl.}
proc gemnim_sleep_ms(ms: uint32) {.importc, cdecl.}
proc gemnim_beep(freqHz: uint32): int32 {.importc, cdecl.}

proc isValid*(win: GeminiWindow): bool = uint32(win) != 0

proc createWindow*(x, y: int32, width, height: uint32, title: string): GeminiWindow =
  GeminiWindow(uint32(gemnim_win_create(x, y, width, height, title.cstring)))

proc createContentWindow*(x, y: int32, width, height: uint32, title: string): GeminiWindow =
  GeminiWindow(uint32(gemnim_win_create_content(x, y, width, height, title.cstring)))

proc fillRect*(win: GeminiWindow, x, y: int32, width, height, color: uint32): int32 =
  gemnim_fill_rect(uint32(win), x, y, width, height, color)

proc drawString*(win: GeminiWindow, x, y: int32, text: string, color: uint32): int32 =
  gemnim_draw_string(uint32(win), x, y, text.cstring, color)

proc setPixel*(win: GeminiWindow, x, y: int32, color: uint32): int32 =
  gemnim_set_pixel(uint32(win), x, y, color)

proc blit*(win: GeminiWindow, x, y: int32, width, height: uint32, pixels: ptr uint32): int32 =
  gemnim_blit(uint32(win), x, y, width, height, pixels)

proc readPixels*(win: GeminiWindow, x, y: int32, width, height: uint32, pixels: ptr uint32): int32 =
  gemnim_read_pixels(uint32(win), x, y, width, height, pixels)

proc pollEvent*(win: GeminiWindow, event: var GeminiEvent): int32 =
  gemnim_poll_event(uint32(win), addr event)

proc setTitle*(win: GeminiWindow, title: string): int32 =
  gemnim_set_title(uint32(win), title.cstring)

proc setGeometry*(win: GeminiWindow, x, y: int32, width, height: uint32): int32 =
  gemnim_win_set_geometry(uint32(win), x, y, width, height)

proc setContentGeometry*(win: GeminiWindow, x, y: int32, width, height: uint32): int32 =
  gemnim_win_set_content_geometry(uint32(win), x, y, width, height)

proc windowState*(win: GeminiWindow, operation: uint32): int32 =
  gemnim_win_state(uint32(win), operation)

proc ticks*(): uint32 = gemnim_ticks()
proc sleepMs*(ms: uint32) = gemnim_sleep_ms(ms)
proc beep*(freqHz: uint32): int32 = gemnim_beep(freqHz)
