// Package gemini provides TinyGo/WebAssembly bindings for the Gemini host
// imports implemented by WASM.ELF. String bytes are borrowed only for the
// duration of a host call; TinyGo's collector is non-moving.
package gemini

import (
	"runtime"
	"unsafe"
)

// Event is the fixed 16-byte Gemini input-event ABI layout.
type Event struct {
	Type uint32
	D0   uint32
	D1   uint32
	D2   uint32
}

const (
	EventNone        = 0
	EventKey         = 1
	EventMouseClick  = 2
	EventResize      = 3
	EventMouseDown   = 4
	EventMouseUp     = 5
	EventMouseMove   = 6
	EventMouseDblclk = 7
)

const (
	WinMinimize    = 0
	WinMaximize    = 1
	WinRestore     = 2
	WinSetGeometry = 3
	WinHide        = 4
)

const MaxBlitPixels = 4194304

//go:wasmimport gemini window_create
func hostWindowCreate(x, y, width, height uint32, titlePtr unsafe.Pointer, titleLen uint32) uint32

//go:wasmimport gemini window_create_content
func hostWindowCreateContent(x, y, width, height uint32, titlePtr unsafe.Pointer, titleLen uint32) uint32

//go:wasmimport gemini fill_rect
func hostFillRect(win uint32, x, y, width, height, color uint32) int32

//go:wasmimport gemini draw_string
func hostDrawString(win uint32, x, y uint32, textPtr unsafe.Pointer, textLen, color uint32) int32

//go:wasmimport gemini set_pixel
func hostSetPixel(win, x, y, color uint32) int32

//go:wasmimport gemini blit
func hostBlit(win uint32, x, y, width, height uint32, pixels unsafe.Pointer) int32

//go:wasmimport gemini canvas_dispatch
func hostCanvasDispatch(view, request unsafe.Pointer) int32

//go:wasmimport gemini read_pixels
func hostReadPixels(win uint32, x, y, width, height uint32, pixels unsafe.Pointer) int32

//go:wasmimport gemini poll_event
func hostPollEvent(win uint32, event unsafe.Pointer) int32

//go:wasmimport gemini set_title
func hostSetTitle(win uint32, titlePtr unsafe.Pointer, titleLen uint32) int32

//go:wasmimport gemini window_state
func hostWindowState(win, operation, a, b uint32) int32

//go:wasmimport gemini ticks
func Ticks() uint32

//go:wasmimport gemini sleep_ms
func SleepMS(ms uint32)

//go:wasmimport gemini beep
func Beep(freqHz uint32) int32

//go:wasmimport gemini abi_version
func ABIVersion() uint32

//go:wasmimport gemini capabilities
func Capabilities(word uint32) uint32

func stringptr(s string) unsafe.Pointer {
	if len(s) == 0 {
		return unsafe.Pointer(nil)
	}
	return unsafe.Pointer(&[]byte(s)[0])
}

func WindowCreate(x, y int32, width, height uint32, title string) uint32 {
	ptr := stringptr(title)
	return hostWindowCreate(uint32(x), uint32(y), width, height, ptr, uint32(len(title)))
}

func WindowCreateContent(x, y int32, width, height uint32, title string) uint32 {
	ptr := stringptr(title)
	return hostWindowCreateContent(uint32(x), uint32(y), width, height, ptr, uint32(len(title)))
}

func FillRect(win uint32, x, y int32, width, height, color uint32) int32 {
	return hostFillRect(win, uint32(x), uint32(y), width, height, color)
}

func DrawString(win uint32, x, y int32, text string, color uint32) int32 {
	ptr := stringptr(text)
	return hostDrawString(win, uint32(x), uint32(y), ptr, uint32(len(text)), color)
}

func SetPixel(win uint32, x, y int32, color uint32) int32 {
	return hostSetPixel(win, uint32(x), uint32(y), color)
}

func Blit(win uint32, x, y int32, width, height uint32, pixels []uint32) int32 {
	if len(pixels) == 0 {
		return -22
	}
	return hostBlit(win, uint32(x), uint32(y), width, height, unsafe.Pointer(&pixels[0]))
}

// Canvas draws into caller-owned packed RGB pixels and presents them with one blit.
type Canvas struct {
	width  uint32
	height uint32
	pixels []uint32
}

type CanvasPoint struct {
	X int32
	Y int32
}

type BitmapFont struct {
	FirstChar, GlyphCount, GlyphWidth, GlyphHeight uint32
	AdvanceX, LineHeight, RowStrideBytes, GlyphStrideBytes uint32
	Data []byte
	Format uint32
}

