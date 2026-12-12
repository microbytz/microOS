// jvm.c — uJ (Dmitry Grinberg's embedded JVM) driver for Gemini OS.
//
// Loads JAVA.PAK (concatenated [.class files, each prefixed with a 24-bit
// big-endian length]) from /APPS, feeds every class to ujLoadClass (retrying
// on DEPENDENCY_MISSING so load order doesn't matter), runs <clinit>s, then
// invokes the first class's main()V on uJ's internal green threads.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "common.h"
#include "uj.h"
#include "gemkit.h"

// ---------------- platform hooks ----------------

// uJ reads class bytes through this callback; userData is just the address
// of the class's bytes in RAM (our fs files are memory-resident).
UInt8 ujReadClassByte(UInt32 userData, UInt32 offset){
	return ((const UInt8*)userData)[offset];
}

#ifdef UJ_LOG
void ujLog(const char* fmtStr, ...){
	char buf[512];
	int n = vsnprintf(buf, sizeof(buf), fmtStr, (void*)(&fmtStr + 1));
	if(n > 0) write(1, buf, n);
}
#endif

void err(const char* str){
	printf("JAVA-ERR: %s\n", str);
}

// minimal board API (referenced by native UC class below)
void board_init(void){}
UInt32 getClock(void){
	struct tms t;
	if(times(&t) < 0) return 0;
	return (UInt32)(t.tms_utime + t.tms_stime);
}
UInt32 getClkTicksPerSec(void){ return 18; }
void fail_msg(UInt8 var){ printf("JAVA-ERR: fail %u\n", var); }

// ---------------- minimal UC native class ----------------
// Lets Java code read the timer:  UC.clkGet() -> ticks, UC.clkSpeed() -> Hz.

static UInt8 natUc_clkGet(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	return ujThreadPush(t, getClock(), false) ? UJ_ERR_NONE : UJ_ERR_STACK_SPACE;
}
static UInt8 natUc_clkSpeed(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	return ujThreadPush(t, getClkTicksPerSec(), false) ? UJ_ERR_NONE : UJ_ERR_STACK_SPACE;
}
static UInt8 natUc_instrsGet(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	return ujThreadPush(t, ujGetNumInstrs(), false) ? UJ_ERR_NONE : UJ_ERR_STACK_SPACE;
}

