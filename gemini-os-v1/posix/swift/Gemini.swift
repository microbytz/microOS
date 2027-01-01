@_silgen_name("gemini_write")
private func geminiWrite(_ bytes: UnsafePointer<UInt8>, _ count: Int32)
@_silgen_name("gemini_gui_win_create")
private func geminiGuiWindowCreate(_ x: Int32, _ y: Int32, _ width: UInt32, _ height: UInt32, _ title: UnsafePointer<UInt8>) -> UInt32
@_silgen_name("gemini_gui_win_create_content")
private func geminiGuiWindowCreateContent(_ x: Int32, _ y: Int32, _ width: UInt32, _ height: UInt32, _ title: UnsafePointer<UInt8>) -> UInt32
@_silgen_name("gemini_gui_fill_rect")
private func geminiGuiFillRect(_ win: UInt32, _ x: Int32, _ y: Int32, _ width: UInt32, _ height: UInt32, _ color: UInt32) -> Int32
@_silgen_name("gemini_gui_draw_string")
private func geminiGuiDrawString(_ win: UInt32, _ x: Int32, _ y: Int32, _ text: UnsafePointer<UInt8>, _ color: UInt32) -> Int32
@_silgen_name("gemini_gui_set_pixel")
private func geminiGuiSetPixel(_ win: UInt32, _ x: Int32, _ y: Int32, _ color: UInt32) -> Int32
@_silgen_name("gemini_gui_blit")
private func geminiGuiBlit(_ win: UInt32, _ x: Int32, _ y: Int32, _ width: UInt32, _ height: UInt32, _ pixels: UnsafePointer<UInt32>) -> Int32
@_silgen_name("gemini_gui_read_pixels")
private func geminiGuiReadPixels(_ win: UInt32, _ x: Int32, _ y: Int32, _ width: UInt32, _ height: UInt32, _ pixels: UnsafeMutablePointer<UInt32>) -> Int32
@_silgen_name("gemini_gui_set_title")
private func geminiGuiSetTitle(_ win: UInt32, _ title: UnsafePointer<UInt8>) -> Int32
@_silgen_name("gemini_gui_set_geometry")
private func geminiGuiSetGeometry(_ win: UInt32, _ x: Int32, _ y: Int32, _ width: UInt32, _ height: UInt32) -> Int32
@_silgen_name("gemini_gui_set_content_geometry")
private func geminiGuiSetContentGeometry(_ win: UInt32, _ x: Int32, _ y: Int32, _ width: UInt32, _ height: UInt32) -> Int32
@_silgen_name("gemini_gui_win_state")
private func geminiGuiWindowState(_ win: UInt32, _ operation: UInt32) -> Int32
@_silgen_name("gemini_gui_ticks")
private func geminiGuiTicks() -> UInt32
@_silgen_name("gemini_gui_sleep_ms")
private func geminiGuiSleepMS(_ ms: UInt32)
@_silgen_name("gemini_gui_beep")
private func geminiGuiBeep(_ freqHz: UInt32) -> Int32

public struct GeminiWindow {
    public let raw: UInt32

    public static func create(x: Int32, y: Int32, width: UInt32, height: UInt32, title: StaticString) -> GeminiWindow {
        GeminiWindow(raw: geminiGuiWindowCreate(x, y, width, height, title.utf8Start))
    }

    public static func createContent(x: Int32, y: Int32, width: UInt32, height: UInt32, title: StaticString) -> GeminiWindow {
        GeminiWindow(raw: geminiGuiWindowCreateContent(x, y, width, height, title.utf8Start))
    }

    public var isValid: Bool { raw != 0 }

    public func fillRect(x: Int32, y: Int32, width: UInt32, height: UInt32, color: UInt32) -> Int32 {
        geminiGuiFillRect(raw, x, y, width, height, color)
    }

    public func drawString(x: Int32, y: Int32, text: StaticString, color: UInt32) -> Int32 {
        geminiGuiDrawString(raw, x, y, text.utf8Start, color)
    }

