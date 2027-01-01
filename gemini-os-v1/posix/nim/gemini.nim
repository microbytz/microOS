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

  GeminiCanvas* = object
    width: uint32
    height: uint32
    pixels*: seq[uint32]

  GeminiCanvasPoint* {.bycopy.} = object
    x*, y*: int32

  GeminiBitmapFont* {.bycopy.} = object
    firstChar*, glyphCount*, glyphWidth*, glyphHeight*: uint32
    advanceX*, lineHeight*, rowStrideBytes*, glyphStrideBytes*: uint32
    data*: ptr uint8
    dataCapacity*: csize_t
    format*: uint32

  NativeCanvasView {.bycopy.} = object
    width, height, stride: uint32
    pixels: ptr uint32
    capacityPixels: csize_t

  NativeCanvasRequest {.bycopy.} = object
    op: uint32
    a: array[8, int32]
    u: array[8, uint32]
    source: ptr uint32
    sourceWidth, sourceHeight, sourceStride: uint32
    sourceCapacity: csize_t
    points: ptr GeminiCanvasPoint
    pointCount: csize_t
    intersections: ptr int32
    intersectionCapacity: csize_t
    font: ptr GeminiBitmapFont
    text: ptr uint8
    textLength: csize_t
    color: uint32
    window: pointer
    presentScratch: ptr uint32
    presentScratchCapacity: csize_t

const
  CanvasClear = 1'u32
  CanvasSetPixel = 2'u32
  CanvasFillRect = 3'u32
  CanvasDrawRect = 4'u32
  CanvasDrawLine = 5'u32
  CanvasFillEllipse = 6'u32
  CanvasDrawEllipse = 7'u32
  CanvasDrawPolygon = 8'u32
  CanvasFillPolygon = 9'u32
  CanvasBlendPixel = 10'u32
  CanvasBlendRect = 11'u32
  CanvasBlitRect = 12'u32
  CanvasBlendBlitRect = 13'u32
  CanvasBlitScaled = 14'u32
  CanvasBlendBlitScaled = 15'u32
  CanvasDrawText = 16'u32
  CanvasDrawTextDefault = 17'u32
  CanvasPresent = 18'u32
  CanvasPresentRect = 19'u32
  CanvasPresentAtomic = 20'u32
  CanvasPresentRectAtomic = 21'u32

proc geminiCanvasBridgeDispatch(canvas: ptr NativeCanvasView,
                                request: ptr NativeCanvasRequest): int32
  {.importc: "gk_canvas_bridge_dispatch", cdecl.}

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

# Whole-file loading through the mini-libc linked into every Nim app; the
# C wrapper in gemini_nim_runtime.c keeps FILE* types out of generated code.
# Returns an empty seq when the file is missing or unreadable.
proc gemnim_read_file(path: cstring, buf: ptr byte, capacity: uint32): int32
  {.importc: "gemnim_read_file", cdecl.}

proc readFileBytes*(path: string, maxBytes: int = 1 shl 20): seq[byte] =
  if maxBytes <= 0: return
  result = newSeq[byte](maxBytes)
  let n = gemnim_read_file(path, addr result[0], uint32(maxBytes))
  if n <= 0:
    result = @[]
  else:
    result.setLen(int(n))

proc ticks*(): uint32 = gemnim_ticks()
proc sleepMs*(ms: uint32) = gemnim_sleep_ms(ms)
proc beep*(freqHz: uint32): int32 = gemnim_beep(freqHz)

proc newCanvas*(width, height: uint32, pixels: seq[uint32]): GeminiCanvas =
  let area = uint64(width) * uint64(height)
  if width == 0 or height == 0 or width > 0xffff'u32 or height > 0xffff'u32 or
      area > uint64(GUI_MAX_BLIT_PIXELS) or area > uint64(high(int)) or
      area > uint64(pixels.len):
    return
  result.width = width
  result.height = height
  result.pixels = pixels

proc isValid*(canvas: GeminiCanvas): bool =
  canvas.width != 0 and canvas.height != 0 and
    canvas.width <= 0xffff'u32 and canvas.height <= 0xffff'u32 and
    uint64(canvas.width) * uint64(canvas.height) <= uint64(GUI_MAX_BLIT_PIXELS) and
    uint64(canvas.width) * uint64(canvas.height) <= uint64(canvas.pixels.len)

proc width*(canvas: GeminiCanvas): uint32 = canvas.width
proc height*(canvas: GeminiCanvas): uint32 = canvas.height

proc request(op: uint32, color: uint32): NativeCanvasRequest =
  result.op = op
  result.color = color