type canvasNativeView struct {
	width, height, stride uint32
	pixels, capacity uint32
}

type canvasNativeFont struct {
	firstChar, glyphCount, glyphWidth, glyphHeight uint32
	advanceX, lineHeight, rowStrideBytes, glyphStrideBytes uint32
	data, dataCapacity, format uint32
}

type canvasNativeRequest struct {
	op uint32
	a [8]int32
	u [8]uint32
	source uint32
	sourceWidth, sourceHeight, sourceStride, sourceCapacity uint32
	points, pointCount uint32
	intersections, intersectionCapacity uint32
	font uint32
	text, textLength uint32
	color, window uint32
	presentScratch, presentScratchCapacity uint32
}

func NewCanvas(width, height uint32, pixels []uint32) (*Canvas, int32) {
	count := uint64(width) * uint64(height)
	if width == 0 || height == 0 || width > 0xffff || height > 0xffff ||
		count > MaxBlitPixels || uint64(len(pixels)) < count {
		return nil, -22
	}
	return &Canvas{width: width, height: height, pixels: pixels[:int(count)]}, 0
}

func (c *Canvas) Width() uint32 {
	if c == nil {
		return 0
	}
	return c.width
}

func (c *Canvas) Height() uint32 {
	if c == nil {
		return 0
	}
	return c.height
}

func (c *Canvas) Pixels() []uint32 {
	if c == nil {
		return nil
	}
	return c.pixels
}

func (c *Canvas) Clear(color uint32) {
	req := canvasRequest(1, color)
	_ = c.dispatch(&req)
}

func (c *Canvas) SetPixel(x, y int32, color uint32) {
	req := canvasRequest(2, color)
	req.a[0], req.a[1] = x, y
	_ = c.dispatch(&req)
}

func (c *Canvas) FillRect(x, y int32, width, height, color uint32) {
	req := canvasRequest(3, color)
	req.a[0], req.a[1] = x, y
	req.u[0], req.u[1] = width, height
	_ = c.dispatch(&req)
}

func (c *Canvas) DrawRect(x, y int32, width, height, color uint32) {
	req := canvasRequest(4, color)
	req.a[0], req.a[1] = x, y
	req.u[0], req.u[1] = width, height
	_ = c.dispatch(&req)
}

func (c *Canvas) Present(win uint32, x, y int32) int32 {
	if c == nil {
		return -22
	}
	if uint64(len(c.pixels)) < uint64(c.width)*uint64(c.height) {
		return -22
	}
	return Blit(win, x, y, c.width, c.height, c.pixels)
}

func canvasRequest(op, color uint32) canvasNativeRequest {
	return canvasNativeRequest{op: op, color: color}
}

func guestPointer(p unsafe.Pointer) uint32 {
	return uint32(uintptr(p))
}

func (c *Canvas) dispatch(req *canvasNativeRequest) int32 {
	if c == nil || c.width == 0 || c.height == 0 || len(c.pixels) < int(c.width*c.height) {
		return -22
	}
	view := canvasNativeView{
		width: c.width, height: c.height, stride: c.width,
		pixels: guestPointer(unsafe.Pointer(&c.pixels[0])),
		capacity: uint32(len(c.pixels)),
	}
	return hostCanvasDispatch(unsafe.Pointer(&view), unsafe.Pointer(req))
}

func (c *Canvas) DrawLine(x0, y0, x1, y1 int32, color uint32) {
	req := canvasRequest(5, color)
	req.a[0], req.a[1], req.a[2], req.a[3] = x0, y0, x1, y1
	_ = c.dispatch(&req)
}

func (c *Canvas) FillEllipse(cx, cy int32, rx, ry, color uint32) {
	req := canvasRequest(6, color)
	req.a[0], req.a[1] = cx, cy
	req.u[0], req.u[1] = rx, ry
	_ = c.dispatch(&req)
}

func (c *Canvas) DrawEllipse(cx, cy int32, rx, ry, color uint32) {
	req := canvasRequest(7, color)
	req.a[0], req.a[1] = cx, cy
	req.u[0], req.u[1] = rx, ry
	_ = c.dispatch(&req)
}

func (c *Canvas) FillCircle(cx, cy int32, radius, color uint32) {
	c.FillEllipse(cx, cy, radius, radius, color)
}

func (c *Canvas) DrawCircle(cx, cy int32, radius, color uint32) {
	c.DrawEllipse(cx, cy, radius, radius, color)
}

