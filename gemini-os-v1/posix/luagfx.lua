dofile("/APPS/GEMCANVAS.LUA")
print("LUAGFX:start")
local win = gemini.winCreateContent(170, 110, 96, 64, "Lua Gemini")
if win == 0 then
    print("LUAGFX:create-fail")
    os.exit(1)
end
local canvasPixels = {}
for i = 1, 32 * 16 do canvasPixels[i] = 0 end
local canvas = gemini.newCanvas(32, 16, canvasPixels)
if not canvas then
    print("LUAGFX:canvas-init-fail")
    os.exit(1)
end
canvas:clear(0x302038)
canvas:fillRect(-2, -2, 4, 4, 0x55aaee)
canvas:drawRect(0, 0, 32, 16, 0xffffff)
canvas:fillRect(3, 3, 22, 8, 0x16846b)
canvas:setPixel(2, 2, 0xf0c040)
if canvas:present(win, 0, 0) < 0 or
   gemini.drawString(win, 6, 8, "Lua GUI", gemini.WHITE) < 0 then
    print("LUAGFX:draw-fail")
    os.exit(1)
end
print("LUAGFX:window")
local canvasReadback = gemini.readPixels(win, 0, 0, 3, 3)
if not canvasReadback or canvasReadback[1] ~= 0xffffff or
   canvasReadback[5] ~= 0x55aaee or canvasReadback[9] ~= 0xf0c040 then
    print("LUAGFX:canvas-fail")
    os.exit(1)
end
print("LUAGFX:canvas")

canvas:drawLine(5, 12, 10, 15, 0x0000ff)
canvas:fillCircle(8, 12, 1, 0xff0000)
local polygon = {{12, 10}, {16, 10}, {14, 14}}
local intersections = {0, 0, 0}
if canvas:fillPolygon(polygon, intersections, 0x00ffff) < 0 then
    print("LUAGFX:polygon-fail")
    os.exit(1)
end
canvas:drawPolygon({{23, 2}, {27, 2}, {27, 6}, {23, 6}}, 0xff00ff)
canvas:drawEllipse(30, 5, 2, 1, 0xff00ff)
canvas:setPixel(20, 12, 0x0000ff)
canvas:blendPixel(20, 12, 0x80ff0000)
canvas:setPixel(21, 12, 0x0000ff)
if canvas:blitRect(21, 12, {0x80ff0000}, 1, 1, 1, 0, 0, 1, 1, true) < 0 then
    print("LUAGFX:blend-blit-fail")
    os.exit(1)
end
local paddedSprite = {0xabcdef, 0x223344, 0xdeadbeef,
                      0x556677, 0x8899aa, 0xdeadbeef}
if canvas:blitRect(17, 10, paddedSprite, 2, 2, 3, 0, 0, 2, 2) < 0 then
    print("LUAGFX:blit-rect-fail")
    os.exit(1)
end
local sprite = {0x11aa22, 0x223344, 0x445566, 0x667788}
if canvas:blitScaled(22, 10, 4, 4, sprite, 2, 2, 2) < 0 then
    print("LUAGFX:sprite-fail")
    os.exit(1)
end
canvas:setPixel(27, 11, 0x0000ff)
if canvas:blitScaled(27, 10, 2, 2, {0x80ff0000}, 1, 1, 1, true) < 0 or
   canvas:drawTextDefault(0, 8, "A", 0xffffffff) < 0 or
   canvas:drawTextDefault(8, 8, "\xC3\xA9", 0xffff00ff) < 0 then
    print("LUAGFX:blend-text-fail")
    os.exit(1)
end
local customFont = {
    firstChar = 90, glyphCount = 1, glyphWidth = 1, glyphHeight = 1,
    advanceX = 1, lineHeight = 1, rowStrideBytes = 1, glyphStrideBytes = 1,
    data = {255}, format = 0
}
if canvas:drawText(customFont, 31, 14, "Z", 0xffffffff) < 0 then
    print("LUAGFX:custom-text-fail")
    os.exit(1)
end
canvas:drawCircle(30, 11, 1, 0xffaa00)
canvas:setPixel(29, 12, 0x0000ff)
canvas:blendRect(29, 12, 1, 1, 0x8000ff00)
if canvas:presentAtomic(win, 0, 0, {}) < 0 then
    print("LUAGFX:atomic-present-fail")
    os.exit(1)