proc dispatch(canvas: var GeminiCanvas,
              req: var NativeCanvasRequest): int32 =
  if not canvas.isValid: return -22
  var view = NativeCanvasView(width: canvas.width, height: canvas.height,
    stride: canvas.width, pixels: addr canvas.pixels[0],
    capacityPixels: csize_t(canvas.pixels.len))
  geminiCanvasBridgeDispatch(addr view, addr req)

proc clear*(canvas: var GeminiCanvas, color: uint32) =
  var req = request(CanvasClear, color)
  discard canvas.dispatch(req)

proc setPixel*(canvas: var GeminiCanvas, x, y: int32, color: uint32) =
  var req = request(CanvasSetPixel, color)
  req.a[0] = x
  req.a[1] = y
  discard canvas.dispatch(req)

proc fillRect*(canvas: var GeminiCanvas, x, y: int32,
               width, height, color: uint32) =
  var req = request(CanvasFillRect, color)
  req.a[0] = x
  req.a[1] = y
  req.u[0] = width
  req.u[1] = height
  discard canvas.dispatch(req)

proc drawRect*(canvas: var GeminiCanvas, x, y: int32,
               width, height, color: uint32) =
  var req = request(CanvasDrawRect, color)
  req.a[0] = x
  req.a[1] = y
  req.u[0] = width
  req.u[1] = height
  discard canvas.dispatch(req)

proc drawLine*(canvas: var GeminiCanvas, x0, y0, x1, y1: int32,
               color: uint32) =
  var req = request(CanvasDrawLine, color)
  req.a[0] = x0
  req.a[1] = y0
  req.a[2] = x1
  req.a[3] = y1
  discard canvas.dispatch(req)

proc fillEllipse*(canvas: var GeminiCanvas, cx, cy: int32,
                  rx, ry, color: uint32) =
  var req = request(CanvasFillEllipse, color)
  req.a[0] = cx
  req.a[1] = cy
  req.u[0] = rx
  req.u[1] = ry
  discard canvas.dispatch(req)

proc drawEllipse*(canvas: var GeminiCanvas, cx, cy: int32,
                  rx, ry, color: uint32) =
  var req = request(CanvasDrawEllipse, color)
  req.a[0] = cx
  req.a[1] = cy
  req.u[0] = rx
  req.u[1] = ry
  discard canvas.dispatch(req)

proc fillCircle*(canvas: var GeminiCanvas, cx, cy: int32,
                 radius, color: uint32) =
  canvas.fillEllipse(cx, cy, radius, radius, color)

proc drawCircle*(canvas: var GeminiCanvas, cx, cy: int32,
                 radius, color: uint32) =
  canvas.drawEllipse(cx, cy, radius, radius, color)

proc drawPolygon*(canvas: var GeminiCanvas, points: openArray[GeminiCanvasPoint],
                  color: uint32) =
  var req = request(CanvasDrawPolygon, color)
  if points.len > 0:
    req.points = unsafeAddr points[0]
  req.pointCount = csize_t(points.len)
  discard canvas.dispatch(req)

proc fillPolygon*(canvas: var GeminiCanvas, points: openArray[GeminiCanvasPoint],
                  intersections: var seq[int32], color: uint32): int32 =
  var req = request(CanvasFillPolygon, color)
  if points.len > 0:
    req.points = unsafeAddr points[0]
  req.pointCount = csize_t(points.len)
  if intersections.len > 0:
    req.intersections = addr intersections[0]
  req.intersectionCapacity = csize_t(intersections.len)
  canvas.dispatch(req)

proc blendPixel*(canvas: var GeminiCanvas, x, y: int32, colorArgb: uint32) =
  var req = request(CanvasBlendPixel, colorArgb)
  req.a[0] = x
  req.a[1] = y
  discard canvas.dispatch(req)

proc blendRect*(canvas: var GeminiCanvas, x, y: int32,
                width, height, colorArgb: uint32) =
  var req = request(CanvasBlendRect, colorArgb)
  req.a[0] = x
  req.a[1] = y
  req.u[0] = width
  req.u[1] = height
  discard canvas.dispatch(req)

proc blitRect*(canvas: var GeminiCanvas, dstX, dstY: int32,
               source: openArray[uint32], sourceWidth, sourceHeight,
               sourceStride: uint32, srcX, srcY: int32,
               width, height: uint32, blend = false): int32 =
  var req = request(if blend: CanvasBlendBlitRect else: CanvasBlitRect, 0)
  req.a[0] = dstX
  req.a[1] = dstY
  req.a[2] = srcX
  req.a[3] = srcY
  req.u[0] = width
  req.u[1] = height
  req.source = if source.len > 0: unsafeAddr source[0] else: nil
  req.sourceWidth = sourceWidth
  req.sourceHeight = sourceHeight
  req.sourceStride = sourceStride
  req.sourceCapacity = csize_t(source.len)
  canvas.dispatch(req)

