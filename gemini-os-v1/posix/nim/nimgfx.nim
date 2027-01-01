import gemini

echo "NIMGFX:start"
let win = createContentWindow(130, 100, 96, 64, "Nim Gemini")
if not win.isValid:
  echo "NIMGFX:create-fail"
  quit(1)
var canvasPixels = newSeq[uint32](32 * 16)
var canvas = newCanvas(32, 16, canvasPixels)
if not canvas.isValid:
  echo "NIMGFX:canvas-init-fail"
  quit(1)
canvas.clear(0x3a3020'u32)
canvas.fillRect(-2, -2, 4, 4, 0x55aaee'u32)
canvas.drawRect(0, 0, 32, 16, 0xffffff'u32)
canvas.fillRect(3, 3, 22, 8, 0x16846b'u32)
canvas.setPixel(2, 2, 0xf0c040'u32)
if canvas.present(win) < 0 or win.drawString(6, 8, "Nim GUI", 0xffffff'u32) < 0:
  echo "NIMGFX:draw-fail"
  quit(1)
echo "NIMGFX:window"
var canvasReadback: array[9, uint32]
if win.readPixels(0, 0, 3, 3, addr canvasReadback[0]) < 0 or
   canvasReadback[0] != 0xffffff'u32 or canvasReadback[4] != 0x55aaee'u32 or
   canvasReadback[8] != 0xf0c040'u32:
  echo "NIMGFX:canvas-fail"
  quit(1)
echo "NIMGFX:canvas"

canvas.drawLine(5, 12, 10, 15, 0x0000ff'u32)
canvas.fillCircle(8, 12, 1, 0xff0000'u32)
let polygon = [
  GeminiCanvasPoint(x: 12, y: 10),
  GeminiCanvasPoint(x: 16, y: 10),
  GeminiCanvasPoint(x: 14, y: 14)]
var intersections = newSeq[int32](polygon.len)
if canvas.fillPolygon(polygon, intersections, 0x00ffff'u32) < 0:
  echo "NIMGFX:polygon-fail"
  quit(1)
canvas.drawPolygon([
  GeminiCanvasPoint(x: 23, y: 2),
  GeminiCanvasPoint(x: 27, y: 2),
  GeminiCanvasPoint(x: 27, y: 6),
  GeminiCanvasPoint(x: 23, y: 6)], 0xff00ff'u32)
canvas.drawEllipse(30, 5, 2, 1, 0xff00ff'u32)
canvas.setPixel(20, 12, 0x0000ff'u32)
canvas.blendPixel(20, 12, 0x80ff0000'u32)
canvas.setPixel(21, 12, 0x0000ff'u32)
let alphaBlit = [0x80ff0000'u32]
if canvas.blitRect(21, 12, alphaBlit, 1, 1, 1, 0, 0, 1, 1, true) < 0:
  echo "NIMGFX:blend-blit-fail"
  quit(1)
let paddedSprite = [
  0xabcdef'u32, 0x223344'u32, 0xdeadbeef'u32,
  0x556677'u32, 0x8899aa'u32, 0xdeadbeef'u32]
if canvas.blitRect(17, 10, paddedSprite, 2, 2, 3, 0, 0, 2, 2) < 0:
  echo "NIMGFX:blit-rect-fail"
  quit(1)
let sprite = [0x11aa22'u32, 0x223344'u32, 0x445566'u32, 0x667788'u32]
if canvas.blitScaled(22, 10, 4, 4, sprite, 2, 2, 2) < 0:
  echo "NIMGFX:sprite-fail"
  quit(1)
canvas.setPixel(27, 11, 0x0000ff'u32)
let alphaSprite = [0x80ff0000'u32]
if canvas.blitScaled(27, 10, 2, 2, alphaSprite, 1, 1, 1, true) < 0 or
    canvas.drawTextDefault(0, 8, "A", 0xffffffff'u32) < 0 or
    canvas.drawTextDefault(8, 8, "\xC3\xA9", 0xffff00ff'u32) < 0:
  echo "NIMGFX:blend-text-fail"
  quit(1)
var coverage = [255'u8]
var customFont = GeminiBitmapFont(
  firstChar: 90, glyphCount: 1, glyphWidth: 1, glyphHeight: 1,
  advanceX: 1, lineHeight: 1, rowStrideBytes: 1, glyphStrideBytes: 1,
  data: addr coverage[0], dataCapacity: 1, format: 0)
if canvas.drawText(customFont, 31, 14, "Z", 0xffffffff'u32) < 0:
  echo "NIMGFX:custom-text-fail"
  quit(1)
canvas.drawCircle(30, 11, 1, 0xffaa00'u32)
canvas.setPixel(29, 12, 0x0000ff'u32)
canvas.blendRect(29, 12, 1, 1, 0x8000ff00'u32)
var atomicScratch = newSeq[uint32](32 * 16)
if canvas.presentAtomic(win, 0, 0, atomicScratch) < 0:
  echo "NIMGFX:atomic-present-fail"
  quit(1)
var advanced: array[32 * 16, uint32]
if win.readPixels(0, 0, 32, 16, addr advanced[0]) < 0 or
    advanced[12 * 32 + 8] != 0xff0000'u32 or
    advanced[11 * 32 + 15] != 0x00ffff'u32 or
    advanced[12 * 32 + 20] != 0x80007f'u32 or
    advanced[12 * 32 + 21] != 0x80007f'u32 or
    advanced[11 * 32 + 18] != 0x8899aa'u32 or
    advanced[5 * 32 + 28] != 0xff00ff'u32 or
    advanced[2 * 32 + 23] != 0xff00ff'u32 or
    advanced[11 * 32 + 29] != 0xffaa00'u32 or
    advanced[12 * 32 + 29] != 0x00807f'u32 or
    advanced[14 * 32 + 31] != 0xffffff'u32 or
    advanced[11 * 32 + 23] != 0x11aa22'u32 or
    advanced[11 * 32 + 27] != 0x80007f'u32 or
    advanced[8 * 32 + 3] != 0xffffff'u32 or
    advanced[8 * 32 + 12] != 0xff00ff'u32 or
    advanced[14 * 32 + 8] != 0x0000ff'u32:
  echo "NIMGFX:advanced-fail"
  quit(1)
var partialScratch = newSeq[uint32](27 * 6)
if canvas.presentRectAtomic(win, 0, 40, 5, 10, 27, 6, partialScratch) < 0 or
    canvas.presentRect(win, 0, 30, 22, 10, 4, 4) < 0:
  echo "NIMGFX:partial-present-fail"
  quit(1)
var partialReadback: array[1, uint32]
if win.readPixels(3, 42, 1, 1, addr partialReadback[0]) < 0 or
    partialReadback[0] != 0xff0000'u32:
  echo "NIMGFX:partial-readback-fail"
  quit(1)
echo "NIMGFX:advanced"

var pixels = [0xcc4488'u32, 0x44cc88'u32, 0x44cc88'u32, 0xcc4488'u32]
if win.blit(8, 24, 2, 2, addr pixels[0]) < 0:
  echo "NIMGFX:blit-fail"
  quit(1)
var readback: array[4, uint32]
if win.readPixels(8, 24, 2, 2, addr readback[0]) < 0:
  echo "NIMGFX:read-fail"
  quit(1)
var pixelsOk = true
for i in 0..3:
  if (readback[i] and 0xffffff'u32) != pixels[i]:
    pixelsOk = false
if not pixelsOk:
  echo "NIMGFX:pixels-fail"
  quit(1)
echo "NIMGFX:pixels"

# Scalable TrueType text: load the test font, checked-init a single-font
# chain, measure, draw onto a private canvas and count ink.
let fontBytes = readFileBytes("/APPS/VERDANA.TTF")
if fontBytes.len < 1000:
  echo "NIMGFX:ttf-load-fail"
  quit(1)
if validateTtf(fontBytes) != 0:
  echo "NIMGFX:ttf-validate-fail"
  quit(1)
let chain = initTtfChain([fontBytes])
if not chain.isValid:
  echo "NIMGFX:ttf-init-fail"
  quit(1)
let (measured, rcMeasure) = chain.measureTtfText(12.0, "Ttf7")
let (lineHeight, rcLine) = chain.ttfLineHeight(12.0)
if rcMeasure != 0 or rcLine != 0 or measured == 0 or lineHeight == 0:
  echo "NIMGFX:ttf-measure-fail"
  quit(1)
var ttfPixels = newSeq[uint32](64 * 20)
var ttfCanvas = newCanvas(64, 20, ttfPixels)
if not ttfCanvas.isValid:
  echo "NIMGFX:ttf-canvas-fail"
  quit(1)
if ttfCanvas.drawTtfText(chain, 1, 1, 12.0, "Ttf7", 0xffffffff'u32) < 0:
  echo "NIMGFX:ttf-draw-fail"
  quit(1)
if ttfCanvas.present(win, 16, 42) < 0:
  echo "NIMGFX:ttf-present-fail"
  quit(1)
var ink = 0
for p in ttfCanvas.pixels:
  if p != 0'u32: ink.inc
if ink < 10:
  echo "NIMGFX:ttf-ink-fail"
  quit(1)
echo "NIMGFX:ttf"

discard win.setTitle("Nim Gemini 1.3")
discard beep(880)
sleepMs(30)
discard beep(0)
echo "NIMGFX:done"
