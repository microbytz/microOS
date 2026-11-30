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