    public func setPixel(x: Int32, y: Int32, color: UInt32) -> Int32 {
        geminiGuiSetPixel(raw, x, y, color)
    }

    public func blit(x: Int32, y: Int32, width: UInt32, height: UInt32, pixels: UnsafePointer<UInt32>) -> Int32 {
        geminiGuiBlit(raw, x, y, width, height, pixels)
    }

    public func readPixels(x: Int32, y: Int32, width: UInt32, height: UInt32, pixels: UnsafeMutablePointer<UInt32>) -> Int32 {
        geminiGuiReadPixels(raw, x, y, width, height, pixels)
    }

    public func setTitle(_ title: StaticString) -> Int32 {
        geminiGuiSetTitle(raw, title.utf8Start)
    }

    public func setGeometry(x: Int32, y: Int32, width: UInt32, height: UInt32) -> Int32 {
        geminiGuiSetGeometry(raw, x, y, width, height)
    }

    public func setContentGeometry(x: Int32, y: Int32, width: UInt32, height: UInt32) -> Int32 {
        geminiGuiSetContentGeometry(raw, x, y, width, height)
    }

    public func state(_ operation: UInt32) -> Int32 {
        geminiGuiWindowState(raw, operation)
    }
}

@frozen public struct GeminiCanvasPoint {
    public var x: Int32
    public var y: Int32
    public init(x: Int32, y: Int32) { self.x = x; self.y = y }
}

/// Caller-owned bitmap font descriptor matching the SDK font layout.
@frozen public struct GeminiBitmapFont {
    public var firstChar, glyphCount, glyphWidth, glyphHeight: UInt32
    public var advanceX, lineHeight, rowStrideBytes, glyphStrideBytes: UInt32
    public var data: UnsafePointer<UInt8>
    public var dataCapacity: UInt
    public var format: UInt32

    public init(firstChar: UInt32, glyphCount: UInt32, glyphWidth: UInt32,
                glyphHeight: UInt32, advanceX: UInt32, lineHeight: UInt32,
                rowStrideBytes: UInt32, glyphStrideBytes: UInt32,
                data: UnsafePointer<UInt8>, dataCapacity: UInt,
                format: UInt32) {
        self.firstChar = firstChar
        self.glyphCount = glyphCount
        self.glyphWidth = glyphWidth
        self.glyphHeight = glyphHeight
        self.advanceX = advanceX
        self.lineHeight = lineHeight
        self.rowStrideBytes = rowStrideBytes
        self.glyphStrideBytes = glyphStrideBytes
        self.data = data
        self.dataCapacity = dataCapacity
        self.format = format
    }
}

@frozen @usableFromInline struct NativeCanvasView {
    @usableFromInline var width, height, stride: UInt32
    @usableFromInline var pixels: UnsafeMutablePointer<UInt32>
    @usableFromInline var capacityPixels: UInt
}

@frozen @usableFromInline struct NativeCanvasRequest {
    @usableFromInline var op: UInt32
    @usableFromInline var a: (Int32, Int32, Int32, Int32, Int32, Int32, Int32, Int32)
    @usableFromInline var u: (UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32)
    @usableFromInline var source: UnsafePointer<UInt32>?
    @usableFromInline var sourceWidth, sourceHeight, sourceStride: UInt32
    @usableFromInline var sourceCapacity: UInt
    @usableFromInline var points: UnsafePointer<GeminiCanvasPoint>?
    @usableFromInline var pointCount: UInt
    @usableFromInline var intersections: UnsafeMutablePointer<Int32>?
    @usableFromInline var intersectionCapacity: UInt
    @usableFromInline var font: UnsafePointer<GeminiBitmapFont>?
    @usableFromInline var text: UnsafePointer<UInt8>?
    @usableFromInline var textLength: UInt
    @usableFromInline var color: UInt32
    @usableFromInline var window: UnsafeMutableRawPointer?
    @usableFromInline var presentScratch: UnsafeMutablePointer<UInt32>?
    @usableFromInline var presentScratchCapacity: UInt
}