func (c *Canvas) DrawPolygon(points []CanvasPoint, color uint32) {
	req := canvasRequest(8, color)
	if len(points) > 0 {
		req.points = guestPointer(unsafe.Pointer(&points[0]))
	}
	req.pointCount = uint32(len(points))
	_ = c.dispatch(&req)
}

func (c *Canvas) FillPolygon(points []CanvasPoint, intersections []int32, color uint32) int32 {
	req := canvasRequest(9, color)
	if len(points) > 0 {
		req.points = guestPointer(unsafe.Pointer(&points[0]))
	}
	if len(intersections) > 0 {
		req.intersections = guestPointer(unsafe.Pointer(&intersections[0]))
	}
	req.pointCount = uint32(len(points))
	req.intersectionCapacity = uint32(len(intersections))
	return c.dispatch(&req)
}

func (c *Canvas) BlendPixel(x, y int32, argb uint32) {
	req := canvasRequest(10, argb)
	req.a[0], req.a[1] = x, y
	_ = c.dispatch(&req)
}

func (c *Canvas) BlendRect(x, y int32, width, height, argb uint32) {
	req := canvasRequest(11, argb)
	req.a[0], req.a[1] = x, y
	req.u[0], req.u[1] = width, height
	_ = c.dispatch(&req)
}

func (c *Canvas) BlitRect(dstX, dstY int32, source []uint32,
	srcWidth, srcHeight, srcStride uint32,
	srcX, srcY int32, width, height uint32, blend bool) int32 {
	op := uint32(12)
	if blend {
		op = 13
	}
	req := canvasRequest(op, 0)
	req.a[0], req.a[1], req.a[2], req.a[3] = dstX, dstY, srcX, srcY
	req.u[0], req.u[1] = width, height
	req.sourceWidth, req.sourceHeight, req.sourceStride = srcWidth, srcHeight, srcStride
	req.sourceCapacity = uint32(len(source))
	if len(source) > 0 {
		req.source = guestPointer(unsafe.Pointer(&source[0]))
	}
	return c.dispatch(&req)
}

func (c *Canvas) BlitScaled(dstX, dstY int32, dstWidth, dstHeight uint32,
	source []uint32, srcWidth, srcHeight, srcStride uint32, blend bool) int32 {
	op := uint32(14)
	if blend {
		op = 15
	}
	req := canvasRequest(op, 0)
	req.a[0], req.a[1] = dstX, dstY
	req.u[0], req.u[1] = dstWidth, dstHeight
	req.sourceWidth, req.sourceHeight, req.sourceStride = srcWidth, srcHeight, srcStride
	req.sourceCapacity = uint32(len(source))
	if len(source) > 0 {
		req.source = guestPointer(unsafe.Pointer(&source[0]))
	}
	return c.dispatch(&req)
}

func (c *Canvas) DrawTextDefault(x, y int32, text string, colorArgb uint32) int32 {
	req := canvasRequest(17, colorArgb)
	req.a[0], req.a[1] = x, y
	req.textLength = uint32(len(text))
	if len(text) > 0 {
		req.text = guestPointer(unsafe.Pointer(unsafe.StringData(text)))
	}
	rc := c.dispatch(&req)
	runtime.KeepAlive(text)
	return rc
}

func (c *Canvas) DrawText(font *BitmapFont, x, y int32, text string, colorArgb uint32) int32 {
	if font == nil {
		return -22
	}
	nativeFont := canvasNativeFont{
		firstChar: font.FirstChar, glyphCount: font.GlyphCount,
		glyphWidth: font.GlyphWidth, glyphHeight: font.GlyphHeight,
		advanceX: font.AdvanceX, lineHeight: font.LineHeight,
		rowStrideBytes: font.RowStrideBytes, glyphStrideBytes: font.GlyphStrideBytes,
		dataCapacity: uint32(len(font.Data)), format: font.Format,
	}
	if len(font.Data) > 0 {
		nativeFont.data = guestPointer(unsafe.Pointer(&font.Data[0]))
	}
	req := canvasRequest(16, colorArgb)
	req.a[0], req.a[1] = x, y
	req.font = guestPointer(unsafe.Pointer(&nativeFont))
	req.textLength = uint32(len(text))
	if len(text) > 0 {
		req.text = guestPointer(unsafe.Pointer(unsafe.StringData(text)))
	}
	rc := c.dispatch(&req)
	runtime.KeepAlive(font)
	runtime.KeepAlive(text)
	runtime.KeepAlive(font.Data)
	return rc
}