end
local advanced = gemini.readPixels(win, 0, 0, 32, 16)
if not advanced or advanced[12 * 32 + 8 + 1] ~= 0xff0000 or
   advanced[11 * 32 + 15 + 1] ~= 0x00ffff or
   advanced[12 * 32 + 20 + 1] ~= 0x80007f or
   advanced[12 * 32 + 21 + 1] ~= 0x80007f or
   advanced[11 * 32 + 18 + 1] ~= 0x8899aa or
   advanced[5 * 32 + 28 + 1] ~= 0xff00ff or
   advanced[2 * 32 + 23 + 1] ~= 0xff00ff or
   advanced[11 * 32 + 29 + 1] ~= 0xffaa00 or
   advanced[12 * 32 + 29 + 1] ~= 0x00807f or
   advanced[14 * 32 + 31 + 1] ~= 0xffffff or
   advanced[11 * 32 + 23 + 1] ~= 0x11aa22 or
   advanced[11 * 32 + 27 + 1] ~= 0x80007f or
   advanced[8 * 32 + 3 + 1] ~= 0xffffff or
   advanced[8 * 32 + 12 + 1] ~= 0xff00ff or
   advanced[14 * 32 + 8 + 1] ~= 0x0000ff then
    print("LUAGFX:advanced-fail")
    os.exit(1)
end
local partialScratch = {}
for i = 1, 27 * 6 do partialScratch[i] = 0 end
if canvas:presentRectAtomic(win, 0, 40, 5, 10, 27, 6, partialScratch) < 0 or
   canvas:presentRect(win, 0, 30, 22, 10, 4, 4) < 0 then
    print("LUAGFX:partial-present-fail")
    os.exit(1)
end
local partial = gemini.readPixels(win, 3, 42, 1, 1)
if not partial or partial[1] ~= 0xff0000 then
    print("LUAGFX:partial-readback-fail")
    os.exit(1)
end
print("LUAGFX:advanced")

local pixels = {0xcc4488, 0x8844cc, 0x8844cc, 0xcc4488}
if gemini.blit(win, 8, 24, 2, 2, pixels) < 0 then
    print("LUAGFX:blit-fail")
    os.exit(1)
end
local readback = gemini.readPixels(win, 8, 24, 2, 2)
if not readback then
    print("LUAGFX:read-fail")
    os.exit(1)
end
for i = 1, 4 do
    if (readback[i] % 0x1000000) ~= pixels[i] then
        print("LUAGFX:pixels-fail")
        os.exit(1)
    end
end
print("LUAGFX:pixels")

-- Scalable TrueType text: load the test font through the io library,
-- checked-init native side, measure, draw onto a private canvas, count ink.
local fontFile = io.open("/APPS/VERDANA.TTF", "rb")
if not fontFile then
    print("LUAGFX:ttf-load-fail")
    os.exit(1)
end
local fontBytes = fontFile:read("*a")
fontFile:close()
if not fontBytes or #fontBytes < 1000 then
    print("LUAGFX:ttf-load-fail")
    os.exit(1)
end
local ttfHandle = gemini.ttfInit(fontBytes)
if not ttfHandle then
    print("LUAGFX:ttf-init-fail")
    os.exit(1)
end
local lineHeight = gemini.ttfLineHeight(ttfHandle, 12.0)
local measured = gemini.ttfMeasure(ttfHandle, 12.0, "Ttf7")
if not lineHeight or not measured or lineHeight == 0 or measured == 0 then
    print("LUAGFX:ttf-measure-fail")
    os.exit(1)
end
local ttfPixels = {}
for i = 1, 64 * 20 do ttfPixels[i] = 0 end
local ttfCanvas = gemini.newCanvas(64, 20, ttfPixels)
if not ttfCanvas then
    print("LUAGFX:ttf-canvas-fail")
    os.exit(1)
end
if ttfCanvas:drawTtfText(ttfHandle, 1, 1, 12.0, "Ttf7", 0xffffffff) < 0 then
    print("LUAGFX:ttf-draw-fail")
    os.exit(1)
end
if ttfCanvas:present(win, 16, 42) < 0 then
    print("LUAGFX:ttf-present-fail")
    os.exit(1)
end
local ink = 0
for i = 1, 64 * 20 do
    if ttfPixels[i] ~= 0 then ink = ink + 1 end
end
gemini.ttfFree(ttfHandle)
if ink < 10 then
    print("LUAGFX:ttf-ink-fail")
    os.exit(1)
end
print("LUAGFX:ttf")

gemini.setTitle(win, "Lua Gemini 1.3")
gemini.beep(880)
gemini.sleepMs(30)
gemini.beep(0)
print("LUAGFX:done")
