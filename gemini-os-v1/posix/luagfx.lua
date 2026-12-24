print("LUAGFX:start")
local win = gemini.winCreateContent(170, 110, 96, 64, "Lua Gemini")
if win == 0 then
    print("LUAGFX:create-fail")
    os.exit(1)
end
if gemini.fillRect(win, 0, 0, 96, 64, 0x302038) < 0 or
   gemini.drawString(win, 6, 8, "Lua GUI", gemini.WHITE) < 0 then
    print("LUAGFX:draw-fail")
    os.exit(1)
end
print("LUAGFX:window")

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

gemini.setTitle(win, "Lua Gemini 1.3")
gemini.beep(880)
gemini.sleepMs(30)
gemini.beep(0)
print("LUAGFX:done")
