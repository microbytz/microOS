package main

import (
	"os"

	"gemini-os/wasmgo/gemini"
)

func main() {
	println("GOGFX:start")
	win := gemini.WindowCreateContent(110, 110, 96, 64, "Go WASM Gemini")
	if win == 0 {
		println("GOGFX:create-fail")
		return
	}
	canvasPixels := make([]uint32, 32*16)
	canvas, canvasErr := gemini.NewCanvas(32, 16, canvasPixels)
	if canvasErr < 0 || canvas == nil {
		println("GOGFX:canvas-init-fail")
		return
	}
	canvas.Clear(0x402030)
	canvas.FillRect(-2, -2, 4, 4, 0x55aaee)
	canvas.DrawRect(0, 0, 32, 16, 0xffffff)
	canvas.FillRect(3, 3, 22, 8, 0x16846b)
	canvas.SetPixel(2, 2, 0xf0c040)
	if canvas.Present(win, 0, 0) < 0 ||
		gemini.DrawString(win, 6, 8, "Go WASM GUI", 0xffffff) < 0 {
		println("GOGFX:draw-fail")
		return
	}
	println("GOGFX:window")
	canvasReadback := make([]uint32, 9)
	if gemini.ReadPixels(win, 0, 0, 3, 3, canvasReadback) < 0 ||
		canvasReadback[0] != 0xffffff || canvasReadback[4] != 0x55aaee ||
		canvasReadback[8] != 0xf0c040 {
		println("GOGFX:canvas-fail")
		return
	}
	println("GOGFX:canvas")

	canvas.DrawLine(5, 12, 10, 15, 0x0000ff)
	canvas.FillCircle(8, 12, 1, 0xff0000)
	polygon := []gemini.CanvasPoint{{X: 12, Y: 10}, {X: 16, Y: 10}, {X: 14, Y: 14}}
	intersections := make([]int32, len(polygon))
	if canvas.FillPolygon(polygon, intersections, 0x00ffff) < 0 {
		println("GOGFX:polygon-fail")
		return
	}
	canvas.DrawPolygon([]gemini.CanvasPoint{
		{X: 23, Y: 2}, {X: 27, Y: 2}, {X: 27, Y: 6}, {X: 23, Y: 6},
	}, 0xff00ff)
	canvas.DrawEllipse(30, 5, 2, 1, 0xff00ff)
	canvas.SetPixel(20, 12, 0x0000ff)
	canvas.BlendPixel(20, 12, 0x80ff0000)
	canvas.SetPixel(21, 12, 0x0000ff)
	if canvas.BlitRect(21, 12, []uint32{0x80ff0000}, 1, 1, 1,
		0, 0, 1, 1, true) < 0 {
		println("GOGFX:blend-blit-fail")
		return
	}
	paddedSprite := []uint32{0xabcdef, 0x223344, 0xdeadbeef, 0x556677, 0x8899aa, 0xdeadbeef}
	if canvas.BlitRect(17, 10, paddedSprite, 2, 2, 3, 0, 0, 2, 2, false) < 0 {
		println("GOGFX:blit-rect-fail")
		return
	}
	sprite := []uint32{0x11aa22, 0x223344, 0x445566, 0x667788}
	if canvas.BlitScaled(22, 10, 4, 4, sprite, 2, 2, 2, false) < 0 {
		println("GOGFX:sprite-fail")
		return
	}
	canvas.SetPixel(27, 11, 0x0000ff)
	if canvas.BlitScaled(27, 10, 2, 2, []uint32{0x80ff0000}, 1, 1, 1, true) < 0 ||
		canvas.DrawTextDefault(0, 8, "A", 0xffffffff) < 0 ||
		canvas.DrawTextDefault(8, 8, "\u00e9", 0xffff00ff) < 0 {
		println("GOGFX:blend-text-fail")
		return
	}
	customFont := &gemini.BitmapFont{
		FirstChar: 90, GlyphCount: 1, GlyphWidth: 1, GlyphHeight: 1,
		AdvanceX: 1, LineHeight: 1, RowStrideBytes: 1,
		GlyphStrideBytes: 1, Data: []byte{255}, Format: 0,
	}
	if canvas.DrawText(customFont, 31, 14, "Z", 0xffffffff) < 0 {
		println("GOGFX:custom-text-fail")
		return
	}
	canvas.DrawCircle(30, 11, 1, 0xffaa00)
	canvas.SetPixel(29, 12, 0x0000ff)
	canvas.BlendRect(29, 12, 1, 1, 0x8000ff00)
	if canvas.PresentAtomic(win, 0, 0, make([]uint32, 32*16)) < 0 {
		println("GOGFX:atomic-present-fail")
		return
	}
	advanced := make([]uint32, 32*16)
	if gemini.ReadPixels(win, 0, 0, 32, 16, advanced) < 0 ||
		advanced[12*32+8] != 0xff0000 ||
		advanced[11*32+15] != 0x00ffff ||
		advanced[12*32+20] != 0x80007f ||
		advanced[12*32+21] != 0x80007f ||
		advanced[11*32+18] != 0x8899aa ||
		advanced[5*32+28] != 0xff00ff ||
		advanced[2*32+23] != 0xff00ff ||
		advanced[11*32+29] != 0xffaa00 ||
		advanced[12*32+29] != 0x00807f ||
		advanced[14*32+31] != 0xffffff ||
		advanced[11*32+23] != 0x11aa22 ||
		advanced[11*32+27] != 0x80007f ||
		advanced[8*32+3] != 0xffffff ||
		advanced[8*32+12] != 0xff00ff ||
		advanced[14*32+8] != 0x0000ff {
		println("GOGFX:advanced-fail")
		return
	}
	if canvas.PresentRectAtomic(win, 0, 40, 5, 10, 27, 6, make([]uint32, 27*6)) < 0 ||
		canvas.PresentRect(win, 0, 30, 22, 10, 4, 4) < 0 {
		println("GOGFX:partial-present-fail")
		return
	}
	partial := make([]uint32, 1)
	if gemini.ReadPixels(win, 3, 42, 1, 1, partial) < 0 || partial[0] != 0xff0000 {
		println("GOGFX:partial-readback-fail")
		return
	}
	println("GOGFX:advanced")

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
	// Scalable TrueType text: read the test font over WASI, checked-init a
	// single-font chain, measure, draw onto a private canvas and count ink.
	fontBytes, err := os.ReadFile("/APPS/VERDANA.TTF")
	if err != nil || len(fontBytes) < 1000 {
		println("GOGFX:ttf-load-fail")
		return
	}
	if gemini.TtfValidate(fontBytes, 0) != 0 {
		println("GOGFX:ttf-validate-fail")
		return
	}
	chain, rc := gemini.TtfInitChain([][]byte{fontBytes}, true)
	if rc != 0 {
		println("GOGFX:ttf-init-fail")
		return
	}
	measured, rcM := chain.MeasureTtfText(12.0, "Ttf7")
	lineHeight, rcL := chain.TtfLineHeight(12.0)
	if rcM != 0 || rcL != 0 || measured == 0 || lineHeight == 0 {
		println("GOGFX:ttf-measure-fail")
		return
	}
	ttfPixels := make([]uint32, 64*20)
	ttfCanvas, ttfCanvasRc := gemini.NewCanvas(64, 20, ttfPixels)
	if ttfCanvasRc < 0 || ttfCanvas == nil {
		println("GOGFX:ttf-canvas-fail")
		return
	}
	ttfCanvas.Clear(0)
	if ttfCanvas.DrawTtfText(chain, 1, 1, 12.0, "Ttf7", 0xffffffff) < 0 {
		println("GOGFX:ttf-draw-fail")
		return
	}
	if ttfCanvas.Present(win, 16, 42) < 0 {
		println("GOGFX:ttf-present-fail")
		return
	}
	ink := 0
	for _, p := range ttfPixels {
		if p != 0 {
			ink++
		}
	}
	if ink < 10 {
		println("GOGFX:ttf-ink-fail")
		return
	}
	println("GOGFX:ttf")

	_ = gemini.SetTitle(win, "Go WASM 1.3")
	_ = gemini.Beep(880)
	gemini.SleepMS(30)
	_ = gemini.Beep(0)
	println("GOGFX:done")
}