proc blitScaled*(canvas: var GeminiCanvas, dstX, dstY: int32,
                 dstWidth, dstHeight: uint32, source: openArray[uint32],
                 sourceWidth, sourceHeight, sourceStride: uint32,
                 blend = false): int32 =
  var req = request(if blend: CanvasBlendBlitScaled else: CanvasBlitScaled, 0)
  req.a[0] = dstX
  req.a[1] = dstY
  req.u[0] = dstWidth
  req.u[1] = dstHeight
  req.source = if source.len > 0: unsafeAddr source[0] else: nil
  req.sourceWidth = sourceWidth
  req.sourceHeight = sourceHeight
  req.sourceStride = sourceStride
  req.sourceCapacity = csize_t(source.len)
  canvas.dispatch(req)

proc drawTextDefault*(canvas: var GeminiCanvas, x, y: int32,
                      text: string, colorArgb: uint32): int32 =
  var req = request(CanvasDrawTextDefault, colorArgb)
  req.a[0] = x
  req.a[1] = y
  req.text = cast[ptr uint8](text.cstring)
  req.textLength = csize_t(text.len)
  canvas.dispatch(req)

proc drawText*(canvas: var GeminiCanvas, font: var GeminiBitmapFont,
               x, y: int32, text: string, colorArgb: uint32): int32 =
  var req = request(CanvasDrawText, colorArgb)
  req.a[0] = x
  req.a[1] = y
  req.font = addr font
  req.text = cast[ptr uint8](text.cstring)
  req.textLength = csize_t(text.len)
  canvas.dispatch(req)

proc presentRect*(canvas: var GeminiCanvas, win: GeminiWindow,
                  dstX, dstY, srcX, srcY: int32,
                  width, height: uint32): int32 =
  var req = request(CanvasPresentRect, 0)
  req.a[0] = dstX
  req.a[1] = dstY
  req.a[2] = srcX
  req.a[3] = srcY
  req.u[0] = width
  req.u[1] = height
  req.window = cast[pointer](uint32(win))
  canvas.dispatch(req)

proc presentRectAtomic*(canvas: var GeminiCanvas, win: GeminiWindow,
                        dstX, dstY, srcX, srcY: int32,
                        width, height: uint32,
                        scratch: var seq[uint32]): int32 =
  var req = request(CanvasPresentRectAtomic, 0)
  req.a[0] = dstX
  req.a[1] = dstY
  req.a[2] = srcX
  req.a[3] = srcY
  req.u[0] = width
  req.u[1] = height
  req.window = cast[pointer](uint32(win))
  if scratch.len > 0:
    req.presentScratch = addr scratch[0]
  req.presentScratchCapacity = csize_t(scratch.len)
  canvas.dispatch(req)

proc present*(canvas: var GeminiCanvas, win: GeminiWindow,
              x = 0'i32, y = 0'i32): int32 =
  var req = request(CanvasPresent, 0)
  req.a[0] = x
  req.a[1] = y
  req.window = cast[pointer](uint32(win))
  canvas.dispatch(req)

proc presentAtomic*(canvas: var GeminiCanvas, win: GeminiWindow,
                    x, y: int32, scratch: var seq[uint32]): int32 =
  var req = request(CanvasPresentAtomic, 0)
  req.a[0] = x
  req.a[1] = y
  req.window = cast[pointer](uint32(win))
  if scratch.len > 0:
    req.presentScratch = addr scratch[0]
  req.presentScratchCapacity = csize_t(scratch.len)
  canvas.dispatch(req)


# ---------------------------------------------------------------------------
# Scalable TrueType text — direct FFI to sdk/truetype.c, mirroring
# sdk/include/gemini/truetype.h. Handles are caller-owned value storage and
# need no destroy; the chain keeps the font byte strings alive for exactly
# the handle lifetime. Checked initialization validates untrusted font
# bytes before parsing and is the default. Cache keys are initialization
# counters rather than addresses, so handle storage may move safely.
# ---------------------------------------------------------------------------

type
  TtfFontRaw* {.bycopy.} = object
    opaque*: array[48, uint32]

  TtfChain* = object
    fonts: seq[TtfFontRaw]
    datas: seq[seq[byte]]

proc gk_ttf_validate(data: ptr byte, dataSize: csize_t,
                     fontIndex: uint32): int32 {.importc, cdecl.}
proc gk_ttf_init_index(font: ptr TtfFontRaw, data: ptr byte,
                       dataSize: csize_t, fontIndex: uint32): int32
  {.importc, cdecl.}
