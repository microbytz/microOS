import gemini

echo "NIMGFX:start"
let win = createContentWindow(130, 100, 96, 64, "Nim Gemini")
if not win.isValid:
  echo "NIMGFX:create-fail"
  quit(1)
if win.fillRect(0, 0, 96, 64, 0x3a3020'u32) < 0 or
   win.drawString(6, 8, "Nim GUI", 0xffffff'u32) < 0:
  echo "NIMGFX:draw-fail"
  quit(1)
echo "NIMGFX:window"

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

discard win.setTitle("Nim Gemini 1.3")
discard beep(880)
sleepMs(30)
discard beep(0)
echo "NIMGFX:done"
