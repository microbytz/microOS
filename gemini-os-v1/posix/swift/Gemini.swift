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