@_silgen_name("gk_canvas_bridge_dispatch")
private func geminiCanvasBridgeDispatch(
    _ canvas: UnsafeMutablePointer<NativeCanvasView>,
    _ request: UnsafePointer<NativeCanvasRequest>) -> Int32

/// Packed RGB canvas. The caller must keep the supplied pixel buffer alive.
public struct GeminiCanvas {
    public let width: UInt32
    public let height: UInt32
    private var storage: UnsafeMutableBufferPointer<UInt32>

    public init?(width: UInt32, height: UInt32,
                 pixels: UnsafeMutableBufferPointer<UInt32>) {
        let area = UInt64(width) * UInt64(height)
        if width == 0 || height == 0 || width > 0xffff || height > 0xffff ||
            area > 4_194_304 || area > UInt64(Int32.max) ||
            area > UInt64(pixels.count) || pixels.baseAddress == nil {
            return nil
        }
        self.width = width
        self.height = height
        self.storage = UnsafeMutableBufferPointer(start: pixels.baseAddress,
                                                  count: Int(area))
    }

    private static func makeRequest(_ op: UInt32, _ color: UInt32) -> NativeCanvasRequest {
        NativeCanvasRequest(op: op, a: (0, 0, 0, 0, 0, 0, 0, 0),
            u: (0, 0, 0, 0, 0, 0, 0, 0), source: nil,
            sourceWidth: 0, sourceHeight: 0, sourceStride: 0, sourceCapacity: 0,
            points: nil, pointCount: 0, intersections: nil,
            intersectionCapacity: 0, font: nil, text: nil, textLength: 0,
            color: color, window: nil, presentScratch: nil,
            presentScratchCapacity: 0)
    }

    private mutating func dispatch(_ request: inout NativeCanvasRequest) -> Int32 {
        guard let base = storage.baseAddress else { return -22 }
        var view = NativeCanvasView(width: width, height: height, stride: width,
                                    pixels: base, capacityPixels: UInt(storage.count))
        return withUnsafeMutablePointer(to: &view) { viewPointer in
            withUnsafePointer(to: &request) { requestPointer in
                geminiCanvasBridgeDispatch(viewPointer, requestPointer)
            }
        }
    }

    public mutating func clear(_ color: UInt32) {
        var request = Self.makeRequest(1, color)
        _ = dispatch(&request)
    }

    public mutating func setPixel(x: Int32, y: Int32, color: UInt32) {
        var request = Self.makeRequest(2, color)
        request.a.0 = x; request.a.1 = y
        _ = dispatch(&request)
    }

    public mutating func fillRect(x: Int32, y: Int32, width: UInt32,
                                  height: UInt32, color: UInt32) {
        var request = Self.makeRequest(3, color)
        request.a.0 = x; request.a.1 = y
        request.u.0 = width; request.u.1 = height
        _ = dispatch(&request)
    }

    public mutating func drawRect(x: Int32, y: Int32, width: UInt32,
                                  height: UInt32, color: UInt32) {
        var request = Self.makeRequest(4, color)
        request.a.0 = x; request.a.1 = y
        request.u.0 = width; request.u.1 = height
        _ = dispatch(&request)
    }

    public mutating func drawLine(x0: Int32, y0: Int32, x1: Int32,
                                  y1: Int32, color: UInt32) {
        var request = Self.makeRequest(5, color)
        request.a.0 = x0; request.a.1 = y0
        request.a.2 = x1; request.a.3 = y1
        _ = dispatch(&request)
    }

    public mutating func fillEllipse(cx: Int32, cy: Int32, rx: UInt32,
                                     ry: UInt32, color: UInt32) {
        var request = Self.makeRequest(6, color)
        request.a.0 = cx; request.a.1 = cy
        request.u.0 = rx; request.u.1 = ry
        _ = dispatch(&request)
    }

    public mutating func drawEllipse(cx: Int32, cy: Int32, rx: UInt32,
                                     ry: UInt32, color: UInt32) {
        var request = Self.makeRequest(7, color)
        request.a.0 = cx; request.a.1 = cy
        request.u.0 = rx; request.u.1 = ry
        _ = dispatch(&request)
    }

