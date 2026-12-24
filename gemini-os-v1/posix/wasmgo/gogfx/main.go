package main

import "gemini-os/wasmgo/gemini"

func main() {
	println("GOGFX:start")
	win := gemini.WindowCreateContent(110, 110, 96, 64, "Go WASM Gemini")
	if win == 0 {
		println("GOGFX:create-fail")
		return
	}
	if gemini.FillRect(win, 0, 0, 96, 64, 0x402030) < 0 ||
		gemini.DrawString(win, 6, 8, "Go WASM GUI", 0xffffff) < 0 {
		println("GOGFX:draw-fail")
		return
	}
	println("GOGFX:window")

	pixels := []uint32{0xcc8844, 0x8844cc, 0x8844cc, 0xcc8844}
	if gemini.Blit(win, 8, 24, 2, 2, pixels) < 0 {
		println("GOGFX:blit-fail")
		return
	}
	readback := make([]uint32, 4)
	if gemini.ReadPixels(win, 8, 24, 2, 2, readback) < 0 {
		println("GOGFX:read-fail")
		return
	}
	for i := range pixels {
		if readback[i]&0xffffff != pixels[i] {
			println("GOGFX:pixels-fail")
			return
		}
	}
	println("GOGFX:pixels")
	_ = gemini.SetTitle(win, "Go WASM 1.3")
	_ = gemini.Beep(880)
	gemini.SleepMS(30)
	_ = gemini.Beep(0)
	println("GOGFX:done")
}
