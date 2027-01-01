@_silgen_name("gemini_canvas_demo_buffer")
private func geminiCanvasDemoBuffer() -> UnsafeMutablePointer<UInt32>
@_silgen_name("gemini_canvas_demo_triangle")
private func geminiCanvasDemoTriangle() -> UnsafeMutablePointer<GeminiCanvasPoint>
@_silgen_name("gemini_canvas_demo_outline")
private func geminiCanvasDemoOutline() -> UnsafeMutablePointer<GeminiCanvasPoint>
@_silgen_name("gemini_canvas_demo_intersections")
private func geminiCanvasDemoIntersections() -> UnsafeMutablePointer<Int32>
@_silgen_name("gemini_canvas_demo_padded_sprite")
private func geminiCanvasDemoPaddedSprite() -> UnsafeMutablePointer<UInt32>
@_silgen_name("gemini_canvas_demo_sprite")
private func geminiCanvasDemoSprite() -> UnsafeMutablePointer<UInt32>
@_silgen_name("gemini_canvas_demo_blit_pixels")
private func geminiCanvasDemoBlitPixels() -> UnsafeMutablePointer<UInt32>
@_silgen_name("gemini_canvas_demo_argb_sprite")
private func geminiCanvasDemoArgbSprite() -> UnsafeMutablePointer<UInt32>
@_silgen_name("gemini_canvas_demo_partial_scratch")
private func geminiCanvasDemoPartialScratch() -> UnsafeMutablePointer<UInt32>
@_silgen_name("gemini_canvas_demo_coverage")
private func geminiCanvasDemoCoverage() -> UnsafeMutablePointer<UInt8>
@_silgen_name("gemini_swift_font_data")
private func geminiSwiftFontData() -> UnsafeMutablePointer<UInt8>
@_silgen_name("gemini_swift_font_size")
private func geminiSwiftFontSize() -> UInt32
@_silgen_name("gemini_swift_load_font")
private func geminiSwiftLoadFont() -> UInt32
@_silgen_name("gemini_swift_ttf_storage")
private func geminiSwiftTtfStorage() -> UnsafeMutablePointer<UInt32>
@_silgen_name("gemini_swift_ttf_canvas")
private func geminiSwiftTtfCanvas() -> UnsafeMutablePointer<UInt32>