    public mutating func fillCircle(cx: Int32, cy: Int32, radius: UInt32,
                                    color: UInt32) {
        fillEllipse(cx: cx, cy: cy, rx: radius, ry: radius, color: color)
    }

    public mutating func drawCircle(cx: Int32, cy: Int32, radius: UInt32,
                                    color: UInt32) {
        drawEllipse(cx: cx, cy: cy, rx: radius, ry: radius, color: color)
    }

    public mutating func drawPolygon(_ points: [GeminiCanvasPoint],
                                     color: UInt32) -> Int32 {
        return points.withUnsafeBufferPointer {
            drawPolygon($0, color: color)
        }
    }

    public mutating func drawPolygon(
            _ points: UnsafeBufferPointer<GeminiCanvasPoint>,
            color: UInt32) -> Int32 {
        var request = Self.makeRequest(8, color)
        request.points = points.baseAddress
        request.pointCount = UInt(points.count)
        return dispatch(&request)
    }

    public mutating func fillPolygon(_ points: [GeminiCanvasPoint],
                                     intersections: inout [Int32],
                                     color: UInt32) -> Int32 {
        return points.withUnsafeBufferPointer { pointBuffer in
            intersections.withUnsafeMutableBufferPointer { scratch in
                fillPolygon(pointBuffer, intersections: scratch, color: color)
            }
        }
    }

    public mutating func fillPolygon(
            _ points: UnsafeBufferPointer<GeminiCanvasPoint>,
            intersections: UnsafeMutableBufferPointer<Int32>,
            color: UInt32) -> Int32 {
        var request = Self.makeRequest(9, color)
        request.points = points.baseAddress
        request.pointCount = UInt(points.count)
        request.intersections = intersections.baseAddress
        request.intersectionCapacity = UInt(intersections.count)
        return dispatch(&request)
    }

    public mutating func blendPixel(x: Int32, y: Int32, argb: UInt32) {
        var request = Self.makeRequest(10, argb)
        request.a.0 = x; request.a.1 = y
        _ = dispatch(&request)
    }

    public mutating func blendRect(x: Int32, y: Int32, width: UInt32,
                                   height: UInt32, argb: UInt32) {
        var request = Self.makeRequest(11, argb)
        request.a.0 = x; request.a.1 = y
        request.u.0 = width; request.u.1 = height
        _ = dispatch(&request)
    }

    public mutating func blitRect(x: Int32, y: Int32, source: [UInt32],
                                  sourceWidth: UInt32, sourceHeight: UInt32,
                                  sourceStride: UInt32, srcX: Int32, srcY: Int32,
                                  width: UInt32, height: UInt32,
                                  blend: Bool = false) -> Int32 {
        return source.withUnsafeBufferPointer { buffer in
            blitRect(x: x, y: y, source: buffer, sourceWidth: sourceWidth,
                     sourceHeight: sourceHeight, sourceStride: sourceStride,
                     srcX: srcX, srcY: srcY, width: width, height: height,
                     blend: blend)
        }
    }

    public mutating func blitRect(x: Int32, y: Int32,
                                  source: UnsafeBufferPointer<UInt32>,
                                  sourceWidth: UInt32, sourceHeight: UInt32,
                                  sourceStride: UInt32, srcX: Int32, srcY: Int32,
                                  width: UInt32, height: UInt32,
                                  blend: Bool = false) -> Int32 {
        var request = Self.makeRequest(blend ? 13 : 12, 0)
        request.a.0 = x; request.a.1 = y
        request.a.2 = srcX; request.a.3 = srcY
        request.u.0 = width; request.u.1 = height
        request.sourceWidth = sourceWidth
        request.sourceHeight = sourceHeight
        request.sourceStride = sourceStride
        request.sourceCapacity = UInt(source.count)
        request.source = source.baseAddress
        return dispatch(&request)
    }

