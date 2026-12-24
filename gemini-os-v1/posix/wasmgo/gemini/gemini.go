// Package gemini provides TinyGo/WebAssembly bindings for the Gemini host
// imports implemented by WASM.ELF. Strings are copied only for the duration
// of the host call; TinyGo's collector is non-moving, so these pointers are
// stable across each import invocation.
package gemini

import "unsafe"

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