static const UjNativeClass nativeCls_UC = {
	"UC",
	0,
	0,
	NULL,
	NULL,
	3,
	{
		{ "clkGet",    "()I", natUc_clkGet,    JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "clkSpeed",  "()I", natUc_clkSpeed,  JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "instrsGet", "()I", natUc_instrsGet, JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
	}
};

// ---------------- gemini.os.GemNative native class ----------------
// Primitives backing the pure-Java gemini.os.Gem wrapper (windows, drawing,
// input, speaker) — the same gemkit.h syscall surface as BASIC/MPY/C#.
// Args pop off the uJ stack in reverse order (last arg first).

static UInt8 natGem_winCreateB(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	UInt32 arr = ujThreadPop(t);
	UInt32 h   = ujThreadPop(t);
	UInt32 w   = ujThreadPop(t);
	UInt32 y   = ujThreadPop(t);
	UInt32 x   = ujThreadPop(t);
	char title[64];
	UInt32 len = ujArrayLen(arr);
	UInt8* raw = (UInt8*)ujArrayRawAccessStart(arr);
	UInt32 i;
	if(len >= sizeof(title)) len = sizeof(title) - 1;
	for(i = 0; i < len; i++){
		char c = raw ? (char)raw[i] : 0;
		title[i] = c ? c : '?';
	}
	title[i] = 0;
	if(raw) ujArrayRawAccessFinish(arr);
	return ujThreadPush(t, (UInt32)(uintptr_t)gk_win_create((int)x, (int)y, (int)w, (int)h, title), false)
		? UJ_ERR_NONE : UJ_ERR_STACK_SPACE;
}

static UInt8 natGem_fillRect(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	UInt32 color = ujThreadPop(t);
	UInt32 h   = ujThreadPop(t);
	UInt32 w   = ujThreadPop(t);
	UInt32 y   = ujThreadPop(t);
	UInt32 x   = ujThreadPop(t);
	UInt32 win = ujThreadPop(t);
	gk_fill_rect((gk_win_t)(uintptr_t)win, (int)x, (int)y, (int)w, (int)h, color);
	return UJ_ERR_NONE;
}

static UInt8 natGem_drawStringB(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	UInt32 color = ujThreadPop(t);
	UInt32 arr   = ujThreadPop(t);
	UInt32 y     = ujThreadPop(t);
	UInt32 x     = ujThreadPop(t);
	UInt32 win   = ujThreadPop(t);
	char text[256];
	UInt32 len = ujArrayLen(arr);
	UInt8* raw = (UInt8*)ujArrayRawAccessStart(arr);
	UInt32 i;
	if(len >= sizeof(text)) len = sizeof(text) - 1;
	for(i = 0; i < len; i++){
		char c = raw ? (char)raw[i] : 0;
		text[i] = c ? c : '?';
	}
	text[i] = 0;
	if(raw) ujArrayRawAccessFinish(arr);
	gk_draw_string((gk_win_t)(uintptr_t)win, (int)x, (int)y, text, color);
	return UJ_ERR_NONE;
}

static UInt8 natGem_setPixel(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	UInt32 color = ujThreadPop(t);
	UInt32 y     = ujThreadPop(t);
	UInt32 x     = ujThreadPop(t);
	UInt32 win   = ujThreadPop(t);
	gk_set_pixel((gk_win_t)(uintptr_t)win, (int)x, (int)y, color);
	return UJ_ERR_NONE;
}

// First pending key char (draining non-key events), 0 when none. Non-blocking.
static UInt8 natGem_pollKey(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	UInt32 win = ujThreadPop(t);
	gk_event_t ev;
	UInt32 key = 0;
	while(gk_poll_event((gk_win_t)(uintptr_t)win, &ev) == 1){
		if(ev.type == GK_EVT_KEY && key == 0) key = ev.d0;
	}
	return ujThreadPush(t, key, false) ? UJ_ERR_NONE : UJ_ERR_STACK_SPACE;
}

static UInt8 natGem_beep(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	gk_beep(ujThreadPop(t));
	return UJ_ERR_NONE;
}

static UInt8 natGem_sleepMs(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	gk_sleep_ms(ujThreadPop(t));
	return UJ_ERR_NONE;
}

static UInt8 natGem_ticks(struct UjThread* t, _UNUSED_ struct UjClass* cls){
	return ujThreadPush(t, gk_ticks(), false) ? UJ_ERR_NONE : UJ_ERR_STACK_SPACE;
}

static const UjNativeClass nativeCls_GemNative = {
	"gemini/os/GemNative",
	0,
	0,
	NULL,
	NULL,
	8,
	{
		{ "winCreateB",  "(IIII[B)I", natGem_winCreateB,  JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "fillRect",    "(IIIIII)V", natGem_fillRect,    JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "drawStringB", "(III[BI)V", natGem_drawStringB, JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "setPixel",    "(IIII)V",   natGem_setPixel,    JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "pollKey",     "(I)I",      natGem_pollKey,     JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "beep",        "(I)V",      natGem_beep,        JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "sleepMs",     "(I)V",      natGem_sleepMs,     JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
		{ "ticks",       "()I",       natGem_ticks,       JAVA_ACC_PUBLIC | JAVA_ACC_NATIVE | JAVA_ACC_STATIC },
	}
};

// ---------------- pack reader ----------------
// JAVA.PAK: repeat { UInt24 len (big-endian); len bytes of .class data }

static int load_pak(const char* path, struct UjClass** mainClsP){

	int fd = open(path, 0 /*O_RDONLY*/);
	if(fd < 0){ printf("JAVA: cannot open %s\n", path); return -1; }

	char hdr[3];
	if(read(fd, hdr, 3) != 3){ close(fd); printf("JAVA: empty pack\n"); return -1; }

	// First entry is the main class. Load entries with a retry loop so
	// superclass/interface dependencies resolve regardless of pack order.
	UInt8* data[32];
	UInt32 sizes[32];
	int nfiles = 0;
	{
		UInt32 len = ((UInt8)hdr[0] << 16) | ((UInt8)hdr[1] << 8) | (UInt8)hdr[2];
		while(nfiles < 32){
			UInt8* b = (UInt8*)malloc(len ? len : 1);
			if(!b) break;
			if(read(fd, (char*)b, len) != (int)len){ free(b); break; }
			data[nfiles] = b;
			sizes[nfiles] = len;
			nfiles++;
			if(read(fd, hdr, 3) != 3) break;
			len = ((UInt8)hdr[0] << 16) | ((UInt8)hdr[1] << 8) | (UInt8)hdr[2];
		}
	}
	close(fd);
	if(!nfiles){ printf("JAVA: pack has no classes\n"); return -1; }
	printf("JAVA: pack has %d classes\n", nfiles);

	char done[32];
	memset(done, 0, sizeof(done));
	int remaining = nfiles, passes = 0;
	while(remaining && passes < nfiles + 4){
		passes++;
		for(int i = 0; i < nfiles; i++){
			if(done[i]) continue;
			UInt8 r = ujLoadClass((UInt32)data[i], (i == 0) ? mainClsP : NULL);
			if(r == UJ_ERR_NONE){ done[i] = 1; remaining--; }
			else if(r == UJ_ERR_DEPENDENCY_MISSING){ /* retry next pass */ }
			else { printf("JAVA: class %d load failed %d\n", i, r); return -1; }
		}
	}
	if(remaining){ printf("JAVA: %d classes unresolvable\n", remaining); return -1; }
	return 0;
}

// ---------------- entry ----------------

int main(int argc, char** argv){

	const char* pak = (argc > 1) ? argv[1] : "/APPS/JAVA.PAK";
	printf("JAVA: uJ embedded JVM starting (%s)\n", pak);

	UInt8 ret = ujInit(NULL);
	if(ret != UJ_ERR_NONE){ printf("JAVA: ujInit fail %d\n", ret); return 1; }

	ret = ujRegisterNativeClass(&nativeCls_UC, NULL, NULL);
	if(ret != UJ_ERR_NONE){ printf("JAVA: UC register fail %d\n", ret); return 1; }

	ret = ujRegisterNativeClass(&nativeCls_GemNative, NULL, NULL);
	if(ret != UJ_ERR_NONE){ printf("JAVA: GemNative register fail %d\n", ret); return 1; }

	struct UjClass* mainCls = NULL;
	if(load_pak(pak, &mainCls) || !mainCls){ printf("JAVA: load fail\n"); return 1; }

	ret = ujInitAllClasses();
	if(ret != UJ_ERR_NONE){ printf("JAVA: clinit fail %d\n", ret); return 1; }

	UInt32 th = ujThreadCreate(2048);	// default 192-word stack overflows on
									// even modest recursion (fib(12) etc.)
	if(!th){ printf("JAVA: thread create fail\n"); return 1; }

	int r = ujThreadGoto(th, mainCls, "main", "()V");
	if(r == UJ_ERR_METHOD_NONEXISTENT){ printf("JAVA: no main()V\n"); return 1; }
	if(r != UJ_ERR_NONE){ printf("JAVA: goto main fail %d\n", r); return 1; }

	while(ujCanRun()){
		r = ujInstr();
		if(r != UJ_ERR_NONE){
			printf("JAVA: instr err %d @ pc=0x%X\n", r, ujThreadDbgGetPc(th));
			return 1;
		}
	}
	printf("JAVA: vm exit (%lu instrs)\n", (unsigned long)ujGetNumInstrs());
	return 0;
}