    public mutating func blitScaled(x: Int32, y: Int32, width: UInt32,
                                    height: UInt32, source: [UInt32],
                                    sourceWidth: UInt32, sourceHeight: UInt32,
                                    sourceStride: UInt32,
                                    blend: Bool = false) -> Int32 {
        return source.withUnsafeBufferPointer { buffer in
            blitScaled(x: x, y: y, width: width, height: height,
                       source: buffer, sourceWidth: sourceWidth,
                       sourceHeight: sourceHeight, sourceStride: sourceStride,
                       blend: blend)
        }
    }

    public mutating func blitScaled(x: Int32, y: Int32, width: UInt32,
                                    height: UInt32,
                                    source: UnsafeBufferPointer<UInt32>,
                                    sourceWidth: UInt32, sourceHeight: UInt32,
                                    sourceStride: UInt32,
                                    blend: Bool = false) -> Int32 {
        var request = Self.makeRequest(blend ? 15 : 14, 0)
        request.a.0 = x; request.a.1 = y
        request.u.0 = width; request.u.1 = height
        request.sourceWidth = sourceWidth
        request.sourceHeight = sourceHeight
        request.sourceStride = sourceStride
        request.sourceCapacity = UInt(source.count)
        request.source = source.baseAddress
        return dispatch(&request)
    }

    public mutating func drawTextDefault(x: Int32, y: Int32,
                                         text: StaticString,
                                         colorArgb: UInt32) -> Int32 {
        var request = Self.makeRequest(17, colorArgb)
        request.a.0 = x; request.a.1 = y
        request.text = text.utf8Start
        request.textLength = UInt(text.utf8CodeUnitCount)
        return dispatch(&request)
    }

    public mutating func drawText(font: GeminiBitmapFont, x: Int32, y: Int32,
                                  text: StaticString, colorArgb: UInt32) -> Int32 {
        var request = Self.makeRequest(16, colorArgb)
        request.a.0 = x; request.a.1 = y
        request.text = text.utf8Start
        request.textLength = UInt(text.utf8CodeUnitCount)
        return withUnsafePointer(to: font) { fontPointer in
            request.font = fontPointer
            return dispatch(&request)
        }
    }

    public mutating func presentRect(to window: GeminiWindow, x: Int32, y: Int32,
                                     srcX: Int32, srcY: Int32,
                                     width: UInt32, height: UInt32) -> Int32 {
        var request = Self.makeRequest(19, 0)
        request.a.0 = x; request.a.1 = y
        request.a.2 = srcX; request.a.3 = srcY
        request.u.0 = width; request.u.1 = height
        request.window = UnsafeMutableRawPointer(bitPattern: UInt(window.raw))
        return dispatch(&request)
    }

    public mutating func presentRectAtomic(to window: GeminiWindow,
                                           x: Int32, y: Int32,
                                           srcX: Int32, srcY: Int32,
                                           width: UInt32, height: UInt32,
                                           scratch: inout [UInt32]) -> Int32 {
        return scratch.withUnsafeMutableBufferPointer { buffer in
            presentRectAtomic(to: window, x: x, y: y, srcX: srcX, srcY: srcY,
                              width: width, height: height, scratch: buffer)
        }
    }

    public mutating func presentRectAtomic(to window: GeminiWindow,
                                           x: Int32, y: Int32,
                                           srcX: Int32, srcY: Int32,
                                           width: UInt32, height: UInt32,
                                           scratch: UnsafeMutableBufferPointer<UInt32>) -> Int32 {
        var request = Self.makeRequest(21, 0)
        request.a.0 = x; request.a.1 = y
        request.a.2 = srcX; request.a.3 = srcY
        request.u.0 = width; request.u.1 = height
        request.window = UnsafeMutableRawPointer(bitPattern: UInt(window.raw))
        request.presentScratch = scratch.baseAddress
        request.presentScratchCapacity = UInt(scratch.count)
        return dispatch(&request)
    }