@_cdecl("gemini_swift_main")
public func swiftMain() -> Int32 {
    Gemini.write("SWIFTGFX:start\n")
    let win = GeminiWindow.createContent(x: 150, y: 100, width: 96, height: 64, title: "Swift Gemini")
    if !win.isValid {
        Gemini.write("SWIFTGFX:create-fail\n")
        return 1
    }
    let canvasPixels = UnsafeMutableBufferPointer(
        start: geminiCanvasDemoBuffer(), count: 32 * 16)
    guard var canvas = GeminiCanvas(width: 32, height: 16, pixels: canvasPixels) else {
        Gemini.write("SWIFTGFX:canvas-init-fail\n")
        return 1
    }
    canvas.clear(0x203a20)
    canvas.fillRect(x: -2, y: -2, width: 4, height: 4, color: 0x55aaee)
    canvas.drawRect(x: 0, y: 0, width: 32, height: 16, color: 0xffffff)
    canvas.fillRect(x: 3, y: 3, width: 22, height: 8, color: 0x16846b)
    canvas.setPixel(x: 2, y: 2, color: 0xf0c040)
    if canvas.present(to: win) < 0 ||
       win.drawString(x: 6, y: 8, text: "Swift GUI", color: 0xffffff) < 0 {
        Gemini.write("SWIFTGFX:draw-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:window\n")
    let canvasReadOK = win.readPixels(x: 0, y: 0, width: 3, height: 3,
                                      pixels: canvasPixels.baseAddress!) >= 0
    if !canvasReadOK {
        Gemini.write("SWIFTGFX:canvas-read-fail\n")
        return 1
    }
    if canvasPixels[0] != 0xffffff || canvasPixels[4] != 0x55aaee ||
       canvasPixels[8] != 0xf0c040 {
        Gemini.write("SWIFTGFX:canvas-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:canvas\n")
    canvas.clear(0x203a20)
    Gemini.write("SWIFTGFX:advanced-start\n")

    canvas.drawLine(x0: 5, y0: 12, x1: 10, y1: 15, color: 0x0000ff)
    canvas.fillCircle(cx: 8, cy: 12, radius: 1, color: 0xff0000)
    Gemini.write("SWIFTGFX:line-circle\n")
    let polygon = UnsafeBufferPointer(start: geminiCanvasDemoTriangle(), count: 3)
    Gemini.write("SWIFTGFX:polygon-data\n")
    let intersections = UnsafeMutableBufferPointer(
        start: geminiCanvasDemoIntersections(), count: 3)
    Gemini.write("SWIFTGFX:polygon-scratch\n")
    if canvas.fillPolygon(polygon, intersections: intersections, color: 0x00ffff) < 0 {
        Gemini.write("SWIFTGFX:polygon-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:shapes\n")
    let outline = UnsafeBufferPointer(start: geminiCanvasDemoOutline(), count: 4)
    _ = canvas.drawPolygon(outline, color: 0xff00ff)
    canvas.drawEllipse(cx: 30, cy: 5, rx: 2, ry: 1, color: 0xff00ff)
    canvas.setPixel(x: 20, y: 12, color: 0x0000ff)
    canvas.blendPixel(x: 20, y: 12, argb: 0x80ff0000)
    canvas.setPixel(x: 21, y: 12, color: 0x0000ff)
    let alphaSprite = UnsafeBufferPointer(start: geminiCanvasDemoArgbSprite(), count: 1)
    if canvas.blitRect(x: 21, y: 12, source: alphaSprite,
                       sourceWidth: 1, sourceHeight: 1, sourceStride: 1,
                       srcX: 0, srcY: 0, width: 1, height: 1, blend: true) < 0 {
        Gemini.write("SWIFTGFX:blend-blit-fail\n")
        return 1
    }
    let paddedSprite = UnsafeBufferPointer(
        start: geminiCanvasDemoPaddedSprite(), count: 6)
    if canvas.blitRect(x: 17, y: 10, source: paddedSprite,
                       sourceWidth: 2, sourceHeight: 2, sourceStride: 3,
                       srcX: 0, srcY: 0, width: 2, height: 2) < 0 {
        Gemini.write("SWIFTGFX:blit-rect-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:blit-rect\n")
    let sprite = UnsafeBufferPointer(start: geminiCanvasDemoSprite(), count: 4)
    if canvas.blitScaled(x: 22, y: 10, width: 4, height: 4, source: sprite,
                         sourceWidth: 2, sourceHeight: 2, sourceStride: 2) < 0 {
        Gemini.write("SWIFTGFX:sprite-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:scaled-sprite\n")
    canvas.setPixel(x: 27, y: 11, color: 0x0000ff)
    if canvas.blitScaled(x: 27, y: 10, width: 2, height: 2,
                         source: alphaSprite, sourceWidth: 1,
                         sourceHeight: 1, sourceStride: 1, blend: true) < 0 ||
       canvas.drawTextDefault(x: 0, y: 8, text: "A", colorArgb: 0xffffffff) < 0 ||
       canvas.drawTextDefault(x: 8, y: 8, text: "\u{00E9}",
                              colorArgb: 0xffff00ff) < 0 {
        Gemini.write("SWIFTGFX:blend-text-fail\n")
        return 1
    }
    let coverage = geminiCanvasDemoCoverage()
    let customFont = GeminiBitmapFont(
        firstChar: 90, glyphCount: 1, glyphWidth: 1, glyphHeight: 1,
        advanceX: 1, lineHeight: 1, rowStrideBytes: 1,
        glyphStrideBytes: 1, data: UnsafePointer(coverage),
        dataCapacity: 1, format: 0)
    let customTextStatus = canvas.drawText(font: customFont, x: 31, y: 14,
                                          text: "Z", colorArgb: 0xffffffff)
    if customTextStatus < 0 {
        Gemini.write("SWIFTGFX:custom-text-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:text\n")
    canvas.drawCircle(cx: 30, cy: 11, radius: 1, color: 0xffaa00)
    canvas.setPixel(x: 29, y: 12, color: 0x0000ff)
    canvas.blendRect(x: 29, y: 12, width: 1, height: 1, argb: 0x8000ff00)
    let noScratch = UnsafeMutableBufferPointer<UInt32>(start: nil, count: 0)
    if canvas.presentAtomic(to: win, scratch: noScratch) < 0 {
        Gemini.write("SWIFTGFX:atomic-present-fail\n")
        return 1
    }
    let partialScratch = UnsafeMutableBufferPointer(
        start: geminiCanvasDemoPartialScratch(), count: 27 * 6)
    if canvas.presentRectAtomic(to: win, x: 0, y: 40, srcX: 5, srcY: 10,
                                width: 27, height: 6, scratch: partialScratch) < 0 ||
       canvas.presentRect(to: win, x: 0, y: 30, srcX: 22, srcY: 10,
                          width: 4, height: 4) < 0 {
        Gemini.write("SWIFTGFX:partial-present-fail\n")
        return 1
    }
    if win.readPixels(x: 0, y: 0, width: 32, height: 16,
                      pixels: canvasPixels.baseAddress!) < 0 ||
       canvasPixels[12 * 32 + 8] != 0xff0000 ||
       canvasPixels[11 * 32 + 15] != 0x00ffff ||
       canvasPixels[12 * 32 + 20] != 0x80007f ||
       canvasPixels[12 * 32 + 21] != 0x80007f ||
       canvasPixels[11 * 32 + 18] != 0x8899aa ||
       canvasPixels[5 * 32 + 28] != 0xff00ff ||
       canvasPixels[2 * 32 + 23] != 0xff00ff ||
       canvasPixels[11 * 32 + 29] != 0xffaa00 ||
       canvasPixels[12 * 32 + 29] != 0x00807f ||
       canvasPixels[14 * 32 + 31] != 0xffffff ||
       canvasPixels[11 * 32 + 23] != 0x11aa22 ||
       canvasPixels[11 * 32 + 27] != 0x80007f ||
       canvasPixels[8 * 32 + 3] != 0xffffff ||
       canvasPixels[8 * 32 + 12] != 0xff00ff ||
       canvasPixels[14 * 32 + 8] != 0x0000ff {
        Gemini.write("SWIFTGFX:advanced-fail\n")
        return 1
    }
    if win.readPixels(x: 3, y: 42, width: 1, height: 1,
                      pixels: canvasPixels.baseAddress!) < 0 ||
       canvasPixels[0] != 0xff0000 {
        Gemini.write("SWIFTGFX:partial-readback-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:advanced\n")

    let pixels = geminiCanvasDemoBlitPixels()
    if win.blit(x: 8, y: 24, width: 2, height: 2, pixels: pixels) < 0 {
        Gemini.write("SWIFTGFX:blit-fail\n")
        return 1
    }
    if win.readPixels(x: 8, y: 24, width: 2, height: 2,
                      pixels: canvasPixels.baseAddress!) < 0 {
        Gemini.write("SWIFTGFX:read-fail\n")
        return 1
    }
    for i in 0..<4 {
        if (canvasPixels[i] & 0xffffff) != pixels[i] {
            Gemini.write("SWIFTGFX:pixels-fail\n")
            return 1
        }
    }
    Gemini.write("SWIFTGFX:pixels\n")
    // Scalable TrueType text: the C runtime loads the test font into a
    // static buffer; checked-init one handle, measure, draw, count ink.
    let fontSize = geminiSwiftLoadFont()
    if fontSize < 1000 {
        Gemini.write("SWIFTGFX:ttf-load-fail\n")
        return 1
    }
    let fontData = geminiSwiftFontData()
    if GeminiTtf.validate(data: fontData, count: UInt(fontSize)) != 0 {
        Gemini.write("SWIFTGFX:ttf-validate-fail\n")
        return 1
    }
    let storage = UnsafeMutableBufferPointer(
        start: geminiSwiftTtfStorage(), count: GeminiTtf.storageWords)
    if GeminiTtf.initFont(storage: storage, data: fontData,
                          count: UInt(fontSize)) != 0 {
        Gemini.write("SWIFTGFX:ttf-init-fail\n")
        return 1
    }
    let fonts = UnsafePointer(geminiSwiftTtfStorage())
    let (lineHeight, rcLine) = GeminiTtf.lineHeight(fonts: fonts, pixelHeight: 12.0)
    let (measured, rcMeasure) = GeminiTtf.measure(
        fonts: fonts, fontCount: 1, pixelHeight: 12.0, text: "Ttf7")
    if rcLine != 0 || rcMeasure != 0 || lineHeight == 0 || measured == 0 {
        Gemini.write("SWIFTGFX:ttf-measure-fail\n")
        return 1
    }
    let ttfBuffer = UnsafeMutableBufferPointer(
        start: geminiSwiftTtfCanvas(), count: 64 * 20)
    guard var ttfCanvas = GeminiCanvas(width: 64, height: 20, pixels: ttfBuffer) else {
        Gemini.write("SWIFTGFX:ttf-canvas-fail\n")
        return 1
    }
    ttfCanvas.clear(0)
    if ttfCanvas.drawTtfText(fonts: fonts, fontCount: 1, x: 1, y: 1,
                             pixelHeight: 12.0, text: "Ttf7",
                             colorArgb: 0xffffffff) < 0 {
        Gemini.write("SWIFTGFX:ttf-draw-fail\n")
        return 1
    }
    if ttfCanvas.present(to: win, x: 16, y: 42) < 0 {
        Gemini.write("SWIFTGFX:ttf-present-fail\n")
        return 1
    }
    var ink = 0
    for i in 0..<(64 * 20) {
        if ttfBuffer[i] != 0 { ink += 1 }
    }
    if ink < 10 {
        Gemini.write("SWIFTGFX:ttf-ink-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:ttf\n")

    _ = win.setTitle("Swift Gemini 1.3")
    _ = Gemini.beep(880)
    Gemini.sleepMS(30)
    _ = Gemini.beep(0)
    Gemini.write("SWIFTGFX:done\n")
    return 0
}