func (c *Canvas) PresentRect(win uint32, dstX, dstY, srcX, srcY int32,
	width, height uint32) int32 {
	if c == nil || width == 0 || height == 0 {
		return 0
	}
	sx, sy, dx, dy := int64(srcX), int64(srcY), int64(dstX), int64(dstY)
	right, bottom := sx+int64(width), sy+int64(height)
	if sx < 0 {
		dx -= sx
		sx = 0
	}
	if sy < 0 {
		dy -= sy
		sy = 0
	}
	if right > int64(c.width) {
		right = int64(c.width)
	}
	if bottom > int64(c.height) {
		bottom = int64(c.height)
	}
	if sx >= right || sy >= bottom {
		return 0
	}
	copyWidth, copyHeight := uint32(right-sx), uint32(bottom-sy)
	if dx < -0x80000000 || dx > 0x7fffffff ||
		dy < -0x80000000 || dy+int64(copyHeight)-1 > 0x7fffffff {
		return 0
	}
	var rc int32
	for row := uint32(0); row < copyHeight; row++ {
		start := uint32(sy+int64(row))*c.width + uint32(sx)
		rc = hostBlit(win, uint32(dx), uint32(dy+int64(row)), copyWidth, 1,
			unsafe.Pointer(&c.pixels[start]))
		if rc < 0 {
			return rc
		}
	}
	return rc
}

func (c *Canvas) PresentRectAtomic(win uint32, dstX, dstY, srcX, srcY int32,
	width, height uint32, scratch []uint32) int32 {
	if c == nil || width == 0 || height == 0 {
		return 0
	}
	sx, sy, dx, dy := int64(srcX), int64(srcY), int64(dstX), int64(dstY)
	right, bottom := sx+int64(width), sy+int64(height)
	if sx < 0 {
		dx -= sx
		sx = 0
	}
	if sy < 0 {
		dy -= sy
		sy = 0
	}
	if right > int64(c.width) {
		right = int64(c.width)
	}
	if bottom > int64(c.height) {
		bottom = int64(c.height)
	}
	if sx >= right || sy >= bottom {
		return 0
	}
	copyWidth, copyHeight := uint32(right-sx), uint32(bottom-sy)
	if dx < -0x80000000 || dx > 0x7fffffff ||
		dy < -0x80000000 || dy+int64(copyHeight)-1 > 0x7fffffff {
		return 0
	}
	if sx == 0 && copyWidth == c.width {
		start := uint32(sy) * c.width
		return hostBlit(win, uint32(dx), uint32(dy), copyWidth, copyHeight,
			unsafe.Pointer(&c.pixels[start]))
	}
	required := uint64(copyWidth) * uint64(copyHeight)
	if required > uint64(len(scratch)) || required == 0 {
		return -22
	}
	for row := uint32(0); row < copyHeight; row++ {
		src := (uint32(sy)+row)*c.width + uint32(sx)
		dst := row * copyWidth
		copy(scratch[dst:dst+copyWidth], c.pixels[src:src+copyWidth])
	}
	return hostBlit(win, uint32(dx), uint32(dy), copyWidth, copyHeight,
		unsafe.Pointer(&scratch[0]))
}

func (c *Canvas) PresentAtomic(win uint32, x, y int32, scratch []uint32) int32 {
	if c == nil {
		return -22
	}
	return c.PresentRectAtomic(win, x, y, 0, 0, c.width, c.height, scratch)
}

func ReadPixels(win uint32, x, y int32, width, height uint32, pixels []uint32) int32 {
	if len(pixels) == 0 {
		return -22
	}
	return hostReadPixels(win, uint32(x), uint32(y), width, height, unsafe.Pointer(&pixels[0]))
}

func PollEvent(win uint32, ev *Event) int32 {
	return hostPollEvent(win, unsafe.Pointer(ev))
}

func SetTitle(win uint32, title string) int32 {
	ptr := stringptr(title)
	return hostSetTitle(win, ptr, uint32(len(title)))
}

func WindowState(win, operation, a, b uint32) int32 {
	return hostWindowState(win, operation, a, b)
}

func SetGeometry(win uint32, x, y int32, width, height uint32) int32 {
	xy := (uint32(uint16(y)) << 16) | uint32(uint16(x))
	wh := ((width & 0xffff) << 16) | (height & 0xffff)
	return hostWindowState(win, WinSetGeometry, xy, wh)
}