    public mutating func present(to window: GeminiWindow,
                                 x: Int32 = 0, y: Int32 = 0) -> Int32 {
        var request = Self.makeRequest(18, 0)
        request.a.0 = x; request.a.1 = y
        request.window = UnsafeMutableRawPointer(bitPattern: UInt(window.raw))
        return dispatch(&request)
    }

    public mutating func presentAtomic(to window: GeminiWindow,
                                       x: Int32 = 0, y: Int32 = 0,
                                       scratch: inout [UInt32]) -> Int32 {
        return scratch.withUnsafeMutableBufferPointer { buffer in
            presentAtomic(to: window, x: x, y: y, scratch: buffer)
        }
    }

    public mutating func presentAtomic(to window: GeminiWindow,
                                       x: Int32 = 0, y: Int32 = 0,
                                       scratch: UnsafeMutableBufferPointer<UInt32>) -> Int32 {
        var request = Self.makeRequest(20, 0)
        request.a.0 = x; request.a.1 = y
        request.window = UnsafeMutableRawPointer(bitPattern: UInt(window.raw))
        request.presentScratch = scratch.baseAddress
        request.presentScratchCapacity = UInt(scratch.count)
        return dispatch(&request)
    }
}

public enum Gemini {
    public static func ticks() -> UInt32 { geminiGuiTicks() }
    public static func sleepMS(_ ms: UInt32) { geminiGuiSleepMS(ms) }
    public static func beep(_ freqHz: UInt32) -> Int32 { geminiGuiBeep(freqHz) }

    public static func write(_ text: StaticString) {
        geminiWrite(text.utf8Start, Int32(text.utf8CodeUnitCount))
    }

    public static func writePositive(_ value: Int32) {
        if value < 0 { return }
        if value >= 10 { writePositive(value / 10) }
        let digits: StaticString = "0123456789"
        geminiWrite(digits.utf8Start.advanced(by: Int(value % 10)), 1)
    }
}


// MARK: - Scalable TrueType text
//
// Direct FFI to sdk/truetype.c mirroring sdk/include/gemini/truetype.h,
// following the same caller-owns-everything pattern as GeminiCanvas: font
// handle storage, font bytes and pixel buffers are all caller-allocated and
// must stay alive and unmodified while in use. Handles are value storage
// and need no destroy. Cache keys are initialization counters rather than
// addresses, so handle storage may move safely. Checked initialization
// validates untrusted font bytes before parsing; use it for downloaded or
// user-supplied fonts.

@_silgen_name("gk_ttf_validate")
private func gkTtfValidate(_ data: UnsafePointer<UInt8>, _ dataSize: UInt,
                           _ fontIndex: UInt32) -> Int32
@_silgen_name("gk_ttf_init_index")
private func gkTtfInitIndex(_ font: UnsafeMutablePointer<UInt32>,
                            _ data: UnsafePointer<UInt8>, _ dataSize: UInt,
                            _ fontIndex: UInt32) -> Int32
@_silgen_name("gk_ttf_init_index_checked")
private func gkTtfInitIndexChecked(_ font: UnsafeMutablePointer<UInt32>,
                                   _ data: UnsafePointer<UInt8>, _ dataSize: UInt,
                                   _ fontIndex: UInt32) -> Int32
@_silgen_name("gk_ttf_line_height")
private func gkTtfLineHeight(_ font: UnsafePointer<UInt32>,
                             _ pixelHeight: Float,
                             _ lineHeight: UnsafeMutablePointer<UInt32>) -> Int32
@_silgen_name("gk_ttf_measure_text_chain_utf8")
private func gkTtfMeasureChain(_ fonts: UnsafePointer<UInt32>, _ fontCount: UInt32,
                               _ pixelHeight: Float, _ text: UnsafePointer<UInt8>?,
                               _ textLength: UInt,
                               _ width: UnsafeMutablePointer<UInt32>) -> Int32
@_silgen_name("gk_canvas_draw_ttf_text_chain_utf8")
private func gkTtfDrawChain(_ canvas: UnsafeMutablePointer<NativeCanvasView>,
                            _ fonts: UnsafePointer<UInt32>, _ fontCount: UInt32,
                            _ x: Int32, _ y: Int32, _ pixelHeight: Float,
                            _ text: UnsafePointer<UInt8>?, _ textLength: UInt,
                            _ colorArgb: UInt32) -> Int32
