@_cdecl("gemini_swift_main")
public func swiftMain() -> Int32 {
    Gemini.write("SWIFTGFX:start\n")
    let win = GeminiWindow.createContent(x: 150, y: 100, width: 96, height: 64, title: "Swift Gemini")
    if !win.isValid {
        Gemini.write("SWIFTGFX:create-fail\n")
        return 1
    }
    if win.fillRect(x: 0, y: 0, width: 96, height: 64, color: 0x203a20) < 0 ||
       win.drawString(x: 6, y: 8, text: "Swift GUI", color: 0xffffff) < 0 {
        Gemini.write("SWIFTGFX:draw-fail\n")
        return 1
    }
    Gemini.write("SWIFTGFX:window\n")

    let pixels: [UInt32] = [0xcc8844, 0x4488cc, 0x4488cc, 0xcc8844]
    var writeOK = false
    pixels.withUnsafeBufferPointer { buffer in
        if buffer.baseAddress != nil {
            writeOK = win.blit(x: 8, y: 24, width: 2, height: 2, pixels: buffer.baseAddress!) >= 0
        }
    }
    if !writeOK {
        Gemini.write("SWIFTGFX:blit-fail\n")
        return 1
    }
    var readback: [UInt32] = [0, 0, 0, 0]
    var readOK = false
    readback.withUnsafeMutableBufferPointer { buffer in
        if buffer.baseAddress != nil {
            readOK = win.readPixels(x: 8, y: 24, width: 2, height: 2, pixels: buffer.baseAddress!) >= 0
        }
    }
    if !readOK {
        Gemini.write("SWIFTGFX:read-fail\n")
        return 1
    }
    for i in 0..<4 {
        if (readback[i] & 0xffffff) != pixels[i] {
            Gemini.write("SWIFTGFX:pixels-fail\n")
            return 1
        }
    }
    Gemini.write("SWIFTGFX:pixels\n")
    _ = win.setTitle("Swift Gemini 1.3")
    _ = Gemini.beep(880)
    Gemini.sleepMS(30)
    _ = Gemini.beep(0)
    Gemini.write("SWIFTGFX:done\n")
    return 0
}