proc gk_ttf_init_index_checked(font: ptr TtfFontRaw, data: ptr byte,
                               dataSize: csize_t, fontIndex: uint32): int32
  {.importc, cdecl.}
proc gk_ttf_line_height(font: ptr TtfFontRaw, pixelHeight: cfloat,
                        lineHeight: ptr uint32): int32 {.importc, cdecl.}
proc gk_ttf_measure_text_chain_utf8(fonts: ptr TtfFontRaw, fontCount: uint32,
                                    pixelHeight: cfloat, text: ptr uint8,
                                    textLength: csize_t, width: ptr uint32): int32
  {.importc, cdecl.}
proc gk_canvas_draw_ttf_text_chain_utf8(canvas: ptr NativeCanvasView,
                                        fonts: ptr TtfFontRaw,
                                        fontCount: uint32, x, y: int32,
                                        pixelHeight: cfloat, text: ptr uint8,
                                        textLength: csize_t,
                                        colorArgb: uint32): int32
  {.importc, cdecl.}
proc gk_ttf_cache_clear_impl(): void {.importc: "gk_ttf_cache_clear", cdecl.}

const TtfMaxFonts* = 16

proc validateTtf*(data: seq[byte], fontIndex: uint32 = 0): int32 =
  if data.len == 0: return -22
  gk_ttf_validate(unsafeAddr data[0], csize_t(data.len), fontIndex)

proc initTtfChain*(datas: openArray[seq[byte]], fontIndex: uint32 = 0,
                   checked: bool = true): TtfChain =
  ## Initialize one handle per font byte string as a contiguous fallback
  ## chain of 1..16 fonts. Returns an empty chain (fontCount == 0) on error;
  ## check with isValid.
  if datas.len < 1 or datas.len > TtfMaxFonts: return
  for d in datas:
    if d.len == 0: return
  result.datas = @datas
  result.fonts = newSeq[TtfFontRaw](datas.len)
  for i in 0 ..< datas.len:
    let rc =
      if checked:
        gk_ttf_init_index_checked(addr result.fonts[i],
          unsafeAddr result.datas[i][0], csize_t(result.datas[i].len), fontIndex)
      else:
        gk_ttf_init_index(addr result.fonts[i],
          unsafeAddr result.datas[i][0], csize_t(result.datas[i].len), fontIndex)
    if rc != 0:
      result.fonts = @[]
      result.datas = @[]
      return

proc isValid*(chain: TtfChain): bool =
  chain.fonts.len > 0 and chain.fonts.len <= TtfMaxFonts

proc fontCount*(chain: TtfChain): int = chain.fonts.len

proc ttfLineHeight*(chain: TtfChain, pixelHeight: cfloat): tuple[height: uint32, rc: int32] =
  if not chain.isValid: return (0'u32, -22'i32)
  var h: uint32
  let rc = gk_ttf_line_height(addr chain.fonts[0], pixelHeight, addr h)
  (h, rc)

proc measureTtfText*(chain: TtfChain, pixelHeight: cfloat,
                     text: string): tuple[width: uint32, rc: int32] =
  if not chain.isValid: return (0'u32, -22'i32)
  var width: uint32
  var textPtr: ptr uint8
  if text.len > 0:
    textPtr = cast[ptr uint8](unsafeAddr text[0])
  let rc = gk_ttf_measure_text_chain_utf8(addr chain.fonts[0],
    uint32(chain.fonts.len), pixelHeight, textPtr, csize_t(text.len), addr width)
  (width, rc)

proc drawTtfText*(canvas: var GeminiCanvas, chain: TtfChain, x, y: int32,
                  pixelHeight: cfloat, text: string, colorArgb: uint32): int32 =
  ## Alpha-blend shaped UTF-8 text onto the canvas. x,y are the top-left
  ## corner of the first typographic line box; color is ARGB.
  if not canvas.isValid or not chain.isValid: return -22
  var view = NativeCanvasView(width: canvas.width, height: canvas.height,
    stride: canvas.width, pixels: addr canvas.pixels[0],
    capacityPixels: csize_t(canvas.pixels.len))
  var textPtr: ptr uint8
  if text.len > 0:
    textPtr = cast[ptr uint8](unsafeAddr text[0])
  gk_canvas_draw_ttf_text_chain_utf8(addr view, addr chain.fonts[0],
    uint32(chain.fonts.len), x, y, pixelHeight, textPtr, csize_t(text.len),
    colorArgb)

proc ttfCacheClear*() =
  ## Release the process-global glyph and shaped-layout caches. Optional;
  ## the caches are bounded.
  gk_ttf_cache_clear_impl()