@_silgen_name("gk_ttf_cache_clear")
private func gkTtfCacheClearImpl()

public enum GeminiTtf {
    /// Machine words of opaque storage per font handle.
    public static let storageWords = 48
    public static let maxFonts = 16

    /// Validate glyf-based TrueType font bytes without initializing a
    /// handle. fontIndex is zero for ordinary single-font files.
    public static func validate(data: UnsafePointer<UInt8>, count: UInt,
                                fontIndex: UInt32 = 0) -> Int32 {
        if count == 0 { return -22 }
        return gkTtfValidate(data, count, fontIndex)
    }

    /// Initialize one font handle into caller-owned storage of at least
    /// storageWords machine words. For a fallback chain, initialize
    /// successive handles in one contiguous buffer at offsets of
    /// storageWords words each; up to maxFonts handles. The font bytes must
    /// outlive the handle. With checked=true the bytes are validated before
    /// parsing; use that for downloaded or user-supplied fonts.
    public static func initFont(storage: UnsafeMutableBufferPointer<UInt32>,
                                data: UnsafePointer<UInt8>, count: UInt,
                                fontIndex: UInt32 = 0, checked: Bool = true) -> Int32 {
        if count == 0 || storage.count < storageWords ||
            storage.baseAddress == nil {
            return -22
        }
        if checked {
            return gkTtfInitIndexChecked(storage.baseAddress!, data, count, fontIndex)
        }
        return gkTtfInitIndex(storage.baseAddress!, data, count, fontIndex)
    }

    /// Scaled typographic line advance in whole pixels for the first font
    /// in the chain. fonts references the contiguous handle storage.
    public static func lineHeight(fonts: UnsafePointer<UInt32>,
                                  pixelHeight: Float) -> (UInt32, Int32) {
        var height: UInt32 = 0
        let rc = gkTtfLineHeight(fonts, pixelHeight, &height)
        return (height, rc)
    }

    /// Maximum horizontal advance of UTF-8 text in whole pixels under the
    /// chain's shaping and fallback rules.
    public static func measure(fonts: UnsafePointer<UInt32>, fontCount: UInt32,
                               pixelHeight: Float, text: StaticString) -> (UInt32, Int32) {
        // StaticString like Gemini.write: the UTF8 bytes are compile-time
        // constant, so measuring needs no allocation. Dynamic Strings are
        // unsupported - Array(text.utf8) uses runtime machinery this
        // freestanding embedded target does not have.
        var width: UInt32 = 0
        let rc = gkTtfMeasureChain(fonts, fontCount, pixelHeight,
                                   text.utf8Start, UInt(text.utf8CodeUnitCount), &width)
        return (width, rc)
    }

    /// Release the process-global glyph and shaped-layout caches. Optional;
    /// the caches are bounded.
    public static func cacheClear() {
        gkTtfCacheClearImpl()
    }
}

extension GeminiCanvas {
    /// Alpha-blend shaped UTF-8 text onto the canvas. x,y are the top-left
    /// corner of the first typographic line box; color is ARGB. fonts
    /// references the contiguous chain handle storage.
    public mutating func drawTtfText(fonts: UnsafePointer<UInt32>, fontCount: UInt32,
                                     x: Int32, y: Int32, pixelHeight: Float,
                                     text: StaticString, colorArgb: UInt32) -> Int32 {
        guard let base = storage.baseAddress else { return -22 }
        var view = NativeCanvasView(width: width, height: height, stride: width,
                                    pixels: base, capacityPixels: UInt(storage.count))
        return withUnsafeMutablePointer(to: &view) { viewPointer in
            gkTtfDrawChain(viewPointer, fonts, fontCount, x, y, pixelHeight,
                           text.utf8Start, UInt(text.utf8CodeUnitCount), colorArgb)
        }
    }
}
