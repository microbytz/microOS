// winebox.c — run real Windows PE32 console .EXEs in a ring-3 process.
//
//   winebox <prog.exe> [args...]
//
// The PE image loads into our heap (relocations applied — 0x400000 is below
// our user base). Imports resolve against a table of __stdcall kernel32 /
// msvcrt / advapi / user32 / ws2_32 / ntdll shims. A fake TEB/PEB sits at
// linear 0 (flat fs) so SEH frames + fs:[x] reads work. msvcrt streams use
// real _iobuf-shaped structs so getc/putc macros work.
//
// Missing imports resolve to a generated thunk that names the function and
// exits cleanly — the app can never wedge the OS.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <fcntl.h>
#include <ctype.h>
#include <time.h>
#include <setjmp.h>
#include <math.h>
#include "wb_font.h"
#ifndef WINBOX_HOST
#include <glibc_min.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <strings.h>
#ifndef stricmp
#define stricmp strcasecmp
#endif
// gemlibc has no rand/srand — a small LCG for the PE's rand() import
static unsigned wb_seed = 0x12345;
static int    wb_rand(void){ wb_seed = wb_seed * 1103515245 + 12345; return (int)((wb_seed >> 16) & 0x7FFF); }
static void   wb_srand(unsigned s){ wb_seed = s; }
#define rand  wb_rand
#define srand wb_srand
static char* wb_w2a(const unsigned short* w, char* buf, unsigned bs);
static unsigned wb_a2w(const char* a, unsigned short* w, unsigned ws);
#else
#include <io.h>
#include <windows.h>
#define usleep(u) (void)0
#define mkdir(p,m) _mkdir(p)
// minimal dirent for the host smoke-build
struct dirent { char d_name[256]; unsigned char d_type; };
typedef struct DIR_ { void* h; int first; char dir[256]; } DIR;
static struct dirent g_de;
static DIR* opendir(const char* p){
	DIR* d = malloc(sizeof(DIR));
	snprintf(d->dir, sizeof(d->dir), "%s\\*", p);
	d->first = 1;
	return d;
}
static struct dirent* readdir(DIR* d){
	WIN32_FIND_DATAA w;
	if(d->first){ d->first = 0; d->h = FindFirstFileA(d->dir, &w);
		if(d->h == INVALID_HANDLE_VALUE) return 0; }
	else if(!FindNextFileA(d->h, &w)) return 0;
	strncpy(g_de.d_name, w.cFileName, 255); g_de.d_name[255] = 0;
	g_de.d_type = (w.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 4 : 8;
	return &g_de;
}
static void closedir(DIR* d){ if(d->h) FindClose(d->h); free(d); }
static int strcasecmp(const char* a, const char* b){ return _stricmp(a, b); }
static int strncasecmp(const char* a, const char* b, unsigned n){ return _strnicmp(a, b, n); }
#endif

#define STDCALL __attribute__((stdcall))
#define CDECL   /* msvcrt imports are caller-cleans-stack cdecl */

// ------------------------------------------------------------- state

static unsigned char* img_base;
static unsigned       img_size, img_entry, tls_dir;
static jmp_buf        exit_env;
static int            exited;
static unsigned       w_lasterr;
static unsigned char* teb;
static char           cmdline_buf[512];
static int            w_argc;
static char**         w_argv;
static char**         w_environ;
static char           w_progname[256];

// Win32 HANDLE -> fd table
#define MAX_WH 256
static int wh_fd[MAX_WH];
#define H_STDIN  0x1001
#define H_STDOUT 0x1002
#define H_STDERR 0x1003
#define H_PROC   0x1004
#define H_THREAD 0x1005
#define H_HEAP   0x1006

static void CDECL w_exit(unsigned code);
static void unimpl_report(unsigned idx, unsigned caller);
static void trc_dump(void);

static int wh_alloc(int fd){
	for(int i = 1; i < MAX_WH; i++)
		if(wh_fd[i] < 0){ wh_fd[i] = fd; return (unsigned)(0x2000 + i); }
	return 0;
}
static int wh_get(unsigned h){
	if(h == H_STDIN) return 0;
	if(h == H_STDOUT) return 1;
	if(h == H_STDERR) return 2;
	if(h >= 0x2000 && h < 0x2000 + MAX_WH) return wh_fd[h - 0x2000];
	return -1;
}

static int host_open_flags(unsigned access, unsigned disp){
	int f;
	if((access & 0xC0000000) == 0xC0000000) f = O_RDWR;
	else if(access & 0x40000000) f = O_WRONLY;
	else f = O_RDONLY;
	switch(disp){
		case 1: f |= O_CREAT | O_TRUNC; break;      // CREATE_ALWAYS
		case 2: f |= O_CREAT | O_EXCL;  break;      // CREATE_NEW
		case 4: f |= O_CREAT;           break;      // OPEN_ALWAYS
		case 5: f |= O_CREAT | O_TRUNC; break;      // TRUNCATE_EXISTING
	}
	return f;
}

// ---------------------------------------------------------------- msvcrt FILEs
// Real _iobuf layout — the getc/putc/putchar macros deref _cnt/_ptr.

typedef struct {
	char* _ptr; int _cnt; char* _base;
	int _flag; int _file; int _charbuf; int _bufsiz; char* _tmpfname;
} MSFILE;

#define M_IOREAD  0x01
#define M_IOWRT   0x02
#define M_IONBF   0x04
#define M_IOMYBUF 0x08
#define M_IOEOF   0x10
#define M_IOERR   0x20
#define M_IORW    0x80

#define NIOB 20
static MSFILE w_iob[NIOB];
static int    w_errno_var;
static int    w_commode, w_fmode, w_mb_cur_max = 1, w_timezone_v;

static void file_init(MSFILE* f, int fd, int flag){
	memset(f, 0, sizeof(*f));
	f->_file = fd;
	f->_flag = flag;
	f->_bufsiz = 512;
	f->_base = malloc(512);
	f->_ptr = f->_base;
	f->_cnt = 0;
}
static MSFILE* iob_alloc(void){
	for(int i = 3; i < NIOB; i++)
		if(!w_iob[i]._flag){ file_init(&w_iob[i], -1, M_IORW); return &w_iob[i]; }
	return 0;
}
static void CDECL w_exit(unsigned code){
	printf("\nWINEBOX: exit %u\n", code);
	fflush(stdout);
	exited = (int)code;
	longjmp(exit_env, 1);
}

static int CDECL w_filbuf(MSFILE* f){
	if(!f->_base) file_init(f, f->_file, M_IOREAD);
	int r = (int)read(f->_file, f->_base, 512);
	if(r <= 0){ f->_cnt = 0; f->_flag |= r == 0 ? M_IOEOF : M_IOERR; return -1; }
	f->_ptr = f->_base;
	f->_cnt = r - 1;
	return (unsigned char)*f->_ptr++;
}
static int CDECL w_flsbuf(int c, MSFILE* f){
	if(f->_base){
		unsigned n = (unsigned)(f->_ptr - f->_base);
		if(n) write(f->_file, f->_base, n);
		f->_ptr = f->_base;
		f->_cnt = f->_bufsiz - 1;
		*f->_ptr++ = (char)c;
		return (unsigned char)c;
	}
	char b = (char)c;
	return write(f->_file, &b, 1) == 1 ? (unsigned char)c : -1;
}
static MSFILE* CDECL w_fopen(const char* path, const char* mode){
	int fl;
	switch(mode[0]){
		case 'r': fl = O_RDONLY; break;
		case 'w': fl = O_WRONLY | O_CREAT | O_TRUNC; break;
		case 'a': fl = O_WRONLY | O_CREAT | O_APPEND; break;
		default:  fl = O_RDONLY; break;
	}
	if(strchr(mode, '+')) fl = (fl & ~3) | O_RDWR;
	int fd = open(path, fl);
	if(fd < 0){ w_errno_var = 2; return 0; }
	MSFILE* f = iob_alloc();
	if(!f){ close(fd); return 0; }
	f->_file = fd;
	f->_flag = mode[0] == 'r' ? M_IOREAD : M_IOWRT;
	return f;
}
static int CDECL w_fclose(MSFILE* f){
	int r = close(f->_file);
	f->_flag = 0;
	return r;
}
static unsigned CDECL w_fread(void* p, unsigned sz, unsigned n, MSFILE* f){
	unsigned want = sz * n, got = 0;
	char* o = p;
	while(got < want && f->_cnt > 0){
		unsigned take = f->_cnt < want - got ? f->_cnt : want - got;
		memcpy(o + got, f->_ptr, take);
		f->_ptr += take; f->_cnt -= take; got += take;
	}
	if(got < want){
		int r = (int)read(f->_file, o + got, want - got);
		if(r > 0) got += r;
		else f->_flag |= M_IOEOF;
	}
	return sz ? got / sz : 0;
}
static unsigned CDECL w_fwrite(const void* p, unsigned sz, unsigned n, MSFILE* f){
	int r = (int)write(f->_file, p, sz * n);
	return r > 0 && sz ? (unsigned)r / sz : 0;
}
static int CDECL w_fputs(const char* s, MSFILE* f){
	return write(f->_file, s, strlen(s)) >= 0 ? 0 : -1;
}
static int CDECL w_fputc(int c, MSFILE* f){
	char b = (char)c;
	return write(f->_file, &b, 1) == 1 ? c : -1;
}
static char* CDECL w_fgets(char* s, int n, MSFILE* f){
	int i = 0;
	while(i < n - 1){
		if(f->_cnt <= 0){
			int r = w_filbuf(f);
			if(r < 0) break;
			s[i++] = (char)r;
			if(r == '\n') break;
			continue;
		}
		s[i++] = *f->_ptr++;
		f->_cnt--;
		if(s[i - 1] == '\n') break;
	}
	s[i] = 0;
	return i ? s : 0;
}
static int CDECL w_fseek(MSFILE* f, long off, int whence){
	f->_cnt = 0; f->_ptr = f->_base;
	return lseek(f->_file, (int)off, whence) < 0 ? -1 : 0;
}
static long CDECL w_ftell(MSFILE* f){
	long cur = (long)lseek(f->_file, 0, 1);
	return cur - f->_cnt;
}
static int CDECL w_fprintf(MSFILE* f, const char* fmt, ...){
	char buf[1024];
	va_list ap; va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	write(f->_file, buf, n);
	return n;
}
static int CDECL w_vfprintf(MSFILE* f, const char* fmt, void* ap){
	char buf[1024];
	int n = vsnprintf(buf, sizeof(buf), fmt, (va_list)ap);
	write(f->_file, buf, n);
	return n;
}
static int CDECL w_vprintf(const char* fmt, void* ap){
	char buf[1024];
	int n = vsnprintf(buf, sizeof(buf), fmt, (va_list)ap);
	write(1, buf, n);
	return n;
}
static int CDECL w_feof(MSFILE* f){ return f->_flag & M_IOEOF; }
static int CDECL w_ferror(MSFILE* f){ return f->_flag & M_IOERR; }
static void CDECL w_clearerr(MSFILE* f){ f->_flag &= ~(M_IOEOF | M_IOERR); }
static int CDECL w_ungetc(int c, MSFILE* f){
	if(f->_cnt < f->_bufsiz && f->_ptr > f->_base){
		*--f->_ptr = (char)c; f->_cnt++;
		return c;
	}
	return -1;
}
static void CDECL w_setbuf(MSFILE* f, char* b){}
static int CDECL w_setvbuf(MSFILE* f, char* b, int m, unsigned sz){ return 0; }
static int CDECL w_fflush(MSFILE* f){
	if(f->_base && (f->_flag & M_IOWRT)){
		unsigned n = (unsigned)(f->_ptr - f->_base);
		if(n) write(f->_file, f->_base, n);
		f->_ptr = f->_base; f->_cnt = f->_bufsiz;
	}
	return 0;
}
static int CDECL w_puts(const char* s){
	int n = (int)write(1, s, strlen(s));
	write(1, "\n", 1);
	return n >= 0 ? 0 : -1;
}
static int CDECL w_fgetc(MSFILE* f){
	if(f->_cnt <= 0) return w_filbuf(f);
	f->_cnt--;
	return (unsigned char)*f->_ptr++;
}

// ---------------------------------------------------------------- kernel32

static unsigned STDCALL k_GetStdHandle(unsigned id){
	return id == (unsigned)-10 ? H_STDIN : id == (unsigned)-11 ? H_STDOUT : H_STDERR;
}
static int STDCALL k_WriteFile(unsigned h, const void* buf, unsigned n, unsigned* written, void* ov){
	int fd = wh_get(h);
	if(fd < 0){ w_lasterr = 6; return 0; }
	int r = (int)write(fd, buf, n);
	if(r < 0){ w_lasterr = 5; return 0; }
	if(written) *written = (unsigned)r;
	return 1;
}
static int STDCALL k_ReadFile(unsigned h, void* buf, unsigned n, unsigned* rd, void* ov){
	int fd = wh_get(h);
	if(fd < 0){ w_lasterr = 6; return 0; }
	int r;
#ifndef WINBOX_HOST
	if(fd == 0){
		// non-blocking console poll — loop once for bytes already queued
		r = (int)__syscall3(SYS_READ, 0, (unsigned)buf, n);
		if(r < 0) r = 0;
	} else
#endif
		r = (int)read(fd, buf, n);
	if(r < 0){ w_lasterr = 5; return 0; }
	if(rd) *rd = (unsigned)r;
	return 1;
}
static int STDCALL k_WriteConsoleW(unsigned h, const unsigned short* s, unsigned n, unsigned* wn, void* r){
	char b[512];
	unsigned i = 0;
	for(; i < n && i < 511; i++) b[i] = s[i] < 0x80 ? (char)s[i] : '?';
	return k_WriteFile(h, b, i, wn, r);
}
static int STDCALL k_WriteConsoleA(unsigned h, const void* s, unsigned n, unsigned* wn, void* r){
	return k_WriteFile(h, s, n, wn, r);
}
static int STDCALL k_ReadConsoleA(unsigned h, void* b, unsigned n, unsigned* rd, void* r){
	return k_ReadFile(h, b, n, rd, r);
}
// ---- child processes --------------------------------------------------------
// A Win32 child is a fresh WINEBOX.ELF instance launched on the target PE
// via SYS_SPAWN — real process isolation (own address space, own loader
// state). Handles live at WB_H_PROC+i and are waited via SYS_WAIT exactly
// like winebox thread handles (0x6000+tid).
#define WB_PROC_MAX 8
#define WB_H_PROC   0x3000
typedef struct { int pid; int exited; int code; } wb_proc_t;
static wb_proc_t wb_proc[WB_PROC_MAX];
extern int kill(int, int);                  // SYS_KILL: sig 0 = terminate
extern int spawn2(const char*, const char*, int, int);   // SYS_SPAWN2: fd grafting
extern int spawn3(const char*, const char*, int, int, int);  // SYS_SPAWN3: + stderr

static int wb_proc_alloc(int pid){
	for(int i = 0; i < WB_PROC_MAX; i++)
		if(wb_proc[i].pid <= 0){
			wb_proc[i].pid = pid; wb_proc[i].exited = 0; wb_proc[i].code = 0;
			return i;
		}
	return -1;
}
// Nonblocking reap: 1 if the child has exited (code captured), 0 if running.
static int wb_proc_done(wb_proc_t* p){
	if(p->exited) return 1;
	int r = (int)__syscall1(SYS_WAIT, (unsigned)p->pid);
	if(r == -11) return 0;                    // still running
	p->exited = 1; p->code = (r < 0) ? 0 : r;
	return 1;
}
// Resolve a PE path: drive-letter map, backslashes, then /APPS + /APPDATA
// basename fallbacks. Returns a guest fs path or -1.
static int wb_pe_path(const char* name, char* out, int osz){
	char buf[256];
	if(!name || !*name) return -1;
	if(name[0] && name[1] == ':'){
		char d = (char)toupper((unsigned char)name[0]);
		snprintf(buf, sizeof buf, "%s%s", d == 'D' ? "/APPS/" : "/APPDATA/", name + 2);
	} else {
		strncpy(buf, name, sizeof buf - 1); buf[sizeof buf - 1] = 0;
	}
	for(char* c = buf; *c; c++) if(*c == '\\') *c = '/';
	while(buf[0] == '/' && buf[1] == '/') memmove(buf, buf + 1, strlen(buf));
	int fd = open(buf, O_RDONLY);
	if(fd >= 0){ close(fd); strncpy(out, buf, osz - 1); out[osz - 1] = 0; return 0; }
	const char* base = strrchr(buf, '/'); base = base ? base + 1 : buf;
	char cand[256];
	snprintf(cand, sizeof cand, "/APPS/%s", base);
	fd = open(cand, O_RDONLY);
	if(fd >= 0){ close(fd); strncpy(out, cand, osz - 1); out[osz - 1] = 0; return 0; }
	snprintf(cand, sizeof cand, "/APPDATA/%s", base);
	fd = open(cand, O_RDONLY);
	if(fd >= 0){ close(fd); strncpy(out, cand, osz - 1); out[osz - 1] = 0; return 0; }
	return -1;
}
static void* STDCALL k_CreateFileA(const char* path, unsigned access, unsigned share,
		void* sa, unsigned disp, unsigned flags, unsigned templ){
	// '/'-absolute paths and drive-letter paths both pass straight to our fs
	const char* p = path;
	static char xp[256];
	if(p[0] && p[1] == ':'){
		char drv = (char)toupper((unsigned char)p[0]);
		if(drv == 'C' || drv == 'A'){ snprintf(xp, sizeof(xp), "/APPDATA/%s", p + 2); p = xp; }
		else if(drv == 'D'){ snprintf(xp, sizeof(xp), "/APPS/%s", p + 2); p = xp; }
	}
	while(*p == '\\' || (*p == '/' && xp == p)) p += (p[0] == '\\');
	int fd = open(p, host_open_flags(access, disp));
	if(fd < 0){ w_lasterr = 2; return (void*)-1; }
	return (void*)wh_alloc(fd);
}
static void* STDCALL k_CreateFileW(const unsigned short* path, unsigned access,
		unsigned share, void* sa, unsigned disp, unsigned flags, unsigned templ){
	char pb[256]; wb_w2a(path, pb, sizeof(pb));
	return k_CreateFileA(pb, access, share, sa, disp, flags, templ);
}
static void wb_sync_close(unsigned h);              // fwd — defined with the sync tables
static int STDCALL k_CloseHandle(unsigned h){
	if(h >= WB_H_PROC && h < WB_H_PROC + WB_PROC_MAX){
		if(wb_proc[h - WB_H_PROC].pid <= 0){ w_lasterr = 6; return 0; }
		wb_proc[h - WB_H_PROC].pid = -1;              // release; child keeps running
		return 1;
	}
	if(h >= 0x6000 && h < 0x6000 + 0x1000) return 1;   // thread pseudo-handle
	if(h >= 0x7100 && h < 0x7300 + 16){ wb_sync_close(h); return 1; }
	int fd = wh_get(h);
	if(fd < 0){ w_lasterr = 6; return 0; }
	if(h >= 0x2000){ wh_fd[h - 0x2000] = -1; close(fd); }
	return 1;
}
static unsigned STDCALL k_GetFileSize(unsigned h, unsigned* hi){
	int fd = wh_get(h);
	if(fd < 0){ w_lasterr = 6; return (unsigned)-1; }
	int cur = (int)lseek(fd, 0, 1);
	int end = (int)lseek(fd, 0, 2);
	lseek(fd, cur, 0);
	if(end < 0){ w_lasterr = 5; return (unsigned)-1; }
	if(hi) *hi = 0;
	return (unsigned)end;
}
static int STDCALL k_GetFileSizeEx(unsigned h, long long* out){
	unsigned hi;
	unsigned lo = k_GetFileSize(h, &hi);
	if(lo == (unsigned)-1) return 0;
	*out = ((long long)hi << 32) | lo;
	return 1;
}
static unsigned STDCALL k_SetFilePointer(unsigned h, int dist, int* hi, unsigned method){
	int fd = wh_get(h);
	if(fd < 0){ w_lasterr = 6; return (unsigned)-1; }
	int r = (int)lseek(fd, dist, (int)method);
	if(r < 0){ w_lasterr = 5; return (unsigned)-1; }
	if(hi) *hi = 0;
	return (unsigned)r;
}
static int STDCALL k_SetEndOfFile(unsigned h){ return wh_get(h) >= 0; }
static unsigned STDCALL k_GetFileType(unsigned h){
	int fd = wh_get(h);
	if(fd < 0) return 0;
	return fd <= 2 ? 2 : 1;
}
static int STDCALL k_GetFileAttributesA(const char* p){
	static char xp[256];
	if(p[0] && p[1] == ':'){
		snprintf(xp, sizeof(xp), "/APPDATA/%s", p + 2);
		p = xp;
	}
	int fd = open(p, O_RDONLY);
	if(fd < 0){ w_lasterr = 2; return -1; }
	close(fd);
	return 0x20;
}
static int STDCALL k_GetFileAttributesExA(const char* p, int lvl, void* out){
	if(k_GetFileAttributesA(p) < 0) return 0;
	memset(out, 0, 36);
	*(unsigned*)out = 0x20;
	return 1;
}
static int STDCALL k_GetFileAttributesW(const unsigned short* p){
	char pb[256]; wb_w2a(p, pb, sizeof(pb));
	return k_GetFileAttributesA(pb);
}
static int STDCALL k_GetFileAttributesExW(const unsigned short* p, int lvl, void* out){
	char pb[256]; wb_w2a(p, pb, sizeof(pb));
	return k_GetFileAttributesExA(pb, lvl, out);
}
static int STDCALL k_SetFileAttributesA(const char* p, unsigned a){ return 1; }
static int STDCALL k_FlushFileBuffers(unsigned h){ return wh_get(h) >= 0; }
static int STDCALL k_GetFileInformationByHandle(unsigned h, void* info){
	if(wh_get(h) < 0) return 0;
	memset(info, 0, 52);
	return 1;
}
static unsigned STDCALL k_GetFullPathNameA(const char* p, unsigned n, char* out, char** filepart){
	unsigned l = strlen(p);
	if(l >= n) return l + 1;
	strcpy(out, p);
	char* c = out;
	while(*c){ if(*c == '\\') *c = '/'; c++; }
	if(filepart) *filepart = strrchr(out, '/') ? strrchr(out, '/') + 1 : out;
	return l;
}

// alloc registry: track allocation sizes so EM_SETHANDLE (and LocalSize)
// can bound app-provided buffers safely.
static struct { void* p; unsigned n; } wb_alloc[256];
static int wb_alloc_n;
static void wb_a_rec(void* p, unsigned n){
	if(!p) return;
	for(int i = 0; i < wb_alloc_n; i++)
		if(wb_alloc[i].p == p){ wb_alloc[i].n = n; return; }
	if(wb_alloc_n >= 256) return;
	wb_alloc[wb_alloc_n].p = p; wb_alloc[wb_alloc_n].n = n; wb_alloc_n++;
}
static void wb_a_unrec(void* p){
	for(int i = 0; i < wb_alloc_n; i++)
		if(wb_alloc[i].p == p){
			wb_alloc[i] = wb_alloc[--wb_alloc_n]; return;
		}
}
static unsigned wb_a_size(const void* p){
	for(int i = 0; i < wb_alloc_n; i++)
		if(wb_alloc[i].p == p) return wb_alloc[i].n;
	return 0;
}

static unsigned STDCALL k_GetProcessHeap(void){ return H_HEAP; }
static void* STDCALL k_HeapAlloc(unsigned heap, unsigned flags, unsigned n){
	void* p = malloc(n ? n : 1);
	wb_a_rec(p, n ? n : 1);
	return p;
}
static int STDCALL k_HeapFree(unsigned heap, unsigned flags, void* p){
	if(p){ wb_a_unrec(p); free(p); }
	return 1;
}
static void* STDCALL k_HeapReAlloc(unsigned h, unsigned f, void* p, unsigned n){
	void* q = realloc(p, n ? n : 1);
	if(q != p && p) wb_a_unrec(p);
	if(q) wb_a_rec(q, n ? n : 1);
	return q;
}
static unsigned STDCALL k_HeapSize(unsigned h, unsigned f, const void* p){
	unsigned n = wb_a_size(p);
	return n ? n : (unsigned)-1;
}
static unsigned STDCALL k_HeapCreate(unsigned f, unsigned init, unsigned max){ return 0x1100; }
static int STDCALL k_HeapDestroy(unsigned h){ return 1; }
static int STDCALL k_HeapSetInformation(unsigned h, unsigned c, void* p, unsigned n){ return 1; }
static int STDCALL k_HeapValidate(unsigned h, unsigned f, const void* p){ return 1; }
static void* STDCALL k_LocalFree(void* p){ if(p){ wb_a_unrec(p); free(p); } return 0; }
static void* STDCALL k_GlobalAlloc(unsigned f, unsigned n){
	void* p = malloc(n ? n : 1);
	wb_a_rec(p, n);
	return p;
}
static void* STDCALL k_GlobalFree(void* p){ if(p){ wb_a_unrec(p); free(p); } return 0; }
static unsigned STDCALL k_LocalSize(void* p){ return wb_a_size(p); }
static void* STDCALL k_VirtualAlloc(void* addr, unsigned size, unsigned type, unsigned prot){
	return malloc((size + 0xFFF) & ~0xFFFu);
}
static int STDCALL k_VirtualFree(void* p, unsigned sz, unsigned type){ return 1; }
static int STDCALL k_VirtualProtect(void* p, unsigned n, unsigned prot, unsigned* old){
	if(old)*old = 4;
	return 1;
}
static unsigned STDCALL k_VirtualQuery(const void* p, void* info, unsigned n){
	if(n >= 28){
		unsigned* u = info;
		u[0] = (unsigned)p; u[1] = (unsigned)p; u[2] = 0x1000; u[3] = 4;
		u[4] = 0x1000; u[5] = 0x1000; u[6] = 4;
		return 28;
	}
	return 0;
}

typedef struct { const char* name; void* fn; int data; } imp_t;
static const imp_t imports[];

typedef struct wb_mod {
	char name[64];
	unsigned char* base;
	unsigned size, entry, exp_rva, exp_sz;
	struct wb_mod* next;
} wb_mod_t;
static wb_mod_t* wb_mod_load(const char* dll);
static wb_mod_t* wb_mod_find(const char* dll);
static wb_mod_t* wb_mod_by_base(unsigned h);
static unsigned wb_exp_byname(wb_mod_t* m, const char* fn);
static unsigned wb_exp_byord(wb_mod_t* m, unsigned ord);
static void* wb_builtin_addr(const char* fn);
static unsigned STDCALL k_GetModuleHandleA(const char* n){
	if(n){
		wb_mod_t* m = wb_mod_find(n);
		if(m) return (unsigned)m->base;
	}
	return (unsigned)img_base;
}
static unsigned STDCALL k_GetModuleHandleW(const unsigned short* n){
	if(n){
		char b[96]; wb_w2a(n, b, sizeof(b));
		wb_mod_t* m = wb_mod_find(b);
		if(m) return (unsigned)m->base;
	}
	return (unsigned)img_base;
}
// GetProcAddress(hmod, name): probe a loaded module's export table when hmod
// is a real DLL base; otherwise resolve against the builtin table. NULL for
// unknowns so callers take fallback paths.
static void* STDCALL k_GetProcAddress(unsigned h, const char* name){
	if(!name) return 0;
	wb_mod_t* m = wb_mod_by_base(h);
	if(m){
		if(((unsigned)name & 0xFFFF0000) == 0)
			return (void*)wb_exp_byord(m, (unsigned)name & 0xFFFF);
		return (void*)wb_exp_byname(m, name);
	}
	if(((unsigned)name & 0xFFFF0000) == 0) return 0;   // ordinal, builtins
	return wb_builtin_addr(name);
}
// Some apps walk the export table of a LoadLibrary handle themselves
// (D+ resolves GetProcAddress from kernel32 by hand, then uses it for its
// own dynamic loading). Hand out a synthesized aggregate PE: valid MZ/PE
// headers plus a REAL export dir listing every builtin — each exported
// "function" is a jmp stub inside the fake image so the app's own walker
// gets callable addresses for all ~600 shims.
static unsigned char* wb_fakepe;
static unsigned wb_fake_pe(void){
	if(wb_fakepe) return (unsigned)wb_fakepe;
	unsigned n = 0;
	while(imports[n].name) n++;
	unsigned stubs = 0x4000;                    // RVA of stub area
	unsigned total = stubs + n * 8;
	unsigned char* b = calloc(1, total);
	if(!b) return 0x5000;
	wb_fakepe = b;
	b[0] = 'M'; b[1] = 'Z';
	*(unsigned*)(b + 0x3C) = 0x80;              // e_lfanew
	unsigned char* pe = b + 0x80;
	memcpy(pe, "PE\0\0", 4);
	*(unsigned short*)(pe + 4) = 0x14C;         // Machine i386
	*(unsigned short*)(pe + 4 + 18) = 0xE0;     // SizeOfOptionalHeader
	*(unsigned*)(pe + 0x78) = 0x100;            // export dir RVA
	unsigned char* ed = b + 0x100;
	unsigned* funcs = (unsigned*)(b + 0x140);
	unsigned* names = (unsigned*)(b + 0x140 + n * 4);
	unsigned short* ords = (unsigned short*)(b + 0x140 + n * 8);
	unsigned char* strs = b + 0x140 + n * 8 + n * 2;
	*(unsigned*)(ed + 0x10) = 1;                // Base
	*(unsigned*)(ed + 0x14) = n;                // NumberOfFunctions
	*(unsigned*)(ed + 0x18) = n;                // NumberOfNames
	*(unsigned*)(ed + 0x1C) = 0x140;            // AddressOfFunctions
	*(unsigned*)(ed + 0x20) = (unsigned)((unsigned char*)names - b);
	*(unsigned*)(ed + 0x24) = (unsigned)((unsigned char*)ords - b);
	unsigned soff = (unsigned)((unsigned char*)strs - b);
	for(unsigned i = 0; i < n; i++){
		funcs[i] = stubs + i * 8;
		ords[i] = (unsigned short)i;
		unsigned l = strlen(imports[i].name) + 1;
		if(soff + l >= stubs) break;            // name blob cap
		memcpy(b + soff, imports[i].name, l);
		names[i] = soff;
		soff += l;
	}
	for(unsigned i = 0; i < n; i++){
		unsigned char* s = b + stubs + i * 8;
		s[0] = 0xB8;                            // mov eax, imm32
		*(unsigned*)(s + 1) = (unsigned)imports[i].fn;
		s[5] = 0xFF; s[6] = 0xE0;               // jmp eax
	}
	return (unsigned)b;
}
static unsigned STDCALL k_LoadLibraryA(const char* n){
	wb_mod_t* m = n ? wb_mod_load(n) : 0;
	// Missing file: fake-PE handle — GetProcAddress still probes builtins,
	// and the app's own export walkers see an empty table.
	unsigned r = m ? (unsigned)m->base : wb_fake_pe();
	return r;
}
static unsigned STDCALL k_LoadLibraryW(const unsigned short* n){
	char b[96];
	return k_LoadLibraryA(n ? wb_w2a(n, b, sizeof(b)) : 0);
}
static unsigned STDCALL k_LoadLibraryExA(const char* n, unsigned h, unsigned f){
	return k_LoadLibraryA(n);
}
static unsigned STDCALL k_LoadLibraryExW(const unsigned short* n, unsigned h, unsigned f){
	return k_LoadLibraryW(n);
}
static int STDCALL k_GetModuleHandleExA(unsigned f, const char* n, unsigned* out){
	if(out)*out = (unsigned)k_GetModuleHandleA(n);
	return 1;
}
static int STDCALL k_FreeLibrary(unsigned h){
	wb_mod_t* m = wb_mod_by_base(h);
	if(!m) return 1;
	if(m->entry)
		((int (STDCALL *)(unsigned,unsigned,void*))(m->base + m->entry))
			(h, 0 /*DLL_PROCESS_DETACH*/, 0);
	return 1;
}
static unsigned STDCALL k_GetModuleFileNameA(unsigned h, char* buf, unsigned n){
	unsigned l = strlen(w_progname);
	if(!n) return l;
	if(l >= n){ memcpy(buf, w_progname, n); buf[n - 1] = 0; return n; }
	strcpy(buf, w_progname);
	return l;
}
static unsigned STDCALL k_GetModuleFileNameW(unsigned h, unsigned short* buf, unsigned n){
	unsigned l = strlen(w_progname);
	if(!n) return l;
	return wb_a2w(w_progname, buf, n) - 1;
}

static unsigned STDCALL k_GetTickCount(void){ return (unsigned)clock(); }
static int STDCALL k_QueryPerformanceCounter(long long* out){ *out = (long long)clock() * 1000; return 1; }
static int STDCALL k_QueryPerformanceFrequency(long long* out){ *out = 1000000; return 1; }
#ifndef SYS_PROCESS_YIELD
#define SYS_PROCESS_YIELD 10
#endif
// Real Sleep: SYS_PROCESS_SLEEP ticks run at the PIT's ~18Hz, so a 1ms
// Sleep still costs ~55ms — coarse but honest. Sleep(0) is a pure yield.
static void wb_sleep_ms(unsigned ms){
	if(!ms){ __syscall1(SYS_PROCESS_YIELD, 0); return; }
	unsigned t = (ms * 18u + 999u) / 1000u;
	__syscall1(SYS_PROCESS_SLEEP, t ? t : 1);
}
static void STDCALL k_Sleep(unsigned ms){ wb_sleep_ms(ms); }
// Current thread's real tid (threads are process_t slots — getpid()).
static unsigned wb_tid(void){ return (unsigned)__syscall0(SYS_GETPID); }
static void STDCALL k_GetSystemTimeAsFileTime(void* out){
	long long t = ((long long)time(0) + 11644473600LL) * 10000000LL;
	memcpy(out, &t, 8);
}
static void STDCALL k_GetSystemTime(void* out){ memset(out, 0, 16); }
static int STDCALL k_SystemTimeToFileTime(const void* st, void* ft){ memset(ft, 0, 8); return 1; }
static int STDCALL k_FileTimeToSystemTime(const void* ft, void* st){ memset(st, 0, 16); return 1; }
static void STDCALL k_GetLocalTime(void* out){ memset(out, 0, 16); }
static void STDCALL k_GetSystemInfo(void* out){
	unsigned* u = out;
	memset(out, 0, 36);
	u[0] = 0;                       // PROCESSOR_ARCHITECTURE_INTEL
	u[1] = 4096;                    // page size
	u[2] = 0x10000; u[3] = 0x7FFEFFFF; // min/max app addr
	u[5] = 0;                       // active mask
	u[8] = 1;                       // number of processors
}
static int STDCALL k_GlobalMemoryStatusEx(void* out){
	memset(out, 0, 64);
	*(unsigned*)out = 64;
	((unsigned char*)out)[4] = 50;
	return 1;
}
static int STDCALL k_GetVersionExA(void* out){
	memset(out, 0, 148);
	unsigned* u = out;
	u[1] = 6; u[2] = 1; u[3] = 7601; u[4] = 2;
	return 1;
}
static unsigned STDCALL k_GetVersion(void){ return 0x0A280106; }
static int STDCALL k_IsProcessorFeaturePresent(unsigned f){ return 1; }

static unsigned STDCALL k_GetCurrentProcess(void){ return H_PROC; }
static unsigned STDCALL k_GetCurrentProcessId(void){ return (unsigned)getpid(); }
static unsigned STDCALL k_GetCurrentThreadId(void){ return wb_tid(); }
static unsigned STDCALL k_GetCurrentThread(void){ return 0x6000 + wb_tid(); }
static int STDCALL k_TerminateProcess(unsigned h, unsigned code){
	if(h >= WB_H_PROC && h < WB_H_PROC + WB_PROC_MAX){
		wb_proc_t* p = &wb_proc[h - WB_H_PROC];
		if(p->pid <= 0){ w_lasterr = 6; return 0; }
		if(kill(p->pid, 0) < 0 && !p->exited){ w_lasterr = 5; return 0; }
		p->exited = 1; p->code = (int)code;
		return 1;
	}
	w_exit(code); return 0;                       // pseudo handle = self
}
static void STDCALL k_ExitProcess(unsigned code){ w_exit(code); }
static int STDCALL k_GetExitCodeProcess(unsigned h, unsigned* out){
	if(!out) return 0;
	if(h >= WB_H_PROC && h < WB_H_PROC + WB_PROC_MAX){
		wb_proc_t* p = &wb_proc[h - WB_H_PROC];
		if(p->pid <= 0){ w_lasterr = 6; return 0; }
		if(!wb_proc_done(p)){ *out = 0x103; return 1; }   // STILL_ACTIVE
		*out = (unsigned)p->code; return 1;
	}
	*out = 0x103; return 1;                   // pseudo handles: still active
}
static int STDCALL k_CreateProcessA(const char* app, char* cmdline, void* psa,
		void* tsa, int inherit, unsigned cflags, void* env, const char* curdir,
		void* si, unsigned* pi){
	(void)psa; (void)tsa; (void)inherit; (void)env; (void)curdir; (void)si;
	(void)cflags;   // CREATE_SUSPENDED unsupported — child runs immediately
	char exename[260]; const char* rest = "";
	if(app && *app){
		strncpy(exename, app, sizeof exename - 1); exename[sizeof exename - 1] = 0;
		const char* r = cmdline ? cmdline : "";
		if(*r == '"'){ const char* e = strchr(r + 1, '"'); r = e ? e + 1 : r + strlen(r); }
		else while(*r && *r != ' ') r++;
		while(*r == ' ') r++;
		rest = r;
	} else if(cmdline && *cmdline){
		const char* r = cmdline;
		if(*r == '"'){
			const char* e = strchr(r + 1, '"');
			int closed = e != 0; if(!e) e = r + strlen(r);
			unsigned n = (unsigned)(e - r - 1);
			if(n >= sizeof exename) n = sizeof exename - 1;
			memcpy(exename, r + 1, n); exename[n] = 0; r = closed ? e + 1 : e;
		} else {
			const char* e = r; while(*e && *e != ' ') e++;
			unsigned n = (unsigned)(e - r);
			if(n >= sizeof exename) n = sizeof exename - 1;
			memcpy(exename, r, n); exename[n] = 0; r = e;
		}
		while(*r == ' ') r++;
		rest = r;
	} else { w_lasterr = 87; return 0; }        // ERROR_INVALID_PARAMETER
	char fspath[256], args[512];
	if(wb_pe_path(exename, fspath, sizeof fspath) < 0){ w_lasterr = 2; return 0; }
	snprintf(args, sizeof args, "%s %s", fspath, rest);
	// STARTF_USESTDHANDLES (0x100): graft the caller's std handles onto the
	// child via SYS_SPAWN3 — this is what makes output-capture pipes work
	// (compiler drivers reading assembler/linker output). STARTUPINFO:
	// dwFlags@44, hStdInput@56, hStdOutput@60, hStdError@64 — stderr gets
	// its own graft through the 3-fd spawn; the console fds are the default.
	int in_fd = -1, out_fd = -1, err_fd = -1;
	if(si){
		unsigned fl = *(const unsigned*)((const char*)si + 44);
		if(fl & 0x100){
			int fi = wh_get(*(const unsigned*)((const char*)si + 56));
			int fo = wh_get(*(const unsigned*)((const char*)si + 60));
			int fe = wh_get(*(const unsigned*)((const char*)si + 64));
			if(fi >= 0) in_fd = fi;
			if(fo >= 0) out_fd = fo;
			if(fe >= 0) err_fd = fe;
		}
	}
	int pid = (in_fd >= 0 || out_fd >= 0 || err_fd >= 0)
		? spawn3("/APPS/WINEBOX.ELF", args, in_fd, out_fd, err_fd)
		: spawn("/APPS/WINEBOX.ELF", args);
	if(pid < 0){ w_lasterr = 193; return 0; }   // ERROR_BAD_EXE_FORMAT
	int slot = wb_proc_alloc(pid);
	if(slot < 0){ kill(pid, 0); w_lasterr = 8; return 0; }
	if(pi){ pi[0] = WB_H_PROC + slot; pi[1] = 0x6000 + pid; pi[2] = (unsigned)pid; pi[3] = (unsigned)pid; }
	return 1;
}
static int STDCALL k_CreateProcessW(const unsigned short* app, unsigned short* cmdline,
		void* psa, void* tsa, int inherit, unsigned cflags, void* env,
		const unsigned short* curdir, void* si, unsigned* pi){
	char a[260], c[1024], d[260];
	const char* ap = 0, *cp = 0, *dp = 0;
	if(app){ wb_w2a(app, a, sizeof a); ap = a; }
	if(cmdline){ wb_w2a(cmdline, c, sizeof c); cp = c; }
	if(curdir){ wb_w2a(curdir, d, sizeof d); dp = d; }
	return k_CreateProcessA(ap, (char*)cp, psa, tsa, inherit, cflags, env, dp, si, pi);
}
static int STDCALL k_OpenProcess(unsigned access, int inherit, unsigned pid){
	(void)access; (void)inherit;
	int r = (int)__syscall1(SYS_WAIT, pid);
	if(r == -3){ w_lasterr = 87; return 0; }    // no such process
	int slot = wb_proc_alloc((int)pid);
	if(slot < 0){ w_lasterr = 8; return 0; }
	if(r != -11){ wb_proc[slot].exited = 1; wb_proc[slot].code = r; }
	return WB_H_PROC + slot;
}
static int STDCALL k_GetProcessId(unsigned h){
	if(h >= WB_H_PROC && h < WB_H_PROC + WB_PROC_MAX){
		wb_proc_t* p = &wb_proc[h - WB_H_PROC];
		return p->pid > 0 ? p->pid : 0;
	}
	return (int)getpid();
}
static int STDCALL k_SetErrorMode(unsigned m){ return 0; }
// ---------------- SEH over POSIX signal delivery --------------------------
// The kernel delivers ring-3 CPU faults to our sigaction handler with a
// sigcontext on the stack (ctx[]). We translate it into EXCEPTION_RECORD +
// CONTEXT_i386, then walk the fs:[0] EXCEPTION_REGISTRATION chain exactly
// like ntdll's RtlDispatchException.

typedef struct wb_exc_rec {
	unsigned code, flags;
	struct wb_exc_rec* link;
	unsigned addr, nparams;
	unsigned params[15];
} wb_exc_rec_t;
typedef struct {
	unsigned flags;                       // ContextFlags
	unsigned dr0, dr1, dr2, dr3, dr6, dr7;
	unsigned fsa[28];                     // FLOATING_SAVE_AREA
	unsigned gs, fs, es, ds;
	unsigned edi, esi, ebx, edx, ecx, eax;
	unsigned ebp, eip, cs, eflags, esp, ss;
	unsigned ext[128];
} wb_ctx_t;

#define WB_SEH_CONTINUE   0
#define WB_SEH_SEARCH     1
#define WB_SEH_UNWINDING  0x02

static unsigned wb_unhandled_filter;

static int seh_dispatch(wb_exc_rec_t* rec, wb_ctx_t* ctx){
	unsigned err = ((volatile unsigned*)teb)[0];
	int walks = 0;
	while(err != 0xFFFFFFFFu && walks++ < 1024){
		// registration records must live in the user region
		if(!((err >= 0x08000000u && err < 0x09000000u) || (err >= 0x40000000u && err < 0x42000000u))) break;
		unsigned* r = (unsigned*)err;
		int (*fn)(wb_exc_rec_t*, unsigned, wb_ctx_t*, unsigned) =
			(void*)r[1];
		int disp = fn(rec, err, ctx, err);
		if(disp == WB_SEH_CONTINUE) return 1;
		err = r[0];
	}
	return 0;
}
static void seh_unwind(unsigned target, wb_exc_rec_t* rec, wb_ctx_t* ctx){
	unsigned err = ((volatile unsigned*)teb)[0];
	int walks = 0;
	while(err != 0xFFFFFFFFu && err != target && walks++ < 1024){
		if(!((err >= 0x08000000u && err < 0x09000000u) || (err >= 0x40000000u && err < 0x42000000u))) break;
		unsigned* r = (unsigned*)err;
		rec->flags |= WB_SEH_UNWINDING;
		int (*fn)(wb_exc_rec_t*, unsigned, wb_ctx_t*, unsigned) =
			(void*)r[1];
		fn(rec, err, ctx, err);
		err = r[0];
	}
}
// call a frame funclet (filter/finally) with the guarded function's ebp —
// MSVC funclets reach their locals through the parent frame pointer.
static int wb_call_frame_fn(unsigned fn, unsigned ebp){
	int r;
	__asm__ volatile(
		"pushl %%ebp\n\t"
		"movl %2, %%ebp\n\t"
		"call *%1\n\t"
		"popl %%ebp"
		: "=a"(r) : "r"(fn), "r"(ebp) : "memory", "ecx", "edx");
	return r;
}
// MSVC scopetable entry: {EnclosingLevel, FilterFunc, HandlerFunc}
typedef struct { unsigned prev_try, filter, handler; } wb_scope_t;
// __local_unwind2(est, target): run finally funclets from current trylevel
// down to (not incl.) target; registration record layout:
// {prev, handler, scopetable, trylevel, _ebp, ...}
static void CDECL m_local_unwind2(unsigned est, unsigned target_tl){
	unsigned* r = (unsigned*)est;
	wb_scope_t* sc = (wb_scope_t*)r[2];
	unsigned tl = r[3], fbp = r[4];
	int walks = 0;
	while(tl != target_tl && tl != 0xFFFFFFFEu && walks++ < 256){
		if(sc[tl].filter == 0 && sc[tl].handler)
			wb_call_frame_fn(sc[tl].handler, fbp);
		tl = sc[tl].prev_try;
	}
	r[3] = target_tl;
}
// _except_handler3/_except_handler4 — the MSVC frame handler the compiler
// registers as ERR.handler. Search: run the filter for this trylevel;
// EXECUTE_HANDLER unwinds then resumes at the handler code address.
static int wb_except_common(wb_exc_rec_t* rec, unsigned est,
                            wb_ctx_t* ctx, unsigned dc){
	unsigned* r = (unsigned*)est;
	wb_scope_t* sc = (wb_scope_t*)r[2];
	unsigned tl = r[3], fbp = r[4];
	if(rec->flags & WB_SEH_UNWINDING){
		m_local_unwind2(est, 0xFFFFFFFEu);
		return WB_SEH_SEARCH;
	}
	if(!sc || tl == 0xFFFFFFFEu) return WB_SEH_SEARCH;
	wb_scope_t* se = &sc[tl];
	if(!se->filter) return WB_SEH_SEARCH;
	int res = wb_call_frame_fn(se->filter, fbp);
	if(res == 0) return WB_SEH_SEARCH;              // continue search
	if(res == -1) return WB_SEH_CONTINUE;           // continue execution
	// EXECUTE_HANDLER(1): unwind to this frame, resume in handler code
	seh_unwind(est, rec, ctx);
	ctx->eip = se->handler;
	ctx->ebp = fbp;
	ctx->esp = est + 24;
	return WB_SEH_CONTINUE;
}
static int CDECL m_except_handler3(wb_exc_rec_t* r, unsigned e,
                                   wb_ctx_t* c, unsigned d){
	return wb_except_common(r, e, c, d);
}
static int CDECL m_except_handler4(wb_exc_rec_t* r, unsigned e,
                                   wb_ctx_t* c, unsigned d){
	return wb_except_common(r, e, c, d);
}
static int CDECL m_cxx_frame_handler3(wb_exc_rec_t* r, unsigned e,
                                      wb_ctx_t* c, unsigned d){
	return WB_SEH_SEARCH;                             // no C++ EH yet
}
static void CDECL m_global_unwind2(unsigned est){
	wb_exc_rec_t rec; memset(&rec, 0, sizeof(rec));
	seh_unwind(est, &rec, 0);
}
// sigcontext layout from the kernel signal frame (after the sig arg):
// [0]eip [1]cs [2]eflags [3]esp [4]ss [5..11] edi..eax [12]mask
// [13]fault-addr [14]err-code [15]int-no
static void seh_ctx_writeback(unsigned* sc, wb_ctx_t* ctx){
	sc[0] = ctx->eip;
	sc[2] = (ctx->eflags & 0x0CD5u) | (sc[2] & ~0x0CD5u);
	sc[3] = ctx->esp;
	sc[5] = ctx->edi; sc[6] = ctx->esi; sc[7] = ctx->ebp;
	sc[8] = ctx->ebx; sc[9] = ctx->edx; sc[10] = ctx->ecx;
	sc[11] = ctx->eax;
}
static int seh_ctx_build(unsigned* sc, wb_ctx_t* ctx){
	ctx->flags = 0x1007F;
	ctx->eip = sc[0]; ctx->cs = sc[1]; ctx->eflags = sc[2];
	ctx->esp = sc[3]; ctx->ss = sc[4];
	ctx->edi = sc[5]; ctx->esi = sc[6]; ctx->ebp = sc[7];
	ctx->ebx = sc[8]; ctx->edx = sc[9]; ctx->ecx = sc[10];
	ctx->eax = sc[11];
	return 1;
}
// Entry thunk: capture esp before any prologue — the signal frame is
// [ret][sig][ctx...] so frame+2 is the sigcontext.
__asm__(
".globl _seh_sigentry\n"
"_seh_sigentry:\n\t"
"movl %esp, %eax\n\t"
"pushl %eax\n\t"
"call _seh_sigimpl\n\t"
"addl $4, %esp\n\t"
"ret");
static void __attribute__((used)) seh_sigimpl(unsigned* frame){
	int sig = (int)frame[1];
	unsigned* sc = frame + 2;                // sigcontext after ret+sig
	wb_exc_rec_t rec; memset(&rec, 0, sizeof(rec));
	wb_ctx_t ctx; memset(&ctx, 0, sizeof(ctx));
	rec.code = (sig == 4 /*SIGILL*/)  ? 0xC000001D :
	           (sig == 8 /*SIGFPE*/)  ? 0xC0000094 :
	           (sig == 5 /*SIGTRAP*/) ? 0x80000003 : 0xC0000005;
	rec.addr = sc[0];
	if(rec.code == 0xC0000005){
		rec.nparams = 2;
		rec.params[0] = (sc[14] & 2) ? 1 : 0;   // err bit1: write access
		rec.params[1] = sc[13];                 // fault address
	}
	seh_ctx_build(sc, &ctx);
	if(seh_dispatch(&rec, &ctx)){
		seh_ctx_writeback(sc, &ctx);
		return;                               // sigreturn resumes guest
	}
	if(wb_unhandled_filter){
		unsigned info[2] = {(unsigned)&rec, (unsigned)&ctx};
		int (*f)(unsigned*) = (void*)wb_unhandled_filter;
		if(f(info) == -1){                        // CONTINUE_EXECUTION
			seh_ctx_writeback(sc, &ctx);
			return;
		}
	}
	printf("\nWINEBOX: unhandled exception %x at %x\n", rec.code, rec.addr);
	printf("CTX eip=%x esp=%x ebp=%x eax=%x ebx=%x ecx=%x edx=%x\n",
	       ctx.eip, ctx.esp, ctx.ebp, ctx.eax, ctx.ebx, ctx.ecx, ctx.edx);
	unsigned* sp = (unsigned*)ctx.esp;
	for(int i = 0; i < 10; i++)
		printf("  [%x]=%x", (unsigned)&sp[i], sp[i]);
	printf("\n");
	trc_dump();
	w_exit((int)rec.code);
}
static void seh_install(void){
	extern int sigaction(int, void(*)(int), void*);
	extern void seh_sigentry(int);
	void (*h)(int) = (void(*)(int))seh_sigentry;
	sigaction(11 /*SIGSEGV*/, h, 0);
	sigaction(4  /*SIGILL*/,  h, 0);
	sigaction(8  /*SIGFPE*/,  h, 0);
	sigaction(10 /*SIGBUS*/,  h, 0);
}

static void STDCALL k_RaiseException(unsigned c, unsigned f, unsigned n, const void* a){
	wb_exc_rec_t rec; memset(&rec, 0, sizeof(rec));
	wb_ctx_t ctx; memset(&ctx, 0, sizeof(ctx));
	rec.code = c; rec.flags = f & 1;              // NONCONTINUABLE
	rec.addr = ((unsigned*)&c)[-3];               // caller return addr
	if(n > 15) n = 15;
	rec.nparams = n;
	if(a) memcpy(rec.params, a, n * 4);
	if(seh_dispatch(&rec, &ctx)){
		if(rec.flags & 1){
			printf("WINEBOX: noncontinuable exception resumed\n");
			w_exit(0xC0000025);
		}
		return;
	}
	if(wb_unhandled_filter){
		unsigned info[2] = {(unsigned)&rec, (unsigned)&ctx};
		int (*fn)(unsigned*) = (void*)wb_unhandled_filter;
		if(fn(info) == -1) return;
	}
	printf("\nWINEBOX: unhandled exception %x at %x\n", rec.code, rec.addr);
	trc_dump();
	w_exit((int)c);
}
static void STDCALL n_RtlUnwind(unsigned target, wb_exc_rec_t* rec,
                                unsigned ret, wb_ctx_t* ctx){
	seh_unwind(target, rec, ctx);
}
static unsigned STDCALL k_SetUnhandledExceptionFilter(void* f){
	unsigned old = wb_unhandled_filter;
	wb_unhandled_filter = (unsigned)f;
	return old;
}
static int STDCALL k_UnhandledExceptionFilter(void* info){
	unsigned* p = (unsigned*)info;
	wb_exc_rec_t* rec = (wb_exc_rec_t*)p[0];
	wb_ctx_t* ctx = (wb_ctx_t*)p[1];
	if(wb_unhandled_filter){
		int (*f)(unsigned*) = (void*)wb_unhandled_filter;
		return f(p);
	}
	if(seh_dispatch(rec, ctx)) return -1;         // continue execution
	return 0;                                     // continue search → die
}
static void STDCALL k_SetLastError(unsigned e){ w_lasterr = e; }
static unsigned STDCALL k_GetLastError(void){ return w_lasterr; }
static unsigned STDCALL k_FormatMessageA(unsigned flags, const void* src, unsigned id,
		unsigned lang, char* buf, unsigned size, void* args){
	if(!size) return 0;
	int n = snprintf(buf, size, "Win32 error %u", id);
	buf[size - 1] = 0;
	return (unsigned)n;
}

static void STDCALL k_InitializeCriticalSection(void* cs){ memset(cs, 0, 24); }
static void STDCALL k_DeleteCriticalSection(void* cs){}
static void STDCALL k_EnterCriticalSection(void* cs){}
static void STDCALL k_LeaveCriticalSection(void* cs){}
static int STDCALL k_InitializeCriticalSectionEx(void* cs, unsigned a, unsigned b){
	memset(cs, 0, 24); return 1;
}
static int STDCALL k_TryEnterCriticalSection(void* cs){ return 1; }

static unsigned* tls_slots;
static unsigned STDCALL k_TlsAlloc(void){
	for(unsigned i = 0; i < 64; i++)
		if(!tls_slots[i + 8]){ tls_slots[i + 8] = 1; return i; }
	return (unsigned)-1;
}
static int STDCALL k_TlsSetValue(unsigned idx, void* v){
	if(idx >= 64){ w_lasterr = 87; return 0; }
	tls_slots[idx + 8] = (unsigned)v;
	return 1;
}
static void* STDCALL k_TlsGetValue(unsigned idx){
	if(idx >= 64){ w_lasterr = 87; return 0; }
	return (void*)tls_slots[idx + 8];
}
static int STDCALL k_TlsFree(unsigned idx){
	if(idx >= 64) return 0;
	tls_slots[idx + 8] = 0;
	return 1;
}

static unsigned STDCALL k_GetEnvironmentVariableA(const char* n, char* out, unsigned n_size){
	const char* v = getenv(n);
	if(!v){ w_lasterr = 203; return 0; }
	unsigned l = strlen(v);
	if(l < n_size){ strcpy(out, v); return l; }
	return l + 1;
}
static unsigned STDCALL k_GetEnvironmentVariableW(const unsigned short* n, unsigned short* out, unsigned sz){
	char nb[128]; int i = 0;
	while(n[i] && i < 127){ nb[i] = (char)n[i]; i++; }
	nb[i] = 0;
	const char* v = getenv(nb);
	if(!v){ w_lasterr = 203; return 0; }
	unsigned l = 0;
	if(sz){
		while(v[l] && l < sz - 1){ out[l] = (unsigned char)v[l]; l++; }
		out[l] = 0;
	}
	return l;
}
static int STDCALL k_SetEnvironmentVariableA(const char* n, const char* v){
	setenv(n, v ? v : "", 1);
	return 1;
}
static char* STDCALL k_GetEnvironmentStringsA(void){
	static char envblk[1024];
	static int init;
	if(!init){
		init = 1;
		char* o = envblk;
		const char* kv[] = {"PATH=/APPS", "HOME=/APPDATA", "SYSTEMROOT=C:\\WIN", "COMSPEC=C:\\CMD.EXE", 0};
		for(int i = 0; kv[i]; i++){ strcpy(o, kv[i]); o += strlen(kv[i]) + 1; }
		*o = 0;
	}
	return envblk;
}
static int STDCALL k_FreeEnvironmentStringsA(char* p){ return 1; }
static const char* STDCALL k_GetCommandLineA(void){ return cmdline_buf; }
static const unsigned short* STDCALL k_GetCommandLineW(void){
	static unsigned short wbuf[512];
	unsigned i = 0;
	for(; cmdline_buf[i] && i < 510; i++) wbuf[i] = (unsigned char)cmdline_buf[i];
	wbuf[i] = 0;
	return wbuf;
}
static unsigned STDCALL k_GetCommandLineW_stub(void){ return (unsigned)k_GetCommandLineW(); }

static int STDCALL k_GetConsoleMode(unsigned h, unsigned* mode){
	if(!mode) return 0;
	*mode = 3;
	return wh_get(h) >= 0;
}
static int STDCALL k_SetConsoleMode(unsigned h, unsigned mode){ return 1; }
static unsigned STDCALL k_GetConsoleCP(void){ return 437; }
static unsigned STDCALL k_GetConsoleOutputCP(void){ return 437; }
static int STDCALL k_SetConsoleCP(unsigned c){ return 1; }
static int STDCALL k_SetConsoleOutputCP(unsigned c){ return 1; }
static int STDCALL k_GetConsoleScreenBufferInfo(unsigned h, void* out){
	unsigned short* u = out;
	memset(out, 0, 22);
	u[0] = 80; u[1] = 25;
	u[5] = 7;
	u[6] = 0; u[7] = 0; u[8] = 79; u[9] = 24;
	u[10] = 80; u[11] = 25;
	return 1;
}
static int STDCALL k_SetConsoleCursorPosition(unsigned h, unsigned pos){ return 1; }
static int STDCALL k_SetConsoleTextAttribute(unsigned h, unsigned a){ return 1; }
static int STDCALL k_GetNumberOfConsoleInputEvents(unsigned h, unsigned* n){ *n = 0; return 1; }
static int STDCALL k_ReadConsoleInputA(unsigned h, void* b, unsigned n, unsigned* r){ *r = 0; return 1; }
static int STDCALL k_PeekConsoleInputW(unsigned h, void* b, unsigned n, unsigned* r){ *r = 0; return 1; }
static int STDCALL k_FillConsoleOutputCharacterA(unsigned h, int c, unsigned n, unsigned p, unsigned* w){ *w = n; return 1; }
static int STDCALL k_FillConsoleOutputAttribute(unsigned h, unsigned a, unsigned n, unsigned p, unsigned* w){ *w = n; return 1; }
static unsigned STDCALL k_GetConsoleTitleA(char* b, unsigned n){ if(n) b[0] = 0; return 0; }
static int STDCALL k_SetConsoleTitleA(const char* t){ return 1; }
static unsigned STDCALL k_CreateConsoleScreenBuffer(unsigned a, unsigned s, void* sa, unsigned m, void* r){ return 0x2100; }
static int STDCALL k_SetConsoleActiveScreenBuffer(unsigned h){ return 1; }
static int STDCALL k_SetConsoleScreenBufferSize(unsigned h, unsigned s){ return 1; }
static int STDCALL k_SetConsoleCtrlHandler(void* h, int add){ return 1; }
static int STDCALL k_GenerateConsoleCtrlEvent(unsigned e, unsigned g){ return 1; }
static int STDCALL k_AreFileApisANSI(void){ return 1; }
static int STDCALL k_SetFileApisToANSI(void){ return 1; }
static int STDCALL k_FreeConsole(void){ return 1; }
static int STDCALL k_AllocConsole(void){ return 1; }
static int STDCALL k_AttachConsole(unsigned pid){ return 1; }

static int STDCALL k_GetCPInfo(unsigned cp, void* out){
	unsigned* u = out;
	u[0] = 1;
	u[1] = '?';
	u[2] = 0;
	memset((char*)out + 8, 0, 12);
	return 1;
}
static int STDCALL k_IsValidCodePage(unsigned cp){ return cp == 437 || cp == 1252 || cp == 65001; }
static unsigned STDCALL k_GetACP(void){ return 437; }
static unsigned STDCALL k_GetOEMCP(void){ return 437; }
static int utf16len(const unsigned short* s){ int n = 0; while(s[n]) n++; return n; }
static int STDCALL k_MultiByteToWideChar(unsigned cp, unsigned flags, const char* src,
		int srclen, unsigned short* dst, int dstlen){
	if(srclen < 0) srclen = (int)strlen(src) + 1;
	if(!dst) return srclen;
	int i = 0;
	for(; i < srclen && i < dstlen; i++) dst[i] = (unsigned char)src[i];
	return i;
}
static int STDCALL k_WideCharToMultiByte(unsigned cp, unsigned flags, const unsigned short* src,
		int srclen, char* dst, int dstlen, const char* def, int* used){
	if(srclen < 0) srclen = utf16len(src) + 1;
	if(!dst) return srclen;
	int i = 0;
	for(; i < srclen && i < dstlen; i++) dst[i] = src[i] < 0x80 ? (char)src[i] : '?';
	return i;
}
static int STDCALL k_CompareStringW(unsigned loc, unsigned f, const unsigned short* a, int al,
		const unsigned short* b, int bl){
	if(al < 0) al = utf16len(a);
	if(bl < 0) bl = utf16len(b);
	int m = al < bl ? al : bl;
	for(int i = 0; i < m; i++)
		if(a[i] != b[i]) return a[i] < b[i] ? 1 : 3;
	return al == bl ? 2 : (al < bl ? 1 : 3);
}
static int STDCALL k_GetStringTypeW(unsigned t, const unsigned short* s, int n, unsigned short* out){
	int l = n < 0 ? utf16len(s) : n;
	for(int i = 0; i < l; i++){
		unsigned short c = s[i];
		out[i] = (c >= 'A' && c <= 'Z' ? 1 : 0) | (c >= 'a' && c <= 'z' ? 2 : 0)
		       | (c >= '0' && c <= '9' ? 4 : 0) | (c == ' ' ? 8 : 0) | 0x8000;
	}
	return 1;
}
static int STDCALL k_LCMapStringW(unsigned loc, unsigned flags, const unsigned short* s, int n,
		unsigned short* out, int m){
	int l = n < 0 ? utf16len(s) : n;
	if(out && m){
		int i = 0;
		for(; i < l && i < m; i++){
			unsigned short c = s[i];
			out[i] = (flags & 0x200) ? ((c >= 'a' && c <= 'z') ? (unsigned short)(c - 32) : c) : c;
		}
		return i;
	}
	return l;
}

// Sync objects are implemented further down (shared-address-space structs
// + sleep-poll blocking). Forward decls let the import table stay simple.
static unsigned wb_evt_create(int manual, int init, const char* n);
static int      wb_evt_set(unsigned h, int v);
static int      wb_evt_pulse(unsigned h);
static unsigned wb_wait_obj(unsigned h, unsigned ms);
static unsigned wb_msgwait(unsigned n, const unsigned* h, int all,
                           unsigned ms, unsigned w);
static unsigned STDCALL k_CreateEventA(void* sa, int manual, int init, const char* n){ (void)sa; return wb_evt_create(manual, init, n); }
static int STDCALL k_SetEvent(unsigned h){ return wb_evt_set(h, 1); }
static int STDCALL k_ResetEvent(unsigned h){ return wb_evt_set(h, 0); }
static int STDCALL k_PulseEvent(unsigned h){ return wb_evt_pulse(h); }
static unsigned STDCALL k_WaitForSingleObject(unsigned h, unsigned ms){ return wb_wait_obj(h, ms); }
static unsigned STDCALL k_WaitForMultipleObjects(unsigned n, const unsigned* h, int all, unsigned ms){
	if(all){
		unsigned waited = 0;
		for(unsigned i = 0; i < n; i++){
			unsigned rem = (ms == 0xFFFFFFFFu) ? ms : (ms > waited ? ms - waited : 0);
			if(wb_wait_obj(h[i], rem) == 0x102) return 0x102;
			waited += 55;                       // sleep-poll granularity
		}
		return 0;
	}
	unsigned waited = 0;
	for(;;){
		for(unsigned i = 0; i < n; i++)
			if(wb_wait_obj(h[i], 0) != 0x102) return i;
		if(!ms) return 0x102;
		if(ms != 0xFFFFFFFFu && waited >= ms) return 0x102;
		wb_sleep_ms(55); waited += 55;
	}
}
static unsigned STDCALL k_MsgWaitForMultipleObjects(unsigned n, const unsigned* h, int all, unsigned ms, unsigned w){
	return wb_msgwait(n, h, all, ms, w);
}
static int STDCALL k_GetOverlappedResult(unsigned h, void* ov, unsigned* n, int wait){ return 0; }
static int STDCALL k_DeviceIoControl(unsigned h, unsigned code, void* in, unsigned ni, void* out, unsigned no, unsigned* r, void* ov){ return 0; }
static int STDCALL k_PeekNamedPipe(unsigned h, void* b, unsigned n, unsigned* r, unsigned* a, unsigned* l){ return 0; }
static int STDCALL k_CreatePipe(unsigned* r, unsigned* w, void* sa, unsigned sz){
	int pfd[2];
	if(pipe(pfd) < 0) return 0;
	*r = wh_alloc(pfd[0]);
	*w = wh_alloc(pfd[1]);
	return 1;
}
static unsigned STDCALL k_CreateNamedPipeA(const char* n, unsigned a, unsigned b, unsigned c,
		unsigned d, unsigned e, unsigned f, unsigned g, void* sa){ return (unsigned)-1; }
static int STDCALL k_DuplicateHandle(unsigned sp, unsigned sh, unsigned tp, unsigned* th,
		unsigned acc, int inh, unsigned opts){
	int fd = wh_get(sh);
	if(fd < 0) return 0;
	if(th) *th = wh_alloc(dup(fd));
	return 1;
}
static int STDCALL k_SetHandleInformation(unsigned h, unsigned m, unsigned f){ return 1; }
static int STDCALL k_GetHandleInformation(unsigned h, unsigned* f){ if(f)*f = 1; return 1; }

static unsigned STDCALL k_GetTempPathA(unsigned n, char* out){
	const char* t = "/APPDATA/";
	unsigned l = strlen(t);
	if(l >= n) return l + 1;
	strcpy(out, t);
	return l;
}
static unsigned STDCALL k_GetTempFileNameA(const char* dir, const char* pre, unsigned num, char* out){
	snprintf(out, 260, "%s%stmp%u", dir ? dir : "/APPDATA/",
	         pre ? pre : "bb", num ? num : 1);
	return 1;
}
static unsigned STDCALL k_GetSystemDirectoryA(char* out, unsigned n){
	if(n < 13) return 13;
	strcpy(out, "C:\\WIN\\SYS32"); return 12;
}
static unsigned STDCALL k_GetWindowsDirectoryA(char* out, unsigned n){
	if(n < 7) return 7;
	strcpy(out, "C:\\WIN"); return 6;
}
static int STDCALL k_GetDiskFreeSpaceA(const char* r, unsigned* a, unsigned* b, unsigned* c, unsigned* d){
	if(a)*a = 512; if(b)*b = 8; if(c)*c = 65536; if(d)*d = 1024;
	return 1;
}
static int STDCALL k_GetDiskFreeSpaceExA(const char* r, void* a, void* b, void* c){
	if(a)memset(a, 0, 8);
	if(b){ memset(b, 0, 8); *(unsigned*)b = 0x100000; }
	if(c)memset(c, 0, 8);
	return 1;
}
static unsigned STDCALL k_GetDriveTypeA(const char* r){ return 3; }
static unsigned STDCALL k_GetLogicalDrives(void){ return 4; }
static int STDCALL k_GetVolumeInformationA(const char* r, char* vn, unsigned vs,
		unsigned* sn, unsigned* mc, unsigned* fl, char* fn, unsigned fs){
	if(vn && vs){ strncpy(vn, "GEMINI", vs); vn[vs - 1] = 0; }
	if(sn)*sn = 0x12345678; if(mc)*mc = 255; if(fl)*fl = 0;
	if(fn && fs){ strncpy(fn, "GFS", fs); fn[fs - 1] = 0; }
	return 1;
}
static unsigned STDCALL k_GetCompressedFileSizeA(const char* p, unsigned* hi){
	if(k_GetFileAttributesA(p) == (unsigned)-1) return (unsigned)-1;
	int fd = open(p, O_RDONLY);
	if(fd < 0) return (unsigned)-1;
	int e = (int)lseek(fd, 0, 2);
	close(fd);
	return (unsigned)e;
}
static int STDCALL k_DeleteFileA(const char* p){ return unlink(p) == 0; }
static int STDCALL k_MoveFileExA(const char* a, const char* b, unsigned f){ return rename(a, b) == 0; }
static int STDCALL k_CreateDirectoryA(const char* p, void* sa){ return mkdir(p, 0777) == 0; }
static int STDCALL k_RemoveDirectoryA(const char* p){ return rmdir(p) == 0; }
static int STDCALL k_CopyFileA(const char* a, const char* b, int fe){
	int s = open(a, O_RDONLY);
	if(s < 0) return 0;
	int dfd = open(b, O_WRONLY | O_CREAT | O_TRUNC);
	if(dfd < 0){ close(s); return 0; }
	char buf[512]; int n;
	while((n = (int)read(s, buf, 512)) > 0) write(dfd, buf, n);
	close(s); close(dfd);
	return 1;
}
static int STDCALL k_FileTimeToLocalFileTime(const void* in, void* out){ memcpy(out, in, 8); return 1; }
static int STDCALL k_GetFileTime(unsigned h, void* c, void* a, void* w){
	if(c)memset(c, 0, 8); if(a)memset(a, 0, 8); if(w)memset(w, 0, 8);
	return 1;
}
static int STDCALL k_SetFileTime(unsigned h, void* c, void* a, void* w){ return 1; }
static int STDCALL k_LockFileEx(unsigned h, unsigned f, unsigned r, unsigned lo, unsigned hi, void* ov){ return 1; }
static int STDCALL k_UnlockFile(unsigned h, unsigned a, unsigned b, unsigned c, unsigned d){ return 1; }
static int STDCALL k_GetComputerNameA(char* b, unsigned* n){
	if(!n || *n < 7){ if(n) *n = 7; return 0; }   // "GEMINI"+NUL needed
	strcpy(b, "GEMINI"); *n = 6; return 1;
}
static int STDCALL k_GetUserNameA(char* b, unsigned* n){
	if(!n || *n < 7){ if(n) *n = 7; return 0; }
	strcpy(b, "gemini"); *n = 6; return 1;
}
// W wrappers: convert the wide string args then delegate to the A body.
// Without these the import table's W-name->A-fn aliases feed UTF-16 data to
// ANSI parsers (a wide path reads as its first character then NUL).
static unsigned STDCALL k_FindFirstFileA(const char* spec, void* data);
static int STDCALL k_DeleteFileW(const unsigned short* p){
	char b[256]; return k_DeleteFileA(wb_w2a(p, b, sizeof(b)));
}
static int STDCALL k_MoveFileExW(const unsigned short* a, const unsigned short* b, unsigned f){
	char ba[256], bb[256];
	return k_MoveFileExA(wb_w2a(a, ba, sizeof(ba)), wb_w2a(b, bb, sizeof(bb)), f);
}
static int STDCALL k_MoveFileW(const unsigned short* a, const unsigned short* b){
	return k_MoveFileExW(a, b, 1);          // MOVEFILE_REPLACE_EXISTING
}
static int STDCALL k_CopyFileW(const unsigned short* a, const unsigned short* b, int fe){
	char ba[256], bb[256];
	return k_CopyFileA(wb_w2a(a, ba, sizeof(ba)), wb_w2a(b, bb, sizeof(bb)), fe);
}
static int STDCALL k_CreateDirectoryW(const unsigned short* p, void* sa){
	char b[256]; return k_CreateDirectoryA(wb_w2a(p, b, sizeof(b)), sa);
}
static int STDCALL k_RemoveDirectoryW(const unsigned short* p){
	char b[256]; return k_RemoveDirectoryA(wb_w2a(p, b, sizeof(b)));
}
static int STDCALL k_SetFileAttributesW(const unsigned short* p, unsigned a){
	char b[256]; return k_SetFileAttributesA(wb_w2a(p, b, sizeof(b)), a);
}
static unsigned STDCALL k_FindFirstFileW(const unsigned short* spec, void* data){
	char sb[256]; return k_FindFirstFileA(wb_w2a(spec, sb, sizeof(sb)), data);
}
static unsigned STDCALL k_GetTempPathW(unsigned n, unsigned short* out){
	char tb[256]; unsigned r = k_GetTempPathA(sizeof(tb), tb);
	if(r >= n) return r;
	return wb_a2w(tb, out, n) - 1;
}
static unsigned STDCALL k_GetTempFileNameW(const unsigned short* dir,
		const unsigned short* pre, unsigned num, unsigned short* out){
	char db[256], pb[64], ob[260];
	unsigned r = k_GetTempFileNameA(wb_w2a(dir, db, sizeof(db)),
	                              wb_w2a(pre, pb, sizeof(pb)), num, ob);
	return r ? wb_a2w(ob, out, 260) - 1 : 0;
}
static unsigned STDCALL k_GetSystemDirectoryW(unsigned short* out, unsigned n){
	char tb[256]; k_GetSystemDirectoryA(tb, sizeof(tb));
	return wb_a2w(tb, out, n) - 1;
}
static unsigned STDCALL k_GetWindowsDirectoryW(unsigned short* out, unsigned n){
	char tb[256]; k_GetWindowsDirectoryA(tb, sizeof(tb));
	return wb_a2w(tb, out, n) - 1;
}
static int STDCALL k_GetComputerNameW(unsigned short* b, unsigned* n){
	char tb[64]; unsigned l = 63;
	if(!k_GetComputerNameA(tb, &l)) return 0;
	*n = wb_a2w(tb, b, *n ? *n + 1 : 64) - 1; return 1;
}
static int STDCALL k_GetUserNameW(unsigned short* b, unsigned* n){
	char tb[64]; unsigned l = 63;
	if(!k_GetUserNameA(tb, &l)) return 0;
	*n = wb_a2w(tb, b, *n ? *n + 1 : 64) - 1; return 1;
}
static int STDCALL k_SetEnvironmentVariableW(const unsigned short* n, const unsigned short* v){
	char nb[128], vb[512];
	return k_SetEnvironmentVariableA(wb_w2a(n, nb, sizeof(nb)),
	                                 v ? wb_w2a(v, vb, sizeof(vb)) : 0);
}
static unsigned STDCALL k_GetFullPathNameW(const unsigned short* p, unsigned n,
		unsigned short* out, unsigned short** filepart){
	char pb[256], ob[256]; char* fp = 0;
	unsigned r = k_GetFullPathNameA(wb_w2a(p, pb, sizeof(pb)), sizeof(ob), ob, &fp);
	if(r >= n) return r;
	unsigned w = wb_a2w(ob, out, n) - 1;
	if(filepart) *filepart = out + (fp ? (int)(fp - ob) : 0);
	return w;
}
static int STDCALL k_FormatMessageW(unsigned fl, const void* src,
		unsigned id, unsigned lang, unsigned short* out, unsigned n,
		void* args);
static unsigned STDCALL k_GetUserDefaultLCID(void){ return 0x409; }
static int STDCALL k_IsDBCSLeadByte(unsigned char c){ return 0; }
static int STDCALL k_IsDBCSLeadByteEx(unsigned cp, unsigned char c){ return 0; }
static int STDCALL k_IsWow64Process(unsigned h, int* out){ *out = 0; return 1; }
static unsigned STDCALL k_SetThreadUILanguage(unsigned l){ return 0x409; }
static void* STDCALL k_EncodePointer(void* p){ return (void*)((unsigned)p ^ 0xA5A5A5A5u); }
static void* STDCALL k_DecodePointer(void* p){ return (void*)((unsigned)p ^ 0xA5A5A5A5u); }
static unsigned STDCALL k_FindFirstVolumeW(unsigned short* b, unsigned n){ return (unsigned)-1; }
static int STDCALL k_FindNextVolumeW(unsigned h, unsigned short* b, unsigned n){ return 0; }
static int STDCALL k_FindVolumeClose(unsigned h){ return 1; }
static unsigned STDCALL k_CreateToolhelp32Snapshot(unsigned f, unsigned pid){ return (unsigned)-1; }
static int STDCALL k_Process32First(unsigned h, void* e){ return 0; }
static int STDCALL k_Process32Next(unsigned h, void* e){ return 0; }
static int STDCALL k_GetProcessAffinityMask(unsigned h, unsigned* a, unsigned* b){ *a = 1; *b = 1; return 1; }
static int STDCALL k_GetProcessTimes(unsigned h, void* a, void* b, void* c, void* d){
	memset(a, 0, 8); memset(b, 0, 8); memset(c, 0, 8); memset(d, 0, 8);
	return 1;
}
static int STDCALL k_ReadProcessMemory(unsigned h, const void* a, void* b, unsigned n, unsigned* r){
	memcpy(b, a, n); if(r)*r = n; return 1;
}
static unsigned STDCALL k_CreateRemoteThread(unsigned h, void* a, unsigned s, void* f, void* p, unsigned fl, unsigned* id){ return 0; }
static unsigned STDCALL k_CreateFileMappingA(unsigned h, void* sa, unsigned prot, unsigned hi, unsigned lo, const char* n){ return 0; }
static void* STDCALL k_MapViewOfFile(unsigned h, unsigned a, unsigned b, unsigned c, unsigned d){ return 0; }
static int STDCALL k_UnmapViewOfFile(const void* p){ return 1; }
static int STDCALL k_SetSystemTime(const void* st){ return 0; }
static int STDCALL k_ReadDirectoryChangesW(unsigned h, void* b, unsigned n, int w, unsigned f, unsigned* r, void* ov, void* cb){ return 0; }

// findfirst/findnext — WIN32_FIND_DATAA
static int pat_match2(const char* pat, const char* str){
	const char* sp = 0, *ss = 0;
	while(*str){
		if(*pat == '?' || toupper((unsigned char)*pat) == toupper((unsigned char)*str)){ pat++; str++; }
		else if(*pat == '*'){ sp = ++pat; ss = str; }
		else if(sp){ pat = sp; str = ++ss; }
		else return 0;
	}
	while(*pat == '*') pat++;
	return !*pat;
}
#define MAX_FH 16
static int  fh_used[MAX_FH];
static char fh_dir[MAX_FH][256];
static char fh_pat[MAX_FH][64];

static int find_next_into(int i, void* data){
	DIR* d = opendir(fh_dir[i]);
	if(!d) return 0;
	struct dirent* de;
	while((de = readdir(d))){
		if(pat_match2(fh_pat[i], de->d_name)){
			char* n = (char*)data + 44;
			strncpy(n, de->d_name, 259); n[259] = 0;
			((unsigned*)data)[0] = (de->d_type == 4) ? 0x10 : 0x20;
			closedir(d);
			return 1;
		}
	}
	closedir(d);
	return 0;
}
static unsigned STDCALL k_FindFirstFileA(const char* spec, void* data){
	char dir[256]; strncpy(dir, spec, 255); dir[255] = 0;
	char* c = dir;
	while(*c){ if(*c == '\\') *c = '/'; c++; }
	char* sep = strrchr(dir, '/');
	const char* pat = "*";
	if(sep){ pat = sep + 1; *sep = 0; if(!dir[0]) strcpy(dir, "/"); }
	else { strcpy(dir, "."); pat = spec; }
	if(dir[0] && dir[1] == ':'){            // C:\foo -> /APPDATA/foo
		char xp[256];
		snprintf(xp, sizeof(xp), "/APPDATA/%s", dir + 2);
		strcpy(dir, xp);
	}
	int i;
	for(i = 0; i < MAX_FH; i++) if(!fh_used[i]) break;
	if(i == MAX_FH){ w_lasterr = 8; return (unsigned)-1; }
	fh_used[i] = 1;
	strcpy(fh_dir[i], dir);
	strncpy(fh_pat[i], pat, 63); fh_pat[i][63] = 0;
	// consume the first match now; mark next call to resume after it
	if(!find_next_into(i, data)){
		fh_used[i] = 0;
		w_lasterr = 2;
		return (unsigned)-1;
	}
	// remember the name we returned so FindNext skips it
	strncpy((char*)data + 320, "x", 1);    // scratch — not used
	return 0x4000 + i;
}
static int STDCALL k_FindNextFileA(unsigned h, void* data){
	if(h < 0x4000 || h >= 0x4000 + MAX_FH){ w_lasterr = 6; return 0; }
	int i = (int)h - 0x4000;
	// skip until we pass the previously returned name (already in data+44)
	char prev[260]; strncpy(prev, (char*)data + 44, 259); prev[259] = 0;
	DIR* d = opendir(fh_dir[i]);
	if(!d){ w_lasterr = 18; return 0; }
	struct dirent* de;
	int saw_prev = 0;
	while((de = readdir(d))){
		if(!pat_match2(fh_pat[i], de->d_name)) continue;
		if(!saw_prev){
			if(!strcmp(de->d_name, prev)) saw_prev = 1;
			continue;
		}
		char* n = (char*)data + 44;
		strncpy(n, de->d_name, 259); n[259] = 0;
		((unsigned*)data)[0] = (de->d_type == 4) ? 0x10 : 0x20;
		closedir(d);
		return 1;
	}
	closedir(d);
	w_lasterr = 18;
	return 0;
}
static int STDCALL k_FindClose(unsigned h){
	if(h >= 0x4000 && h < 0x4000 + MAX_FH) fh_used[h - 0x4000] = 0;
	return 1;
}

// advapi32 — registry/tokens report "not found" cleanly
// ---- minimal in-memory registry (session-scoped) -----------------------------
#define REG_HK0 0x7800
static struct { int used; char path[96]; } reg_keys[24];
static struct { int used, key; char name[64]; unsigned type, len;
                unsigned char data[48]; } reg_vals[64];
static int reg_open(unsigned h, const char* name, void* out, int create){
	char path[128];
	if(h >= REG_HK0 && h < REG_HK0 + 24 && reg_keys[h - REG_HK0].used)
		snprintf(path, sizeof(path), "%s\\%s",
		         reg_keys[h - REG_HK0].path, name ? name : "");
	else snprintf(path, sizeof(path), "%s\\%s",
		h == 0x80000001u || h == 0x80000000u ? "hkcu" :
		h == 0x80000002u || h == 0x80000003u ? "hklm" :
		h == 0x80000005u ? "hkcr" : "hku", name ? name : "");
	for(char* c = path; *c; c++) if(*c >= 'A' && *c <= 'Z') *c += 32;
	int i;
	for(i = 0; i < 24; i++)
		if(reg_keys[i].used && !strcmp(reg_keys[i].path, path)) break;
	if(i == 24 && create){
		for(i = 0; i < 24 && reg_keys[i].used; i++);
		if(i < 24){ reg_keys[i].used = 1;
			strncpy(reg_keys[i].path, path, 95); reg_keys[i].path[95] = 0; }
	}
	if(i == 24) return 2;
	if(out) *(unsigned*)out = REG_HK0 + i;
	return 0;
}
static int reg_valid(unsigned k){
	return k >= REG_HK0 && k < REG_HK0 + 24 && reg_keys[k - REG_HK0].used;
}
static int reg_val_slot(int ki, const char* name, int create){
	char nm[64]; int i;
	strncpy(nm, name ? name : "", 63); nm[63] = 0;
	for(char* c = nm; *c; c++) if(*c >= 'A' && *c <= 'Z') *c += 32;
	for(i = 0; i < 64; i++)
		if(reg_vals[i].used && reg_vals[i].key == ki && !strcmp(reg_vals[i].name, nm)) return i;
	if(!create) return -1;
	for(i = 0; i < 64 && reg_vals[i].used; i++);
	if(i == 64) return -1;
	reg_vals[i].used = 1; reg_vals[i].key = ki;
	strcpy(reg_vals[i].name, nm); reg_vals[i].len = 0;
	return i;
}
static int reg_set(unsigned k, const char* name, unsigned t, const void* d, unsigned sz){
	if(!reg_valid(k)) return 6;
	int i = reg_val_slot(k - REG_HK0, name, 1);
	if(i < 0) return 5;
	reg_vals[i].type = t;
	reg_vals[i].len = sz > 48 ? 48 : sz;
	if(d && sz) memcpy(reg_vals[i].data, d, reg_vals[i].len);
	return 0;
}
static int reg_query(unsigned k, const char* name, unsigned* t, void* d, unsigned* s){
	if(!reg_valid(k)) return 2;
	int i = reg_val_slot(k - REG_HK0, name, 0);
	if(i < 0) return 2;
	if(t) *t = reg_vals[i].type;
	if(s){
		if(d) memcpy(d, reg_vals[i].data,
		             *s < reg_vals[i].len ? *s : reg_vals[i].len);
		*s = reg_vals[i].len;
	}
	return 0;
}
// Hive persistence: both tables serialize verbatim (fixed-size records)
// to /APPDATA/WINREG.BIN. Concurrent saves are serialized with a lockfile:
// O_EXCL creation is atomic in the kernel, so the first creator wins and
// everyone else spin-waits a tick at a time. Without it, two processes
// reading generation N and writing N+1 in any interleaving lose keys —
// merge-union alone cannot close that window (REGTEST flaked on exactly
// this). A process dying mid-save leaks the lock; accepted, documented.
static int reg_lock(void){
	for(int t = 0; t < 400; t++){
		int fd = open("/APPDATA/WINREG.LCK", O_WRONLY | O_CREAT | O_EXCL);
		if(fd >= 0){ close(fd); return 1; }
		__syscall1(SYS_PROCESS_SLEEP, 1);
	}
	return 0;
}
static void reg_unlock(void){ unlink("/APPDATA/WINREG.LCK"); }
static void reg_save(void){
	// Merge with the on-disk hive before writing: verbatim overwrite lets
	// a later-exiting process clobber keys it never knew about. Keys and
	// values are append-only, so union is the correct merge: file entries
	// survive, in-memory entries win per key+name.
	static struct { int used; char path[96]; } fk[24];
	static struct { int used, key; char name[64]; unsigned type, len;
	                unsigned char data[48]; } fv[64];
	int locked = reg_lock();
	memset(fk, 0, sizeof fk);
	memset(fv, 0, sizeof fv);
	int fd = open("/APPDATA/WINREG.BIN", O_RDONLY);
	if(fd >= 0){
		unsigned hdr[4];
		if(read(fd, hdr, sizeof hdr) == (int)sizeof hdr &&
		   hdr[0] == 0x47455257u){
			if(read(fd, fk, sizeof fk) == (int)sizeof fk)
				read(fd, fv, sizeof fv);
		}
		close(fd);
	}
	int kmap[24];
	for(int i = 0; i < 24; i++){
		kmap[i] = -1;
		if(!reg_keys[i].used) continue;
		int j;
		for(j = 0; j < 24; j++)
			if(fk[j].used && !strcmp(fk[j].path, reg_keys[i].path)) break;
		if(j == 24){
			for(j = 0; j < 24 && fk[j].used; j++);
			if(j < 24){
				fk[j].used = 1;
				strncpy(fk[j].path, reg_keys[i].path, 95);
				fk[j].path[95] = 0;
			}
		}
		if(j < 24) kmap[i] = j;
	}
	for(int i = 0; i < 64; i++){
		if(!reg_vals[i].used) continue;
		int mk = reg_vals[i].key;
		if(mk < 0 || mk >= 24 || kmap[mk] < 0) continue;
		int fi = kmap[mk], j;
		for(j = 0; j < 64; j++)
			if(fv[j].used && fv[j].key == fi &&
			   !strcmp(fv[j].name, reg_vals[i].name)) break;
		if(j == 64){
			for(j = 0; j < 64 && fv[j].used; j++);
			if(j == 64) continue;
		}
		fv[j].used = 1;
		fv[j].key = fi;
		strncpy(fv[j].name, reg_vals[i].name, 63);
		fv[j].type = reg_vals[i].type;
		fv[j].len = reg_vals[i].len;
		memcpy(fv[j].data, reg_vals[i].data, 48);
	}
	// Write-to-temp + rename: with a dozen winebox processes exiting in a
	// burst, a direct O_TRUNC write leaves the hive zero-length for the
	// whole save — a concurrent saver merging in that window reads an
	// "empty" hive and then clobbers the completed one, losing keys
	// (REGTEST flaked exactly this way: passed with slow printf-observability
	// builds, failed without). The rename is the atomic commit point.
	// per-pid tmp name: concurrent savers must not share the scratch file
	char tmp[64];
	snprintf(tmp, sizeof tmp, "/APPDATA/WR%04X.TMP", getpid() & 0xFFFF);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC);
	if(fd < 0) return;
	unsigned hdr[4] = {0x47455257u, 1, 24, 64};    // 'WREG', v1
	if(write(fd, hdr, sizeof hdr) < 0){ close(fd); return; }
	write(fd, fk, sizeof fk);
	write(fd, fv, sizeof fv);
	close(fd);
	rename(tmp, "/APPDATA/WINREG.BIN");
	if(locked) reg_unlock();
}
static void reg_load(void){
	int fd = open("/APPDATA/WINREG.BIN", O_RDONLY);
	if(fd < 0) return;
	unsigned hdr[4];
	if(read(fd, hdr, sizeof hdr) == (int)sizeof hdr && hdr[0] == 0x47455257u){
		if(read(fd, reg_keys, sizeof reg_keys) < 0){ close(fd); return; }
		read(fd, reg_vals, sizeof reg_vals);
	}
	close(fd);
}
static int STDCALL a_RegOpenKeyW(unsigned h, const void* n, void* out){
	char a[96]; wb_w2a(n, a, sizeof(a)); return reg_open(h, a, out, 0);
}
static int STDCALL a_RegOpenKeyA(unsigned h, const char* n, void* out){
	return reg_open(h, n, out, 0);
}
static int STDCALL a_RegOpenKeyExW(unsigned h, const unsigned short* n,
		unsigned o, unsigned a2, unsigned* out){
	char a[96]; wb_w2a(n, a, sizeof(a)); return reg_open(h, a, out, 0);
}
static int STDCALL a_RegOpenKeyExA(unsigned h, const char* n,
		unsigned o, unsigned a2, unsigned* out){ return reg_open(h, n, out, 0); }
static int STDCALL a_RegCreateKeyExW(unsigned h, const void* n, unsigned r,
		void* c, unsigned o, unsigned s, void* sec, void* out, void* d){
	char a[96]; wb_w2a(n, a, sizeof(a)); return reg_open(h, a, out, 1);
}
static int STDCALL a_RegCreateKeyExA(unsigned h, const char* n, unsigned r,
		void* c, unsigned o, unsigned s, void* sec, void* out, void* d){
	return reg_open(h, n, out, 1);
}
static int STDCALL a_RegCloseKey(unsigned k){
	// Registry keys are persistent objects, not handles — closing the handle
	// must NOT delete the key. The slot table IS the key store (and what the
	// hive serializes), so used stays set. Slots are never recycled within
	// a session (24 max); documented in AGENTS.md.
	(void)k;
	return 0;
}
static int STDCALL a_RegSetValueExW(unsigned k, const void* n, unsigned r,
		unsigned t, const void* d, unsigned sz){
	char a[64]; wb_w2a(n, a, sizeof(a)); return reg_set(k, a, t, d, sz);
}
static int STDCALL a_RegSetValueExA(unsigned k, const char* n, unsigned r,
		unsigned t, const void* d, unsigned sz){ return reg_set(k, n, t, d, sz); }
static int STDCALL a_RegQueryValueExW(unsigned k, const unsigned short* n,
		unsigned* r, unsigned* t, void* d, unsigned* s){
	char a[64]; wb_w2a(n, a, sizeof(a)); return reg_query(k, a, t, d, s);
}
static int STDCALL a_RegQueryValueExA(unsigned k, const char* n,
		unsigned* r, unsigned* t, void* d, unsigned* s){
	return reg_query(k, n, t, d, s);
}
static int STDCALL a_OpenProcessToken(unsigned h, unsigned a, unsigned* out){ return 0; }
static int STDCALL a_GetTokenInformation(unsigned h, unsigned c, void* i, unsigned n, unsigned* r){ return 0; }
static int STDCALL a_SetTokenInformation(unsigned h, unsigned c, void* i, unsigned n){ return 0; }
static int STDCALL a_DuplicateToken(unsigned h, unsigned a, unsigned* out){ return 0; }
static int STDCALL a_CheckTokenMembership(unsigned h, void* s, int* out){ return 0; }
static int STDCALL a_EqualSid(void* a, void* b){ return 0; }
static int STDCALL a_GetSecurityInfo(unsigned h, unsigned t, unsigned i, void** o, void** p, void** q, void** r, void** s){ return 5; }
static int STDCALL a_AccessCheck(void* sd, unsigned th, unsigned acc, void* map, void* priv, unsigned* pl, unsigned* ga, int* as){ return 0; }
static int STDCALL a_CryptAcquireContextA(unsigned* h, const char* c, const char* p, unsigned t, unsigned f){ *h = 0x9000; return 1; }
static int STDCALL a_CryptGenRandom(unsigned h, unsigned n, unsigned char* b){
	for(unsigned i = 0; i < n; i++) b[i] = (unsigned char)(rand() & 0xFF);
	return 1;
}
static int STDCALL a_CryptReleaseContext(unsigned h, unsigned f){ return 1; }
static int STDCALL a_SystemFunction036(void* b, unsigned n){
	unsigned char* p = b;
	for(unsigned i = 0; i < n; i++) p[i] = (unsigned char)(rand() & 0xFF);
	return 1;
}
static int STDCALL a_SaferCreateLevel(unsigned a, unsigned b, unsigned c, unsigned* d, void* e){ return 0; }
static int STDCALL a_SaferComputeTokenFromLevel(unsigned a, unsigned b, unsigned* c, unsigned d, void* e){ return 0; }

// ------------------------------------------------------------ user32/gdi32
// Real window + message-pump layer mapped onto our native GUI syscalls
// (SYS_GUI_WIN_CREATE / FILL_RECT / DRAW_STRING / SET_PIXEL / INPUT_POLL).
// __syscall5 (edi = 5th arg) now comes from glibc_min.h — same definition.
#ifndef WINBOX_HOST
#define W32_SC_WINCREATE   6
#define W32_SC_FILLRECT    3
#define W32_SC_DRAWSTR     4
#define W32_SC_SETPIXEL    5
#define W32_SC_POLL        16
#define W32_SC_SLEEP       11
#define W32_SC_YIELD       10
#define W32_SC_SETTITLE    77
#define W32_SC_BLIT        79
#define W32_SC_READ        82
#else
#define W32_SC_WINCREATE   0
#define W32_SC_FILLRECT    0
#define W32_SC_DRAWSTR     0
#define W32_SC_SETPIXEL    0
#define W32_SC_POLL        0
#define W32_SC_SLEEP       0
#define W32_SC_YIELD       0
#define W32_SC_BLIT        0
#define W32_SC_READ        0
#endif

#define WB_MAXWIN 128
#define WB_MAXCLS 16
#define WB_MSGQ   64
#define WB_HWND0  0x10000    // fake HWND base — never a valid ptr

typedef struct { char name[32]; unsigned wndproc, style, builtin;
	unsigned menu_name; } wb_cls_t;
typedef struct {
	unsigned handle;       // native window handle (0 for child windows)
	unsigned wndproc;      // PE WndProc (stdcall fn ptr in guest space)
	int used, shown, need_paint, closed;
	int cls;               // class-table index, -1 = PE-registered class
	int parent;            // wb_win[] index of parent, -1 = top-level
	int x, y, w, h;        // x/y are parent-client coords for children
	unsigned menu;         // attached menu handle (top windows)
	char* etext;           // EDIT control text buffer
	unsigned elen, ecaret; // EDIT length + caret position
	unsigned esel_anchor;  // selection anchor (sel = anchor..ecaret)
	unsigned style;        // window style (ES_*/WS_*)
	int escroll, ehscroll; // first visible display row / char col
	int emodify;           // EM_SETMODIFY flag
	unsigned ecap;         // etext capacity (bytes)
	int eown;              // we allocated etext (free on destroy/SETHANDLE)
	char* eundo;           // undo snapshot buffer (lazy 64KB)
	unsigned eundo_len, eundo_caret, eundo_anchor;
	int eundo_modify, eundo_valid;
	int elast_type;        // last edit group: 1=ins 2=bs 3=del 4=other
	unsigned elast_end;    // caret pos after last group op
	int bcheck;            // BUTTON check state (BM_SETCHECK/GETCHECK)
	unsigned dlgproc;      // dialog proc (guest stdcall fn)
	int dlgret, dlgdone;   // EndDialog result / flag
	int ereadonly;         // ES_READONLY via EM_SETREADONLY
	unsigned elimit;       // EM_LIMITTEXT cap
	unsigned etab;         // EM_SETTABSTOPS chars-per-stop
	unsigned efont;        // WM_SETFONT handle
	int efmt;              // EM_FMTLINES flag
	unsigned defid;        // DM_SETDEFID default-button id
	unsigned exstyle;      // WS_EX_* from CreateWindowEx
	unsigned udata;        // GWL_USERDATA
	void* ctl;             // LISTBOX/COMBOBOX/SCROLLBAR state (wb_lbox_t/wb_sb_t)
} wb_win_t;
typedef struct { unsigned hwnd, msg, wp, lp; } wb_msg_t;
// menu item: sub != 0 = popup submenu handle; fl: 1=sep 2=grayed 4=checked
typedef struct { int used; unsigned n;
	struct { unsigned id; unsigned sub; unsigned fl; char str[24]; } it[16];
} wb_menu_t;

static wb_cls_t wb_cls[WB_MAXCLS];
static wb_win_t wb_win[WB_MAXWIN];
static wb_menu_t wb_menu[8];
static wb_msg_t wb_q[WB_MSGQ];
static unsigned wb_qh, wb_qt;
static unsigned wb_quit_code;
static int wb_quit_posted;
static unsigned wb_focus_hwnd;
static int wb_esc;                     // ANSI escape parser state
static unsigned wb_escnum, wb_mods;    // ESC[n params + shift/ctrl/alt bits
static char wb_clip[65536];            // internal EDIT clipboard
static unsigned wb_clip_len;
static unsigned wb_textcolor = 0, wb_bkmode = 2 /*TRANSPARENT*/;
// Win32 timers — clock() runs at 50 Hz (CLOCKS_PER_SEC).
static struct { int used; unsigned hwnd, id, cb, ms; unsigned long due; }
	wb_tmr[12];

#define WB_MHMENU0 0x20000
#define WB_MENUH   16

// LISTBOX/COMBOBOX items; SCROLLBAR range state
#define WB_LBI_MAX 96
typedef struct {
	unsigned n; int sel, top, dropped;
	char it[WB_LBI_MAX][48];
	unsigned ud[WB_LBI_MAX];
} wb_lbox_t;
typedef struct { int mn, mx, pos, page; } wb_sb_t;

typedef int (STDCALL *WB_WNDPROC)(unsigned, unsigned, unsigned, unsigned);

static wb_win_t* wb_find(unsigned hwnd){
	if(hwnd < WB_HWND0) return 0;
	unsigned i = (hwnd - WB_HWND0) / 4;
	return (i < WB_MAXWIN && wb_win[i].used) ? &wb_win[i] : 0;
}
static unsigned wb_hwnd(wb_win_t* w){ return WB_HWND0 + (w - wb_win) * 4; }
static wb_menu_t* wb_mfind(unsigned m){
	if(m < WB_MHMENU0) return 0;
	unsigned i = (m - WB_MHMENU0) / 4;
	return (i < 8 && wb_menu[i].used) ? &wb_menu[i] : 0;
}
static unsigned wb_mhandle(wb_menu_t* m){ return WB_MHMENU0 + (m - wb_menu) * 4; }
static void wb_post(unsigned hwnd, unsigned msg, unsigned wp, unsigned lp){
	unsigned n = (wb_qt + 1) % WB_MSGQ;
	if(n == wb_qh) return;
	wb_q[wb_qt].hwnd = hwnd; wb_q[wb_qt].msg = msg;
	wb_q[wb_qt].wp = wp;   wb_q[wb_qt].lp = lp;
	wb_qt = n;
}
// dropdown state: bar >= 0 = index of open menubar item; bar == -2 = modal
// TrackPopupMenu; bar == -1 = closed. Panel rect is in owner client coords.
static struct { unsigned owner; int bar; unsigned sub;
	int px, py, pw, ph; int sel; unsigned sel_id; } wb_dd = {0, -1, 0, 0, 0, 0, 0, -1, 0};
static wb_win_t* wb_capture;               // implicit mouse capture while held

static int wb_builtin_proc(wb_win_t* w, unsigned msg, unsigned wp, unsigned lp);
static wb_win_t* wb_top(wb_win_t* w, int* ox, int* oy);
static void wb_native_fill(unsigned w, int x, int y, int ww, int hh, unsigned c);
static void wb_draw_menubar(wb_win_t* w);
static void wb_draw_dropdown(wb_win_t* w);
static void wb_dd_close(wb_win_t* w);
static unsigned wb_set_focus(unsigned hwnd);
static void wb_timer_poll(void);
static unsigned STDCALL u_CreateMenu(void);
static unsigned STDCALL u_LoadMenuA(unsigned h, unsigned name);
static unsigned STDCALL u_GetFocus(void);
static int wb_call_wndproc(wb_win_t* w, unsigned msg, unsigned wp, unsigned lp){
	if(!w) return 0;
	if(!(w->cls >= 0 && wb_cls[w->cls].builtin)){
		static unsigned seen[64]; static int nseen;
		unsigned key = (wb_hwnd(w) & 0xFFFF) | (msg << 16);
		int dup = 0;
		static int wb_trace_msg = 0;  // set 1 to trace non-builtin wndproc messages
		for(int i = 0; i < nseen; i++) if(seen[i] == key){ dup = 1; break; }
		if(!dup && nseen < 64 && wb_trace_msg){
			seen[nseen++] = key;
			printf("SOLTRACE: msg=%x hwnd=%x ci=%d wp=%x lp=%x\n",
			       msg, wb_hwnd(w), w->cls, wp, lp);
		}
	}
	if(w->cls >= 0 && wb_cls[w->cls].builtin)
		return wb_builtin_proc(w, msg, wp, lp);
	if(!w->wndproc) return 0;
	if(w->dlgproc){                               // dialog: DM_* to manager
		if(msg == 0x66 /*DM_SETDEFID*/){ w->defid = wp; return 1; }
		if(msg == 0x67 /*DM_GETDEFID*/)
			return w->defid ? (int)(0x535B0000u | w->defid) : 0;
		if(msg == 0x0F){                          // dialog manager paints bg
			int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
			if(t) wb_native_fill(t->handle, ox, oy, w->w, w->h, 0xF0F0F0);
			w->need_paint = 0;                    // BeginPaint validates
		}
	}
	return ((WB_WNDPROC)w->wndproc)(wb_hwnd(w), msg, wp, lp);
}
// abs position of a window's client origin on its top-level native surface
static wb_win_t* wb_top(wb_win_t* w, int* ox, int* oy){
	int x = 0, y = 0, depth = 0;
	while(w && w->parent >= 0 && w->parent < WB_MAXWIN && depth++ < WB_MAXWIN){
		x += w->x; y += w->y;
		w = &wb_win[w->parent];
	}
	if(w && w->menu) y += WB_MENUH;    // menu bar eats top of client area
	if(ox) *ox = x;
	if(oy) *oy = y;
	return w;
}

static unsigned wb_create_native(int x, int y, int w, int h, const char* t){
#ifndef WINBOX_HOST
	unsigned r = __syscall5(W32_SC_WINCREATE, (unsigned)x, (unsigned)y,
	                  ((unsigned)w << 16) | (unsigned)h, (unsigned)t, 0);
	return r;
#else
	return 0;
#endif
}
static void wb_native_fill(unsigned w, int x, int y, int ww, int hh, unsigned c){
#ifndef WINBOX_HOST
	__syscall5(W32_SC_FILLRECT, w, (unsigned)x, (unsigned)y,
	           ((unsigned)ww << 16) | (unsigned)hh, c);
#endif
}
static void wb_native_text(unsigned w, int x, int y, const char* s, unsigned c){
#ifndef WINBOX_HOST
	__syscall5(W32_SC_DRAWSTR, w, (unsigned)x, (unsigned)y, (unsigned)s, c);
#endif
}
static void wb_native_px(unsigned w, int x, int y, unsigned c){
#ifndef WINBOX_HOST
	__syscall5(W32_SC_SETPIXEL, w, (unsigned)x, (unsigned)y, 0, c);
#endif
}
static void wb_native_read(unsigned w, int x, int y, int ww, int hh, unsigned* dst){
#ifndef WINBOX_HOST
	__syscall5(W32_SC_READ, w, (unsigned)x, (unsigned)y,
	           ((unsigned)ww << 16) | (unsigned)hh, (unsigned)dst);
#endif
}

// ---- menu dropdown helpers -------------------------------------------------
#define WB_DDH 16                            // dropdown row height
// display length of a label with & mnemonics stripped
static int wb_mlen(const char* s){
	int n = 0;
	for(const char* p = s; *p; p++) if(*p != '&') n++;
	return n;
}
// strip & mnemonics into out (out must fit strlen(s)+1)
static void wb_mstrip(const char* s, char* out){
	while(*s){ if(*s != '&') *out++ = *s; s++; }
	*out = 0;
}
static int wb_bar_iw(const char* s){ return 8 + wb_mlen(s) * 8 + 8; }
// x offset (owner-client) of bar item idx
static int wb_bar_x(wb_menu_t* mm, int idx){
	int x = 6;
	for(int i = 0; i < idx; i++) x += wb_bar_iw(mm->it[i].str);
	return x;
}
// index of bar item under client-x mx, or -1
static int wb_bar_hit(wb_menu_t* mm, int mx){
	int x = 6;
	for(unsigned k = 0; k < mm->n; k++){
		int iw = wb_bar_iw(mm->it[k].str);
		if(mx >= x && mx < x + iw) return k;
		x += iw;
	}
	return -1;
}
static void wb_dd_open(wb_win_t* w, int bar){
	wb_menu_t* mm = wb_mfind(w->menu);
	if(!mm || bar < 0 || bar >= (int)mm->n || !mm->it[bar].sub) return;
	wb_menu_t* sm = wb_mfind(mm->it[bar].sub);
	if(!sm) return;
	wb_dd.owner = wb_hwnd(w); wb_dd.bar = bar;
	wb_dd.sub = mm->it[bar].sub; wb_dd.sel = -1; wb_dd.sel_id = 0;
	unsigned mw = 4;
	for(unsigned i = 0; i < sm->n; i++){
		unsigned l = (unsigned)wb_mlen(sm->it[i].str) * 8;
		if(l > mw) mw = l;
	}
	wb_dd.px = wb_bar_x(mm, bar); wb_dd.py = WB_MENUH;
	wb_dd.pw = (int)mw + 36;
	wb_dd.ph = (int)sm->n * WB_DDH + 6;
	// apps enable/gray items here before the panel shows
	wb_call_wndproc(w, 0x117 /*WM_INITMENUPOPUP*/,
	                mm->it[bar].sub, (unsigned)bar);
	wb_draw_menubar(w);                       // highlight the open item
	wb_draw_dropdown(w);
}
static void wb_dd_close(wb_win_t* w){
	if(wb_dd.bar == -1) return;
	wb_dd.bar = -1;
	wb_capture = 0;
	if(!w || !w->used) return;
	// erase the panel: fill its rect with face color, then let every window
	// under it repaint — the popup drew directly over the framebuffer.
	wb_native_fill(w->handle, wb_dd.px, wb_dd.py, wb_dd.pw, wb_dd.ph, 0xE8E8E8);
	for(int i = 0; i < WB_MAXWIN; i++){
		wb_win_t* c = &wb_win[i];
		if(c->used && c->shown) c->need_paint = 1;
	}
	wb_draw_menubar(w);
}
static void wb_draw_dropdown(wb_win_t* w){
	if(wb_dd.bar == -1 || wb_dd.owner != wb_hwnd(w)) return;
	wb_menu_t* sm = wb_mfind(wb_dd.sub);
	if(!sm) return;
	unsigned h = w->handle;
	int x = wb_dd.px, y = wb_dd.py;
	wb_native_fill(h, x, y, wb_dd.pw, wb_dd.ph, 0xF5F5F5);
	wb_native_fill(h, x, y, wb_dd.pw, 1, 0x606060);
	wb_native_fill(h, x, y + wb_dd.ph - 1, wb_dd.pw, 1, 0x606060);
	wb_native_fill(h, x, y, 1, wb_dd.ph, 0x606060);
	wb_native_fill(h, x + wb_dd.pw - 1, y, 1, wb_dd.ph, 0x606060);
	int ry = y + 3;
	for(unsigned i = 0; i < sm->n; i++){
		char buf[24];
		wb_mstrip(sm->it[i].str, buf);
		if(sm->it[i].fl & 1){                 // separator
			wb_native_fill(h, x + 3, ry + 7, wb_dd.pw - 6, 1, 0xA0A0A0);
		} else {
			if((int)i == wb_dd.sel)
				wb_native_fill(h, x + 2, ry, wb_dd.pw - 4, WB_DDH, 0x3465A4);
			if(sm->it[i].fl & 4)              // checked
				wb_native_text(h, x + 5, ry + 4, "v",
				               (int)i == wb_dd.sel ? 0xFFFFFF : 0);
			wb_native_text(h, x + 18, ry + 4, buf,
			               sm->it[i].fl & 2 ? 0x909090 :
			               (int)i == wb_dd.sel ? 0xFFFFFF : 0);
		}
		ry += WB_DDH;
	}
}

// child hit-test: top-level w, client coords (below menu bar) → deepest child
static wb_win_t* wb_hittest(wb_win_t* w, int mx, int my){
	wb_menu_t* mm = wb_mfind(w->menu);
	int cmy = my - (mm ? WB_MENUH : 0);
	for(int k = 0; k < WB_MAXWIN; k++){
		wb_win_t* c = &wb_win[k];
		if(!c->used || c->parent < 0 || &wb_win[c->parent] != w)
			continue;
		if(mx >= c->x && mx < c->x + c->w &&
		   cmy >= c->y && cmy < c->y + c->h)
			return c;
	}
	return w;
}
// client coords → coords relative to target t (child of top, or top itself)
static void wb_relc(wb_win_t* top, wb_win_t* t, int mx, int my, int* rx, int* ry){
	*rx = mx; *ry = my;
	if(t == top) return;
	if(wb_mfind(top->menu)) *ry -= WB_MENUH;
	*rx -= t->x; *ry -= t->y;
}

static int wb_lastmx, wb_lastmy;   // screen pos of last native mouse event

// Pull native input events for every live window and convert to Win32 msgs.
static void wb_pump_native(void){
#ifndef WINBOX_HOST
	wb_timer_poll();
	for(int i = 0; i < WB_MAXWIN; i++){
		wb_win_t* w = &wb_win[i];
		if(!w->used || !w->handle || w->closed) continue;
		unsigned ev[4];
		int r = (int)__syscall2(W32_SC_POLL, w->handle, (unsigned)ev);
		if(r < 0){                    // window destroyed (close button)
			w->closed = 1;            // stay 'used' so WM_CLOSE dispatches;
			wb_post(wb_hwnd(w), 0x10 /*WM_CLOSE*/, 0, 0);   // DefWindowProc
			wb_post(wb_hwnd(w), 0x02 /*WM_DESTROY*/, 0, 0); // path follows
			continue;
		}
		if(!r) continue;
		unsigned type = ev[0];
		if(type == 1){                // KEY: char d0, modifiers d1
			unsigned dst = wb_focus_hwnd && wb_find(wb_focus_hwnd)
			             ? wb_focus_hwnd : wb_hwnd(w);
			wb_mods = ev[2];
			unsigned c = ev[1];
			// ANSI escape sequences → virtual keys
			unsigned vk = 0;
			if(wb_esc == 0){
				if(c == 0x1B){ wb_esc = 1; continue; }
			} else if(wb_esc == 1){
				wb_esc = 0;
				if(c == '['){ wb_esc = 2; continue; }
				if(c == 'O'){ wb_esc = 4; continue; }
				if(wb_dd.bar != -1){                   // ESC while menu open
					wb_dd_close(w); continue;
				}
				wb_post(dst, 0x100, 27, wb_mods);      // bare ESC
				wb_post(dst, 0x102, 27, wb_mods);
				// fall through to process this char normally
			} else if(wb_esc == 4){                // ESC O P..S = F1-F4
				wb_esc = 0;
				if(c >= 'P' && c <= 'S') vk = 112 + c - 'P';
				else { wb_post(dst, 0x100, 27, 0); }
			} else {                               // ESC [ params [final]
				if(c == '~' || (c >= 'A' && c <= 'Z') || c == 'F' || c == 'H'){
					wb_esc = 0;
					switch(c){
					case 'A': vk = 38; break;      // up
					case 'B': vk = 40; break;      // down
					case 'C': vk = 39; break;      // right
					case 'D': vk = 37; break;      // left
					case 'H': vk = 36; break;      // home
					case 'F': vk = 35; break;      // end
					case '~':
						switch(wb_escnum){
						case 1: case 7: vk = 36; break;   // home
						case 4: case 8: vk = 35; break;   // end
						case 2: vk = 45; break;           // insert
						case 3: vk = 46; break;           // delete
						case 5: vk = 33; break;           // pgup
						case 6: vk = 34; break;           // pgdn
						case 11: vk = 112; break; case 12: vk = 113;
						case 13: vk = 114; break; case 14: vk = 115;
						case 15: vk = 116; break;         // F5
						case 17: vk = 117; break; case 18: vk = 118;
						case 19: vk = 119; break; case 20: vk = 120;
						case 21: vk = 121; break; case 23: vk = 122;
						case 24: vk = 123; break;
						}
						break;
					}
					wb_escnum = 0;
				} else if(c >= '0' && c <= '9'){
					wb_escnum = wb_escnum * 10 + c - '0';
					continue;
				} else { wb_esc = 0; wb_escnum = 0; }
			}
			if(vk){
				if(wb_dd.bar != -1){              // menu nav keys
					wb_menu_t* sm = wb_mfind(wb_dd.sub);
					if(vk == 27){ wb_dd_close(w); }
					else if(sm && (vk == 38 || vk == 40)){
						int d = vk == 38 ? -1 : 1, n = (int)sm->n, s = wb_dd.sel;
						for(int t = 0; t < n; t++){
							s = (s + d + n) % n;
							if(!(sm->it[s].fl & 3)) break;
						}
						wb_dd.sel = s; wb_draw_dropdown(w);
					}
					else if(sm && vk == 13 && wb_dd.sel >= 0 &&
					        !(sm->it[wb_dd.sel].fl & 3)){
						unsigned cid = sm->it[wb_dd.sel].id;
						int modal = (wb_dd.bar == -2);
						wb_dd.sel_id = cid; wb_dd_close(w);
						if(!modal) wb_post(wb_hwnd(w), 0x111, cid, 0);
					}
					else if(wb_dd.bar >= 0 && (vk == 37 || vk == 39)){
						wb_menu_t* mm = wb_mfind(w->menu);
						int d = vk == 37 ? -1 : 1, n = mm ? (int)mm->n : 0;
						for(int t = 0; mm && t < n; t++){
							int b = (wb_dd.bar + d * (t + 1) % n + n) % n;
							if(mm->it[b].sub){ wb_dd_open(w, b); break; }
						}
					}
					continue;
				}
				wb_post(dst, 0x100 /*WM_KEYDOWN*/, vk, wb_mods);
				continue;
			}
			{
				unsigned cvk = c & 0xFF;
				if(c == '\r' || c == '\n'){ cvk = 13; c = '\r'; }
				else if(c == '\b') cvk = 8;
				else if(c == '\t') cvk = 9;
				wb_post(dst, 0x100 /*WM_KEYDOWN*/, cvk, wb_mods);
				wb_post(dst, 0x102 /*WM_CHAR*/, c, wb_mods);
			}
		} else if(type == 2){         // legacy CLICK — covered by DOWN/UP/DBLCLK
		} else if(type >= 4 && type <= 7){   // mouse DOWN/UP/MOVE/DBLCLK
			int mx = (int)ev[1], my = (int)ev[2];
			wb_lastmx = w->x + mx; wb_lastmy = w->y + my;
			wb_menu_t* mm = wb_mfind(w->menu);
			if(type == 4){            // press: dropdown routing first
				if(wb_dd.bar != -1){
					if(wb_hwnd(w) != wb_dd.owner){
						wb_dd_close(wb_find(wb_dd.owner));
					} else if(my >= wb_dd.py && my < wb_dd.py + wb_dd.ph &&
					          mx >= wb_dd.px && mx < wb_dd.px + wb_dd.pw){
						wb_menu_t* sm = wb_mfind(wb_dd.sub);
						int row = (my - wb_dd.py - 3) / WB_DDH;
						if(sm && row >= 0 && row < (int)sm->n &&
						   !(sm->it[row].fl & 3)){
							unsigned cid = sm->it[row].id;
							int modal = (wb_dd.bar == -2);
							wb_dd.sel_id = cid;
							wb_dd_close(w);
							if(!modal) wb_post(wb_hwnd(w), 0x111, cid, 0);
						}
						continue;
					} else if(mm && wb_dd.bar >= 0 && my >= 0 && my < WB_MENUH){
						int hit = wb_bar_hit(mm, mx);
						if(hit == wb_dd.bar) wb_dd_close(w);
						else if(hit >= 0 && mm->it[hit].sub) wb_dd_open(w, hit);
						else if(hit >= 0 && !(mm->it[hit].fl & 2)){
							unsigned cid = mm->it[hit].id;
							wb_dd_close(w);
							wb_post(wb_hwnd(w), 0x111, cid, 0);
						} else wb_dd_close(w);
						continue;
					} else {
						wb_dd_close(w);
						continue;
					}
				}
				if(mm && my >= 0 && my < WB_MENUH){
					int hit = wb_bar_hit(mm, mx);
					if(hit >= 0){
						if(mm->it[hit].sub) wb_dd_open(w, hit);
						else if(!(mm->it[hit].fl & 2))
							wb_post(wb_hwnd(w), 0x111 /*WM_COMMAND*/,
							        mm->it[hit].id, 0);
					}
					continue;
				}
			}
			wb_win_t* hit = (type == 5 || (type == 6 && wb_capture)) && wb_capture
				? wb_capture : wb_hittest(w, mx, my);
			int hx, hy;
			wb_relc(w, hit, mx, my, &hx, &hy);
			unsigned lp = ((unsigned)hx & 0xFFFF) | (((unsigned)hy & 0xFFFF) << 16);
			unsigned btn = ev[3];                    // PS/2 bits: 1=L 2=R 4=M
			if(type == 4){                         // L/R/M DOWN
				wb_capture = hit;
				wb_set_focus(wb_hwnd(hit));
				unsigned m = (btn & 2) ? 0x204 : (btn & 4) ? 0x207 : 0x201;
				wb_post(wb_hwnd(hit), m, 0, lp);
			} else if(type == 5){                  // L/R/M UP
				unsigned m = (btn & 2) ? 0x205 : (btn & 4) ? 0x208 : 0x202;
				wb_post(wb_hwnd(hit), m, 0, lp);
				wb_capture = 0;
			} else if(type == 6){                  // MOVE — mk in wParam
				unsigned mk = (btn & 1) | ((btn & 2) << 1) | ((btn & 4) >> 1);
				wb_post(wb_hwnd(hit), 0x200, mk, lp);
			} else {                               // DBLCLK
				unsigned m = (btn & 2) ? 0x206 : (btn & 4) ? 0x209 : 0x203;
				wb_post(wb_hwnd(hit), m, 0, lp);
			}
		} else if(type == 3){         // RESIZE w,h
			w->w = ev[1]; w->h = ev[2];
			w->need_paint = 1;
			wb_post(wb_hwnd(w), 0x05 /*WM_SIZE*/, 0,
			        (ev[1] & 0xFFFF) | (ev[2] << 16));
		}
	}
#endif
}

// user32
static unsigned STDCALL u_GetConsoleWindow(void){ return 0; }
static int STDCALL u_IsIconic(unsigned h){ return 0; }
static int STDCALL u_TranslateMessage(const void* m){ return 1; }
// focus change helper — posts KILLFOCUS/SETFOCUS and ACTIVATE across tops
static unsigned wb_set_focus(unsigned hwnd){
	unsigned prev = wb_focus_hwnd;
	if(prev == hwnd) return prev;
	wb_win_t* nw = hwnd ? wb_find(hwnd) : 0;
	if(hwnd && !nw) return prev;
	if(prev && wb_find(prev))
		wb_post(prev, 0x08 /*WM_KILLFOCUS*/, hwnd, 0);
	if(prev || hwnd){
		wb_win_t* pt = prev ? wb_top(wb_find(prev), 0, 0) : 0;
		wb_win_t* nt = nw   ? wb_top(nw, 0, 0) : 0;
		if(pt != nt){
			if(pt) wb_post(wb_hwnd(pt), 0x06 /*WM_ACTIVATE*/, 0, 0);
			if(nt) wb_post(wb_hwnd(nt), 0x06 /*WM_ACTIVATE*/, 1, 0);
		}
	}
	wb_focus_hwnd = hwnd;
	if(nw) wb_post(hwnd, 0x07 /*WM_SETFOCUS*/, prev, 0);
	return prev;
}
// real SetTimer — clock() ticks at 50 Hz; WM_TIMER posts on expiry
static unsigned STDCALL u_SetTimer(unsigned h, unsigned id, unsigned ms, void* f){
	int slot = -1;
	for(int i = 0; i < 12; i++){
		if(wb_tmr[i].used && wb_tmr[i].hwnd == h && wb_tmr[i].id == id){ slot = i; break; }
		if(!wb_tmr[i].used && slot < 0) slot = i;
	}
	if(slot < 0) return 0;
	unsigned long tk = ((unsigned long)ms * 50ul + 999ul) / 1000ul;
	if(!tk) tk = 1;
	wb_tmr[slot].used = 1; wb_tmr[slot].hwnd = h; wb_tmr[slot].id = id;
	wb_tmr[slot].cb = (unsigned)f; wb_tmr[slot].ms = ms;
	wb_tmr[slot].due = (unsigned long)clock() + tk;
	return id;
}
static int STDCALL u_KillTimer(unsigned h, unsigned id){
	for(int i = 0; i < 12; i++)
		if(wb_tmr[i].used && wb_tmr[i].hwnd == h && wb_tmr[i].id == id){
			wb_tmr[i].used = 0; return 1;
		}
	return 0;
}
// fire due timers — coalesce: don't stack a pending WM_TIMER for the same id
static void wb_timer_poll(void){
	unsigned long now = (unsigned long)clock();
	for(int i = 0; i < 12; i++){
		if(!wb_tmr[i].used || (long)(now - wb_tmr[i].due) < 0) continue;
		unsigned long tk = ((unsigned long)wb_tmr[i].ms * 50ul + 999ul) / 1000ul;
		if(!tk) tk = 1;
		wb_tmr[i].due = now + tk;
		int pending = 0;
		for(unsigned q = wb_qh; q != wb_qt; q = (q + 1) % WB_MSGQ)
			if(wb_q[q].msg == 0x113 && wb_q[q].hwnd == wb_tmr[i].hwnd &&
			   wb_q[q].wp == wb_tmr[i].id){ pending = 1; break; }
		if(!pending)
			wb_post(wb_tmr[i].hwnd, 0x113 /*WM_TIMER*/,
			        wb_tmr[i].id, wb_tmr[i].cb);
	}
}
static unsigned STDCALL u_SetFocus0(unsigned h){ return h; }

static unsigned STDCALL u_RegisterClassA(const void* wc){
	const unsigned* p = (const unsigned*)wc;
	const char* nm = (const char*)p[9];           // lpszClassName
	for(int i = 0; i < WB_MAXCLS; i++)
		if(!wb_cls[i].name[0]){
			strncpy(wb_cls[i].name, nm ? nm : "?", 31);
			wb_cls[i].wndproc = p[1];              // lpfnWndProc
			wb_cls[i].style = p[0];
			wb_cls[i].menu_name = p[8];            // lpszMenuName
			return i + 1;
		}
	return 0;
}
// WNDCLASSEXA adds cbSize + hIconSm — lpszMenuName=lpszClass at [9]/[10]
static unsigned STDCALL u_RegisterClassExA(const void* wc){
	const unsigned* p = (const unsigned*)wc;
	const char* nm = (const char*)p[10];
	printf("SOLTRACE: RegisterClassExA %s proc=%x\n", nm ? nm : "?", p[2]);
	for(int i = 0; i < WB_MAXCLS; i++)
		if(!wb_cls[i].name[0]){
			strncpy(wb_cls[i].name, nm ? nm : "?", 31);
			wb_cls[i].wndproc = p[2];
			wb_cls[i].style = p[1];
			wb_cls[i].menu_name = p[9];
			return i + 1;
		}
	return 0;
}
static int wb_class_idx(unsigned cls){
	if((cls & 0xFFFF0000) == 0){                  // atom or builtin id
		unsigned i = cls & 0xFFFF;
		if(i && i <= WB_MAXCLS) return i - 1;
		// predefined control-class atoms 0x80..0x85
		if(i >= 0x80 && i <= 0x85){
			static const int a2c[6] = {2, 0, 1, 3, 4, 5};
			return a2c[i - 0x80];
		}
		return -1;
	}
	const char* nm = (const char*)cls;
	for(int i = 0; i < WB_MAXCLS; i++)
		if(wb_cls[i].name[0] && !strcmp(wb_cls[i].name, nm))
			return i;
	return -1;
}
static void wb_builtin_classes(void){
	strcpy(wb_cls[0].name, "EDIT");    wb_cls[0].builtin = 1;
	strcpy(wb_cls[1].name, "STATIC");  wb_cls[1].builtin = 1;
	strcpy(wb_cls[2].name, "BUTTON");  wb_cls[2].builtin = 1;
	strcpy(wb_cls[3].name, "LISTBOX");  wb_cls[3].builtin = 1;
	strcpy(wb_cls[4].name, "SCROLLBAR");wb_cls[4].builtin = 1;
	strcpy(wb_cls[5].name, "COMBOBOX"); wb_cls[5].builtin = 1;
	strcpy(wb_cls[6].name, "msctls_statusbar32"); wb_cls[6].builtin = 1;
	strcpy(wb_cls[7].name, "ToolbarWindow32");    wb_cls[7].builtin = 1;
	strcpy(wb_cls[8].name, "SysListView32");      wb_cls[8].builtin = 1;
}
static void wb_native_state(unsigned hnd, unsigned op, unsigned a, unsigned b);
static int STDCALL u_MoveWindow(unsigned hwnd, int x, int y, int w, int h, int rp);
static unsigned STDCALL u_CreateWindowExA(unsigned ex, unsigned cls,
		const char* title, unsigned style, int x, int y, int w, int h,
		unsigned parent, unsigned menu, unsigned inst, void* param){
	int ci = wb_class_idx(cls);
	int is_child = (style & 0x40000000) || (parent && wb_find(parent));
		printf("SOLTRACE: CreateWindowEx cls=%x ci=%d title=%s xywh=%d,%d,%d,%d style=%x\n",
		       cls, ci, title ? title : "?", x, y, w, h, style, parent);
	// Overlapped captioned windows created at 0x0 get materialized through
	// the WM_GETMINMAXINFO clamp after WM_CREATE (below) — flag it before
	// the fallback sizing rewrites w/h so the clamp knows to fire.
	int want_minmax = !is_child && w <= 0 && h <= 0 &&
	                  (style & 0xC00000) == 0xC00000;

	if(is_child){
		if(x == (int)0x80000000) x = 0;
		if(y == (int)0x80000000) y = 0;
		if(w == (int)0x80000000) w = 100;
		if(h == (int)0x80000000) h = 24;
	} else {
		if(x == (int)0x80000000) x = 200;
		if(y == (int)0x80000000) y = 120;
		if(w == (int)0x80000000) w = 420;
		if(h == (int)0x80000000) h = 280;
		// Apps that size themselves from registry/monitor metrics can
		// legitimately arrive at a 0x0 rect when those reads default to
		// zero — a 0-sized top-level window is invisible, so fall back
		// to a usable default instead of handing out a dead hwnd. Only
		// when visible, though: helper windows (FLTimer, message-only
		// popups) deliberately pass 0x0 + no WS_VISIBLE and must stay 0.
		// Captioned overlapped windows are the exception: their real size
		// comes from the WM_GETMINMAXINFO clamp after WM_CREATE, but the
		// native window still needs a nonzero birth size.
		if((style & 0x10000000) || want_minmax){
			if(w <= 0) w = 420;
			if(h <= 0) h = 280;
		}
		if(x < 0 || x > 900) x = 200;
		if(y < 0 || y > 700) y = 120;
	}
	for(int i = 0; i < WB_MAXWIN; i++)
		if(!wb_win[i].used){
			wb_win_t* ww = &wb_win[i];
			memset(ww, 0, sizeof(*ww));
			ww->used = 1;
			ww->shown = (style & 0x10000000 /*WS_VISIBLE*/) ? 1 : 0;
			ww->need_paint = ww->shown;
			ww->x = x; ww->y = y; ww->w = w; ww->h = h;
			ww->cls = ci; ww->style = style;
			ww->exstyle = ex;
			if(is_child){
				ww->menu = menu;              // control id rides in hMenu
			} else {
				unsigned mh = menu;
				if(!mh && ci >= 0 && wb_cls[ci].menu_name)
					mh = u_LoadMenuA(inst, wb_cls[ci].menu_name);
				ww->menu = mh;
			}
			ww->wndproc = (ci >= 0) ? wb_cls[ci].wndproc : 0;
			ww->parent = (is_child && wb_find(parent))
			           ? (int)((parent - WB_HWND0) / 4) : -1;
			if(!is_child){
				ww->handle = wb_create_native(x, y, w, h,
				                              title ? title : "win32");
				if(!ww->shown)
					wb_native_state(ww->handle, 4 /*hide*/, 0, 0);
			}
			{
				// WM_SIZE carries client-area dims (frame chrome excluded)
				int cw = w, ch = h;
				if(!is_child){ cw -= 2; ch -= 22;
					if(ww->menu) ch -= WB_MENUH; }
				if(cw < 0) cw = 0; if(ch < 0) ch = 0;
				wb_post(wb_hwnd(ww), 0x05 /*WM_SIZE*/, 0,
				        ((unsigned)cw & 0xFFFF) | ((unsigned)ch << 16));
			}
			// Real Windows sends WM_NCCREATE then WM_CREATE, both with a
			// CREATESTRUCT* � not the raw lpCreateParams. Object-oriented
			// toolkits (cardlib solitaire!) stash their `this` in WM_NCCREATE
			// via SetWindowLong(hwnd,0) � without it every message reaches a
			// dead wndproc and the window never paints.
			unsigned cs[12];
			cs[0] = (unsigned)param; cs[1] = inst; cs[2] = menu; cs[3] = parent;
			cs[4] = (unsigned)h; cs[5] = (unsigned)w;
			cs[6] = (unsigned)y; cs[7] = (unsigned)x;
			cs[8] = style; cs[9] = (unsigned)title; cs[10] = cls; cs[11] = ex;
			wb_call_wndproc(ww, 0x81 /*WM_NCCREATE*/, 0, (unsigned)cs);
			wb_call_wndproc(ww, 0x01 /*WM_CREATE*/, 0, (unsigned)cs);
			// Real Windows clamps a window's initial placement up to the
			// ptMinTrackSize its wndproc reports through WM_GETMINMAXINFO.
			// Apps rely on this to materialize their size: ReactOS solitaire
			// deliberately CreateWindows at 0x0 "The real size will be
			// computed in WndProc through WM_GETMINMAXINFO" — without the
			// clamp the window stays 0x0 forever = invisible even though
			// ShowWindow later "shows" it. Only overlapped captioned windows:
			// WS_POPUP helpers (FLTimer, message-only) genuinely want 0x0.
			if(want_minmax){
				unsigned mm[10];
				memset(mm, 0, sizeof(mm));
				wb_call_wndproc(ww, 0x24 /*WM_GETMINMAXINFO*/, 0, (unsigned)mm);
				int nw = (int)mm[6] > 0 ? (int)mm[6] : ww->w;
				int nh = (int)mm[7] > 0 ? (int)mm[7] : ww->h;
				printf("SOLTRACE: mintrack %dx%d for cls=%x\n", nw, nh, cls);
				u_MoveWindow(wb_hwnd(ww), ww->x, ww->y, nw, nh, 0);
			}
			return wb_hwnd(ww);
		}
	return 0;
}
static void wb_native_state(unsigned hnd, unsigned op, unsigned a, unsigned b){
#ifndef WINBOX_HOST
	if(hnd) __syscall5(78 /*SYS_GUI_WIN_STATE*/, hnd, op, a | (b << 16), 0, 0);
#endif
}
static int STDCALL u_ShowWindow(unsigned hwnd, int cmd){
	wb_win_t* w = wb_find(hwnd);
	if(!w) return 0;
	int was = w->shown;
	switch(cmd){
	case 0:                                            // SW_HIDE
		w->shown = 0;
		wb_native_state(w->handle, 4, 0, 0);
		break;
	case 3:                                            // SW_MAXIMIZE
		w->shown = 1;
		wb_native_state(w->handle, 1, 0, 0);
		wb_post(hwnd, 0x05, 3 /*SIZE_MAXIMIZED*/,
		        (unsigned)w->w & 0xFFFF | ((unsigned)w->h << 16));
		break;
	case 6:                                            // SW_MINIMIZE
		w->shown = 0;
		wb_native_state(w->handle, 0, 0, 0);
		wb_post(hwnd, 0x05, 1 /*SIZE_MINIMIZED*/, 0);
		break;
	case 9:                                            // SW_RESTORE
		w->shown = 1;
		wb_native_state(w->handle, 2, 0, 0);
		wb_post(hwnd, 0x05, 0 /*SIZE_RESTORED*/,
		        (unsigned)w->w & 0xFFFF | ((unsigned)w->h << 16));
		break;
	default:
		if(cmd > 0 && !w->shown){
			w->shown = 1; w->need_paint = 1;
			wb_native_state(w->handle, 2, 0, 0);
		}
	}
	return was;
}
static int STDCALL u_UpdateWindow(unsigned hwnd){
	wb_win_t* w = wb_find(hwnd);
	if(w && w->need_paint){ wb_post(hwnd, 0x0F /*WM_PAINT*/, 0, 0); }
	return 1;
}
static int STDCALL u_IsWindowVisible(unsigned hwnd){
	wb_win_t* w = wb_find(hwnd);
	return (w && w->shown) ? 1 : 0;
}
static int STDCALL u_IsWindow(unsigned hwnd){ return wb_find(hwnd) ? 1 : 0; }
static unsigned STDCALL u_DefWindowProcA(unsigned hwnd, unsigned msg,
                                       unsigned wp, unsigned lp){
	// Real DefWindowProc validates the window on WM_PAINT (BeginPaint/
	// EndPaint internally) — without this, a deferred WM_PAINT leaves
	// need_paint set forever and starves every other window in the queue.
	if(msg == 0x0F){
		wb_win_t* w = wb_find(hwnd);
		if(w) w->need_paint = 0;
	}
	return 0;
}
static int wb_getmsg(unsigned* m, int block, int rm){
	for(;;){
		if(wb_qh != wb_qt){
			m[0] = wb_q[wb_qh].hwnd; m[1] = wb_q[wb_qh].msg;
			m[2] = wb_q[wb_qh].wp;   m[3] = wb_q[wb_qh].lp;
			m[4] = 0; m[5] = 0; m[6] = 0;   // time, pt
			unsigned msg = m[1];
			if(!rm) return 1;                        // PM_NOREMOVE: keep queued
			wb_qh = (wb_qh + 1) % WB_MSGQ;
			if(msg == 0x12){ wb_quit_posted = 1; return 0; }   // WM_QUIT
			return 1;
		}
		// any window asking for paint? (menu bar redraws with its owner)
		for(int i = 0; i < WB_MAXWIN; i++)
			if(wb_win[i].used && wb_win[i].shown && wb_win[i].need_paint){
				if(wb_win[i].parent < 0 && wb_win[i].menu)
					wb_draw_menubar(&wb_win[i]);
				wb_post(wb_hwnd(&wb_win[i]), 0x0F, 0, 0);
			}
		// popups live above client content — top them off after repaints
		if(wb_dd.bar != -1){
			wb_win_t* ow = wb_find(wb_dd.owner);
			if(ow) wb_draw_dropdown(ow);
		}
		if(wb_qh != wb_qt) continue;
		if(!block) return -1;
		wb_pump_native();
		if(wb_qh == wb_qt)
#ifndef WINBOX_HOST
			__syscall1(W32_SC_SLEEP, 1);
#else
			break;
#endif
	}
}
// MsgWaitForMultipleObjects: like WaitForMultipleObjects but also wakes when
// queued input arrives — returns WAIT_OBJECT_0+n (our base is 0 → n).
static unsigned wb_msgwait(unsigned n, const unsigned* h, int all,
                           unsigned ms, unsigned w){
	(void)w; (void)all;
	unsigned waited = 0;
	for(;;){
		for(unsigned i = 0; i < n; i++)
			if(wb_wait_obj(h[i], 0) != 0x102) return i;
		wb_pump_native();                         // delivers input + timers
		if(wb_qh != wb_qt) return n;
		for(int i = 0; i < WB_MAXWIN; i++)
			if(wb_win[i].used && wb_win[i].shown && wb_win[i].need_paint)
				return n;
		if(!ms) return 0x102;
		if(ms != 0xFFFFFFFFu && waited >= ms) return 0x102;
		wb_sleep_ms(55); waited += 55;
	}
}
static int STDCALL u_GetMessageA(void* m, unsigned h, unsigned a, unsigned b){
	return wb_getmsg((unsigned*)m, 1, 1) > 0 ? 1 : 0;
}
static int STDCALL u_PeekMessageA(void* m, unsigned h, unsigned a, unsigned b, unsigned rm){
	wb_pump_native();
	int r = wb_getmsg((unsigned*)m, 0, rm & 1);
	if(r <= 0)
	return r > 0 ? 1 : 0;
}
static unsigned STDCALL u_DispatchMessageA(const void* m){
	const unsigned* p = (const unsigned*)m;
	if(p[1] == 0x113)
	// WM_TIMER with lpTimerFunc → call the proc, not the wndproc
	if(p[1] == 0x113 && p[3])
		return ((WB_WNDPROC)p[3])(p[0], 0x113, p[2], (unsigned)clock());
	wb_win_t* w = wb_find(p[0]);
	return w ? (unsigned)wb_call_wndproc(w, p[1], p[2], p[3]) : 0;
}
static unsigned STDCALL u_SendMessageA(unsigned hwnd, unsigned msg,
                                     unsigned wp, unsigned lp){
	return (unsigned)wb_call_wndproc(wb_find(hwnd), msg, wp, lp);
}
static int STDCALL u_PostMessageA(unsigned hwnd, unsigned msg,
                                  unsigned wp, unsigned lp){
	wb_post(hwnd, msg, wp, lp); return 1;
}
static void STDCALL u_PostQuitMessage(int code){
	wb_quit_code = (unsigned)code;
	wb_post(0, 0x12, (unsigned)code, 0);
}
static unsigned STDCALL u_GetDC(unsigned hwnd){
	// GetDC(NULL) → screen DC: a dead DC handle whose state still answers
	// GetTextMetrics/GetDeviceCaps queries (same handle CreateDCA gives)
	unsigned r = hwnd ? hwnd : 0xD0F0;
	return r;
}
static int STDCALL u_ReleaseDC(unsigned hwnd, unsigned dc){ return 1; }
// imm32: FLTK resolves these via GetProcAddress and calls them unconditionally;
// ImmIsIME→0 is the honest answer (no IME), context fns get a fake nonzero HIMC.
static unsigned STDCALL i_ImmGetContext(unsigned hwnd){ return hwnd ? hwnd | 0x10000000 : 1; }
static int STDCALL i_ImmReleaseContext(unsigned hwnd, unsigned imc){ return 1; }
static int STDCALL i_ImmSetCompositionWindow(unsigned imc, void* cf){ return 1; }
static int STDCALL i_ImmIsIME(unsigned hkl){ return 0; }
static int STDCALL u_BeginPaint(unsigned hwnd, void* ps){
	unsigned* p = (unsigned*)ps;
	p[0] = hwnd;                                  // hdc
	p[1] = 0;                                     // fErase
	memset(p + 2, 0, 16);                         // rcPaint
	memset(p + 6, 0, 40);                         // fRestore/fIncUpd/rgbReserved
	wb_win_t* w = wb_find(hwnd);
	if(w){
		w->need_paint = 0;
		p[2] = 0; p[3] = 0; p[4] = (unsigned)w->w; p[5] = (unsigned)w->h;
	}
	return hwnd;
}
static int STDCALL u_EndPaint(unsigned hwnd, const void* ps){
	return 1;
}
static int STDCALL u_InvalidateRect(unsigned hwnd, const void* rc, int erase){
	wb_win_t* w = wb_find(hwnd);
	if(w) w->need_paint = 1;
	return 1;
}
static int STDCALL u_ValidateRect(unsigned hwnd, const void* rc){
	wb_win_t* w = wb_find(hwnd);
	if(w) w->need_paint = 0;
	return 1;
}
static int STDCALL u_GetClientRect(unsigned hwnd, void* rc){
	unsigned* r = (unsigned*)rc;
	wb_win_t* w = wb_find(hwnd);
	r[0] = r[1] = 0;
	r[2] = w ? (unsigned)w->w : 400;
	r[3] = w ? (unsigned)w->h : 300;
	if(w && w->parent < 0){
		// top-level client excludes the native frame chrome
		if(r[2] > 2) r[2] -= 2;
		if(r[3] > 22) r[3] -= 22;
		if(w->menu && r[3] > WB_MENUH)
			r[3] -= WB_MENUH;          // client area excludes the menu bar
	}
	return 1;
}
static void wb_native_title(unsigned hwnd, const char* s){
#ifndef WINBOX_HOST
	if(hwnd) __syscall2(W32_SC_SETTITLE, hwnd, (unsigned)s);
#endif
}
static int STDCALL u_SetWindowTextA(unsigned hwnd, const char* s){
	wb_win_t* w = wb_find(hwnd);
	if(!w) return 0;
	if(w->parent < 0 && w->handle) wb_native_title(w->handle, s ? s : "");
	return wb_call_wndproc(w, 0x0C, 0, (unsigned)s);
}
static int STDCALL u_GetWindowTextA(unsigned hwnd, char* s, int n){
	if(n) s[0] = 0; return 0;
}
static int STDCALL u_GetSystemMetrics(int i){
	switch(i){
	case 0: return 1024; case 1: return 768;
	case 2: return 10; case 4: return 20;         // caption
	case 7: case 8: return 4;                     // frame
	case 15: case 16: return 16;                  // scrollbar
	case 20: case 21: return 16;                  // vscroll thumb
	default: return 0;
	}
}
static unsigned STDCALL u_LoadCursorA(unsigned h, unsigned id){ return 0xC001; }
static unsigned STDCALL u_LoadIconA(unsigned h, unsigned id){ return 0xC002; }
static unsigned STDCALL u_SetCursor(unsigned c){ return 0xC001; }
static unsigned STDCALL u_GetDesktopWindow(void){ return 0; }
static unsigned STDCALL u_GetForegroundWindow(void){ return u_GetFocus(); }
static int STDCALL u_DestroyWindow(unsigned hwnd){
	wb_win_t* w = wb_find(hwnd);
	if(!w) return 0;
	int idx = (int)(w - wb_win);
	for(int k = 0; k < WB_MAXWIN; k++)            // kill descendants
		if(wb_win[k].used && wb_win[k].parent == idx){
			wb_call_wndproc(&wb_win[k], 0x02, 0, 0);
			if(wb_win[k].etext){ free(wb_win[k].etext); wb_win[k].etext = 0; }
			if(wb_win[k].ctl){ free(wb_win[k].ctl); wb_win[k].ctl = 0; }
			wb_win[k].used = 0;
			if(wb_capture == &wb_win[k]) wb_capture = 0;
			if(wb_focus_hwnd == wb_hwnd(&wb_win[k])) wb_focus_hwnd = 0;
			if(wb_dd.owner == wb_hwnd(&wb_win[k])) wb_dd.bar = -1;
		}
	wb_call_wndproc(w, 0x02, 0, 0);
	if(w->etext){ free(w->etext); w->etext = 0; }
	if(w->ctl){ free(w->ctl); w->ctl = 0; }
	w->used = 0;
	if(wb_capture == w) wb_capture = 0;
	if(wb_focus_hwnd == hwnd) wb_focus_hwnd = 0;
	if(wb_dd.owner == hwnd) wb_dd.bar = -1;
	return 1;
}
static int STDCALL u_ClientToScreen(unsigned hwnd, void* pt){
	wb_win_t* w = wb_find(hwnd);
	if(!w || !pt) return 0;
	int* p = (int*)pt;
	int cx = p[0], cy = p[1];
	while(w->parent >= 0 && w->parent < WB_MAXWIN){
		cx += w->x; cy += w->y;
		w = &wb_win[w->parent];
	}
	if(wb_mfind(w->menu)) cy += WB_MENUH;
	p[0] = cx + w->x + 1;                        // +1px native border
	p[1] = cy + w->y + 21;                       // +20 title +1 border
	return 1;
}
static int STDCALL u_ScreenToClient(unsigned hwnd, void* pt){
	wb_win_t* w = wb_find(hwnd);
	if(!w || !pt) return 0;
	int* p = (int*)pt;
	int cx = p[0] - 1, cy = p[1] - 21;
	while(w->parent >= 0 && w->parent < WB_MAXWIN){
		cx -= w->x; cy -= w->y;
		w = &wb_win[w->parent];
	}
	cx -= w->x; cy -= w->y;
	if(wb_mfind(w->menu)) cy -= WB_MENUH;
	p[0] = cx; p[1] = cy;
	return 1;
}
static int STDCALL u_EnableWindow(unsigned hwnd, int en){
	wb_win_t* w = wb_find(hwnd);
	if(!w) return 0;
	int was = !(w->style & 0x08000000 /*WS_DISABLED*/);
	if(en) w->style &= ~0x08000000u; else w->style |= 0x08000000u;
	return was;
}
static int STDCALL u_MoveWindow(unsigned hwnd, int x, int y, int w, int h, int rp){
	wb_win_t* ww = wb_find(hwnd);
	if(!ww) return 0;
	int szc = (w != ww->w || h != ww->h), mvc = (x != ww->x || y != ww->y);
	ww->x = x; ww->y = y; ww->w = w; ww->h = h;
#ifndef WINBOX_HOST
	if(ww->parent < 0 && ww->handle)
		__syscall5(78, ww->handle, 3,
		           ((unsigned)(unsigned short)x) |
		           ((unsigned)(unsigned short)y << 16),
		           ((unsigned)(unsigned short)w << 16) |
		           (unsigned)(unsigned short)h, 0);
#endif
	if(szc){
		int cw = w, ch = h;
		if(ww->parent < 0){ cw -= 2; ch -= 22;
			if(ww->menu) ch -= WB_MENUH; }
		if(cw < 0) cw = 0; if(ch < 0) ch = 0;
		wb_post(hwnd, 0x05 /*WM_SIZE*/, 0,
		        ((unsigned)cw & 0xFFFF) | ((unsigned)ch << 16));
	}
	if(mvc && ww->parent < 0)
		wb_post(hwnd, 0x03 /*WM_MOVE*/, 0,
		        ((unsigned)x & 0xFFFF) | ((unsigned)y << 16));
	ww->need_paint = 1;
	return 1;
}
static int STDCALL u_SetWindowPos(unsigned hwnd, unsigned after, int x, int y,
                                  int w, int h, unsigned fl){
	wb_win_t* ww = wb_find(hwnd);
	if(!ww) return 0;
	if(fl & 2){ x = ww->x; y = ww->y; }          // SWP_NOMOVE
	if(fl & 1){ w = ww->w; h = ww->h; }          // SWP_NOSIZE
	return u_MoveWindow(hwnd, x, y, w, h, !(fl & 0x10));
}
static int STDCALL u_RedrawWindow(unsigned hwnd, const void* r, unsigned hr, unsigned f){
	return u_InvalidateRect(hwnd, r, 1);
}

// gdi32 — drawing maps onto the native window's content surface.
// Window DCs are the hwnd; children draw through their top's native handle.
// Memory DCs are handles WB_MDC0+i backed by a real pixel buffer.
#define WB_MDC0 0xD000
typedef struct {
	unsigned handle;                 // hwnd or WB_MDC0+i
	unsigned pen, brush, font;       // selected objects
	unsigned tcolor, bkcolor;
	int bkmode;                      // 1=OPAQUE 2=TRANSPARENT
	int clip_on, hole_n;               // active clip = bounds minus holes
	int cl[4];                        // clip bounds in dc coords
	int holes[32][4];                 // subtracted rects (card shapes)
	unsigned* pix; int pw, ph;       // memdc backing store (bitmap pixels)
	int wox, woy, vox, voy;          // SetWindowOrgEx / SetViewportOrgEx
	int wex, wey, vex, vey;          // SetWindowExtEx / SetViewportExtEx
	int taln;                        // SetTextAlign
} wb_dc_t;
#define WB_MAXDC 24
static wb_dc_t wb_dcs[WB_MAXDC];
static wb_dc_t* wb_dc_state(unsigned dc){
	for(int i = 0; i < WB_MAXDC; i++)
		if(wb_dcs[i].handle == dc) return &wb_dcs[i];
	for(int i = 0; i < WB_MAXDC; i++)
		if(!wb_dcs[i].handle){
			wb_dcs[i].handle = dc; wb_dcs[i].bkmode = 2;
			wb_dcs[i].bkcolor = 0xFFFFFF;
			return &wb_dcs[i];
		}
	return 0;
}
static int wb_obj_kind(unsigned o){
	if(o < 0x1000){                             // stock object
		if(o <= 5) return 'b';                        // WHITE..NULL brush
		if(o <= 8) return 'p';                        // WHITE/BLACK/NULL pen
		return 'f';                                   // fonts & misc
	}
	unsigned t = *(const unsigned*)o;
	if(t == 0xB001) return 'b';
	if(t == 0xB002) return 'p';
	if(t == 0xB003) return 'f';
	if(t == 0xB004) return 'm';                   // bitmap
	return 0;
}
static unsigned wb_obj_color(unsigned o, unsigned dflt){
	if(!o) return dflt;
	if(wb_obj_kind(o) == 'b' && o >= 0x1000) return ((unsigned*)o)[1];
	if(o < 6) return (unsigned[]){0xFFFFFF,0xC0C0C0,0x808080,0x404040,0,0}[o];
	if(o == 7) return 0;                          // BLACK_PEN
	return dflt;
}
static unsigned wb_dc_native(unsigned dc, int* ox, int* oy){
	wb_win_t* w = wb_find(dc);
	if(!w){ if(ox)*ox = 0; if(oy)*oy = 0; return 0; }
	wb_win_t* t = wb_top(w, ox, oy);
	return t ? t->handle : 0;
}
// clip a point/span against a rect-with-holes clip region. cardlib uses
// ExcludeClipRect to cut card-shaped holes before restoring/saving backing
// pixels; representing those holes exactly is what prevents drag trails.
#define WB_CLIP_INF 30000
#define WB_CLIP_SPANS 33
static int wb_clip_point(wb_dc_t* s, int x, int y){
	if(!s || !s->clip_on) return 1;
	if(x < s->cl[0] || y < s->cl[1] || x >= s->cl[2] || y >= s->cl[3]) return 0;
	for(int i=0;i<s->hole_n;i++)
		if(x>=s->holes[i][0] && y>=s->holes[i][1] &&
		   x<s->holes[i][2] && y<s->holes[i][3]) return 0;
	return 1;
}
static int wb_clip_any(wb_dc_t* s, int x, int y, int w, int h){
	if(!s || !s->clip_on) return w>0 && h>0;
	return x<s->cl[2] && x+w>s->cl[0] && y<s->cl[3] && y+h>s->cl[1];
}
static void wb_clip_set(wb_dc_t* s, int l, int t, int r, int b){
	s->clip_on=1; s->hole_n=0;
	s->cl[0]=l; s->cl[1]=t; s->cl[2]=r; s->cl[3]=b;
}
static void wb_clip_exclude(wb_dc_t* s, int l, int t, int r, int b){
	if(!s || r<=l || b<=t) return;
	if(!s->clip_on) wb_clip_set(s,-WB_CLIP_INF,-WB_CLIP_INF,WB_CLIP_INF,WB_CLIP_INF);
	if(s->hole_n < 32){
		s->holes[s->hole_n][0]=l; s->holes[s->hole_n][1]=t;
		s->holes[s->hole_n][2]=r; s->holes[s->hole_n][3]=b;
		s->hole_n++;
	}
}
static void wb_clip_intersect(wb_dc_t* s, int l, int t, int r, int b){
	if(!s) return;
	if(!s->clip_on){ wb_clip_set(s,l,t,r,b); return; }
	if(s->cl[0]<l) s->cl[0]=l; if(s->cl[1]<t) s->cl[1]=t;
	if(s->cl[2]>r) s->cl[2]=r; if(s->cl[3]>b) s->cl[3]=b;
}
// Return the horizontal drawable spans for one scanline. Holes may overlap;
// subtracting them interval-by-interval handles that without double drawing.
static int wb_clip_row_spans(wb_dc_t* s, int y, int x, int w, int out[][2]){
	if(w<=0) return 0;
	if(!s || !s->clip_on){ out[0][0]=x; out[0][1]=x+w; return 1; }
	if(y<s->cl[1] || y>=s->cl[3]) return 0;
	int x2=x+w;
	if(x<s->cl[0]) x=s->cl[0];
	if(x2>s->cl[2]) x2=s->cl[2];
	if(x2<=x) return 0;
	int iv[WB_CLIP_SPANS][2], n=1;
	iv[0][0]=x; iv[0][1]=x2;
	for(int hi=0;hi<s->hole_n;hi++){
		int* h=s->holes[hi];
		if(y<h[1] || y>=h[3]) continue;
		int ni=0, next[WB_CLIP_SPANS][2];
		for(int i=0;i<n;i++){
			int a=iv[i][0], z=iv[i][1];
			if(h[2]<=a || h[0]>=z){ next[ni][0]=a; next[ni][1]=z; ni++; continue; }
			if(a<h[0] && ni<WB_CLIP_SPANS){ next[ni][0]=a; next[ni][1]=h[0]; ni++; }
			if(h[2]<z && ni<WB_CLIP_SPANS){ next[ni][0]=h[2]; next[ni][1]=z; ni++; }
		}
		for(int i=0;i<ni;i++){ iv[i][0]=next[i][0]; iv[i][1]=next[i][1]; }
		n=ni;
	}
	for(int i=0;i<n;i++){ out[i][0]=iv[i][0]; out[i][1]=iv[i][1]; }
	return n;
}
static int wb_clip_type(wb_dc_t* s){
	if(!s || !s->clip_on) return 2;
	if(s->cl[2]<=s->cl[0] || s->cl[3]<=s->cl[1]) return 1;
	return s->hole_n ? 3 : 2;
}
// per-DC op counters for page-band diagnostics (slots = memdc index, 8=win, 9=other)
// target-aware draw ops: window dcs go native, memdcs write their buffer
// target-aware draw ops: window dcs go native, memdcs write their buffer
static void wb_dc_px(unsigned dc, int x, int y, unsigned c){
	wb_dc_t* s = wb_dc_state(dc);
	if(s){ x += s->vox - s->wox; y += s->voy - s->woy; }
	if(s && s->clip_on && !wb_clip_point(s,x,y)) return;
	if(s && s->pix){
		if(x >= 0 && y >= 0 && x < s->pw && y < s->ph)
			s->pix[y * s->pw + x] = c;
		return;
	}
	int ox, oy; unsigned hnd = wb_dc_native(dc, &ox, &oy);
	if(hnd) wb_native_px(hnd, ox + x, oy + y, c);
}
static void wb_dc_fill(unsigned dc, int x, int y, int w, int h, unsigned c){
	wb_dc_t* s = wb_dc_state(dc);
	if(s){ x += s->vox - s->wox; y += s->voy - s->woy; }
	if(s && s->clip_on){
		for(int yy=y; yy<y+h; yy++){
			int spans[WB_CLIP_SPANS][2];
			int n=wb_clip_row_spans(s,yy,x,w,spans);
			for(int si=0;si<n;si++){
				int sx=spans[si][0], sw=spans[si][1]-spans[si][0];
				if(s->pix){
					if(yy>=0 && yy<s->ph)
						for(int xx=sx; xx<sx+sw; xx++)
							if(xx>=0 && xx<s->pw) s->pix[yy*s->pw+xx]=c;
				} else {
					int ox, oy; unsigned hnd=wb_dc_native(dc,&ox,&oy);
					if(hnd) wb_native_fill(hnd,ox+sx,oy+yy,sw,1,c);
				}
			}
		}
		return;
	}
	if(s && s->pix){
		for(int yy=y; yy<y+h; yy++){
			if(yy<0 || yy>=s->ph) continue;
			for(int xx=x; xx<x+w; xx++)
				if(xx>=0 && xx<s->pw) s->pix[yy*s->pw+xx]=c;
		}
		return;
	}
	int ox, oy; unsigned hnd = wb_dc_native(dc, &ox, &oy);
	if(hnd) wb_native_fill(hnd, ox+x, oy+y, w, h, c);
}
static void wb_dc_text(unsigned dc, int x, int y, const char* s, unsigned c){
	wb_dc_t* st = wb_dc_state(dc);
	if(st && st->pix){
		x += st->vox - st->wox; y += st->voy - st->woy;
		int bx = x, by = y, bw = (int)strlen(s) * 8, bh = 8;
		if(st->clip_on && !wb_clip_any(st,bx,by,bw,bh)) return;
		for(int i = 0; s[i]; i++){
			const unsigned char* g = wb_font[(unsigned char)s[i]];
			for(int r = 0; r < 8; r++)
				for(int b = 0; b < 8; b++)
					if(g[r] & (0x80 >> b)){
						int px = x + i * 8 + b, py = y + r;
						if(px >= bx && py >= by && px < bx + bw &&
						   py < by + bh && px < st->pw && py < st->ph &&
						   px >= 0 && py >= 0)
							st->pix[py * st->pw + px] = c;
					}
		}
		return;
	}
	if(st){ x += st->vox - st->wox; y += st->voy - st->woy; }
	int ox, oy; unsigned hnd = wb_dc_native(dc, &ox, &oy);
	if(hnd) wb_native_text(hnd, ox + x, oy + y, s, c);
}
// bulk copy of a packed ARGB rect into the dc (memdc memcpy or one BLIT
// syscall for window dcs — replaces per-pixel SET_PIXEL round-trips)
static void wb_dc_blit(unsigned dc, int x, int y, int w, int h,
                       const unsigned* src){
	if(w <= 0 || h <= 0) return;
	wb_dc_t* s = wb_dc_state(dc);
	if(s){ x += s->vox - s->wox; y += s->voy - s->woy; }
	unsigned stride=(unsigned)w;
	if(s && s->clip_on){
		for(int yy=y; yy<y+h; yy++){
			int spans[WB_CLIP_SPANS][2];
			int n=wb_clip_row_spans(s,yy,x,w,spans);
			for(int si=0;si<n;si++){
				int nx=spans[si][0], nw=spans[si][1]-nx;
				const unsigned* sp=src+(unsigned)(yy-y)*stride+(unsigned)(nx-x);
				if(s->pix){
					if(yy<0 || yy>=s->ph) continue;
					for(int i=0;i<nw;i++){
						int xx=nx+i;
						if(xx>=0 && xx<s->pw) s->pix[yy*s->pw+xx]=sp[i];
					}
				} else {
					int ox,oy; unsigned hnd=wb_dc_native(dc,&ox,&oy);
					if(hnd) __syscall5(W32_SC_BLIT,hnd,(unsigned)(ox+nx),
						(unsigned)(oy+yy),((unsigned)nw<<16)|1,(unsigned)sp);
				}
			}
		}
		return;
	}
	if(s && s->pix){
		for(int j=0;j<h;j++){
			int yy=y+j;
			if(yy<0 || yy>=s->ph) continue;
			for(int i=0;i<w;i++){
				int xx=x+i;
				if(xx>=0 && xx<s->pw) s->pix[yy*s->pw+xx]=src[j*stride+i];
			}
		}
		return;
	}
	int ox,oy; unsigned hnd=wb_dc_native(dc,&ox,&oy);
	if(hnd) __syscall5(W32_SC_BLIT,hnd,(unsigned)(ox+x),(unsigned)(oy+y),
		((unsigned)w<<16)|(unsigned)h,(unsigned)src);
}
static unsigned STDCALL g_GetStockObject(int i){ return (unsigned)i; }
static unsigned STDCALL g_SelectObject(unsigned dc, unsigned o){
	wb_dc_t* s = wb_dc_state(dc);
	if(!s) return 0;
	int k = wb_obj_kind(o);
	if(k == 'b'){ unsigned old = s->brush; s->brush = o; return old; }
	if(k == 'p'){ unsigned old = s->pen;   s->pen   = o; return old; }
	if(k == 'f'){ unsigned old = s->font;  s->font  = o; return old; }
	if(k == 'm' && !o)
		printf("SOLTRACE: selobj NULL bmp dc=%x\n", dc);
	if(k == 'm' && s->pix != (unsigned*)-1){
		unsigned* b = (unsigned*)o;
		s->pix = b + 3; s->pw = (int)b[1]; s->ph = (int)b[2];
		return 0;
	}
	return 0;
}
static int STDCALL g_DeleteObject(unsigned o){
	if(o >= 0x1000){
		unsigned* p = (unsigned*)o;
		if(p[0] == 0xB004){ free(p); return 1; }   // bmp: one alloc
		if(p[0] >= 0xB001 && p[0] <= 0xB006){ free(p); return 1; }
	}
	return 1;
}
static int STDCALL g_GetObjectA(unsigned o, int n, void* out){
	if(o >= 0x1000 && out && n >= 24){
		unsigned* p = (unsigned*)o;
		if(p[0] == 0xB004){                       // BITMAP (24 bytes)
			unsigned* q = (unsigned*)out;
			q[0] = 0;                             // bmType
			q[1] = p[1];                          // bmWidth
			q[2] = p[2];                          // bmHeight
			q[3] = p[1] * 4;                      // bmWidthBytes
			((unsigned short*)q)[8] = 1;          // bmPlanes
			((unsigned short*)q)[9] = 32;         // bmBitsPixel
			q[5] = (unsigned)(p + 3);             // bmBits
			return 24;
		}
	}
	return 0;
}
static unsigned STDCALL g_CreateSolidBrush(unsigned c){
	unsigned* b = malloc(8); if(!b) return 0;
	b[0] = 0xB001; b[1] = c; return (unsigned)b;
}
static unsigned STDCALL g_CreatePen(int st, int w, unsigned c){
	unsigned* p = malloc(12); if(!p) return 0;
	p[0] = 0xB002; p[1] = w ? w : 1; p[2] = c; return (unsigned)p;
}
static unsigned STDCALL g_CreateFontIndirectA(const void* lf){
	unsigned* f = malloc(12); if(!f) return 0;
	f[0] = 0xB003; f[1] = *(const unsigned*)lf;   // lfHeight
	return (unsigned)f;
}
static unsigned g_bmp_create(int w, int h){
	if(w <= 0) w = 1; if(h <= 0) h = 1;
	if(w > 200 || h > 200)
		printf("SOLTRACE: bmpcreate %dx%d\n", w, h);
	if(w > 16384 || h > 16384){ printf("SOLTRACE: bmpcreate REJECT %dx%d\n", w, h); return 0; }
	unsigned* b = malloc(12 + (unsigned)w * (unsigned)h * 4);
	if(!b) return 0;
	b[0] = 0xB004; b[1] = (unsigned)w; b[2] = (unsigned)h;
	memset(b + 3, 0, (unsigned)w * (unsigned)h * 4);
	return (unsigned)b;
}
static unsigned STDCALL g_CreateCompatibleBitmap(unsigned dc, int w, int h){
	return g_bmp_create(w, h);
}
static unsigned STDCALL g_CreateBitmap(int w, int h, unsigned pl, unsigned bp,
                                       const void* bits){
	unsigned b = g_bmp_create(w, h);
	if(b && bits) memcpy((void*)(b + 12), bits, (unsigned)w * (unsigned)h * 4);
	return b;
}
static unsigned STDCALL g_CreateCompatibleDC(unsigned dc){
	for(int i = 0; i < 8; i++){
		unsigned h = WB_MDC0 + i;
		wb_dc_t* s = 0;
		for(int j = 0; j < WB_MAXDC; j++)
			if(wb_dcs[j].handle == h){ s = &wb_dcs[j]; break; }
		if(s) continue;                            // handle in use
		s = wb_dc_state(h);
		if(s){ s->pix = 0; s->pw = s->ph = 1; }
		return h;
	}
	return 0;
}
static int STDCALL g_DeleteDC(unsigned dc){
	for(int i = 0; i < WB_MAXDC; i++)
		if(wb_dcs[i].handle == dc){ memset(&wb_dcs[i], 0, sizeof wb_dcs[i]); }
	return 1;
}
static unsigned STDCALL g_SetTextColor(unsigned dc, unsigned c){
	wb_dc_t* s = wb_dc_state(dc);
	unsigned o = s ? s->tcolor : wb_textcolor;
	if(s) s->tcolor = c; else wb_textcolor = c;
	return o;
}
static unsigned STDCALL g_SetBkColor(unsigned dc, unsigned c){
	wb_dc_t* s = wb_dc_state(dc);
	unsigned o = s ? s->bkcolor : 0xFFFFFF;
	if(s) s->bkcolor = c;
	return o;
}
static int STDCALL g_SetBkMode(unsigned dc, int m){
	wb_dc_t* s = wb_dc_state(dc);
	int o = s ? s->bkmode : (int)wb_bkmode;
	if(s) s->bkmode = m; else wb_bkmode = (unsigned)m;
	return o;
}
static int STDCALL g_GetDeviceCaps(unsigned dc, int i){
	if(i == 8 || i == 10) return 1024;            // HORZRES/VERTRES
	if(i == 12) return 32;                        // BITSPIXEL
	return 0;
}
static int STDCALL g_SetPixel(unsigned dc, int x, int y, unsigned c){
	wb_dc_px(dc, x, y, c); return 1;
}
static int STDCALL g_SetPixelV(unsigned dc, int x, int y, unsigned c){
	wb_dc_px(dc, x, y, c); return 1;
}
static unsigned STDCALL g_GetPixel(unsigned dc, int x, int y){
	wb_dc_t* s = wb_dc_state(dc);
	if(s && s->pix && x >= 0 && y >= 0 && x < s->pw && y < s->ph)
		return s->pix[y * s->pw + x];
	return 0;
}
static int STDCALL g_TextOutA(unsigned dc, int x, int y, const char* s, int len){
	
	if(len < 0) len = s ? (int)strlen(s) : 0;
	char tmp[256];
	if(len > 250) len = 250;
	memcpy(tmp, s ? s : "", len); tmp[len] = 0;
	wb_dc_t* st = wb_dc_state(dc);
	if(st && (st->taln & 0x18)) y -= 8;           // BASELINE/BOTTOM -> top
	if(st && st->bkmode == 1)                     // OPAQUE: paint bk first
		wb_dc_fill(dc, x, y, len * 8, 12, st->bkcolor);
	wb_dc_text(dc, x, y, tmp, st ? st->tcolor : wb_textcolor);
	return 1;
}
static int STDCALL g_ExtTextOutA(unsigned dc, int x, int y, unsigned o,
                                 const void* rc, const char* s, unsigned len,
                                 const void* dx){
	const int* d = (const int*)dx;
	if(!d || !s) return g_TextOutA(dc, x, y, s, (int)len);
	if(len > 250) len = 250;
	
	char tmp[2] = {0, 0};
	wb_dc_t* st = wb_dc_state(dc);
	if(st && (st->taln & 0x18)) y -= 8;
	for(unsigned i = 0; i < len; i++){
		tmp[0] = s[i];
		int adv = d[i] > 0 ? d[i] : 8;
		if(st && st->bkmode == 1)
			wb_dc_fill(dc, x, y, adv, 12, st->bkcolor);
		wb_dc_text(dc, x, y, tmp, st ? st->tcolor : wb_textcolor);
		x += adv;
	}
	return 1;
}
static int STDCALL g_DrawTextA(unsigned dc, const char* s, int len, void* rcp, unsigned fl){
	const int* rc = (const int*)rcp;
	int x = rc ? rc[0] : 0, y = rc ? rc[1] : 0;
	return g_TextOutA(dc, x, y, s, len);
}
static int STDCALL g_FillRect(unsigned dc, const void* rcp, unsigned brush){
	const int* rc = (const int*)rcp;
	if(brush == 5) return 1;                      // NULL_BRUSH
	unsigned color = wb_obj_color(brush, 0xC0C0C0);
	if(brush < 6) color = wb_obj_color(brush, 0xFFFFFF);
	
	if(rc) wb_dc_fill(dc, rc[0], rc[1], rc[2] - rc[0], rc[3] - rc[1], color);
	return 1;
}
static int STDCALL g_Rectangle(unsigned dc, int l, int t, int r, int b){
	
	wb_dc_t* s = wb_dc_state(dc);
	unsigned bc = s ? wb_obj_color(s->brush, 0xFFFFFF) : 0xFFFFFF;
	unsigned pc = s ? wb_obj_color(s->pen, 0) : 0;
	if(!s || s->brush != 5)                       // not NULL_BRUSH → fill
		wb_dc_fill(dc, l + 1, t + 1, r - l - 1, b - t - 1, bc);
	if(!s || s->pen != 8){                        // not NULL_PEN → outline
		wb_dc_fill(dc, l, t, r - l, 1, pc);
		wb_dc_fill(dc, l, b - 1, r - l, 1, pc);
		wb_dc_fill(dc, l, t, 1, b - t, pc);
		wb_dc_fill(dc, r - 1, t, 1, b - t, pc);
	}
	return 1;
}
static int STDCALL g_Ellipse(unsigned dc, int l, int t, int r, int b){
	wb_dc_t* s = wb_dc_state(dc);
	unsigned bc = s ? wb_obj_color(s->brush, 0xFFFFFF) : 0xFFFFFF;
	unsigned pc = s ? wb_obj_color(s->pen, 0) : 0;
	int cx = (l + r) / 2, cy = (t + b) / 2, rx = (r - l) / 2, ry = (b - t) / 2;
	if(rx <= 0 || ry <= 0) return 1;
	long rr = (long)rx * rx * ry * ry;
	long ix = rx > 1 ? rx - 1 : rx, iy = ry > 1 ? ry - 1 : ry;
	long ii = (long)ix * ix * iy * iy;
	for(int y = -ry; y <= ry; y++)
		for(int x = -rx; x <= rx; x++){
			long v = (long)x * x * ry * ry + (long)y * y * rx * rx;
			if(v > rr) continue;
			int rim = (long)x * x * iy * iy + (long)y * y * ix * ix > ii;
			if(rim){ if(!s || s->pen != 8) wb_dc_px(dc, cx + x, cy + y, pc); }
			else if(!s || s->brush != 5) wb_dc_px(dc, cx + x, cy + y, bc);
		}
	return 1;
}
// blits — mdc→mdc and mdc→window (the double-buffer direction)
// apply a raster op to one pixel: classic ternary rops over ARGB words
static unsigned wb_rop(unsigned rop, unsigned s, unsigned d){
	switch(rop){
	case 0xCC0020: return s;              // SRCCOPY
	case 0xEE0086: return s | d;          // SRCPAINT
	case 0x8800C6: return s & d;          // SRCAND
	case 0x660046: return s ^ d;          // SRCINVERT
	case 0x440328: return (~s) & d;       // SRCERASE
	case 0x330008: return ~s;             // NOTSRCCOPY
	case 0x550009: return ~d;             // DSTINVERT
	case 0xBB0226: return (~s) | d;       // MERGEPAINT
	default:         return s;
	}
}
// rop-aware blit into a memory dc pixel buffer; returns 0 if dest has no pix
static int wb_bitblt_mem(unsigned ddc, int dx, int dy, int w, int h,
                         wb_dc_t* src, int sx, int sy, unsigned rop){
	wb_dc_t* dst = wb_dc_state(ddc);
	if(!dst || !dst->pix) return 0;
	dx += dst->vox - dst->wox; dy += dst->voy - dst->woy;
	for(int y = 0; y < h; y++){
		int ssy = sy + y, ddy = dy + y;
		if(ssy < 0 || ssy >= src->ph || ddy < 0 || ddy >= dst->ph) continue;
		for(int x = 0; x < w; x++){
			int ssx = sx + x, ddx = dx + x;
			if(ssx < 0 || ssx >= src->pw || ddx < 0 || ddx >= dst->pw) continue;
			if(dst->clip_on && !wb_clip_point(dst,ddx,ddy)) continue;
			unsigned* dp = &dst->pix[ddy * dst->pw + ddx];
			*dp = wb_rop(rop, src->pix[ssy * src->pw + ssx], *dp);
		}
	}
	return 1;
}
static int g_bitblt(unsigned ddc, int dx, int dy, int w, int h,
                    unsigned sdc, int sx, int sy, unsigned rop,
                    int sw, int sh){
	wb_dc_t* src = wb_dc_state(sdc);
	unsigned* tmp = 0;
	wb_dc_t tmpst;
	if(sw <= 0) sw = w; if(sh <= 0) sh = h;

	// Window DC readback: cardlib continually copies the screen under the
	// drag image into hdcBackGnd. SYS_GUI_READ makes those blits real instead
	// of dead-copying, which is essential for a clean erase on the next move.
	if(src && !src->pix && sw > 0 && sh > 0 &&
	   (unsigned)sw*(unsigned)sh <= 0x100000){
		int ox, oy; unsigned hnd = wb_dc_native(sdc,&ox,&oy);
		if(hnd){
			tmp=malloc((unsigned)sw*(unsigned)sh*4);
			if(tmp){
				wb_native_read(hnd,ox+sx,oy+sy,sw,sh,tmp);
				memset(&tmpst,0,sizeof tmpst);
				tmpst.pix=tmp; tmpst.pw=sw; tmpst.ph=sh;
				src=&tmpst; sx=sy=0;
			}
		}
	}
	// Same-bitmap overlapping copies must behave as if the source were a
	// snapshot. cardlib shifts hdcBackGnd through exactly such a copy; doing it
	// in-place smears rows/columns and reintroduces fragments as a false trail.
	else if(src && src->pix && w > 0 && h > 0){
		wb_dc_t* dst0 = wb_dc_state(ddc);
		if(dst0 && dst0->pix == src->pix &&
		   sx < dx+w && dx < sx+w && sy < dy+h && dy < sy+h &&
		   (unsigned)w*(unsigned)h <= 0x100000){
			tmp=malloc((unsigned)w*(unsigned)h*4);
			if(tmp){
				for(int yy=0; yy<h; yy++)
					for(int xx=0; xx<w; xx++){
						int qx=sx+xx, qy=sy+yy;
						tmp[yy*w+xx]=(qx>=0 && qy>=0 && qx<src->pw && qy<src->ph)
							? src->pix[qy*src->pw+qx] : 0;
					}
				memset(&tmpst,0,sizeof tmpst);
				tmpst.pix=tmp; tmpst.pw=w; tmpst.ph=h;
				src=&tmpst; sx=sy=0;
			}
		}
	}
	if(!src || !src->pix){ static int nb;
		if(nb++ < 6) printf("SOLTRACE: bitblt DEAD src=%x pix=%p\n", sdc, src ? (void*)src->pix : 0);
		return 0; }
	// non-SRCCOPY rops need read-modify-write on the dest -- only memory
	// dcs are readable; cards composite mdc->mdc so this covers them.
	if(rop != 0xCC0020 && rop != 0x42 && rop != 0xFF0062){
		if(wb_bitblt_mem(ddc,dx,dy,w,h,src,sx,sy,rop)){ free(tmp); return 1; }
	}
	if(sw == w && sh == h){
		// unscaled: bulk-blit each row (one syscall/row for window dcs)
		for(int y=0;y<h;y++){
			int ssy=sy+y;
			if(ssy<0 || ssy>=src->ph) continue;
			int x0=sx<0?0:sx;
			int x1=sx+w>src->pw?src->pw:sx+w;
			if(x1<=x0) continue;
			wb_dc_blit(ddc,dx+(x0-sx),dy+y,x1-x0,1,
			           &src->pix[ssy*src->pw+x0]);
		}
		free(tmp);
		return 1;
	}
	for(int y=0;y<h;y++)
		for(int x=0;x<w;x++){
			int ssx=sx+x*sw/w, ssy=sy+y*sh/h;
			if(ssx<0 || ssy<0 || ssx>=src->pw || ssy>=src->ph) continue;
			wb_dc_px(ddc,dx+x,dy+y,src->pix[ssy*src->pw+ssx]);
		}
	free(tmp);
	return 1;
}
static int STDCALL g_BitBlt(unsigned ddc, int dx, int dy, int w, int h,
                            unsigned sdc, int sx, int sy, unsigned rop){
	if((w <= 0 || h <= 0) && rop == 0xCC0020){    // app blits whole surface
		wb_dc_t* s0 = wb_dc_state(sdc);
		if(s0 && s0->pix){ w = s0->pw; h = s0->ph; }
	}
	if(rop == 0x42 || rop == 0x000042)            // BLACKNESS
	{ wb_dc_fill(ddc, dx, dy, w, h, 0); return 1; }
	if(rop == 0xFF0062)                           // WHITENESS
	{ wb_dc_fill(ddc, dx, dy, w, h, 0xFFFFFF); return 1; }
	return g_bitblt(ddc, dx, dy, w, h, sdc, sx, sy, rop, 0, 0);
}
static int STDCALL g_StretchBlt(unsigned ddc, int dx, int dy, int w, int h,
                                unsigned sdc, int sx, int sy, int sw, int sh,
                                unsigned rop){
	return g_bitblt(ddc, dx, dy, w, h, sdc, sx, sy, rop, sw, sh);
}
static int STDCALL g_PatBlt(unsigned dc, int x, int y, int w, int h, unsigned rop){
	wb_dc_t* s = wb_dc_state(dc);
	if(rop == 0x5A)                               // PATINVERT — approximate invert
		return 1;
	unsigned c = s ? wb_obj_color(s->brush, 0) : 0;
	if(rop == 0xFF0062) c = 0xFFFFFF;
	if(rop == 0x42) c = 0;
	wb_dc_fill(dc, x, y, w, h, c);
	return 1;
}
// clip region — a single rect is tracked; region handles are boxed ints
static int STDCALL g_SelectClipRgn(unsigned dc, unsigned rgn){
	wb_dc_t* s = wb_dc_state(dc);
	if(!s) return 0;
	if(!rgn){ s->clip_on=0; s->hole_n=0; return 2; }
	unsigned* r=(unsigned*)rgn;
	if(*r==0xB005){
		wb_clip_set(s,(int)r[1],(int)r[2],(int)r[3],(int)r[4]);
		return wb_clip_type(s);
	}
	return 0;
}
static int STDCALL g_IntersectClipRect(unsigned dc, int l, int t, int r, int b){
	wb_dc_t* s = wb_dc_state(dc);
	if(!s) return 0;
	wb_clip_intersect(s,l,t,r,b);
	return wb_clip_type(s);
}
static unsigned STDCALL g_CreateRectRgn(int l, int t, int r, int b){
	unsigned* p = malloc(20); if(!p) return 0;
	p[0] = 0xB005; p[1] = l; p[2] = t; p[3] = r; p[4] = b;
	return (unsigned)p;
}
static int STDCALL g_GetClipBox(unsigned dc, void* rcp){
	wb_dc_t* s=wb_dc_state(dc); int* r=(int*)rcp;
	if(s && s->clip_on){ memcpy(r,s->cl,16); return wb_clip_type(s); }
	r[0]=r[1]=0; r[2]=10000; r[3]=10000;
	return 2;
}
static int wb_font_h(unsigned dc){
	wb_dc_t* s = wb_dc_state(dc);
	if(s && s->font >= 0x1000){
		const unsigned* f = (const unsigned*)s->font;
		if(f[0] == 0xB003 && f[1]) return (int)f[1];
	}
	return 12;
}
static int STDCALL g_GetTextExtentPoint32A(unsigned dc, const char* s,
                                         int len, void* ptp){
	unsigned* pt = (unsigned*)ptp;
	if(len < 0) len = s ? (int)strlen(s) : 0;
	pt[0] = (unsigned)len * 8; pt[1] = (unsigned)wb_font_h(dc);
	return 1;
}
static unsigned g_curx, g_cury;
static int STDCALL g_MoveToEx(unsigned dc, int x, int y, void* pp){
	if(pp){ ((unsigned*)pp)[0] = g_curx; ((unsigned*)pp)[1] = g_cury; }
	g_curx = x; g_cury = y; return 1;
}
static int STDCALL g_LineTo(unsigned dc, int x, int y){
	wb_dc_t* s = wb_dc_state(dc);
	unsigned pc = s ? wb_obj_color(s->pen, s->tcolor) : 0;
	int x0 = g_curx, y0 = g_cury;
	int dx = x - x0, dy = y - y0;
	int n = dx < 0 ? -dx : dx; if(-dy > n) n = -dy; else if(dy > n) n = dy;
	if(!n) n = 1;
	for(int i = 0; i <= n; i++)
		wb_dc_px(dc, x0 + dx * i / n, y0 + dy * i / n, pc);
	g_curx = x; g_cury = y;
	return 1;
}
static unsigned STDCALL g_GetSysColorBrush(int i){ return g_CreateSolidBrush(0xC0C0C0); }
static unsigned STDCALL u_GetSysColor(int i){
	return i == 5 || i == 15 ? 0xC0C0C0 : i == 2 ? 0x000080 : 0;
}

// --------------------------------------------------- DIBs, dc state, regions
// D+ draws everything (incl. glyphs) through DIB blits — real BITMAPINFO
// decode: BI_RGB 1/4/8/16/24/32bpp, bottom-up rows, DWORD-aligned stride.
// start/nlines select which bottom-up scans the bits buffer holds
// (SetDIBitsToDevice semantics); uncovered image rows stay black.
static unsigned* wb_dib_argb(const void* bmip, const void* bits,
	int* ow, int* oh, unsigned start, unsigned nlines){
	const unsigned char* h = (const unsigned char*)bmip;
	if(!h || !bits || *(const unsigned*)h < 40) return 0;
	int w = *(const int*)(h + 4);
	int ih = *(const int*)(h + 8);
	int bpp = *(const short*)(h + 14);
	unsigned comp = *(const unsigned*)(h + 16);
	unsigned ncl = *(const unsigned*)(h + 32);
	if(w <= 0 || w > 8192 || !ih || ih > 8192 || ih < -8192 || comp)
		return 0;
	int td = ih < 0, hh = td ? -ih : ih;
	unsigned npal = bpp <= 8 ? (ncl ? ncl : (1u << bpp)) : 0;
	const unsigned char* pal = h + *(const unsigned*)h;
	unsigned stride = ((unsigned)w * (unsigned)bpp + 31u) / 32u * 4u;
	unsigned* out = malloc((unsigned)w * (unsigned)hh * 4);
	if(!out) return 0;
	for(int y = 0; y < hh; y++){
		unsigned k = td ? (unsigned)y : (unsigned)(hh - 1 - y); // bottom-up idx
		unsigned* orow = out + y * w;
		if(k < start || k >= start + nlines){
			memset(orow, 0, (unsigned)w * 4); continue;
		}
		const unsigned char* row =
			(const unsigned char*)bits + (k - start) * stride;
		for(int x = 0; x < w; x++){
			unsigned c = 0;
			if(bpp == 32) c = ((const unsigned*)row)[x] & 0xFFFFFF;
			else if(bpp == 24){
				const unsigned char* p = row + x * 3;
				c = p[0] | (p[1] << 8) | (p[2] << 16);
			} else if(bpp == 16){
				unsigned v = ((const unsigned short*)row)[x];
				unsigned r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
				c = (((r << 3) | (r >> 2)) << 16) |
				    (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
			} else {
				unsigned idx;
				if(bpp == 8) idx = row[x];
				else if(bpp == 4)
					idx = (x & 1) ? row[x / 2] & 15 : row[x / 2] >> 4;
				else idx = (row[x / 8] >> (7 - (x & 7))) & 1;
				if(idx < npal){
					const unsigned char* q = pal + idx * 4;
					c = q[0] | (q[1] << 8) | (q[2] << 16);
				}
			}
			orow[x] = c;
		}
	}
	*ow = w; *oh = hh;
	return out;
}
// blit an image region (xs,ys,sw,sh) of top-down ARGB img (iw×ih) into the
// dc at (xd,yd) scaled to dw×dh — nearest neighbour
static void wb_dib_put(unsigned dc, int xd, int yd, unsigned dw, unsigned dh,
	const unsigned* img, int iw, int ih, int xs, int ys,
	unsigned sw, unsigned sh){
	if(!dw || !dh || !sw || !sh || dw > 4096 || dh > 4096) return;
	unsigned* tmp = malloc(dw * dh * 4);
	if(!tmp) return;
	for(unsigned j = 0; j < dh; j++){
		int sy = ys + (int)(j * sh / dh);
		for(unsigned i = 0; i < dw; i++){
			int sx = xs + (int)(i * sw / dw);
			tmp[j * dw + i] =
				(sx >= 0 && sy >= 0 && sx < iw && sy < ih)
				? img[sy * iw + sx] : 0;
		}
	}
	wb_dc_blit(dc, xd, yd, (int)dw, (int)dh, tmp);
	free(tmp);
}
static int STDCALL g_SetDIBitsToDevice(unsigned dc, int xd, int yd,
	unsigned w, unsigned h, int xs, int ys, unsigned start, unsigned nlines,
	const void* bits, const void* bmi, unsigned usage){
	int iw, ih;
	unsigned* img = wb_dib_argb(bmi, bits, &iw, &ih,
	                          start, nlines ? nlines : 0xFFFFu);
	if(!img) return 0;
	wb_dib_put(dc, xd, yd, w, h, img, iw, ih, xs, ys, w, h);
	free(img);
	return (int)nlines;
}
static int STDCALL g_StretchDIBits(unsigned dc, int xd, int yd,
	unsigned dw, unsigned dh, int xs, int ys, unsigned sw, unsigned sh,
	const void* bits, const void* bmi, unsigned usage, unsigned rop){
	int iw, ih;
	unsigned* img = wb_dib_argb(bmi, bits, &iw, &ih, 0, 0xFFFFu);
	if(!img) return 0;
	wb_dib_put(dc, xd, yd, dw, dh, img, iw, ih, xs, ys, sw, sh);
	free(img);
	return (int)sh;
}
static int STDCALL g_SetDIBits(unsigned dc, unsigned bmp, unsigned start,
	unsigned lines, const void* bits, const void* bmi, unsigned usage){
	unsigned* b = (unsigned*)bmp;
	if(!b || b[0] != 0xB004) return 0;
	int iw, ih;
	unsigned* img = wb_dib_argb(bmi, bits, &iw, &ih,
	                          start, lines ? lines : 0xFFFFu);
	if(!img) return 0;
	unsigned w = b[1] < (unsigned)iw ? b[1] : (unsigned)iw;
	unsigned hh = b[2] < (unsigned)ih ? b[2] : (unsigned)ih;
	for(unsigned y = 0; y < hh; y++)
		memcpy((unsigned*)b + 3 + y * b[1], img + y * iw, w * 4);
	free(img);
	return (int)lines;
}
static int STDCALL g_GetDIBits(unsigned dc, unsigned bmp, unsigned start,
	unsigned lines, void* out, void* bmip, unsigned usage){
	unsigned* b = (unsigned*)bmp;
	if(!b || b[0] != 0xB004 || !bmip) return 0;
	unsigned char* h = (unsigned char*)bmip;
	if(!out){                       // query: fill the header
		memset(h, 0, 40);
		*(unsigned*)h = 40;
		*(int*)(h + 4) = (int)b[1]; *(int*)(h + 8) = (int)b[2];
		*(short*)(h + 12) = 1; *(short*)(h + 14) = 32;
		*(unsigned*)(h + 20) = b[1] * b[2] * 4;
		return 1;
	}
	int bpp = *(short*)(h + 14);
	unsigned w = b[1], hh = b[2];
	unsigned stride = bpp == 24 ? (w * 3 + 3) & ~3u : w * 4;
	const unsigned* px = b + 3;
	for(unsigned y = 0; y < hh; y++){
		unsigned char* row = (unsigned char*)out + (hh - 1 - y) * stride;
		for(unsigned x = 0; x < w; x++){
			unsigned c = px[y * w + x] & 0xFFFFFF;
			if(bpp == 24){ row[x*3] = c; row[x*3+1] = c >> 8; row[x*3+2] = c >> 16; }
			else ((unsigned*)row)[x] = c;
		}
	}
	return (int)hh;
}
static unsigned STDCALL g_CreateDIBitmap(unsigned dc, const void* bmh,
	unsigned init, const void* bits, const void* bmi, unsigned usage){
	const unsigned char* h = (const unsigned char*)bmh;
	int w = *(const int*)(h + 4), hh = *(const int*)(h + 8);
	if(hh < 0) hh = -hh;
	unsigned b = g_bmp_create(w, hh);
	if(b && init && bits && bmi){
		int iw, ih;
		unsigned* img = wb_dib_argb(bmi, bits, &iw, &ih, 0, 0xFFFFu);
		if(img){
			unsigned cw = (unsigned)w < (unsigned)iw ? (unsigned)w : (unsigned)iw;
			unsigned ch = (unsigned)hh < (unsigned)ih ? (unsigned)hh : (unsigned)ih;
			for(unsigned y = 0; y < ch; y++)
				memcpy((unsigned*)b + 3 + y * (unsigned)w,
				       img + y * (unsigned)iw, cw * 4);
			free(img);
		}
	}
	return b;
}
static unsigned STDCALL g_CreateDIBSection(unsigned dc, const void* bmi,
	unsigned usage, void** bitsp, unsigned sec, unsigned off){
	const unsigned char* h = (const unsigned char*)bmi;
	int w = *(const int*)(h + 4), hh = *(const int*)(h + 8);
	if(hh < 0) hh = -hh;
	unsigned b = g_bmp_create(w, hh);
	if(bitsp && b) *bitsp = (void*)((unsigned*)b + 3);
	return b;
}
// SaveDC/RestoreDC snapshot the whole dc state (objects, colors, clip, org)
static struct { unsigned dc; wb_dc_t snap; } wb_dcstk[16];
static int wb_dcstk_n;
static int STDCALL g_SaveDC(unsigned dc){
	wb_dc_t* s = wb_dc_state(dc);
	if(!s || wb_dcstk_n >= 16) return 0;
	wb_dcstk[wb_dcstk_n].dc = dc;
	wb_dcstk[wb_dcstk_n].snap = *s;
	return ++wb_dcstk_n;
}
static int STDCALL g_RestoreDC(unsigned dc, int id){
	int lim = id < 0 ? wb_dcstk_n + id : id;
	for(int i = wb_dcstk_n - 1; i >= 0; i--)
		if(wb_dcstk[i].dc == dc){
			wb_dc_t* s = wb_dc_state(dc);
			if(s){ unsigned h = s->handle; *s = wb_dcstk[i].snap; s->handle = h; }
			wb_dcstk_n = i;
			return 1;
		}
	if(lim >= 0 && lim < wb_dcstk_n) wb_dcstk_n = lim;
	return 0;
}
// window/viewport origin — device = logical - worg + vorg (applied in
// wb_dc_px/fill/blit); extents are accepted but not scaled
static int STDCALL g_SetWindowOrgEx(unsigned dc, int x, int y, void* pp){
	wb_dc_t* s = wb_dc_state(dc); if(!s) return 0;
	if(pp){ ((int*)pp)[0] = s->wox; ((int*)pp)[1] = s->woy; }
	s->wox = x; s->woy = y; return 1;
}
static int STDCALL g_SetViewportOrgEx(unsigned dc, int x, int y, void* pp){
	wb_dc_t* s = wb_dc_state(dc); if(!s) return 0;
	if(pp){ ((int*)pp)[0] = s->vox; ((int*)pp)[1] = s->voy; }
	s->vox = x; s->voy = y; return 1;
}
static int STDCALL g_SetWindowExtEx(unsigned dc, int x, int y, void* pp){
	wb_dc_t* s = wb_dc_state(dc); if(!s) return 0;
	if(pp){ ((int*)pp)[0] = s->wex; ((int*)pp)[1] = s->wey; }
	s->wex = x; s->wey = y; return 1;
}
static int STDCALL g_SetViewportExtEx(unsigned dc, int x, int y, void* pp){
	wb_dc_t* s = wb_dc_state(dc); if(!s) return 0;
	if(pp){ ((int*)pp)[0] = s->vex; ((int*)pp)[1] = s->vey; }
	s->vex = x; s->vey = y; return 1;
}
static int STDCALL g_GetWindowExtEx(unsigned dc, void* pp){
	wb_dc_t* s = wb_dc_state(dc); int* p = (int*)pp;
	p[0] = s ? s->wex : 0; p[1] = s ? s->wey : 0; return 1;
}
static int STDCALL g_GetViewportExtEx(unsigned dc, void* pp){
	wb_dc_t* s = wb_dc_state(dc); int* p = (int*)pp;
	p[0] = s ? s->vex : 0; p[1] = s ? s->vey : 0; return 1;
}
static int STDCALL g_GetWindowOrgEx(unsigned dc, void* pp){
	wb_dc_t* s = wb_dc_state(dc); int* p = (int*)pp;
	p[0] = s ? s->wox : 0; p[1] = s ? s->woy : 0; return 1;
}
static int STDCALL g_GetViewportOrgEx(unsigned dc, void* pp){
	wb_dc_t* s = wb_dc_state(dc); int* p = (int*)pp;
	p[0] = s ? s->vox : 0; p[1] = s ? s->voy : 0; return 1;
}
// ExtSelectClipRgn(dc, rgn, mode) -- HRGNs remain single-rect boxes. COPY
// replaces the clip, AND intersects the bounds, and DIFF subtracts a hole
// (the operation cardlib depends on). OR/XOR keep the previous best-effort
// replace semantics because the boxed-HRGN model cannot represent unions.
static int STDCALL g_ExtSelectClipRgn(unsigned dc, unsigned rgn, int mode){
	wb_dc_t* s=wb_dc_state(dc);
	if(!s) return 0;
	const unsigned* r=(const unsigned*)rgn;
	if(mode==5 || !rgn) return g_SelectClipRgn(dc,rgn);
	if(!r || *r!=0xB005) return 0;
	if(mode==1) wb_clip_intersect(s,(int)r[1],(int)r[2],(int)r[3],(int)r[4]);
	else if(mode==4) wb_clip_exclude(s,(int)r[1],(int)r[2],(int)r[3],(int)r[4]);
	else return g_SelectClipRgn(dc,rgn);
	return wb_clip_type(s);
}
static int STDCALL g_DPtoLP(unsigned dc, void* pp, int n){
	wb_dc_t* s = wb_dc_state(dc); int* p = (int*)pp;
	int ax = s ? s->wox - s->vox : 0, ay = s ? s->woy - s->voy : 0;
	for(int i = 0; i < n; i++){ p[2*i] += ax; p[2*i+1] += ay; }
	return 1;
}
static int STDCALL g_LPtoDP(unsigned dc, void* pp, int n){
	wb_dc_t* s = wb_dc_state(dc); int* p = (int*)pp;
	int ax = s ? s->wox - s->vox : 0, ay = s ? s->woy - s->voy : 0;
	for(int i = 0; i < n; i++){ p[2*i] -= ax; p[2*i+1] -= ay; }
	return 1;
}
static int STDCALL g_GetDCOrgEx(unsigned dc, void* pp){
	((int*)pp)[0] = 0; ((int*)pp)[1] = 0; return 1;
}
static int STDCALL g_SetWorldTransform(unsigned dc, const void* x){ return 1; }
static int STDCALL g_ModifyWorldTransform(unsigned dc, const void* x, unsigned m){ return 1; }
static int STDCALL g_SetGraphicsMode(unsigned dc, int m){ return 1; }
static int STDCALL g_GdiFlush(void){ return 1; }
static unsigned STDCALL g_SetTextAlign(unsigned dc, unsigned a){
	wb_dc_t* s = wb_dc_state(dc);
	unsigned o = s ? (unsigned)s->taln : 0;
	if(s) s->taln = (int)a;
	return o;
}
static int STDCALL g_SetStretchBltMode(unsigned dc, int m){ return 4; }
static unsigned STDCALL g_CreateFontA(int h, int w, int e, int o, int wt,
	int it, int un, int st, int cs, int op, int cp, int q, int pf,
	const char* face){
	unsigned* f = malloc(12); if(!f) return 0;
	f[0] = 0xB003; f[1] = h < 0 ? (unsigned)-h : (unsigned)h;
	return (unsigned)f;
}
static unsigned STDCALL g_ExtCreatePen(unsigned st, unsigned w, unsigned lb,
	unsigned lc, unsigned nh, const void* hb){
	return g_CreatePen(0, (int)w, lc);
}
// font enumeration — report one fabricated "System" truetype so apps that
// probe the font list get a usable answer
static int wb_enumfont(const void* fam, void* proc, unsigned lp, int wide){
	if(!proc) return 1;
	unsigned char lf[96]; memset(lf, 0, sizeof lf);
	*(int*)lf = -12;                        // lfHeight
	lf[23] = 1;                             // lfCharSet = DEFAULT_CHARSET
	const char* nm = "System";
	if(wide){
		unsigned short* fn = (unsigned short*)(lf + 28);
		for(int i = 0; nm[i]; i++) fn[i] = (unsigned short)nm[i];
	} else memcpy(lf + 28, nm, 7);
	unsigned char tm[64]; memset(tm, 0, sizeof tm);
	*(int*)(tm) = 12; *(int*)(tm + 4) = 10; *(int*)(tm + 8) = 2;
	return ((int (STDCALL*)(const void*, const void*, unsigned, unsigned))proc)(
		lf, tm, 4 /*TRUETYPE_FONTTYPE*/, lp);
}
static int STDCALL g_EnumFontFamiliesA(unsigned dc, const char* f, void* p, unsigned lp){
	return wb_enumfont(f, p, lp, 0);
}
static int STDCALL g_EnumFontFamiliesW(unsigned dc, const void* f, void* p, unsigned lp){
	return wb_enumfont(f, p, lp, 1);
}
static int STDCALL g_EnumFontFamiliesExA(unsigned dc, const void* lf, void* p, unsigned lp, unsigned fl){
	return wb_enumfont(0, p, lp, 0);
}
static int STDCALL g_EnumFontFamiliesExW(unsigned dc, const void* lf, void* p, unsigned lp, unsigned fl){
	return wb_enumfont(0, p, lp, 1);
}
static int STDCALL g_EnumFontsA(unsigned dc, const char* f, void* p, unsigned lp){
	return wb_enumfont(f, p, lp, 0);
}
static int STDCALL g_EnumFontsW(unsigned dc, const void* f, void* p, unsigned lp){
	return wb_enumfont(f, p, lp, 1);
}
static unsigned STDCALL g_CreateDCA(const char* d, const char* dev,
	const char* out, const void* init){
	// dead DC — draws go nowhere but GetDeviceCaps queries work
	return wb_dc_state(0xD0F0) ? 0xD0F0 : 0;
}
// palettes — display is true color so these only need to not fail
static unsigned STDCALL g_CreatePalette(const void* lp){
	unsigned* p = malloc(8); if(!p) return 0;
	p[0] = 0xB006; p[1] = 0; return (unsigned)p;
}
static unsigned STDCALL g_SelectPalette(unsigned dc, unsigned p, int b){ return 0; }
static unsigned STDCALL g_RealizePalette(unsigned dc){ return 0; }
static int STDCALL g_UpdateColors(unsigned dc){ return 1; }
// regions — single-rect model (0xB005 boxes)
static unsigned STDCALL g_CreatePolygonRgn(const int* pts, int n, int mode){
	if(n <= 0) return 0;
	int l = pts[0], t = pts[1], r = l, b = t;
	for(int i = 1; i < n; i++){
		if(pts[2*i] < l) l = pts[2*i];   if(pts[2*i] > r) r = pts[2*i];
		if(pts[2*i+1] < t) t = pts[2*i+1]; if(pts[2*i+1] > b) b = pts[2*i+1];
	}
	return g_CreateRectRgn(l, t, r + 1, b + 1);
}
static int STDCALL g_CombineRgn(unsigned dst, unsigned s1, unsigned s2, int mode){
	unsigned* d = (unsigned*)dst;
	const unsigned* a = (const unsigned*)s1, *b = (const unsigned*)s2;
	if(!d || *d != 0xB005 || !a || *a != 0xB005) return 0;
	if(s2 && (!b || *b != 0xB005)) return 0;
	if(mode == 1 && b){                       // AND → intersection
		int l = a[1] > b[1] ? (int)a[1] : (int)b[1];
		int t = a[2] > b[2] ? (int)a[2] : (int)b[2];
		int r = a[3] < b[3] ? (int)a[3] : (int)b[3];
		int bt = a[4] < b[4] ? (int)a[4] : (int)b[4];
		d[1] = l; d[2] = t;
		d[3] = r > l ? r : l; d[4] = bt > t ? bt : t;
	} else if((mode == 2 || mode == 3) && b){ // OR/XOR → bbox union
		d[1] = a[1] < b[1] ? a[1] : b[1]; d[2] = a[2] < b[2] ? a[2] : b[2];
		d[3] = a[3] > b[3] ? a[3] : b[3]; d[4] = a[4] > b[4] ? a[4] : b[4];
	} else if(mode == 5){                     // COPY s1 (s2 may be NULL)
		memcpy(d + 1, a + 1, 16);
	} else if(mode == 4 && b){                // DIFF s1 - s2 (rect approx)
		int l = a[1] > b[1] ? (int)a[1] : (int)b[1];
		int t = a[2] > b[2] ? (int)a[2] : (int)b[2];
		int r = a[3] < b[3] ? (int)a[3] : (int)b[3];
		int bt = a[4] < b[4] ? (int)a[4] : (int)b[4];
		if(l < r && t < bt &&
		   (int)b[1] <= (int)a[1] && (int)b[2] <= (int)a[2] &&
		   (int)b[3] >= (int)a[3] && (int)b[4] >= (int)a[4]){
			d[1] = d[2] = d[3] = d[4] = 0;  // fully covered → empty
		} else memcpy(d + 1, a + 1, 16);      // no/partial overlap → s1
	}
	// return region type: 1=NULLREGION, 2=SIMPLEREGION (never complex here)
	return d[3] > d[1] && d[4] > d[2] ? 2 : 1;
}
static int STDCALL g_EqualRgn(unsigned ra, unsigned rb){
	const unsigned* a = (const unsigned*)ra, *b = (const unsigned*)rb;
	return a && b && *a == 0xB005 && *b == 0xB005 && !memcmp(a + 1, b + 1, 16);
}
static int STDCALL g_OffsetRgn(unsigned rgn, int dx, int dy){
	unsigned* r = (unsigned*)rgn;
	if(!r || *r != 0xB005) return 0;
	r[1] += dx; r[2] += dy; r[3] += dx; r[4] += dy;
	return r[3] > r[1] && r[4] > r[2] ? 2 : 1;
}
static int STDCALL g_GetRgnBox(unsigned rgn, void* rcp){
	const unsigned* r = (const unsigned*)rgn; int* o = (int*)rcp;
	if(!r || *r != 0xB005){ o[0] = o[1] = o[2] = o[3] = 0;
		return 0; }
	o[0] = (int)r[1]; o[1] = (int)r[2]; o[2] = (int)r[3]; o[3] = (int)r[4];
	return o[2] > o[0] && o[3] > o[1] ? 2 : 1;
}
static int STDCALL g_RectInRegion(unsigned rgn, const void* rcp){
	const unsigned* r = (const unsigned*)rgn; const int* rc = (const int*)rcp;
	if(!r || *r != 0xB005) return 0;
	return rc[0] < (int)r[3] && rc[2] > (int)r[1] &&
	       rc[1] < (int)r[4] && rc[3] > (int)r[2];
}
// polyline/polygon — FLTK draws borders & icons through these
static void wb_seg(unsigned dc, int x0, int y0, int x1, int y1, unsigned c){
	int dx = x1 - x0, dy = y1 - y0, n = dx < 0 ? -dx : dx;
	if(dy < 0 && -dy > n) n = -dy; else if(dy > n) n = dy;
	if(!n) n = 1;
	for(int i = 0; i <= n; i++)
		wb_dc_px(dc, x0 + dx * i / n, y0 + dy * i / n, c);
}
static int STDCALL g_Polyline(unsigned dc, const int* pts, int n){
	wb_dc_t* s = wb_dc_state(dc);
	unsigned pc = s ? wb_obj_color(s->pen, s->tcolor) : 0;
	for(int i = 1; i < n; i++)
		wb_seg(dc, pts[2*i-2], pts[2*i-1], pts[2*i], pts[2*i+1], pc);
	return 1;
}
static int STDCALL g_Polygon(unsigned dc, const int* pts, int n){
	
	if(n < 2) return 1;
	wb_dc_t* s = wb_dc_state(dc);
	unsigned bc = s ? wb_obj_color(s->brush, 0xFFFFFF) : 0xFFFFFF;
	unsigned pc = s ? wb_obj_color(s->pen, 0) : 0;
	int my = pts[1], MY = pts[1];
	for(int i = 0; i < n; i++){
		if(pts[2*i+1] < my) my = pts[2*i+1];
		if(pts[2*i+1] > MY) MY = pts[2*i+1];
	}
	if(!s || s->brush != 5)
		for(int y = my; y <= MY; y++){
			int xs[64], nx = 0;
			for(int i = 0; i < n && nx < 64; i++){
				int j = (i + 1) % n;
				int y1 = pts[2*i+1], y2 = pts[2*j+1];
				if((y1 <= y) != (y2 <= y))
					xs[nx++] = pts[2*i] +
						(y - y1) * (pts[2*j] - pts[2*i]) / (y2 - y1);
			}
			for(int a = 0; a < nx; a++)
				for(int b2 = a + 1; b2 < nx; b2++)
					if(xs[b2] < xs[a]){ int t = xs[a]; xs[a] = xs[b2]; xs[b2] = t; }
			for(int a = 0; a + 1 < nx; a += 2)
				wb_dc_fill(dc, xs[a], y, xs[a+1] - xs[a], 1, bc);
		}
	if(!s || s->pen != 8)
		for(int i = 0; i < n; i++){
			int j = (i + 1) % n;
			wb_seg(dc, pts[2*i], pts[2*i+1], pts[2*j], pts[2*j+1], pc);
		}
	return 1;
}
static int STDCALL g_PolyPolygon(unsigned dc, const int* pts, const int* cnts, int np){
	int o = 0;
	for(int i = 0; i < np; i++){ g_Polygon(dc, pts + 2 * o, cnts[i]); o += cnts[i]; }
	return 1;
}
static int STDCALL g_Arc(unsigned dc, int l, int t, int r, int b,
                         int xs, int ys, int xe, int ye){
	return g_Ellipse(dc, l, t, r, b);
}
static int STDCALL g_Pie(unsigned dc, int l, int t, int r, int b,
                         int xs, int ys, int xe, int ye){
	return g_Ellipse(dc, l, t, r, b);
}
// print stubs — dialogs get cancelled, spool calls are inert successes
static int STDCALL g_StartDocA(unsigned dc, const void* d){ return 1; }
static int STDCALL g_EndDoc(unsigned dc){ return 1; }
static int STDCALL g_StartPage(unsigned dc){ return 1; }
static int STDCALL g_EndPage(unsigned dc){ return 1; }
static int STDCALL g_AbortDoc(unsigned dc){ return 1; }
static int STDCALL g_SetAbortProc(unsigned dc, void* p){ return 1; }
// ole32 / shell32 — drag&drop and folder browse fail gracefully so apps fall
// back to their non-ole code paths
static unsigned STDCALL o_OleInitialize(void* p){ return 0; }
static void STDCALL o_OleUninitialize(void){}
static unsigned STDCALL o_CoCreateInstance(const void* a, void* b, unsigned c,
	const void* d, void** e){ if(e) *e = 0; return 0x80040154u; }
static unsigned STDCALL o_RegisterDragDrop(unsigned h, void* o){ return 0x80070057u; }
static unsigned STDCALL o_DoDragDrop(void* a, void* b, unsigned m, void* e){
	return 0x80040100u;
}
static void STDCALL o_ReleaseStgMedium(void* m){}
static unsigned STDCALL sh_BrowseForFolderA(void* b){ return 0; }
static unsigned STDCALL sh_GetMalloc(void** p){ if(p) *p = 0; return 1; }
static int STDCALL sh_GetPathFromIDListA(const void* p, char* out){ return 0; }
// user32 additions
static int STDCALL u_GetCursorPos(void* pp){
	int* p = (int*)pp; p[0] = wb_lastmx; p[1] = wb_lastmy; return 1;
}
static int STDCALL u_GetKeyState(int vk){ return 0; }
static unsigned STDCALL u_GetClipboardOwner(void){ return 0; }
static int STDCALL u_MessageBeep(unsigned t){ return 1; }
static int STDCALL u__TrackMouseEvent(void* t){ return 1; }
static int STDCALL u_PostThreadMessageA(unsigned t, unsigned m, unsigned w, unsigned l){
	(void)t;
	wb_post(0, m, w, l);          // thread msgs carry hwnd=0 — FLTK awake()
	return 1;
}
static unsigned STDCALL u_SetActiveWindow(unsigned h){ wb_set_focus(h); return h; }
static int STDCALL u_SetForegroundWindow(unsigned h){ wb_set_focus(h); return 1; }
static int STDCALL u_BringWindowToTop(unsigned h){ wb_set_focus(h); return 1; }
static int STDCALL u_OpenIcon(unsigned h){ return u_ShowWindow(h, 9); }
static int STDCALL u_AdjustWindowRectEx(void* rcp, unsigned st, int menu, unsigned ex){
	int* r = (int*)rcp;
	r[0] -= 8; r[2] += 8; r[3] += 8;
	r[1] -= 8 + 19 + (menu ? 19 : 0);   // frame + caption + menubar
	return 1;
}
static int STDCALL u_MapWindowPoints(unsigned hf, unsigned ht, void* pp, unsigned n){
	int ox = 0, oy = 0;
	if(hf){ wb_win_t* w = wb_find(hf); if(w) wb_top(w, &ox, &oy); }
	if(ht){
		wb_win_t* w = wb_find(ht);
		if(w){ int tx = 0, ty = 0; wb_top(w, &tx, &ty); ox -= tx; oy -= ty; }
	}
	int* p = (int*)pp;
	for(unsigned i = 0; i < n; i++){ p[2*i] += ox; p[2*i+1] += oy; }
	return (int)(((unsigned)ox & 0xFFFF) | ((unsigned)oy << 16));
}
static unsigned STDCALL u_WindowFromPoint(int x, int y){
	for(int i = 0; i < WB_MAXWIN; i++){
		wb_win_t* w = &wb_win[i];
		if(!w->used || w->parent >= 0) continue;
		int mh = wb_mfind(w->menu) ? WB_MENUH : 0;
		if(x >= w->x && x < w->x + w->w && y >= w->y && y < w->y + w->h + mh)
			return wb_hwnd(wb_hittest(w, x - w->x, y - w->y));
	}
	return 0;
}
static int STDCALL u_SysParamsInfo(unsigned act, unsigned uip, void* pv, unsigned f){
	if(!pv) return 0;
	if(act == 0x30){                    // SPI_GETWORKAREA
		int* r = (int*)pv; r[0] = 0; r[1] = 0; r[2] = 1024; r[3] = 700;
		return 1;
	}
	memset(pv, 0, 16); return 1;        // metric structs: zeroed is survivable
}
static int STDCALL u_GetUpdateRgn(unsigned hwnd, unsigned rgn, int erase){
	wb_win_t* w = wb_find(hwnd); unsigned* r = (unsigned*)rgn;
	if(w && r && *r == 0xB005){ r[1] = 0; r[2] = 0; r[3] = w->w; r[4] = w->h; }
	return w ? 2 : 1;                         // SIMPLEREGION / NULLREGION
}
static int STDCALL u_ValidateRgn(unsigned hwnd, unsigned rgn){
	wb_win_t* w = wb_find(hwnd);
	if(w) w->need_paint = 0;
	return 1;
}
// kernel32 additions
static int STDCALL k_lstrcmpA(const char* a, const char* b){
	int r = strcmp(a, b); return r < 0 ? -1 : r > 0 ? 1 : 0;
}
static int STDCALL k_lstrcmpiA(const char* a, const char* b){
	int r = strcasecmp(a, b); return r < 0 ? -1 : r > 0 ? 1 : 0;
}
static int STDCALL k_GetLocaleInfoA(unsigned loc, unsigned type, char* buf, int n){
	const char* s = (type & 0xFFFF) == 0x1001 ? "enu" :
	                (type & 0xFFFF) == 0x1002 ? "USA" : "en-US";
	int l = (int)strlen(s) + 1;
	if(!buf || !n) return l;
	int c = l < n ? l : n;
	memcpy(buf, s, c); buf[c - 1] = 0;
	return c;
}
// msvcrt additions
static int CDECL m__chsize(int fd, long sz){ return ftruncate(fd, sz); }
static int CDECL m__execvp(const char* p, char* const* a){ return execvp(p, a); }
static char* CDECL m_ctime(const void* tpp){
	const time_t* tp = (const time_t*)tpp;
	struct tm* t = localtime(tp);
	static char buf[32];
	static const char* dn[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
	static const char* mn[] = {"Jan","Feb","Mar","Apr","May","Jun",
	                           "Jul","Aug","Sep","Oct","Nov","Dec"};
	snprintf(buf, sizeof buf, "%s %s %02d %02d:%02d:%02d %04d\n",
	         dn[t->tm_wday & 7], mn[t->tm_mon < 12 ? t->tm_mon : 0],
	         t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec, t->tm_year + 1900);
	return buf;
}
static void CDECL m_rewind(void* f){ fseek((FILE*)f, 0, SEEK_SET); }
static unsigned CDECL m_mbstowcs(void* w, const char* s, unsigned n){
	unsigned short* d = (unsigned short*)w;
	if(!n) return 0;
	unsigned i = 0;
	for(; i + 1 < n && s[i]; i++) d[i] = (unsigned char)s[i];
	d[i] = 0;
	return i;
}
static unsigned CDECL m_wcstombs(char* d, const void* w, unsigned n){
	const unsigned short* s = (const unsigned short*)w;
	if(!n) return 0;
	unsigned i = 0;
	for(; i + 1 < n && s[i]; i++) d[i] = s[i] < 256 ? (char)s[i] : '?';
	d[i] = 0;
	return i;
}
static int CDECL m__setjmp(void* env){ return setjmp(env); }
struct wb_mst {                  // msvcrt struct _stat (32-bit time)
	unsigned dev; unsigned short ino; unsigned short mode;
	short nlink, uid, gid; unsigned rdev; long size;
	long atime, mtime, ctime;
};
static void wb_mst_fill(struct wb_mst* o, const struct stat* s){
	o->dev = 1; o->ino = 0; o->nlink = 1; o->uid = 0; o->gid = 0; o->rdev = 1;
	o->size = (long)s->st_size;
	o->atime = (long)s->st_mtime; o->mtime = (long)s->st_mtime;
	o->ctime = (long)s->st_ctime;
	o->mode = (s->st_mode & S_IFDIR ? 0x4000 : 0x8000) | 0x1FF;
}
static int CDECL m__stat(const char* p, void* out){
	struct stat s;
	if(stat(p, &s)) return -1;
	wb_mst_fill((struct wb_mst*)out, &s); return 0;
}
static int CDECL m__fstat(int fd, void* out){
	struct stat s;
	if(fstat(fd, &s)) return -1;
	wb_mst_fill((struct wb_mst*)out, &s); return 0;
}
static void wb_mst64_fill(void* outp, const struct stat* s){
	// msvcrt _stati64: u32 fields then aligned i64 size/times
	unsigned char* o = (unsigned char*)outp;
	memset(o, 0, 56);
	*(unsigned*)(o) = 1;                     // st_dev
	*(unsigned short*)(o + 8) = 1;           // st_nlink
	*(unsigned*)(o + 16) = 1;                // st_rdev
	*(unsigned short*)(o + 6) =
		(unsigned short)((s->st_mode & S_IFDIR ? 0x4000 : 0x8000) | 0x1FF);
	*(long long*)(o + 24) = (long long)s->st_size;
	*(long long*)(o + 32) = (long long)s->st_mtime;
	*(long long*)(o + 40) = (long long)s->st_mtime;
	*(long long*)(o + 48) = (long long)s->st_ctime;
}
static int CDECL m__stati64(const char* p, void* out){
	struct stat s;
	if(stat(p, &s)) return -1;
	wb_mst64_fill(out, &s); return 0;
}
static int CDECL m__fstati64(int fd, void* out){
	struct stat s;
	if(fstat(fd, &s)) return -1;
	wb_mst64_fill(out, &s); return 0;
}
// _findfirst/_findnext over opendir with * ? wildcards
typedef struct { DIR* d; char dir[192]; char pat[64]; } wb_ff_t;
static wb_ff_t wb_ffs[4];
static int wb_ffmatch(const char* pat, const char* s){
	if(*pat == '*'){
		if(!pat[1]) return 1;
		for(; ; s++){ if(wb_ffmatch(pat + 1, s)) return 1; if(!*s) return 0; }
	}
	if(!*pat) return !*s;
	if(*pat == '?' && *s) return wb_ffmatch(pat + 1, s + 1);
	if(tolower((unsigned char)*pat) == tolower((unsigned char)*s))
		return wb_ffmatch(pat + 1, s + 1);
	return 0;
}
static void wb_ff_fill(wb_ff_t* f, void* out, const char* name){
	// _finddata_t: attrib,time_create,time_access,time_write,size,name[260]
	unsigned* o = (unsigned*)out;
	o[0] = 0x20; o[1] = o[2] = o[3] = 0; o[4] = 0;
	char p[256];
	snprintf(p, sizeof p, "%s/%s", f->dir, name);
	struct stat st;
	if(stat(p, &st) == 0){
		o[4] = st.st_size;
		if(st.st_mode & S_IFDIR) o[0] = 0x10;
	}
	char* nm = (char*)(o + 5);
	strncpy(nm, name, 259); nm[259] = 0;
}
static long CDECL m__findfirst(const char* spec, void* out);
static int CDECL m__findnext(long h, void* out){
	wb_ff_t* f = (wb_ff_t*)(h - 1);
	if(f < wb_ffs || f >= wb_ffs + 4 || !f->d) return -1;
	struct dirent* de;
	while((de = readdir(f->d))){
		if(!wb_ffmatch(f->pat, de->d_name)) continue;
		wb_ff_fill(f, out, de->d_name);
		return 0;
	}
	return -1;
}
static long CDECL m__findfirst(const char* spec, void* out){
	for(int i = 0; i < 4; i++) if(!wb_ffs[i].d){
		const char* sl = 0;
		for(const char* p = spec; *p; p++)
			if(*p == '/' || *p == '\\') sl = p;
		if(sl){
			unsigned n2 = (unsigned)(sl - spec);
			if(n2 > 190) n2 = 190;
			memcpy(wb_ffs[i].dir, spec, n2); wb_ffs[i].dir[n2] = 0;
			strncpy(wb_ffs[i].pat, sl + 1, 63);
		} else {
			strcpy(wb_ffs[i].dir, ".");
			strncpy(wb_ffs[i].pat, spec, 63);
		}
		wb_ffs[i].pat[63] = 0;
		DIR* d = opendir(wb_ffs[i].dir);
		if(!d) return -1;
		wb_ffs[i].d = d;
		if(m__findnext((long)(wb_ffs + i) + 1, out) == 0)
			return (long)(wb_ffs + i) + 1;
		closedir(d); wb_ffs[i].d = 0;
		return -1;
	}
	return -1;
}
static int CDECL m__findclose(long h){
	wb_ff_t* f = (wb_ff_t*)(h - 1);
	if(f >= wb_ffs && f < wb_ffs + 4 && f->d){ closedir(f->d); f->d = 0; }
	return 0;
}
static int wb_sys_nerr_v = 36;
static int wb_lc_codepage_v = 1252;

// ------------------------------------------------------------- resources
// PE .rsrc: 3-level tree (Type → Name/ID → Language) → IMAGE_RESOURCE_DATA_
// ENTRY {DataRVA, Size}. Type/name IDs are low 31 bits; high bit = string.
static unsigned res_dir, res_size, img_pref_base;
// resource data entries store absolute VAs — convert to a pointer into our
// mapped image (works whether loaded at the preferred base or relocated)
static void* wb_resptr(unsigned va){
	if(va >= (unsigned)img_base && va < (unsigned)img_base + img_size)
		return (void*)va;                          // live VA in loaded image
	if(va < img_size)
		return img_base + va;                      // RVA (real PEs)
	return img_base + (va - img_pref_base);      // VA at preferred base
}
static const unsigned char* wb_res_find(unsigned type, unsigned name){
	if(!res_dir || res_dir >= img_size) return 0;
	const unsigned char* r = img_base + res_dir;
	const unsigned char* rend = img_base + img_size;   // mapped-image end
	if(res_size && r + res_size < rend) rend = r + res_size;
	if(r + 16 > rend) return 0;
	unsigned n1 = *(const unsigned short*)(r + 14)
	            + *(const unsigned short*)(r + 12);
	if(r + 16 + (unsigned long)n1 * 8 > rend)
		n1 = (rend - r - 16) / 8;
	for(unsigned i = 0; i < n1; i++){
		const unsigned char* e = r + 16 + i * 8;
		unsigned id = *(const unsigned*)e;
		if((id & 0x80000000u) || (id & 0xFFFF) != type) continue;
		unsigned o2 = *(const unsigned*)(e + 4) & 0x7FFFFFFF;
		const unsigned char* l2 = r + o2;
		if(l2 + 16 > rend) continue;
		unsigned n2 = *(const unsigned short*)(l2 + 14)
		            + *(const unsigned short*)(l2 + 12);
		if(l2 + 16 + (unsigned long)n2 * 8 > rend)
			n2 = (rend - l2 - 16) / 8;
		for(unsigned j = 0; j < n2; j++){
			const unsigned char* e2 = l2 + 16 + j * 8;
			unsigned nid = *(const unsigned*)e2;
			if(nid & 0x80000000u){
				// unicode name — match caller's ANSI string or int
				if(name < 0x10000) continue;
				const unsigned short* a =
					(const unsigned short*)(r + (nid & 0x7FFFFFFF) + 2);
				const unsigned short* ae =
					(const unsigned short*)rend;
				const char* b = (const char*)name;
				int k = 0;
				while(&a[k] < ae && a[k] && b[k] &&
				      ((a[k] | 0x20) == ((unsigned char)b[k] | 0x20))) k++;
				if(&a[k] >= ae || a[k] != (unsigned char)b[k]) continue;
			} else if((nid & 0xFFFF) != name) continue;
			unsigned o3 = *(const unsigned*)(e2 + 4) & 0x7FFFFFFF;
			const unsigned char* l3 = r + o3;
			if(l3 + 16 > rend) continue;
			unsigned n3 = *(const unsigned short*)(l3 + 14)
			            + *(const unsigned short*)(l3 + 12);
			if(!n3 || l3 + 24 > rend) return 0;
			const unsigned char* e3 = l3 + 16;
			const unsigned char* de =
				r + (*(const unsigned*)(e3 + 4) & 0x7FFFFFFF);
			if(de + 8 > rend) return 0;
			return de;
		}
	}
	return 0;
}
// returns {data_va, size}; 0 on miss
static int wb_res_get(unsigned type, unsigned name, unsigned* dva, unsigned* sz){
	const unsigned char* de = wb_res_find(type, name);
	if(!de) return 0;
	*dva = *(const unsigned*)de;
	*sz  = *(const unsigned*)(de + 4);
	return 1;
}
static void* STDCALL k_FindResourceA(unsigned h, unsigned name, unsigned type){
	unsigned dva, sz;
	if(!wb_res_get(type, name, &dva, &sz)) return 0;
	return wb_resptr(dva);
}
static unsigned STDCALL k_SizeofResource(unsigned h, unsigned r){ return 0; }
static void* STDCALL k_LoadResource(unsigned h, unsigned r){ return (void*)r; }
static void* STDCALL k_LockResource(unsigned r){ return (void*)r; }

// MENU resource (v0 template): {wVersion=0,wOffset} then items:
//   flags(WORD) [id(WORD) if !popup] text(WCHAR nul-term)
//   flags 0x10=popup 0x80=end. Popups build real child menus.
static const unsigned short* wb_menu_items_d(const unsigned short* p,
                                             const unsigned short* end,
                                             wb_menu_t* mm, int depth){
	if(depth > 8) return end;
	while(p < end){
		unsigned fl = p[0]; p++;
		unsigned id = 0;
		if(!(fl & 0x10)){ id = p[0]; p++; }
		// text — always consume the whole WCHAR string or an overlong
		// item desyncs the walk and the level's END flag never matches
		char txt[24]; unsigned ti = 0;
		while(p < end && p[0]){
			if(ti < 22) txt[ti++] = (char)p[0];
			p++;
		}
		if(p < end && !p[0]) p++;
		txt[ti] = 0;
		if(fl & 0x10){                              // popup → child menu
			unsigned sub = u_CreateMenu();
			wb_menu_t* sm = wb_mfind(sub);
			if(ti && mm->n < 16){
				mm->it[mm->n].id = 0;
				mm->it[mm->n].sub = sub;
				mm->it[mm->n].fl = 0;
				strncpy(mm->it[mm->n].str, txt, 23);
				mm->n++;
			}
			p = wb_menu_items_d(p, end, sm ? sm : mm, depth + 1);
		} else if(mm->n < 16){
			mm->it[mm->n].id = id;
			mm->it[mm->n].sub = 0;
			mm->it[mm->n].fl = ((fl & 3) ? 2 : 0) | ((fl & 8) ? 4 : 0);
			if(!id || !ti) mm->it[mm->n].fl |= 1;    // separator
			strncpy(mm->it[mm->n].str, txt, 23);
			mm->n++;
		}
		if(fl & 0x80) break;
	}
	return p;
}
static const unsigned short* wb_menu_items(const unsigned short* p,
                                           const unsigned short* end,
                                           wb_menu_t* mm){
	return wb_menu_items_d(p, end, mm, 0);
}
static unsigned STDCALL u_LoadMenuA(unsigned h, unsigned name){
	unsigned dva, sz;
	if(!wb_res_get(4 /*RT_MENU*/, name, &dva, &sz)) return 0;
	const unsigned char* p = (const unsigned char*)wb_resptr(dva);
	unsigned ver = *(const unsigned short*)p;
	if(ver) return 0;                             // v1 templates unsupported
	unsigned off = *(const unsigned short*)(p + 2);
	unsigned m = u_CreateMenu();
	wb_menu_t* mm = wb_mfind(m);
	if(mm && sz >= 4 && 4 + off <= sz)
		wb_menu_items((const unsigned short*)(p + 4 + off),
		              (const unsigned short*)(p + sz), mm);
	return m;
}
// accelerators: ACCEL {fVirt+pad(BYTE×2), key(WORD), cmd(WORD), pad(WORD)}
static unsigned STDCALL u_LoadAcceleratorsA(unsigned h, unsigned name){
	unsigned dva, sz;
	if(!wb_res_get(9 /*RT_ACCELERATOR*/, name, &dva, &sz)) return 0;
	unsigned char* a = malloc(sz + 8);
	if(!a) return 0;
	memcpy(a, wb_resptr(dva), sz);
	memset(a + sz, 0, 8);                         // full zero ACCEL terminator
	return (unsigned)a;
}
static int STDCALL u_TranslateAcceleratorA(unsigned hwnd, unsigned acc, unsigned* m){
	if(!acc || !m) return 0;
	if(m[1] != 0x102 && m[1] != 0x100) return 0;  // WM_CHAR/KEYDOWN
	unsigned wp = m[2], mods = m[3];
	const unsigned char* a = (const unsigned char*)acc;
	for(;;){
		unsigned fl = a[0]; unsigned short key = *(const unsigned short*)(a + 2);
		unsigned short cmd = *(const unsigned short*)(a + 4);
		if(!fl && !key && !cmd) break;
		int hit = 0;
		if(!(fl & 0x01)){                           // non-VIRTKEY: match by char
			hit = (key == wp);
		} else {
			// FVIRTKEY: wp carries vk for specials, char for printables
			if(key == wp) hit = 1;
			else if(key >= 'A' && key <= 'Z' && wp == key + 32) hit = 1;
			if(hit){
				unsigned need = ((fl & 0x08) ? 2 : 0) |   // FCONTROL
				                ((fl & 0x04) ? 1 : 0) |   // FSHIFT
				                ((fl & 0x10) ? 4 : 0);    // FALT
				hit = (need == (mods & 7));
			}
		}
		if(hit){
			wb_post(hwnd, 0x111 /*WM_COMMAND*/, cmd, 0);
			return 1;
		}
		a += 8;
	}
	return 0;
}
static int STDCALL u_TranslateAcceleratorW(unsigned hwnd, unsigned acc, unsigned* m){
	return u_TranslateAcceleratorA(hwnd, acc, m);
}
// string table: RT_STRING=6, block=(id>>4)+1, idx=id&15, {WORD len,WCHAR[]}
static int STDCALL u_LoadStringA(unsigned h, unsigned id, char* buf, unsigned n){
	unsigned dva, sz;
	if(!wb_res_get(6, (id >> 4) + 1, &dva, &sz)) return 0;
	const unsigned short* p = (const unsigned short*)wb_resptr(dva);
	const unsigned short* end = p + sz / 2;
	for(unsigned i = 0; i < (id & 15); i++){
		if(p >= end) return 0;
		p += 1 + p[0];
	}
	if(p >= end) return 0;
	unsigned len = p[0];
	if(p + 1 + len > end) len = end - p - 1;
	if(len >= n) len = n - 1;
	for(unsigned i = 0; i < len; i++) buf[i] = (char)p[1 + i];
	buf[len] = 0;
	return (int)len;
}
static unsigned STDCALL u_LoadImageA(unsigned h, unsigned name, unsigned type,
                                     int x, int y, unsigned f){ return 0xC003; }
// LoadMenuIndirect — caller-provided v0 template (bounded by alloc registry)
static unsigned STDCALL u_LoadMenuIndirectA(unsigned tmpl){
	unsigned n = wb_a_size((void*)tmpl);
	if(!n) n = 65536;
	const unsigned char* p = (const unsigned char*)tmpl;
	if(n < 4 || *(const unsigned short*)p) return 0;
	unsigned off = *(const unsigned short*)(p + 2);
	unsigned m = u_CreateMenu();
	wb_menu_t* mm = wb_mfind(m);
	if(mm && 4 + off <= n)
		wb_menu_items((const unsigned short*)(p + 4 + off),
		              (const unsigned short*)(p + n), mm);
	return m;
}

// ------------------------------------------------------------- comdlg32
// GetOpenFileName/GetSaveFileName — a real modal dialog pumped over the
// parent window's native input queue.
static const char* wb_xlat(const char* p, char* buf, unsigned bs){
	if(!p || !*p) return "/APPDATA";
	if(p[0] && p[1] == ':'){
		char drv = (char)toupper((unsigned char)p[0]);
		const char* q = p + 2;
		while(*q == '\\' || *q == '/') q++;
		if(drv == 'C' || drv == 'A'){ snprintf(buf, bs, "/APPDATA/%s", q); return buf; }
		if(drv == 'D'){ snprintf(buf, bs, "/APPS/%s", q); return buf; }
	}
	return p;
}
static int wb_filedlg(unsigned* ofn, int save){
	unsigned hwnd = ofn[1];               // hwndOwner
	char* out = (char*)ofn[7];            // lpstrFile
	unsigned nmax = ofn[8];               // nMaxFile
	const char* idir = (const char*)ofn[11];
	const char* ttl = (const char*)ofn[12];
	wb_win_t* w = wb_find(hwnd);
	if(!w || !out || !nmax) return 0;
	unsigned nh = w->handle;
	if(!nh) return 0;

	char xb[256];
	const char* dir = wb_xlat(idir, xb, sizeof(xb));
	// enumerate files
	char files[48][64]; unsigned nf = 0;
#ifndef WINBOX_HOST
	{
		DIR* dd = opendir(dir);
		if(dd){
			struct dirent* de;
			while((de = readdir(dd)) && nf < 48){
				if(de->d_type == 4) continue;   // dirs skipped
				strncpy(files[nf], de->d_name, 63);
				files[nf][63] = 0;
				nf++;
			}
			closedir(dd);
		}
	}
#endif
	unsigned sel = 0;
	char name[128]; unsigned nl = 0;
	// pre-fill edit line for save, or first entry for open
	if(save){ }
	else if(nf){ strncpy(name, files[0], 127); nl = strlen(name); }
	name[nl] = 0;

	int dw = 380, dh = 220;
	int dx = (w->w - dw) / 2, dy = (w->h - dh) / 2;
	int okx = dx + dw - 170, cnx = dx + dw - 80, by = dy + dh - 30;
	for(;;){
		// redraw
		wb_native_fill(nh, dx, dy, dw, dh, 0xE8E8E8);
		wb_native_fill(nh, dx, dy, dw, 1, 0);  wb_native_fill(nh, dx, dy+dh-1, dw, 1, 0);
		wb_native_fill(nh, dx, dy, 1, dh, 0);  wb_native_fill(nh, dx+dw-1, dy, 1, dh, 0);
		wb_native_text(nh, dx + 8, dy + 4, ttl ? ttl : (save ? "Save As" : "Open"), 0x000080);
		for(unsigned i = 0; i < nf && i < 9; i++){
			if(i == sel)
				wb_native_fill(nh, dx + 8, dy + 22 + i * 12, dw - 16, 11, 0x000080),
				wb_native_text(nh, dx + 10, dy + 24 + i * 12, files[i], 0xFFFFFF);
			else
				wb_native_text(nh, dx + 10, dy + 24 + i * 12, files[i], 0);
		}
		// filename edit line
		wb_native_fill(nh, dx + 8, dy + 22 + 9 * 12 + 4, dw - 16, 13, 0xFFFFFF);
		wb_native_text(nh, dx + 10, dy + 24 + 9 * 12 + 4, name, 0);
		// buttons
		wb_native_fill(nh, okx, by, 70, 18, 0xC0C0C0);
		wb_native_text(nh, okx + 20, by + 5, save ? "Save" : "Open", 0);
		wb_native_fill(nh, cnx, by, 70, 18, 0xC0C0C0);
		wb_native_text(nh, cnx + 14, by + 5, "Cancel", 0);
		// pump input
		unsigned ev[4];
		int r = (int)__syscall2(W32_SC_POLL, nh, (unsigned)ev);
		if(r <= 0){
#ifndef WINBOX_HOST
			__syscall1(W32_SC_SLEEP, 1);
#endif
			continue;
		}
		if(ev[0] == 1){                       // KEY
			unsigned c = ev[1];
			if(c == 27) return 0;             // ESC
			if(c == 13) break;                // Enter = OK
			if(c == 8){ if(nl) name[--nl] = 0; continue; }
			if(c >= 32 && c < 127 && nl < 127){ name[nl++] = (char)c; name[nl] = 0; }
		} else if(ev[0] == 2){                // MOUSE click
			int mx = (int)ev[1], my = (int)ev[2];
			if(my >= by && my < by + 18){
				if(mx >= okx && mx < okx + 70) break;         // OK
				if(mx >= cnx && mx < cnx + 70) return 0;      // Cancel
			}
			for(unsigned i = 0; i < nf && i < 9; i++)
				if(my >= dy + 22 + (int)i * 12 && my < dy + 33 + (int)i * 12 &&
				   mx >= dx + 8 && mx < dx + dw - 8){
					sel = i;
					strncpy(name, files[i], 127); nl = strlen(name);
				}
		}
	}
	if(!nl) return 0;
	snprintf(out, nmax, "C:\\%s", name);    // win32-style path back to caller
	return 1;
}
static int STDCALL c_GetOpenFileNameA(void* ofn){
	return wb_filedlg((unsigned*)ofn, 0);
}
static int STDCALL c_GetSaveFileNameA(void* ofn){
	return wb_filedlg((unsigned*)ofn, 1);
}
static unsigned STDCALL c_CommDlgExtendedError(void){ return 0; }
static int STDCALL c_ChooseColorA(void* cc){ return 0; }
static int STDCALL c_PrintDlgA(void* pd){ return 0; }
static int STDCALL c_ChooseFontA(void* cf){ return 0; }
static int STDCALL c_FindTextA(void* fr){ return 0; }

// builtin window classes — EDIT textbox, STATIC label, BUTTON pushbutton.
// Their wndproc runs here instead of in guest code.
// ---- EDIT display model ------------------------------------------------
// Display rows = logical lines split by \n, word-wrapped to the control
// width when ES_MULTILINE && !WS_HSCROLL. Selection is anchor..ecaret.

static int wb_e_wrapch(wb_win_t* w){
	if(!(w->style & 0x4 /*ES_MULTILINE*/) || (w->style & 0x100000 /*WS_HSCROLL*/))
		return 0;
	int cw = (w->w - 14) / 8;                  // - border - scrollbar
	return cw > 1 ? cw : 1;
}
static unsigned wb_e_sel_lo(wb_win_t* w){
	return w->esel_anchor < w->ecaret ? w->esel_anchor : w->ecaret;
}
static unsigned wb_e_sel_hi(wb_win_t* w){
	return w->esel_anchor > w->ecaret ? w->esel_anchor : w->ecaret;
}
// end-of-row offset (exclusive) starting at rs; returns next row start
static unsigned wb_e_rowend(wb_win_t* w, unsigned rs, unsigned* re){
	const char* t = w->etext;
	unsigned e = rs;
	int wc = wb_e_wrapch(w);
	if(!wc){
		while(e < w->elen && t[e] != '\n') e++;
	} else {
		int col = 0;
		unsigned sp = 0;
		while(e < w->elen && t[e] != '\n'){
			if(col >= wc){ e = sp ? sp : e; break; }
			if(t[e] == ' ') sp = e + 1;
			col++; e++;
		}
	}
	*re = e;
	return (e < w->elen && t[e] == '\n') ? e + 1 : e;
}
static void wb_e_rowcol(wb_win_t* w, unsigned pos, int* prow, int* pcol){
	int row = 0;
	unsigned rs = 0, re;
	for(;;){
		unsigned nrs = wb_e_rowend(w, rs, &re);
		if(pos <= re || re >= w->elen){
			*prow = row;
			*pcol = (pos >= rs) ? (int)(pos - rs) : 0;
			if(pos > re) *pcol = (int)(re - rs);
			return;
		}
		row++; rs = nrs;
	}
}
static unsigned wb_e_posat(wb_win_t* w, int trow, int tcol){
	int row = 0;
	unsigned rs = 0, re;
	for(;;){
		unsigned nrs = wb_e_rowend(w, rs, &re);
		if(row == trow){
			unsigned p = rs + (tcol < 0 ? 0 : (unsigned)tcol);
			if(p > re) p = re;
			if(p > w->elen) p = w->elen;
			return p;
		}
		if(re >= w->elen) return w->elen;
		row++; rs = nrs;
	}
}
static int wb_e_rows(wb_win_t* w){
	int n = 1;
	for(unsigned i = 0; i < w->elen; i++) if(w->etext[i] == '\n') n++;
	if(!wb_e_wrapch(w)) return n;
	// count wrapped rows
	n = 0;
	unsigned rs = 0, re;
	for(;;){ unsigned nrs = wb_e_rowend(w, rs, &re); n++;
	         if(re >= w->elen) break; rs = nrs; }
	return n;
}
static int wb_e_visrows(wb_win_t* w){ return (w->h - 6) / 10; }

static void wb_e_ensure(wb_win_t* w){
	int row, col, vis = wb_e_visrows(w);
	wb_e_rowcol(w, w->ecaret, &row, &col);
	if(row < w->escroll) w->escroll = row;
	if(vis > 0 && row >= w->escroll + vis) w->escroll = row - vis + 1;
	if(w->escroll < 0) w->escroll = 0;
	if(!wb_e_wrapch(w)){
		int cvis = (w->w - 6) / 8;
		if(col < w->ehscroll) w->ehscroll = col;
		if(col >= w->ehscroll + cvis) w->ehscroll = col - cvis + 1;
		if(w->ehscroll < 0) w->ehscroll = 0;
	} else w->ehscroll = 0;
}
static void wb_e_delete(wb_win_t* w, unsigned s, unsigned e){
	if(s >= e || e > w->elen) return;
	memmove(w->etext + s, w->etext + e, w->elen - e + 1);
	w->elen -= e - s;
	w->ecaret = w->esel_anchor = s;
	w->emodify = 1;
}
static int wb_e_delsel(wb_win_t* w){
	unsigned lo = wb_e_sel_lo(w), hi = wb_e_sel_hi(w);
	if(lo == hi) return 0;
	wb_e_delete(w, lo, hi);
	return 1;
}
static void wb_e_insert(wb_win_t* w, const char* s, unsigned n){
	if(!w->etext || !n) return;
	wb_e_delsel(w);
	unsigned room = w->ecap > w->elen + 1 ? w->ecap - w->elen - 1 : 0;
	if(w->elimit){
		unsigned lcap = w->elimit > w->elen ? w->elimit - w->elen : 0;
		if(room > lcap) room = lcap;
	}
	if(n > room) n = room;
	if(!n) return;
	memmove(w->etext + w->ecaret + n, w->etext + w->ecaret,
	        w->elen - w->ecaret + 1);
	memcpy(w->etext + w->ecaret, s, n);
	w->ecaret += n; w->esel_anchor = w->ecaret; w->elen += n;
	w->emodify = 1;
}
static void wb_e_copy(wb_win_t* w){
	unsigned lo = wb_e_sel_lo(w), hi = wb_e_sel_hi(w);
	wb_clip_len = hi - lo;
	if(wb_clip_len > 65535) wb_clip_len = 65535;
	if(wb_clip_len) memcpy(wb_clip, w->etext + lo, wb_clip_len);
}
// ---- undo: single-level toggle snapshot ----------------------------------
// Call wb_e_group BEFORE a mutation; same-type ops at the same caret merge.
static void wb_e_group(wb_win_t* w, int type){
	if(type == w->elast_type && type != 4 && w->ecaret == w->elast_end){
		return;                                   // continue same group
	}
	if(w->etext && w->elen < 65536){
		if(!w->eundo) w->eundo = malloc(65536);
		if(w->eundo){
			memcpy(w->eundo, w->etext, w->elen + 1);
			w->eundo_len = w->elen;
			w->eundo_caret = w->ecaret;
			w->eundo_anchor = w->esel_anchor;
			w->eundo_modify = w->emodify;
			w->eundo_valid = 1;
		}
	} else w->eundo_valid = 0;
	w->elast_type = type;
}
static char wb_etmp[65536];
static int wb_e_undo(wb_win_t* w){
	if(!w->eundo_valid || !w->eundo || !w->etext) return 0;
	if(w->eundo_len > w->ecap - 1) return 0;
	unsigned clen = w->elen, ccaret = w->ecaret, canchor = w->esel_anchor;
	int cmod = w->emodify;
	memcpy(wb_etmp, w->etext, clen + 1);
	memcpy(w->etext, w->eundo, w->eundo_len + 1);
	memcpy(w->eundo, wb_etmp, clen + 1);          // toggle → redo on re-undo
	w->elen = w->eundo_len;        w->eundo_len = clen;
	w->ecaret = w->eundo_caret;    w->eundo_caret = ccaret;
	w->esel_anchor = w->eundo_anchor; w->eundo_anchor = canchor;
	w->emodify = w->eundo_modify;  w->eundo_modify = cmod;
	w->elast_type = 0;
	return 1;
}

// WM_CTLCOLOR*: ask the parent for the control's brush. The child hwnd
// doubles as the DC (wb_dc_native resolves it); the parent may call
// SetTextColor/SetBkColor/SetBkMode on it — those land in wb_textcolor/
// wb_bkmode, read by the paint that follows.
static unsigned wb_ctlcolor(wb_win_t* w, unsigned msg){
	if(w->parent < 0) return 0xFFFFFF;
	wb_win_t* p = &wb_win[w->parent];
	wb_textcolor = 0; wb_bkmode = 2;           // fresh DC defaults
	unsigned hb = wb_call_wndproc(p, msg, wb_hwnd(w), wb_hwnd(w));
	if(hb && hb < 0x10000){                    // stock object id
		switch(hb){
		case 0: return 0xFFFFFF;               // WHITE_BRUSH
		case 1: return 0xC0C0C0;               // LTGRAY_BRUSH
		case 2: return 0x808080;               // GRAY_BRUSH
		case 3: return 0x404040;               // DKGRAY_BRUSH
		case 4: return 0x000000;               // BLACK_BRUSH
		default: return 0xFFFFFF;              // NULL_BRUSH → default
		}
	}
	unsigned* b = (unsigned*)hb;
	if(b && b[0] == 0xB001) return b[1];       // CreateSolidBrush obj
	return 0xFFFFFF;
}

static void wb_edit_paint(wb_win_t* w){
	int ox, oy;
	wb_win_t* top = wb_top(w, &ox, &oy);
	if(!top || !top->handle) return;
	unsigned h = top->handle;
	unsigned ebg = wb_ctlcolor(w, 0x133 /*WM_CTLCOLOREDIT*/);
	wb_native_fill(h, ox, oy, w->w, w->h, ebg);              // edit bg
	wb_native_fill(h, ox, oy, w->w, 1, 0x404040);            // border
	wb_native_fill(h, ox, oy + w->h - 1, w->w, 1, 0x404040);
	wb_native_fill(h, ox, oy, 1, w->h, 0x404040);
	wb_native_fill(h, ox + w->w - 1, oy, 1, w->h, 0x404040);
	if(!w->etext) return;
	int total = wb_e_rows(w), vis = wb_e_visrows(w);
	int sb = (total > vis) ? 8 : 0;                       // vscrollbar width
	if(w->escroll > total - vis && total > vis) w->escroll = total - vis;
	int cx = ox + 3, cy = oy + 3;
	int maxw = w->w - 6 - sb;
	unsigned sel_lo = wb_e_sel_lo(w), sel_hi = wb_e_sel_hi(w);
	// skip to first visible row
	unsigned rs = 0, re = 0;
	int row = 0;
	while(row < w->escroll && re < w->elen){
		rs = wb_e_rowend(w, rs, &re); row++;
	}
	char seg[600];
	while(rs < w->elen || (rs == 0 && !w->elen)){
		if(cy > oy + w->h - 13) break;
		unsigned nrs = wb_e_rowend(w, rs, &re);
		unsigned n = re - rs;
		if(n > sizeof(seg) - 1) n = sizeof(seg) - 1;
		// hscroll in non-wrap mode: trim leading chars
		unsigned voff = 0;
		if(w->ehscroll > 0 && (int)w->ehscroll < (int)n) voff = w->ehscroll;
		// draw unselected/selected segments
		unsigned a = rs + voff, b = re;
		unsigned s0 = sel_lo > a ? sel_lo : a, s1 = sel_hi < b ? sel_hi : b;
		if(s0 > a){
			unsigned m = s0 - a;
			if(m > sizeof(seg) - 1) m = sizeof(seg) - 1;
			memcpy(seg, w->etext + a, m); seg[m] = 0;
			if((int)(a + m - rs - voff) * 8 <= maxw)
				wb_native_text(h, cx, cy, seg, wb_textcolor);
		}
		if(s1 > s0){
			unsigned m = s1 - s0;
			if(m > sizeof(seg) - 1) m = sizeof(seg) - 1;
			int x = cx + (int)(s0 - rs - voff) * 8;
			wb_native_fill(h, x, cy, (int)m * 8, 10, 0x000080);
			memcpy(seg, w->etext + s0, m); seg[m] = 0;
			wb_native_text(h, x, cy, seg, 0xFFFFFF);
		}
		if(b > s1){
			unsigned m = b - s1;
			if(m > sizeof(seg) - 1) m = sizeof(seg) - 1;
			int x = cx + (int)(s1 - rs - voff) * 8;
			memcpy(seg, w->etext + s1, m); seg[m] = 0;
			if(x + (int)m * 8 <= cx + maxw)
				wb_native_text(h, x, cy, seg, wb_textcolor);
		}
		// caret
		if(wb_focus_hwnd == wb_hwnd(w) &&
		   w->ecaret >= rs && w->ecaret <= re && w->ecaret >= a){
			wb_native_fill(h, cx + (int)(w->ecaret - rs - voff) * 8,
			               cy, 2, 10, 0);
		}
		if(re >= w->elen) break;
		rs = nrs; cy += 10;
	}
	// vertical scrollbar: track + proportional thumb
	if(sb){
		int tx = ox + w->w - 9, ty = oy + 2, th = w->h - 4;
		wb_native_fill(h, tx, ty, 8, th, 0xC8C8C8);
		int thumb = th * vis / total;
		if(thumb < 10) thumb = 10;
		int span = (total > vis) ? total - vis : 1;
		int tyoff = ty + (th - thumb) * w->escroll / span;
		wb_native_fill(h, tx, tyoff, 8, thumb, 0x606060);
	}
}
// ---- LISTBOX / COMBOBOX / SCROLLBAR ----------------------------------------
static void wb_ctl_notify(wb_win_t* w, unsigned code){
	if(w->parent >= 0 && w->parent < WB_MAXWIN)
		wb_post(wb_hwnd(&wb_win[w->parent]), 0x111 /*WM_COMMAND*/,
		        (w->menu & 0xFFFF) | (code << 16), wb_hwnd(w));
}
static int wb_lb_rows(wb_win_t* w){ int r = (w->h - 2) / 10; return r > 0 ? r : 1; }

static void wb_lb_paint(wb_win_t* w){
	wb_lbox_t* lb = (wb_lbox_t*)w->ctl;
	int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
	if(!t || !t->handle || !lb) return;
	wb_native_fill(t->handle, ox, oy, w->w, w->h, 0xFFFFFF);
	wb_native_fill(t->handle, ox, oy, w->w, 1, 0);
	wb_native_fill(t->handle, ox, oy + w->h - 1, w->w, 1, 0);
	wb_native_fill(t->handle, ox, oy, 1, w->h, 0);
	wb_native_fill(t->handle, ox + w->w - 1, oy, 1, w->h, 0);
	int rows = wb_lb_rows(w);
	for(int i = 0; i < rows && (unsigned)(lb->top + i) < lb->n; i++){
		int idx = lb->top + i, iy = oy + 1 + i * 10;
		if(idx == lb->sel)
			wb_native_fill(t->handle, ox + 1, iy, w->w - 2, 10, 0x3465A4);
		wb_native_text(t->handle, ox + 3, iy + 1, lb->it[idx],
		               idx == lb->sel ? 0xFFFFFF : 0);
	}
	// thin scroll gutter when items overflow
	if(lb->n > (unsigned)rows){
		int gh = w->h - 2, th = gh * rows / (int)lb->n;
		if(th < 6) th = 6;
		int ty = oy + 1 + (gh - th) * lb->top / (int)(lb->n - rows);
		wb_native_fill(t->handle, ox + w->w - 4, oy + 1, 3, gh, 0xE0E0E0);
		wb_native_fill(t->handle, ox + w->w - 4, ty, 3, th, 0x909090);
	}
}
static void wb_cb_paint(wb_win_t* w){
	wb_lbox_t* lb = (wb_lbox_t*)w->ctl;
	int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
	if(!t || !t->handle || !lb) return;
	int eh = 20;                              // edit row height
	if(w->h < 24 || !(w->style & 0x3)) eh = w->h;  // CBS_SIMPLE shows all
	wb_native_fill(t->handle, ox, oy, w->w, eh, 0xFFFFFF);
	wb_native_fill(t->handle, ox, oy, w->w, 1, 0);
	wb_native_fill(t->handle, ox, oy + eh - 1, w->w, 1, 0);
	wb_native_fill(t->handle, ox, oy, 1, eh, 0);
	wb_native_fill(t->handle, ox + w->w - 1, oy, 1, eh, 0);
	// dropdown button
	int bx = ox + w->w - 16;
	wb_native_fill(t->handle, bx, oy + 1, 15, eh - 2, 0xE0E0E0);
	wb_native_text(t->handle, bx + 4, oy + eh / 2 - 4, "v", 0);
	// current text
	const char* cur = (lb->sel >= 0 && (unsigned)lb->sel < lb->n)
		? lb->it[lb->sel] : (w->etext ? w->etext : "");
	wb_native_text(t->handle, ox + 3, oy + eh / 2 - 4, cur, 0);
	// dropped list or CBS_SIMPLE body
	int ly = oy + eh, lh = w->h - eh;
	if(lb->dropped || (w->style & 3) == 1 /*CBS_SIMPLE*/){
		if(lh < 12) lh = 12 * (lb->n < 6 ? lb->n : 6);
		wb_native_fill(t->handle, ox, ly, w->w, lh, 0xFFFFFF);
		wb_native_fill(t->handle, ox, ly, w->w, 1, 0);
		wb_native_fill(t->handle, ox, ly + lh - 1, w->w, 1, 0);
		wb_native_fill(t->handle, ox, ly, 1, lh, 0);
		wb_native_fill(t->handle, ox + w->w - 1, ly, 1, lh, 0);
		int rows = lh / 10;
		for(int i = 0; i < rows && (unsigned)(lb->top + i) < lb->n; i++){
			int idx = lb->top + i, iy = ly + i * 10;
			if(idx == lb->sel)
				wb_native_fill(t->handle, ox + 1, iy, w->w - 2, 10, 0x3465A4);
			wb_native_text(t->handle, ox + 3, iy + 1, lb->it[idx],
			               idx == lb->sel ? 0xFFFFFF : 0);
		}
	}
}
static int wb_lbox_proc(wb_win_t* w, unsigned msg, unsigned wp, unsigned lp){
	wb_lbox_t* lb;
	int combo = (w->cls == 5);
	switch(msg){
	case 0x01:                                   // WM_CREATE
		w->ctl = calloc(1, sizeof(wb_lbox_t));
		if(combo) w->etext = calloc(1, 256);
		lb = (wb_lbox_t*)w->ctl;
		if(lb){ lb->sel = -1; }
		return 0;
	case 0x02:                                   // WM_DESTROY
		if(w->ctl){ free(w->ctl); w->ctl = 0; }
		if(combo && w->etext){ free(w->etext); w->etext = 0; }
		return 0;
	case 0x0F:                                   // WM_PAINT
		if(combo) wb_cb_paint(w); else wb_lb_paint(w);
		return 0;
	}
	lb = (wb_lbox_t*)w->ctl;
	if(!lb) return 0;
	// normalize LB_* (0x180+) and CB_* (0x140+) to shared op ids
	int op = -1;
	static const unsigned short lb_m[15] =
		{0x180,0x181,0x182,0x184,0x185,0x186,0x187,0x188,
		 0x189,0x18A,0x18B,0x18E,0x18F,0x197,0x199};
	static const unsigned short cb_m[15] =
		{0x143,0x14A,0x144,0x14B,0,    0x14E,0,    0x147,
		 0x148,0x149,0x146,0x15B,0x14C,0x15C,0x150};
	const unsigned short* tb = combo ? cb_m : lb_m;
	for(int i = 0; i < 15; i++)
		if(tb[i] && msg == tb[i]){ op = i; break; }
	if(msg == (combo ? 0x151u : 0x19Au)) op = 15;      // SETITEMDATA
	if(op == 0 || op == 1){                            // ADDSTRING/INSERTSTRING
		if(lb->n >= WB_LBI_MAX) return -1;
		int pos = (op == 0 || (int)wp < 0 || wp > (int)lb->n)
			? (int)lb->n : (int)wp;
		memmove(&lb->it[pos + 1], &lb->it[pos],
		        (lb->n - pos) * sizeof(lb->it[0]));
		memmove(&lb->ud[pos + 1], &lb->ud[pos],
		        (lb->n - pos) * sizeof(unsigned));
		strncpy(lb->it[pos], (const char*)lp, 47);
		lb->it[pos][47] = 0; lb->ud[pos] = 0; lb->n++;
		w->need_paint = 1;
		return pos;
	}
	if(op == 2){                                       // DELETESTRING
		if(wp >= lb->n) return -1;
		memmove(&lb->it[wp], &lb->it[wp + 1],
		        (lb->n - wp - 1) * sizeof(lb->it[0]));
		memmove(&lb->ud[wp], &lb->ud[wp + 1],
		        (lb->n - wp - 1) * sizeof(unsigned));
		lb->n--;
		if(lb->sel == (int)wp) lb->sel = -1;
		else if(lb->sel > (int)wp) lb->sel--;
		w->need_paint = 1;
		return (int)lb->n;
	}
	if(op == 3){                                       // RESETCONTENT
		lb->n = 0; lb->sel = -1; lb->top = 0;
		w->need_paint = 1;
		return 0;
	}
	if(op == 4){                                       // LB_SETSEL
		if((int)wp >= 0 && wp < lb->n) lb->sel = (int)wp;
		w->need_paint = 1;
		return 0;
	}
	if(op == 5){                                       // SETCURSEL
		lb->sel = (wp == 0xFFFFFFFF) ? -1
		          : (wp < lb->n ? (int)wp : -1);
		if(lb->sel >= 0){
			if(lb->sel < lb->top) lb->top = lb->sel;
			if(lb->sel >= lb->top + wb_lb_rows(w))
				lb->top = lb->sel - wb_lb_rows(w) + 1;
		}
		w->need_paint = 1;
		return lb->sel;
	}
	if(op == 6) return (int)wp == lb->sel;             // LB_GETSEL
	if(op == 7) return lb->sel;                        // GETCURSEL
	if(op == 8){                                       // GETTEXT/GETLBTEXT
		if(wp >= lb->n) return -1;
		unsigned cap = wb_a_size((void*)lp);        // 0 = unknown size
		if(cap && strlen(lb->it[wp]) + 1 > cap){
			memcpy((char*)lp, lb->it[wp], cap - 1);
			((char*)lp)[cap - 1] = 0;
		} else strcpy((char*)lp, lb->it[wp]);
		return (int)strlen(lb->it[wp]);
	}
	if(op == 9)                                        // GETTEXTLEN
		return wp < lb->n ? (int)strlen(lb->it[wp]) : -1;
	if(op == 10) return (int)lb->n;                    // GETCOUNT
	if(op == 11) return lb->top;                       // GETTOPINDEX
	if(op == 12){                                      // FINDSTRING
		const char* s = (const char*)lp; int st = (int)wp + 1;
		if(st < 0) st = 0;
		for(unsigned i = st; i < lb->n; i++)
			if(!strncmp(lb->it[i], s, strlen(s))) return (int)i;
		for(int i = 0; i < st && (unsigned)i < lb->n; i++)
			if(!strncmp(lb->it[i], s, strlen(s))) return i;
		return -1;
	}
	if(op == 13){                                      // SETTOPINDEX
		lb->top = (int)wp; if(lb->top < 0) lb->top = 0;
		int mt = (int)lb->n - wb_lb_rows(w);
		if(lb->top > mt) lb->top = mt > 0 ? mt : 0;
		w->need_paint = 1;
		return 0;
	}
	if(op == 14)                                       // GETITEMDATA
		return wp < lb->n ? (int)lb->ud[wp] : -1;
	if(op == 15)                                       // SETITEMDATA
		return wp < lb->n ? (lb->ud[wp] = lp, 0) : -1;
	// per-class remainder
	if(combo){
		if(msg == 0x14F){ lb->dropped = wp ? 1 : 0; w->need_paint = 1;
			wb_ctl_notify(w, wp ? 7 /*CBN_DROPDOWN*/ : 8 /*CBN_CLOSEUP*/);
			return 1; }
		if(msg == 0x157) return lb->dropped;           // CB_GETDROPPEDSTATE
		if(msg == 0x0C){                               // WM_SETTEXT → edit text
			strncpy(w->etext, (const char*)lp, 255);
			lb->sel = -1; w->need_paint = 1; return 1;
		}
		if(msg == 0x0D){                               // WM_GETTEXT (wp = cap)
			if(!wp || !lp) return 0;
			unsigned n = wp - 1;
			unsigned el = strlen(w->etext);
			if(el < n) n = el;
			memcpy((char*)lp, w->etext, n);
			((char*)lp)[n] = 0;
			return (int)n;
		}
		if(msg == 0x0E) return (int)strlen(w->etext);  // GETTEXTLENGTH
		if(msg == 0x102){                              // WM_CHAR → edit
			char c = (char)wp;
			if(c >= ' ' && strlen(w->etext) < 250){
				unsigned n = strlen(w->etext);
				w->etext[n] = c; w->etext[n + 1] = 0;
				lb->sel = -1; w->need_paint = 1;
				wb_ctl_notify(w, 4 /*CBN_EDITCHANGE*/);
			}
			return 0;
		}
		if(msg == 0x100){                              // WM_KEYDOWN
			if(wp == 40 && !lb->dropped){              // down → drop
				lb->dropped = 1; w->need_paint = 1;
				wb_ctl_notify(w, 7); return 0;
			}
			if(lb->dropped && (wp == 38 || wp == 40)){ // arrows pick
				lb->sel += (wp == 40) ? 1 : -1;
				if(lb->sel < 0) lb->sel = 0;
				if(lb->sel >= (int)lb->n) lb->sel = (int)lb->n - 1;
				w->need_paint = 1;
				return 0;
			}
			if(wp == 8 && strlen(w->etext)){           // backspace
				w->etext[strlen(w->etext) - 1] = 0;
				w->need_paint = 1;
				wb_ctl_notify(w, 4);
				return 0;
			}
			if(wp == 13 && lb->dropped){               // enter commits
				lb->dropped = 0;
				if(lb->sel >= 0) strcpy(w->etext, lb->it[lb->sel]);
				w->need_paint = 1;
				wb_ctl_notify(w, 8); wb_ctl_notify(w, 1);
				return 0;
			}
			if(wp == 27 && lb->dropped){ lb->dropped = 0; w->need_paint = 1;
				wb_ctl_notify(w, 8); return 0; }
			return 0;
		}
		if(msg == 0x201){                              // click
			int mx = (int)(lp & 0xFFFF), my = (int)(lp >> 16);
			int eh = (w->h < 24 || !(w->style & 3)) ? w->h : 20;
			if(!lb->dropped){
				if(mx >= w->w - 16 || (w->style & 3) == 2){
					lb->dropped = 1; w->need_paint = 1;
					wb_ctl_notify(w, 7);
				}
				return 0;
			}
			int ly = eh, lh = w->h - eh;
			if(lh < 12) lh = 12 * (lb->n < 6 ? lb->n : 6);
			if(my >= ly && my < ly + lh){
				int row = lb->top + (my - ly) / 10;
				if(row >= 0 && (unsigned)row < lb->n){
					lb->sel = row; lb->dropped = 0;
					strcpy(w->etext, lb->it[row]);
					w->need_paint = 1;
					wb_ctl_notify(w, 8); wb_ctl_notify(w, 1);
				}
				return 0;
			}
			lb->dropped = 0; w->need_paint = 1;
			wb_ctl_notify(w, 8);
			return 0;
		}
	} else {
		if(msg == 0x201){                              // LB click select
			int my = (int)(lp >> 16) - 1;
			int row = lb->top + my / 10;
			if(row >= 0 && (unsigned)row < lb->n && row != lb->sel){
				lb->sel = row; w->need_paint = 1;
				wb_ctl_notify(w, 1 /*LBN_SELCHANGE*/);
			}
			return 0;
		}
		if(msg == 0x203){                              // dblclick
			wb_ctl_notify(w, 2 /*LBN_DBLCLK*/);
			return 0;
		}
		if(msg == 0x100){                              // arrows
			if(wp == 38 || wp == 40){
				lb->sel += (wp == 40) ? 1 : -1;
				if(lb->sel < 0) lb->sel = 0;
				if(lb->sel >= (int)lb->n) lb->sel = (int)lb->n - 1;
				if(lb->sel < lb->top) lb->top = lb->sel;
				if(lb->sel >= lb->top + wb_lb_rows(w))
					lb->top = lb->sel - wb_lb_rows(w) + 1;
				w->need_paint = 1;
				wb_ctl_notify(w, 1);
				return 0;
			}
			return 0;
		}
		if(msg == 0x185)                               // LB_SETSEL (single)
			{ if((int)wp >= 0) lb->sel = (int)wp; w->need_paint = 1; return 0; }
		if(msg == 0x187)                               // LB_GETSEL
			return (int)wp == lb->sel;
	}
	return 0;
}
static void wb_sb_paint(wb_win_t* w){
	wb_sb_t* sb = (wb_sb_t*)w->ctl;
	int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
	if(!t || !t->handle || !sb) return;
	int horiz = (w->w >= w->h);
	int len = horiz ? w->w : w->h, th = horiz ? w->h : w->w;
	wb_native_fill(t->handle, ox, oy, w->w, w->h, 0xE8E8E8);
	// arrows
	if(horiz){
		wb_native_fill(t->handle, ox, oy, th, th, 0xC8C8C8);
		wb_native_fill(t->handle, ox + len - th, oy, th, th, 0xC8C8C8);
		wb_native_text(t->handle, ox + th/2 - 3, oy + th/2 - 4, "<", 0);
		wb_native_text(t->handle, ox + len - th/2 - 3, oy + th/2 - 4, ">", 0);
	} else {
		wb_native_fill(t->handle, ox, oy, th, th, 0xC8C8C8);
		wb_native_fill(t->handle, ox, oy + len - th, th, th, 0xC8C8C8);
		wb_native_text(t->handle, ox + th/2 - 3, oy + th/2 - 4, "^", 0);
		wb_native_text(t->handle, ox + th/2 - 3, oy + len - th/2 - 4, "v", 0);
	}
	int rng = sb->mx - sb->mn;
	if(rng <= 0) return;
	int trk = len - 2 * th;
	int sz = sb->page > 0 ? trk * sb->page / (rng + sb->page) : 16;
	if(sz < 12) sz = 12; if(sz > trk) sz = trk;
	int tpos = th + (trk - sz) * (sb->pos - sb->mn) / rng;
	if(horiz) wb_native_fill(t->handle, ox + tpos, oy, sz, th, 0xB0B0B0);
	else      wb_native_fill(t->handle, ox, oy + tpos, th, sz, 0xB0B0B0);
}
static int wb_sbar_proc(wb_win_t* w, unsigned msg, unsigned wp, unsigned lp){
	if(msg == 0x01){                                   // WM_CREATE
		w->ctl = calloc(1, sizeof(wb_sb_t));
		wb_sb_t* s = (wb_sb_t*)w->ctl;
		if(s){ s->mn = 0; s->mx = 100; s->pos = 0; s->page = 0; }
		return 0;
	}
	if(msg == 0x02){ if(w->ctl){ free(w->ctl); w->ctl = 0; } return 0; }
	if(msg == 0x0F){ wb_sb_paint(w); return 0; }
	wb_sb_t* sb = (wb_sb_t*)w->ctl;
	if(!sb) return 0;
	if(msg == 0xE0){ sb->pos = (int)wp; if(sb->pos < sb->mn) sb->pos = sb->mn;
		if(sb->pos > sb->mx) sb->pos = sb->mx;
		if(lp) w->need_paint = 1; return sb->pos; }    // SBM_SETPOS
	if(msg == 0xE1) return sb->pos;                    // SBM_GETPOS
	if(msg == 0xE2){ sb->mn = (int)wp; sb->mx = (int)lp; // SBM_SETRANGE
		if(sb->pos < sb->mn) sb->pos = sb->mn;
		if(sb->pos > sb->mx) sb->pos = sb->mx;
		w->need_paint = 1; return 0; }
	if(msg == 0xE3){                                   // SBM_GETRANGE
		if(wp) *(int*)wp = sb->mn;
		if(lp) *(int*)lp = sb->mx;
		return 0;
	}
	if(msg == 0xE9){                                   // SBM_SETSCROLLINFO
		const unsigned* p = (const unsigned*)lp;
		unsigned mask = p[1];
		if(mask & 1){ sb->mn = (int)p[2]; sb->mx = (int)p[3]; }
		if(mask & 2) sb->page = (int)p[4];
		if(mask & 4) sb->pos = (int)p[5];
		if(sb->pos < sb->mn) sb->pos = sb->mn;
		if(sb->pos > sb->mx) sb->pos = sb->mx;
		if(!wp || (mask & 0x8000)) w->need_paint = 1;
		return sb->pos;
	}
	if(msg == 0xEA){                                   // SBM_GETSCROLLINFO
		unsigned* p = (unsigned*)lp;
		unsigned mask = p[1];
		if(mask & 1){ p[2] = sb->mn; p[3] = sb->mx; }
		if(mask & 2) p[4] = sb->page;
		if(mask & 4) p[5] = sb->pos;
		p[6] = 0;
		return 1;
	}
	if(msg == 0x201){                                  // click: arrows/track
		int horiz = (w->w >= w->h);
		int th = horiz ? w->h : w->w;
		int c = horiz ? (int)(lp & 0xFFFF) : (int)(lp >> 16);
		int old = sb->pos;
		if(c < th) sb->pos--;
		else if(c >= (horiz ? w->w : w->h) - th) sb->pos++;
		else sb->pos += sb->page > 0 ? sb->page : 10;
		if(sb->pos < sb->mn) sb->pos = sb->mn;
		if(sb->pos > sb->mx) sb->pos = sb->mx;
		if(sb->pos != old){
			w->need_paint = 1;
			if(w->parent >= 0 && w->parent < WB_MAXWIN)
				wb_post(wb_hwnd(&wb_win[w->parent]),
				        horiz ? 0x114 : 0x115,        // HSCROLL/VSCROLL
				        (unsigned)sb->pos << 16 | 5,  // SB_THUMBPOSITION
				        wb_hwnd(w));
		}
		return 0;
	}
	return 0;
}
// ---- comctl32 status bar / toolbar / list view -----------------------------
typedef struct { int nparts, px[16], simple; char pt[8][96]; } wb_stat_t;
typedef struct { int n; int bw;
	struct { int bmp, id, st, sty; } bt[48]; } wb_tbar_t;

static void wb_stat_snap(wb_win_t* w){
	if(w->parent < 0 || w->parent >= WB_MAXWIN) return;
	wb_win_t* p = &wb_win[w->parent];
	if(w->cls == 6){                                   // status bar → bottom
		int h = w->h > 0 ? w->h : 20;
		if(!(w->style & 0x04 /*CCS_NORESIZE*/)){
			w->x = 0; w->w = p->w; w->y = p->h - h;
			if(w->y < 0) w->y = 0;
			if(w->h <= 0) w->h = h;
		}
	} else if(w->cls == 7){                            // toolbar → top
		int h = w->h > 0 ? w->h : 27;
		if(!(w->style & 0x04)){
			w->x = 0; w->y = 0; w->w = p->w;
			if(w->h <= 0) w->h = h;
		}
	}
}
static void wb_stat_paint(wb_win_t* w){
	wb_stat_t* st = (wb_stat_t*)w->ctl;
	int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
	if(!t || !t->handle || !st) return;
	wb_native_fill(t->handle, ox, oy, w->w, w->h, 0xE8E8E8);
	wb_native_fill(t->handle, ox, oy, w->w, 1, 0xA0A0A0);
	wb_native_fill(t->handle, ox, oy + 1, w->w, 1, 0xFFFFFF);
	if(st->simple || st->nparts == 0){
		wb_native_text(t->handle, ox + 4, oy + w->h / 2 - 4, st->pt[0], 0);
		return;
	}
	for(int i = 0; i < st->nparts && i < 8; i++){
		int x0 = i ? st->px[i - 1] : 0;
		int x1 = st->px[i] > 0 && st->px[i] < w->w ? st->px[i] : w->w;
		if(i){
			wb_native_fill(t->handle, ox + x0, oy + 2, 1, w->h - 4, 0xA0A0A0);
			wb_native_fill(t->handle, ox + x0 + 1, oy + 2, 1, w->h - 4, 0xFFFFFF);
		}
		wb_native_text(t->handle, ox + x0 + 4, oy + w->h / 2 - 4,
		               st->pt[i], 0);
		(void)x1;
	}
}
static int wb_stat_proc(wb_win_t* w, unsigned msg, unsigned wp, unsigned lp){
	if(msg == 0x01){                                   // WM_CREATE
		w->ctl = calloc(1, sizeof(wb_stat_t));
		wb_stat_t* s = (wb_stat_t*)w->ctl;
		if(s) s->nparts = 1;
		wb_stat_snap(w);
		return 0;
	}
	if(msg == 0x02){ if(w->ctl){ free(w->ctl); w->ctl = 0; } return 0; }
	if(msg == 0x05){ wb_stat_snap(w); w->need_paint = 1; return 0; }
	if(msg == 0x0F){ wb_stat_paint(w); return 0; }
	wb_stat_t* st = (wb_stat_t*)w->ctl;
	if(!st) return 0;
	switch(msg){
	case 0x401: case 0x40B: {                          // SB_SETTEXT A/W
		int part = (int)(wp & 0xFF);
		if(part < 0 || part >= 8) return 0;
		if(msg == 0x40B){
			char b[96];
			wb_w2a((const unsigned short*)lp, b, 96);
			strncpy(st->pt[part], b, 95);
		} else strncpy(st->pt[part], (const char*)lp, 95);
		st->pt[part][95] = 0;
		w->need_paint = 1;
		return 1;
	}
	case 0x402: {                                      // SB_GETTEXTA
		int part = (int)(wp & 0xFF);
		if(part < 0 || part >= 8) return 0;
		unsigned cap = wb_a_size((void*)lp);
		if(cap && strlen(st->pt[part]) + 1 > cap){
			memcpy((char*)lp, st->pt[part], cap - 1);
			((char*)lp)[cap - 1] = 0;
		} else strcpy((char*)lp, st->pt[part]);
		return (int)strlen(st->pt[part]);
	}
	case 0x403:                                        // SB_GETTEXTLENGTHA
		return ((wp & 0xFF) < 8) ? (int)strlen(st->pt[wp & 0xFF]) : 0;
	case 0x404: {                                      // SB_SETPARTS
		int n = (int)wp;
		if(n < 1) n = 1; if(n > 8) n = 8;
		st->nparts = n;
		const int* e = (const int*)lp;
		for(int i = 0; i < n && i < 16; i++)
			st->px[i] = e[i] < 0 ? w->w : e[i];
		st->simple = 0;
		w->need_paint = 1;
		return 1;
	}
	case 0x406: {                                      // SB_GETPARTS
		int n = (int)wp > st->nparts ? st->nparts : (int)wp;
		int* e = (int*)lp;
		for(int i = 0; i < n; i++) e[i] = st->px[i];
		return st->nparts;
	}
	case 0x409: st->simple = wp ? 1 : 0; w->need_paint = 1; return 0;
	case 0x408: return w->h;                           // SB_SETMINHEIGHT
	case 0x40A: {                                      // SB_GETRECT
		int part = (int)wp;
		unsigned* r = (unsigned*)lp;
		int x0 = part > 0 && part <= st->nparts ? st->px[part - 1] : 0;
		int x1 = part < st->nparts ? st->px[part] : w->w;
		if(x1 <= 0 || x1 > w->w) x1 = w->w;
		r[0] = x0; r[1] = 0; r[2] = x1; r[3] = w->h;
		return 1;
	}
	case 0x407: {                                      // SB_GETBORDERS
		int* b = (int*)lp;
		b[0] = 2; b[1] = 2; b[2] = 1;
		return 1;
	}
	}
	return 0;
}
static void wb_tbar_paint(wb_win_t* w){
	wb_tbar_t* tb = (wb_tbar_t*)w->ctl;
	int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
	if(!t || !t->handle || !tb) return;
	wb_native_fill(t->handle, ox, oy, w->w, w->h, 0xE8E8E8);
	wb_native_fill(t->handle, ox, oy + w->h - 1, w->w, 1, 0xA0A0A0);
	int bw = tb->bw > 0 ? tb->bw : 24;
	for(int i = 0; i < tb->n; i++){
		int bx = ox + 2 + i * bw;
		if(bx + bw > ox + w->w) break;
		if(tb->bt[i].sty & 1){                       // sep
			wb_native_fill(t->handle, bx + bw/2, oy + 4, 1, w->h - 8, 0xA0A0A0);
			continue;
		}
		unsigned bg = (tb->bt[i].st & 2) ? 0xC0C0C0 : 0xE8E8E8;
		if(!(tb->bt[i].st & 4)){                     // enabled
			wb_native_fill(t->handle, bx, oy + 2, bw - 1, w->h - 4, bg);
			wb_native_fill(t->handle, bx, oy + 2, bw - 1, 1, 0xFFFFFF);
			wb_native_fill(t->handle, bx, oy + 2, 1, w->h - 4, 0xFFFFFF);
			wb_native_fill(t->handle, bx, oy + w->h - 3, bw - 1, 1, 0x909090);
			wb_native_fill(t->handle, bx + bw - 2, oy + 2, 1, w->h - 4, 0x909090);
			char ic[2] = { (char)('A' + (tb->bt[i].bmp & 25)), 0 };
			wb_native_text(t->handle, bx + bw/2 - 3, oy + w->h/2 - 4,
			               ic, (tb->bt[i].st & 2) ? 0 : 0x404040);
		} else {
			wb_native_fill(t->handle, bx, oy + 2, bw - 1, w->h - 4, 0xE8E8E8);
		}
	}
}
static int wb_tbar_idx(wb_tbar_t* tb, unsigned id){
	for(int i = 0; i < tb->n; i++)
		if((unsigned)tb->bt[i].id == id) return i;
	return -1;
}
static int wb_tbar_proc(wb_win_t* w, unsigned msg, unsigned wp, unsigned lp){
	if(msg == 0x01){                                   // WM_CREATE
		w->ctl = calloc(1, sizeof(wb_tbar_t));
		wb_tbar_t* t = (wb_tbar_t*)w->ctl;
		if(t) t->bw = 24;
		wb_stat_snap(w);
		return 0;
	}
	if(msg == 0x02){ if(w->ctl){ free(w->ctl); w->ctl = 0; } return 0; }
	if(msg == 0x05){ wb_stat_snap(w); w->need_paint = 1; return 0; }
	if(msg == 0x0F){ wb_tbar_paint(w); return 0; }
	wb_tbar_t* tb = (wb_tbar_t*)w->ctl;
	if(!tb) return 0;
	switch(msg){
	case 0x414: case 0x444: {                          // TB_ADDBUTTONS A/W
		const unsigned char* p = (const unsigned char*)lp;
		for(unsigned i = 0; i < wp && tb->n < 48; i++, p += 20){
			tb->bt[tb->n].bmp = *(const int*)(p);
			tb->bt[tb->n].id  = *(const int*)(p + 4);
			tb->bt[tb->n].st  = p[8];
			tb->bt[tb->n].sty = p[9];
			tb->n++;
		}
		w->need_paint = 1;
		return 1;
	}
	case 0x415: case 0x445: {                          // TB_INSERTBUTTON
		const unsigned char* p = (const unsigned char*)lp;
		int at = (int)wp;
		if(at < 0) at = 0; if(at > tb->n) at = tb->n;
		if(tb->n >= 48) return 0;
		memmove(&tb->bt[at + 1], &tb->bt[at],
		        (tb->n - at) * sizeof(tb->bt[0]));
		tb->bt[at].bmp = *(const int*)p;
		tb->bt[at].id  = *(const int*)(p + 4);
		tb->bt[at].st  = p[8];
		tb->bt[at].sty = p[9];
		tb->n++; w->need_paint = 1;
		return 1;
	}
	case 0x416:                                        // TB_DELETEBUTTON
		if((int)wp < 0 || (int)wp >= tb->n) return 0;
		memmove(&tb->bt[wp], &tb->bt[wp + 1],
		        (tb->n - wp - 1) * sizeof(tb->bt[0]));
		tb->n--; w->need_paint = 1;
		return 1;
	case 0x417: {                                      // TB_GETBUTTON
		if((int)wp < 0 || (int)wp >= tb->n) return 0;
		unsigned char* p = (unsigned char*)lp;
		*(int*)p = tb->bt[wp].bmp;
		*(int*)(p + 4) = tb->bt[wp].id;
		p[8] = tb->bt[wp].st; p[9] = tb->bt[wp].sty;
		return 1;
	}
	case 0x418: return tb->n;                          // TB_BUTTONCOUNT
	case 0x419: return wb_tbar_idx(tb, wp);            // COMMANDTOINDEX
	case 0x41E: return 1;                              // BUTTONSTRUCTSIZE
	case 0x41F:                                        // SETBUTTONSIZE
		tb->bw = (int)(lp & 0xFFFF);
		if(tb->bw <= 0) tb->bw = 24;
		w->need_paint = 1;
		return 1;
	case 0x421: return 1;                              // TB_AUTOSIZE
	case 0x401: {                                      // TB_ENABLEBUTTON
		int i = wb_tbar_idx(tb, wp);
		if(i < 0) return 0;
		if(lp & 1) tb->bt[i].st &= ~4; else tb->bt[i].st |= 4;
		w->need_paint = 1;
		return 1;
	}
	case 0x402: {                                      // TB_CHECKBUTTON
		int i = wb_tbar_idx(tb, wp);
		if(i < 0) return 0;
		if(lp & 1) tb->bt[i].st |= 2; else tb->bt[i].st &= ~2;
		w->need_paint = 1;
		return 1;
	}
	case 0x409: {                                      // ISBUTTONENABLED
		int i = wb_tbar_idx(tb, wp);
		return i >= 0 ? !(tb->bt[i].st & 4) : 0;
	}
	case 0x40A: {                                      // ISBUTTONCHECKED
		int i = wb_tbar_idx(tb, wp);
		return i >= 0 ? !!(tb->bt[i].st & 2) : 0;
	}
	case 0x411: {                                      // TB_SETSTATE
		int i = wb_tbar_idx(tb, wp);
		if(i < 0) return 0;
		int old = tb->bt[i].st;
		tb->bt[i].st = (int)(lp & 0xFF);
		w->need_paint = 1;
		return old;
	}
	case 0x412: {                                      // TB_GETSTATE
		int i = wb_tbar_idx(tb, wp);
		return i >= 0 ? tb->bt[i].st : -1;
	}
	case 0x41C: case 0x44D:                            // ADDSTRING (ignored)
		return 0;
	case 0x201: {                                      // click → command
		int bw = tb->bw > 0 ? tb->bw : 24;
		int i = (int)(lp & 0xFFFF) / bw;
		if(i < 0 || i >= tb->n || (tb->bt[i].sty & 1)) return 0;
		if(tb->bt[i].st & 4) return 0;               // disabled
		if(tb->bt[i].sty & 2)                        // TBSTYLE_CHECK
			tb->bt[i].st ^= 2;
		w->need_paint = 1;
		wb_ctl_notify(w, tb->bt[i].id);              // id in wParam lo
		return 0;
	}
	}
	return 0;
}
// ListView — report-mode list with column headers (enough for file dialogs)
typedef struct { int n, sel;
	struct { char c0[48], c1[48]; unsigned ud; } it[96];
	char hd[8][32]; int nh; } wb_lview_t;
static void wb_lv_paint(wb_win_t* w){
	wb_lview_t* lv = (wb_lview_t*)w->ctl;
	int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
	if(!t || !t->handle || !lv) return;
	int hh = lv->nh ? 14 : 0;
	wb_native_fill(t->handle, ox, oy, w->w, w->h, 0xFFFFFF);
	wb_native_fill(t->handle, ox, oy, w->w, 1, 0);
	wb_native_fill(t->handle, ox, oy + w->h - 1, w->w, 1, 0);
	wb_native_fill(t->handle, ox, oy, 1, w->h, 0);
	wb_native_fill(t->handle, ox + w->w - 1, oy, 1, w->h, 0);
	if(hh){
		wb_native_fill(t->handle, ox + 1, oy + 1, w->w - 2, hh, 0xE8E8E8);
		for(int i = 0; i < lv->nh && i < 8; i++)
			wb_native_text(t->handle, ox + 4 + i * (w->w / lv->nh),
			               oy + 3, lv->hd[i], 0);
	}
	int rows = (w->h - 2 - hh) / 10;
	for(int i = 0; i < rows && i < lv->n; i++){
		int iy = oy + 1 + hh + i * 10;
		if(i == lv->sel)
			wb_native_fill(t->handle, ox + 1, iy, w->w - 2, 10, 0x3465A4);
		wb_native_text(t->handle, ox + 3, iy + 1, lv->it[i].c0,
		               i == lv->sel ? 0xFFFFFF : 0);
	}
}
static int wb_lview_proc(wb_win_t* w, unsigned msg, unsigned wp, unsigned lp){
	if(msg == 0x01){
		w->ctl = calloc(1, sizeof(wb_lview_t));
		wb_lview_t* v = (wb_lview_t*)w->ctl;
		if(v) v->sel = -1;
		return 0;
	}
	if(msg == 0x02){ if(w->ctl){ free(w->ctl); w->ctl = 0; } return 0; }
	if(msg == 0x0F){ wb_lv_paint(w); return 0; }
	wb_lview_t* lv = (wb_lview_t*)w->ctl;
	if(!lv) return 0;
	// LVM_* = 0x1000+; report subset
	if(msg == 0x100B){                                 // LVM_INSERTCOLUMNA
		if(lv->nh < 8){                                // LVCOLUMNA: text at +16
			const unsigned* c = (const unsigned*)lp;
			strncpy(lv->hd[lv->nh < 8 ? lv->nh : 7],
			        (const char*)c[4], 31);
			lv->nh++;
		}
		w->need_paint = 1;
		return lv->nh - 1;
	}
	if(msg == 0x1007 || msg == 0x104B){                // LVM_INSERTITEM A/W
		if(lv->n >= 96) return -1;
		const unsigned* it = (const unsigned*)lp;      // LVITEM
		int i = lv->n;
		strncpy(lv->it[i].c0, (const char*)it[6], 47); // pszText at +24
		lv->it[i].ud = it[7];                          // lParam
		lv->n++;
		w->need_paint = 1;
		return i;
	}
	if(msg == 0x102C){                                 // LVM_SETITEMTEXTA(0x102E W)
		const unsigned* it = (const unsigned*)lp;
		int i = (int)it[0];
		if(i >= 0 && i < lv->n){
			const char* s = (const char*)it[6];
			char* d = it[1] ? lv->it[i].c1 : lv->it[i].c0;
			strncpy(d, s, 47); d[47] = 0;
			w->need_paint = 1;
		}
		return 1;
	}
	if(msg == 0x100C) return lv->n;                    // LVM_GETITEMCOUNT
	if(msg == 0x1008){                                 // LVM_DELETEITEM
		if((int)wp < 0 || (int)wp >= lv->n) return 0;
		memmove(&lv->it[wp], &lv->it[wp + 1],
		        (lv->n - wp - 1) * sizeof(lv->it[0]));
		lv->n--;
		if(lv->sel == (int)wp) lv->sel = -1;
		w->need_paint = 1;
		return 1;
	}
	if(msg == 0x1009){ lv->n = 0; lv->sel = -1;        // DELETEALL
		w->need_paint = 1; return 1; }
	if(msg == 0x1005){                                 // LVM_GETITEM
		unsigned* it = (unsigned*)lp;
		int i = (int)it[0];
		if(i < 0 || i >= lv->n) return 0;
		if(it[6]) strncpy((char*)it[6], lv->it[i].c0,
		                 it[8] ? it[8] : 47);
		it[7] = lv->it[i].ud;
		it[4] = 0;                                     // state
		return 1;
	}
	if(msg == 0x1027){                                 // LVM_GETNEXTITEM(-1 sel)
		if(wp == 0xFFFFFFFF && (lp & 2 /*LVNI_SELECTED*/))
			return lv->sel;
		return -1;
	}
	if(msg == 0x102B){                                 // LVM_SETITEMSTATE
		const unsigned* it = (const unsigned*)lp;
		if(it[1] & 3) lv->sel = (int)it[0];
		w->need_paint = 1;
		return 1;
	}
	if(msg == 0x201){                                  // click select
		int hh = lv->nh ? 14 : 0;
		int row = ((int)(lp >> 16) - 1 - hh) / 10;
		if(row >= 0 && row < lv->n){
			lv->sel = row; w->need_paint = 1;
			if(w->parent >= 0 && w->parent < WB_MAXWIN)
				wb_post(wb_hwnd(&wb_win[w->parent]),
				        0x4E /*WM_NOTIFY*/, w->menu,
				        wb_hwnd(w));
		}
		return 0;
	}
	if(msg == 0x203){                                  // dblclk → activate
		if(w->parent >= 0 && w->parent < WB_MAXWIN)
			wb_post(wb_hwnd(&wb_win[w->parent]), 0x4E,
			        w->menu, wb_hwnd(w));
		return 0;
	}
	return 0;
}
static int wb_builtin_proc(wb_win_t* w, unsigned msg, unsigned wp, unsigned lp){
	const char* cn = wb_cls[w->cls].name;
	if(msg == 0x0F) w->need_paint = 0;                       // WM_PAINT validates
	if(msg == 0x87){                                         // WM_GETDLGCODE
		if(cn[0] == 'E') return 0x80|0x01|0x08;            // WANTCHARS|ARROWS|HASSEL
		if(cn[0] == 'B') return 0x2000|0x08;               // BUTTON|HASSETSEL
		return 0x100;                                      // STATIC
	}
	if(cn[0] == 'E'){                                        // EDIT
		switch(msg){
		case 0x01:                                           // WM_CREATE
			w->etext = calloc(1, 65536);
			w->ecap = 65536; w->eown = 1;
			w->elen = w->ecaret = w->esel_anchor = 0;
			w->escroll = w->ehscroll = w->emodify = 0;
			w->eundo = 0; w->eundo_valid = 0; w->elast_type = 0;
			return 0;
		case 0x02:
			if(w->etext && w->eown){ free(w->etext); w->etext = 0; }
			if(w->eundo){ free(w->eundo); w->eundo = 0; }
			return 0;
		case 0x0C:                                           // WM_SETTEXT
			if(!w->etext) return 0;
			wb_e_group(w, 4);
			strncpy(w->etext, (const char*)lp,
			        w->ecap ? w->ecap - 1 : 0);
			w->elen = strlen(w->etext);
			if(w->ecaret > w->elen) w->ecaret = w->elen;
			if(w->esel_anchor > w->elen) w->esel_anchor = w->elen;
			w->escroll = w->ehscroll = 0; w->emodify = 1;
			wb_e_ensure(w);
			w->need_paint = 1;
			return 1;
		case 0x0D: {                                         // WM_GETTEXT
			if(!wp || !lp) return 0;
			unsigned n = wp - 1;
			if(w->etext && w->elen < n) n = w->elen;
			memcpy((char*)lp, w->etext ? w->etext : "", n);
			((char*)lp)[n] = 0;
			return (int)n;
		}
		case 0x0E: return (int)w->elen;                      // WM_GETTEXTLENGTH
		case 0xB0: {                                         // EM_GETSEL
			if(wp) *(unsigned*)wp = wb_e_sel_lo(w);
			if(lp) *(unsigned*)lp = wb_e_sel_hi(w);
			return (int)(wb_e_sel_lo(w) | (wb_e_sel_hi(w) << 16));
		}
		case 0xB1: {                                         // EM_SETSEL
			if(wp == 0xFFFFFFFF){ w->ecaret = w->elen; w->esel_anchor = w->elen; }
			else {
				w->esel_anchor = wp > w->elen ? w->elen : wp;
				w->ecaret = lp > w->elen ? w->elen : lp;
			}
			wb_e_ensure(w); w->need_paint = 1;
			return 0;
		}
		case 0xC2:                                           // EM_REPLACESEL
			wb_e_group(w, 4);
			wb_e_insert(w, (const char*)lp, strlen((const char*)lp));
			wb_e_ensure(w); w->need_paint = 1;
			return 0;
		case 0xBA: return wb_e_rows(w);                      // EM_GETLINECOUNT
		case 0xBB: {                                         // EM_LINEINDEX
			int trow = (wp == 0xFFFFFFFF) ? -1 : (int)wp;
			if(trow < 0){ int r, c; wb_e_rowcol(w, w->ecaret, &r, &c); trow = r; }
			unsigned rs = 0, re; int row = 0;
			for(;;){
				if(row == trow) return (int)rs;
				unsigned nrs = wb_e_rowend(w, rs, &re);
				if(re >= w->elen) return -1;
				row++; rs = nrs;
			}
		}
		case 0xC9: {                                         // EM_LINEFROMCHAR
			unsigned pos = (wp == 0xFFFFFFFF) ? w->ecaret : wp;
			int r, c; wb_e_rowcol(w, pos > w->elen ? w->elen : pos, &r, &c);
			return r;
		}
		case 0xC1: {                                         // EM_LINELENGTH
			unsigned pos = wp > w->elen ? w->elen : wp;
			int r, c; wb_e_rowcol(w, pos, &r, &c);
			return (int)wb_e_posat(w, r, 0x10000) - (int)wb_e_posat(w, r, 0);
		}
		case 0xCE: return w->escroll;                        // EM_GETFIRSTVISIBLELINE
		case 0xB6: {                                         // EM_LINESCROLL
			int rows = wb_e_rows(w), vis = wb_e_visrows(w);
			w->escroll += (int)lp;
			if(w->escroll < 0) w->escroll = 0;
			if(w->escroll > rows - vis && rows > vis) w->escroll = rows - vis;
			if(!wb_e_wrapch(w)) w->ehscroll += (int)wp;
			if(w->ehscroll < 0) w->ehscroll = 0;
			w->need_paint = 1;
			return 1;
		}
		case 0xB5: {                                         // EM_SCROLL
			int vis = wb_e_visrows(w), d = 0;
			if(wp == 0) d = -1;                              // SB_LINEUP
			else if(wp == 1) d = 1;                          // SB_LINEDOWN
			else if(wp == 2) d = -vis;                       // SB_PAGEUP
			else if(wp == 3) d = vis;                        // SB_PAGEDOWN
			else return 0;
			w->escroll += d;
			if(w->escroll < 0) w->escroll = 0;
			int rows = wb_e_rows(w);
			if(w->escroll > rows - vis && rows > vis) w->escroll = rows - vis;
			// caret follows the scroll like real EDIT
			int r, c; wb_e_rowcol(w, w->ecaret, &r, &c);
			if(r < w->escroll || r >= w->escroll + vis){
				int nr = r < w->escroll ? w->escroll : w->escroll + vis - 1;
				w->ecaret = wb_e_posat(w, nr, c);
				if(!(wb_mods & 1)) w->esel_anchor = w->ecaret;
			}
			w->need_paint = 1;
			return 1;
		}
		case 0xB8: return w->emodify;                        // EM_GETMODIFY
		case 0xB9: w->emodify = wp ? 1 : 0; return 0;        // EM_SETMODIFY
		case 0xC6: return w->eundo_valid;                    // EM_CANUNDO
		case 0xC7: {                                         // EM_UNDO
			int r = wb_e_undo(w);
			if(r){ wb_e_ensure(w); w->need_paint = 1; }
			return r;
		}
		case 0xCD:                                           // EM_EMPTYUNDOBUFFER
			w->eundo_valid = 0; w->elast_type = 0;
			return 0;
		case 0xB2: {                                         // EM_GETRECT
			unsigned* u = (unsigned*)lp;
			u[0] = 3; u[1] = 3; u[2] = w->w - 3; u[3] = w->h - 3;
			return 0;
		}
		case 0xB7: wb_e_ensure(w); return 1;                 // EM_SCROLLCARET
		case 0xC4: {                                         // EM_GETLINE
			unsigned rs = wb_e_posat(w, (int)wp, 0), re;
			wb_e_rowend(w, rs, &re);
			unsigned n = re - rs, cap = *(unsigned short*)lp;
			if(n > cap) n = cap;
			memcpy((char*)lp, w->etext + rs, n);
			return (int)n;
		}
		case 0xC5:                                           // EM_LIMITTEXT
			w->elimit = wp ? wp : 0x7FFFFFF0;
			return 0;
		case 0xD5: return (int)(w->elimit ? w->elimit : 65536);// GETLIMITTEXT
		case 0xC8: w->efmt = (int)wp; return (int)wp;        // EM_FMTLINES
		case 0xCB:                                           // EM_SETTABSTOPS
			w->etab = lp ? *(const unsigned short*)lp / 4 : 8;
			if(!w->etab) w->etab = 8;
			return 1;
		case 0xCF: w->ereadonly = wp ? 1 : 0; return 1;      // EM_SETREADONLY
		case 0xD6: {                                         // EM_POSFROMCHAR
			int r, c;
			wb_e_rowcol(w, wp > w->elen ? w->elen : wp, &r, &c);
			int x = 3 + (c - w->ehscroll) * 8;
			int y = 3 + (r - w->escroll) * 10;
			return (x & 0xFFFF) | (y << 16);
		}
		case 0xD7: {                                         // EM_CHARFROMPOS
			int x = (short)(lp & 0xFFFF), y = (short)(lp >> 16);
			int tr = w->escroll + (y - 3) / 10;
			int tc = (x - 3) / 8 + w->ehscroll;
			return (int)wb_e_posat(w, tr, tc);
		}
		case 0xD3: case 0xD4: return 0;                      // SET/GETMARGINS
		case 0x30: w->efont = wp; if(lp) w->need_paint = 1; return 0; // SETFONT
		case 0x31: return (int)w->efont;                     // WM_GETFONT
		case 0xBD:                                           // EM_GETHANDLE
			return (int)w->etext;
		case 0xBC: {                                         // EM_SETHANDLE
			if(!wp) return 0;
			char* buf = (char*)wp;
			unsigned cap = wb_a_size(buf);
			unsigned l = 0;
			while(l < 65534 && buf[l]) l++;                  // text len (bounded)
			if(!cap) cap = l + 1;                            // untracked alloc:
			                                               // read-only beyond text
			if(w->etext && w->eown) free(w->etext);
			w->etext = buf; w->ecap = cap; w->eown = 0;
			w->elen = l; w->ecaret = w->esel_anchor = 0;
			w->escroll = w->ehscroll = w->emodify = 0;
			w->eundo_valid = 0; w->elast_type = 0;
			w->need_paint = 1;
			return 0;
		}
		case 0x300:                                          // WM_CUT
			wb_e_group(w, 4);
			wb_e_copy(w); wb_e_delsel(w);
			wb_e_ensure(w); w->need_paint = 1; return 0;
		case 0x301: wb_e_copy(w); return 0;                  // WM_COPY
		case 0x302:                                          // WM_PASTE
			wb_e_group(w, 4);
			wb_e_insert(w, wb_clip, wb_clip_len);
			wb_e_ensure(w); w->need_paint = 1; return 0;
		case 0x303:                                          // WM_CLEAR
			wb_e_group(w, 4);
			wb_e_delsel(w); w->need_paint = 1; return 0;
		case 0x102: {                                        // WM_CHAR
			if(!w->etext) return 0;
			unsigned c = wp;
			if(c == 1){                                      // ^A select all
				w->esel_anchor = 0; w->ecaret = w->elen;
			} else if(c == 3){ wb_e_copy(w); return 0; }     // ^C
			else if(w->ereadonly) return 0;
			else if(c == 24){                                // ^X
				wb_e_group(w, 4);
				wb_e_copy(w); wb_e_delsel(w);
			} else if(c == 22){                              // ^V
				wb_e_group(w, 4);
				wb_e_insert(w, wb_clip, wb_clip_len);
			} else if(c == 8){                               // backspace
				wb_e_group(w, 2);
				if(!wb_e_delsel(w) && w->ecaret)
					wb_e_delete(w, w->ecaret - 1, w->ecaret);
				w->elast_end = w->ecaret;
			} else if(c == 127){                             // ^? (DEL char)
				wb_e_group(w, 3);
				if(!wb_e_delsel(w) && w->ecaret < w->elen)
					wb_e_delete(w, w->ecaret, w->ecaret + 1);
				w->elast_end = w->ecaret;
			} else if(c == 13 || c == 10){                   // enter
				if(w->style & 0x4 /*ES_MULTILINE*/ || 1){
					wb_e_group(w, 1);
					wb_e_insert(w, "\n", 1);
					w->elast_end = w->ecaret;
				}
			} else if(c >= 32){
				char ch = (char)c;
				wb_e_group(w, 1);
				wb_e_insert(w, &ch, 1);
				w->elast_end = w->ecaret;
			} else return 0;
			wb_e_ensure(w);
			w->need_paint = 1;
			return 0;
		}
		case 0x100: {                                        // WM_KEYDOWN
			if(!w->etext) return 0;
			int shift = (lp | wb_mods) & 1;
			int ctrl = ((lp | wb_mods) >> 1) & 1;
			int row, col;
			unsigned old = w->ecaret;
			switch(wp){
			case 37:                                         // left
				if(ctrl){
					// word-left: skip spaces then word chars
					while(w->ecaret && w->etext[w->ecaret - 1] == ' ')
						w->ecaret--;
					while(w->ecaret && w->etext[w->ecaret - 1] != ' ' &&
					      w->etext[w->ecaret - 1] != '\n')
						w->ecaret--;
				}
				else if(wb_e_sel_hi(w) != wb_e_sel_lo(w) && !shift)
					w->ecaret = wb_e_sel_lo(w);
				else if(w->ecaret) w->ecaret--;
				break;
			case 39:                                         // right
				if(ctrl){
					while(w->ecaret < w->elen &&
					      w->etext[w->ecaret] != ' ' &&
					      w->etext[w->ecaret] != '\n')
						w->ecaret++;
					while(w->ecaret < w->elen && w->etext[w->ecaret] == ' ')
						w->ecaret++;
				}
				else if(wb_e_sel_hi(w) != wb_e_sel_lo(w) && !shift)
					w->ecaret = wb_e_sel_hi(w);
				else if(w->ecaret < w->elen) w->ecaret++;
				break;
			case 38:                                         // up
				wb_e_rowcol(w, w->ecaret, &row, &col);
				w->ecaret = wb_e_posat(w, row > 0 ? row - 1 : 0, col);
				break;
			case 40:                                         // down
				wb_e_rowcol(w, w->ecaret, &row, &col);
				w->ecaret = wb_e_posat(w, row + 1, col);
				break;
			case 36:                                         // home
				if(ctrl) w->ecaret = 0;
				else {
					wb_e_rowcol(w, w->ecaret, &row, &col);
					w->ecaret = wb_e_posat(w, row, 0);
				}
				break;
			case 35:                                         // end
				if(ctrl) w->ecaret = w->elen;
				else {
					wb_e_rowcol(w, w->ecaret, &row, &col);
					w->ecaret = wb_e_posat(w, row, 0x10000);
				}
				break;
			case 33:                                         // pgup
				wb_e_rowcol(w, w->ecaret, &row, &col);
				row -= wb_e_visrows(w);
				w->ecaret = wb_e_posat(w, row < 0 ? 0 : row, col);
				break;
			case 34:                                         // pgdn
				wb_e_rowcol(w, w->ecaret, &row, &col);
				w->ecaret = wb_e_posat(w, row + wb_e_visrows(w), col);
				break;
			case 46:                                         // delete
				if(w->ereadonly) break;
				wb_e_group(w, 3);
				if(!wb_e_delsel(w) && w->ecaret < w->elen)
					wb_e_delete(w, w->ecaret, w->ecaret + 1);
				w->elast_end = w->ecaret;
				break;
			default: return 0;
			}
			if(shift) ; else w->esel_anchor = w->ecaret;
			if(w->ecaret != old || shift){ wb_e_ensure(w); w->need_paint = 1; }
			return 0;
		}
		case 0x201: {                                        // WM_LBUTTONDOWN
			if(!w->etext) return 0;
			int mx = (int)(lp & 0xFFFF) - 3, my = (int)(lp >> 16) - 3;
			int trow = w->escroll + (my > 0 ? my / 10 : 0);
			int tcol = (mx + w->ehscroll * 8) / 8;
			w->ecaret = wb_e_posat(w, trow, tcol);
			w->esel_anchor = w->ecaret;
			w->need_paint = 1;
			return 0;
		}
		case 0x200: {                                        // WM_MOUSEMOVE (drag)
			if(!w->etext || !(wp & 1)) return 0;           // MK_LBUTTON only
			int mx = (int)(short)(lp & 0xFFFF) - 3;
			int my = (int)(short)(lp >> 16) - 3;
			int trow = w->escroll + (my > 0 ? my / 10 : 0);
			if(my < 0 && w->escroll > 0){ w->escroll--; w->need_paint = 1; }
			if(my >= w->h - 6) w->escroll++;
			int tcol = (mx + w->ehscroll * 8) / 8;
			unsigned np = wb_e_posat(w, trow, tcol);
			if(np != w->ecaret){ w->ecaret = np; w->need_paint = 1; }
			return 0;
		}
		case 0x203: {                                        // WM_LBUTTONDBLCLK
			if(!w->etext) return 0;
			// select the word under the caret
			unsigned s = w->ecaret;
			while(s && w->etext[s - 1] != ' ' && w->etext[s - 1] != '\n') s--;
			unsigned e = w->ecaret;
			while(e < w->elen && w->etext[e] != ' ' && w->etext[e] != '\n') e++;
			w->esel_anchor = s; w->ecaret = e;
			w->need_paint = 1;
			return 0;
		}
		case 0x0F: wb_edit_paint(w); return 0;               // WM_PAINT
		}
		return 0;
	}
	if(cn[0] == 'S' && cn[1] == 'T'){                        // STATIC
		if(msg == 0x0F){
			int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
			if(t && t->handle){
				unsigned sbg = wb_ctlcolor(w, 0x138 /*WM_CTLCOLORSTATIC*/);
				wb_native_fill(t->handle, ox, oy, w->w, w->h, sbg);
				if(w->etext){
					wb_native_text(t->handle, ox + 2, oy + 2,
					               w->etext, wb_textcolor);
				}
			}
		}
		if(msg == 0x01){ w->etext = calloc(1, 1024); return 0; }
		if(msg == 0x02){ if(w->etext){ free(w->etext); w->etext = 0; } return 0; }
		if(msg == 0x0C){ strncpy(w->etext, (const char*)lp, 1023); w->need_paint = 1; return 1; }
		return 0;
	}
	if(cn[0] == 'B'){                                        // BUTTON
		if(msg == 0x01){ w->etext = calloc(1, 256); w->bcheck = 0; return 0; }
		if(msg == 0x02){ if(w->etext){ free(w->etext); w->etext = 0; } return 0; }
		if(msg == 0x0C){ strncpy(w->etext, (const char*)lp, 255); w->need_paint = 1; return 1; }
		if(msg == 0xF0) return w->bcheck;                      // BM_GETCHECK
		if(msg == 0xF1){ w->bcheck = (int)wp; w->need_paint = 1; return 0; }
		if(msg == 0xF2){                                       // BM_SETSTATE
			w->bcheck = wp ? 1 : 0; w->need_paint = 1; return 0;
		}
		if(msg == 0x0F){
			int ox, oy; wb_win_t* t = wb_top(w, &ox, &oy);
			if(t && t->handle){
				unsigned bg = wb_ctlcolor(w, 0x135 /*WM_CTLCOLORBTN*/);
				wb_native_fill(t->handle, ox, oy, w->w, w->h, bg);
				wb_native_fill(t->handle, ox, oy, w->w, 1, 0);
				wb_native_fill(t->handle, ox, oy, 1, w->h, 0);
				if(w->etext)
					wb_native_text(t->handle, ox + 4, oy + 4,
					               w->etext, wb_textcolor);
			}
			return 0;
		}
		if(msg == 0x201 || msg == 0xF5){                     // click / BM_CLICK
			if(w->parent >= 0 && w->parent < WB_MAXWIN){
				wb_post(wb_hwnd(&wb_win[w->parent]), 0x111,
				        w->menu, wb_hwnd(w));           // id = control id
			}
			return 0;
		}
		return 0;
	}
	if(w->cls == 3 || w->cls == 5)                           // LISTBOX / COMBOBOX
		return wb_lbox_proc(w, msg, wp, lp);
	if(w->cls == 4)                                          // SCROLLBAR
		return wb_sbar_proc(w, msg, wp, lp);
	if(w->cls == 6)                                          // status bar
		return wb_stat_proc(w, msg, wp, lp);
	if(w->cls == 7)                                          // toolbar
		return wb_tbar_proc(w, msg, wp, lp);
	if(w->cls == 8)                                          // list view
		return wb_lview_proc(w, msg, wp, lp);
	return 0;
}

// ---- wide-string helpers ---------------------------------------------------
static char* wb_w2a(const unsigned short* w, char* buf, unsigned bs){
	if(!w) return 0;
	unsigned i = 0;
	for(; w[i] && i + 1 < bs; i++) buf[i] = (char)w[i];
	buf[i] = 0;
	return buf;
}
static unsigned wb_a2w(const char* a, unsigned short* w, unsigned ws){
	unsigned i = 0;
	if(!w || !ws) return a ? strlen(a) + 1 : 0;
	if(!a){ w[0] = 0; return 1; }
	for(; a[i] && i + 1 < ws; i++) w[i] = (unsigned char)a[i];
	w[i] = 0;
	return i + 1;
}
static unsigned wb_wstrlen(const unsigned short* w){
	unsigned n = 0; while(w && w[n]) n++; return n;
}
// minimal wide vsnprintf: %s(wide) %S(ansi) %d %i %u %x %X %c %C(ansi) %%
static int wb_vsnwprintf(unsigned short* out, unsigned cap,
		const unsigned short* fmt, va_list ap){
	unsigned oi = 0, fi = 0;
#define WP(c) do{ if(oi + 1 < cap) out[oi] = (unsigned short)(c); oi++; }while(0)
	for(; fmt[fi]; fi++){
		if(fmt[fi] != '%'){ WP(fmt[fi]); continue; }
		fi++;
		if(!fmt[fi]) break;
		int prec = 0, left = 0, width = 0;
		if(fmt[fi] == '-'){ left = 1; fi++; }
		while(fmt[fi] >= '0' && fmt[fi] <= '9')
			width = width * 10 + fmt[fi++] - '0';
		unsigned short c = fmt[fi];
		if(c == 's' || c == 'S'){
			const unsigned short* s;
			unsigned short tmp[512];
			if(c == 's') s = va_arg(ap, const unsigned short*);
			else {
				const char* a = va_arg(ap, const char*);
				wb_a2w(a, tmp, 512); s = tmp;
			}
			if(!s) s = (const unsigned short*)L"(null)";
			unsigned sl = wb_wstrlen(s);
			for(unsigned k = 0; k < sl || (left && k < (unsigned)width); k++)
				WP(k < sl ? s[k] : ' ');
		} else if(c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X'){
			unsigned v = va_arg(ap, unsigned);
			char nb[24]; int ni = 0, neg = 0;
			if(c != 'u' && c != 'x' && c != 'X' && (int)v < 0)
				{ neg = 1; v = (unsigned)(-(int)v); }
			unsigned base = (c == 'x' || c == 'X') ? 16 : 10;
			if(!v) nb[ni++] = '0';
			while(v && ni < 22){
				unsigned d = v % base; v /= base;
				nb[ni++] = (char)(d < 10 ? '0' + d :
					(c == 'X' ? 'A' : 'a') + d - 10);
			}
			int nd = ni + neg;
			for(int k = 0; k < width - nd && !left; k++) WP(' ');
			if(neg) WP('-');
			while(ni) WP(nb[--ni]);
			for(int k = 0; k < width - nd && left; k++) WP(' ');
		} else if(c == 'c'){
			WP(va_arg(ap, unsigned));
		} else if(c == 'C'){
			WP((unsigned char)va_arg(ap, unsigned));
		} else WP(c);
	}
	if(oi >= cap) oi = cap - 1;
	if(cap) out[oi] = 0;
	return (int)oi;
#undef WP
}
static int CDECL m__snwprintf(unsigned short* b, unsigned n,
		const unsigned short* f, ...){
	return wb_vsnwprintf(b, n, f, (va_list)(&f + 1));
}
static int CDECL m_swprintf(unsigned short* b, const unsigned short* f, ...){
	return wb_vsnwprintf(b, 0x10000, f, (va_list)(&f + 1));
}
static int CDECL m__vsnwprintf(unsigned short* b, unsigned n,
		const unsigned short* f, va_list ap){
	return wb_vsnwprintf(b, n, f, ap);
}

// ---- wide msvcrt ------------------------------------------------------------
static unsigned STDCALL k_lstrlenW(const unsigned short* s){ return wb_wstrlen(s); }
static int CDECL m__wtoi(const unsigned short* s){
	int v = 0, neg = 0;
	while(*s == ' ') s++;
	if(*s == '-'){ neg = 1; s++; }
	while(*s >= '0' && *s <= '9') v = v * 10 + *s++ - '0';
	return neg ? -v : v;
}
static int CDECL m_wcscmp(const unsigned short* a, const unsigned short* b){
	while(*a && *a == *b){ a++; b++; }
	return (int)*a - (int)*b;
}
static unsigned short* CDECL m_wcsncpy(unsigned short* d, const unsigned short* s, unsigned n){
	unsigned i = 0;
	for(; s[i] && i < n; i++) d[i] = s[i];
	for(; i < n; i++) d[i] = 0;
	return d;
}
static unsigned short* CDECL m_wcscat(unsigned short* d, const unsigned short* s){
	unsigned short* p = d + wb_wstrlen(d);
	unsigned i = 0;
	for(; s[i]; i++) p[i] = s[i];
	p[i] = 0;
	return d;
}
static unsigned short* CDECL m_wcsrchr(const unsigned short* s, unsigned short c){
	const unsigned short* l = 0;
	for(; s && *s; s++) if(*s == c) l = s;
	return (unsigned short*)l;
}
static int STDCALL u_MessageBoxA(unsigned, const char*, const char*, unsigned);
static unsigned STDCALL u_SendDlgItemMessageA(unsigned, int, unsigned, unsigned, unsigned);
static int STDCALL u_DialogBoxParamA(unsigned, unsigned, unsigned, unsigned, unsigned);
static int STDCALL u_IsDialogMessageA(unsigned, unsigned*);
static unsigned STDCALL u_GetMenu(unsigned);
static int CDECL m_iswctype(unsigned short c, unsigned t){
	if(t & 0x01 && isupper(c)) return 1;
	if(t & 0x02 && islower(c)) return 1;
	if(t & 0x04 && isdigit(c)) return 1;
	if(t & 0x08 && isspace(c)) return 1;
	if(t & 0x10 && ispunct(c)) return 1;
	if(t & 0x100 && isxdigit(c)) return 1;
	if(t & 0x8000 && iscntrl(c)) return 1;
	return 0;
}
static void CDECL m__assert(const char* e, const char* f, unsigned l){
	printf("ASSERT %s %s:%u\n", e ? e : "?", f ? f : "?", l);
	w_exit(3);
}
static void CDECL m__fpreset(void){}
static void CDECL m__set_app_type(unsigned t){}
static void CDECL m__setusermatherr(void* p){}
static void* CDECL m_localeconv(void);
static void CDECL m__lconv_init(void){ m_localeconv(); }
static void CDECL m__winitenv(void* e){}
static long long CDECL m__ftol(double v){ return (long long)v; }
static unsigned short w_cmdlnbuf[1024];
static unsigned short* wb_wcmdln_p;
static unsigned short* CDECL m__wcmdln(void){
	w_cmdlnbuf[0] = '"';
	unsigned o = 1;
	for(int i = 0; i < w_argc && o < 900; i++){
		if(i) w_cmdlnbuf[o++] = ' ';
		for(const char* s = w_argv[i]; *s && o < 1000; s++)
			w_cmdlnbuf[o++] = (unsigned char)*s;
	}
	w_cmdlnbuf[o] = 0;
	return w_cmdlnbuf;
}
// ---- kernel32 W + misc ------------------------------------------------------
static unsigned STDCALL k_MulDiv(int a, int b, int c){
	return c ? (unsigned)((long long)a * b / c) : 0;
}
static int STDCALL k_GetStartupInfoW(void* si){ memset(si, 0, 68); *(unsigned*)si = 68; return 1; }
static int STDCALL k_GetDateFormatW(unsigned l, unsigned f, const void* st,
		const unsigned short* fmt, unsigned short* out, int n){
	return n ? (int)wb_a2w("2025-01-01", out, n) - 1 : 11;
}
static int STDCALL k_GetTimeFormatW(unsigned l, unsigned f, const void* st,
		const unsigned short* fmt, unsigned short* out, int n){
	return n ? (int)wb_a2w("12:00:00", out, n) - 1 : 9;
}
static unsigned STDCALL k_GetUserDefaultUILanguage(void){ return 1033; }
static int STDCALL k_IsTextUnicode(const void* b, unsigned n, void* res){
	const unsigned char* p = (const unsigned char*)b;
	if(res) *(unsigned*)res = 0;
	if(n >= 2 && p[0] == 0xFF && p[1] == 0xFE){
		if(res) *(unsigned*)res |= 0x0001 | 0x0004;   // UNICODE|BOM
		return 1;
	}
	if(n >= 2 && p[0] == 0xFE && p[1] == 0xFF){
		if(res) *(unsigned*)res |= 0x0002 | 0x0008;
		return 1;
	}
	// heuristic: many NULs → UTF-16LE
	unsigned nz = 0, ns = 0;
	for(unsigned i = 0; i + 1 < n && i < 2000; i += 2){
		if(!p[i + 1] && p[i]) ns++;
		else if(!p[i] && p[i + 1]) ns++;
		else nz++;
	}
	if(res && ns * 4 > nz + ns) *(unsigned*)res |= 0x0004;
	return ns * 4 > nz + ns;
}
static int STDCALL k_FormatMessageW(unsigned fl, const void* src,
		unsigned id, unsigned lang, unsigned short* out, unsigned n,
		void* args){
	static const char* errs[] = {
		[0]="OK",[2]="file not found",[3]="path not found",
		[5]="access denied",[6]="invalid handle",[8]="no memory",
		[87]="invalid parameter",[122]="buffer too small",
		[203]="env var not found"};
	const char* m = (fl & 0x2000) ? (const char*)src :
		(id < 256 && errs[id] ? errs[id] : "error");
	unsigned l = wb_a2w(m, out, n);
	return l ? l - 1 : 0;
}
// ---- advapi32: registry stubs (settings default) -----------------------------
// ---- shell32 stubs -------------------------------------------------------------
static void STDCALL s_DragAcceptFiles(unsigned h, int f){}
static unsigned STDCALL s_DragQueryFileW(unsigned h, unsigned i,
		unsigned short* b, unsigned n){ return 0xFFFFFFFF; }
static void STDCALL s_DragFinish(unsigned h){}
static void STDCALL s_SHAddToRecentDocs(unsigned t, const void* p){}
static unsigned STDCALL s_ShellExecuteA(unsigned h, const char* op,
		const char* f, const char* pa, const char* d, int sh){
	(void)h; (void)d; (void)sh;
	if(op && strcasecmp(op, "open")) return 31;
	if(!f) return 31;
	char fspath[256], args[512];
	if(wb_pe_path(f, fspath, sizeof fspath) < 0) return 2;
	snprintf(args, sizeof args, "%s %s", fspath, pa ? pa : "");
	if(spawn("/APPS/WINEBOX.ELF", args) < 0) return 8;
	return 33;
}
static unsigned STDCALL s_ShellExecuteW(unsigned h, const unsigned short* op,
		const unsigned short* f, const unsigned short* pa, const unsigned short* d, int sh){
	(void)h; (void)d; (void)sh;
	char ob[32], fb[260], pb[512];
	if(op){ wb_w2a(op, ob, sizeof ob); if(strcasecmp(ob, "open")) return 31; }
	if(!f) return 31;
	wb_w2a(f, fb, sizeof fb);
	if(pa) wb_w2a(pa, pb, sizeof pb); else pb[0] = 0;
	char fspath[256], args[512];
	if(wb_pe_path(fb, fspath, sizeof fspath) < 0) return 2;   // SE_ERR_FNF
	snprintf(args, sizeof args, "%s %s", fspath, pb);
	if(spawn("/APPS/WINEBOX.ELF", args) < 0) return 8;        // SE_ERR_NOASSOC-ish
	return 33;
}
static unsigned STDCALL k_WinExec(const char* cmdline, unsigned show){
	(void)show;
	unsigned pi[4];
	return k_CreateProcessA(0, (char*)cmdline, 0, 0, 0, 0, 0, 0, 0, pi) ? 33 : 2;
}
static int STDCALL s_ShellAboutW(unsigned h, const void* a, const void* o,
		unsigned i){ return 1; }
// ole32 additions: the base set (CoInitialize/CoCreateInstance/OleInitialize/
// RegisterDragDrop) lives in the ole32/shell32 section further up — these
// fill out the common task-mem + apartment-exit surface.
static int STDCALL o_CoInitializeEx(void* p, unsigned c){ (void)p; (void)c; return 0; }
static void* STDCALL o_CoTaskMemAlloc(unsigned sz){ return malloc(sz ? sz : 1); }
static void STDCALL o_CoTaskMemFree(void* p){ free(p); }
// ---- comdlg32: real modal file picker from builtin controls -------------------
// A LISTBOX of the directory + filename EDIT + OK/Cancel buttons, driven by an
// internal message loop. OPENFILENAME offsets (x86): hwndOwner@4,
// lpstrFilter@12, nFilterIndex@24, lpstrFile@28, nMaxFile@32,
// lpstrInitialDir@44, lpstrTitle@48, Flags@52.
static int cd_done, cd_ok;
static char cd_dir[200];
static char* cd_out; static unsigned cd_outmax;
static unsigned cd_edit = 0, cd_list = 0;
static unsigned STDCALL cd_dlgproc(unsigned hwnd, unsigned msg,
		unsigned wp, unsigned lp){
	if(msg == 0x111){                                // WM_COMMAND
		unsigned id = wp & 0xFFFF, note = wp >> 16;
		if(id == 100 && note == 1){                  // LBN_SELCHANGE
			int sel = (int)u_SendMessageA(cd_list, 0x188 /*LB_GETCURSEL*/, 0, 0);
			if(sel >= 0){
				char nm[128]; nm[0] = 0;
				u_SendMessageA(cd_list, 0x189 /*LB_GETTEXT*/,
				               (unsigned)sel, (unsigned)nm);
				u_SendMessageA(cd_edit, 0x0C /*WM_SETTEXT*/, 0, (unsigned)nm);
			}
			return 0;
		}
		if(id == 1 || (id == 100 && note == 2)){     // OK or LBN_DBLCLK
			char nm[128]; nm[0] = 0;
			u_SendMessageA(cd_edit, 0x0D /*WM_GETTEXT*/, 120, (unsigned)nm);
			if(nm[0] && cd_out){
				if(nm[0] == '/' || (nm[0] && nm[1] == ':'))
					strncpy(cd_out, nm, cd_outmax - 1);
				else
					snprintf(cd_out, cd_outmax, "%s\\%s", cd_dir, nm);
				cd_out[cd_outmax - 1] = 0;
				cd_ok = 1;
			}
			cd_done = 1;
			return 0;
		}
		if(id == 2){ cd_done = 1; return 0; }        // Cancel
	}
	if(msg == 0x10){ cd_done = 1; return 0; }        // WM_CLOSE
	return u_DefWindowProcA(hwnd, msg, wp, lp);
}
// Case-insensitive glob: '*' and '?', ';'-separated alternatives
// ("*.C;*.H"). *.* and * match everything.
static int cd_glob1(const char* pat, const char* s){
	while(*pat){
		if(*pat == '*'){
			while(*pat == '*') pat++;
			if(!*pat) return 1;
			for(const char* t = s; ; t++){
				if(cd_glob1(pat, t)) return 1;
				if(!*t) return 0;
			}
		}
		char a = *pat, b = *s;
		if(a >= 'A' && a <= 'Z') a += 32;
		if(b >= 'A' && b <= 'Z') b += 32;
		if(*pat == '?'){
			if(!*s) return 0;
		} else if(a != b) return 0;
		pat++; s++;
	}
	return !*s;
}
static int cd_globmatch(const char* pats, const char* name){
	char seg[64];
	while(*pats){
		int i = 0;
		while(*pats && *pats != ';' && i < 60) seg[i++] = *pats++;
		seg[i] = 0;
		while(*pats == ';') pats++;
		if(i && cd_glob1(seg, name)) return 1;
		if(!*pats) break;
	}
	return 0;
}
// Host-listing helper: win32 dir ("C:\foo") -> host root ("/APPDATA/foo").
static void cd_hostdir(const char* wdir, char* out, int osz){
	if(!wdir || !*wdir) wdir = "C:\\";
	char tmp[256];
	if(wdir[0] && wdir[1] == ':'){
		char d = (char)toupper((unsigned char)wdir[0]);
		snprintf(tmp, sizeof tmp, "%s%s", d == 'D' ? "/APPS/" : "/APPDATA/",
		         wdir + 2);
	} else strncpy(tmp, wdir, sizeof tmp - 1);
	tmp[sizeof tmp - 1] = 0;
	for(char* c = tmp; *c; c++) if(*c == '\\') *c = '/';
	strncpy(out, tmp, osz - 1); out[osz - 1] = 0;
}
static int cd_filedlg(void* ofnp, int wide){
	if(!ofnp) return 0;
	const unsigned* p = (const unsigned*)ofnp;
	unsigned ofn_flags = p[13];
	const char* idir_a = 0; char idir_conv[128];
	if(wide){
		const unsigned short* ws = (const unsigned short*)p[11];
		if(ws) for(int i = 0; i < 120 && (idir_conv[i] = (char)ws[i]); i++);
		idir_a = ws ? idir_conv : 0;
	} else idir_a = (const char*)p[11];
	// remember the win32-style dir for output composition
	if(idir_a && *idir_a){
		strncpy(cd_dir, idir_a, sizeof cd_dir - 1);
		cd_dir[sizeof cd_dir - 1] = 0;
	} else strcpy(cd_dir, "C:");
	for(char* c = cd_dir; *c; c++) if(*c == '/') *c = '\\';
	int dl = strlen(cd_dir);
	while(dl > 2 && cd_dir[dl - 1] == '\\') cd_dir[--dl] = 0;
	// output buffer (ANSI editing buffer; widened at the end if needed)
	static char outbuf[260]; outbuf[0] = 0;
	cd_out = outbuf; cd_outmax = sizeof outbuf;
	cd_done = 0; cd_ok = 0;
	// register the picker class once
	static int cd_reg;
	if(!cd_reg){
		unsigned wc[12] = {0};
		wc[1] = (unsigned)cd_dlgproc;
		wc[9] = (unsigned)"WBCOMDLG";
		u_RegisterClassA(wc);
		cd_reg = 1;
	}
	unsigned parent = p[1];
	unsigned dlg = u_CreateWindowExA(0, (unsigned)"WBCOMDLG",
		"Open", 0x00C00000 | 0x00080000,          // CAPTION|SYSMENU
		140, 90, 460, 330, parent, 0, 0, 0);
	if(!dlg) return 0;
	unsigned chvis = 0x40000000 | 0x10000000;       // WS_CHILD|WS_VISIBLE
	cd_list = u_CreateWindowExA(0, (unsigned)"LISTBOX", "",
		chvis | 0x200, 8, 8, 428, 224, dlg, 100, 0, 0);
	cd_edit = u_CreateWindowExA(0, (unsigned)"EDIT", "",
		chvis | 0x800000, 8, 240, 300, 24, dlg, 101, 0, 0);
	u_CreateWindowExA(0, (unsigned)"BUTTON", "OK",
		chvis, 316, 240, 120, 24, dlg, 1, 0, 0);
	u_CreateWindowExA(0, (unsigned)"BUTTON", "Cancel",
		chvis, 316, 272, 120, 24, dlg, 2, 0, 0);
	// populate the listbox from the initial dir, honoring lpstrFilter:
	// the filter is double-NUL terminated label\0pattern\0... pairs,
	// nFilterIndex@24 is 1-based, patterns may be ';'-separated globs.
	char pat[96]; pat[0] = 0;
	{
		const char* fp = 0; char fconv[160];
		if(wide){
			const unsigned short* ws = (const unsigned short*)p[3];
			if(ws){ int i; for(i = 0; i < 150 && (fconv[i] = (char)ws[i]); i++); fconv[i] = 0; fp = fconv; }
		} else fp = (const char*)p[3];
		if(fp && *fp){
			unsigned idx = p[6] ? p[6] : 1;      // nFilterIndex, 1-based
			const char* s = fp;
			for(unsigned n = 1; n < idx && *s; n++){
				s += strlen(s) + 1;              // skip label
				if(*s) s += strlen(s) + 1;       // skip pattern
			}
			if(*s) s += strlen(s) + 1;           // skip our label -> pattern
			if(*s){ strncpy(pat, s, 95); pat[95] = 0; }
		}
	}
	char hdir[256]; cd_hostdir(idir_a, hdir, sizeof hdir);
	DIR* d = opendir(hdir);
	if(d){
		struct dirent* de;
		while((de = readdir(d))){
			if(de->d_name[0] == '.') continue;
			if(pat[0] && !cd_globmatch(pat, de->d_name)) continue;
			u_SendMessageA(cd_list, 0x180 /*LB_ADDSTRING*/,
			               0, (unsigned)de->d_name);
		}
		closedir(d);
	}
	// seed the edit with any initial filename the caller passed
	if(!wide && p[7] && *(const char*)p[7])
		u_SendMessageA(cd_edit, 0x0C, 0, p[7]);
	else if(wide && p[7] && *(const unsigned short*)p[7]){
		const unsigned short* ws = (const unsigned short*)p[7];
		char seed[120];
		for(int i = 0; i < 110 && (seed[i] = (char)ws[i]); i++);
		u_SendMessageA(cd_edit, 0x0C, 0, (unsigned)seed);
	}
	// deterministic self-test hook: lpstrFile pre-filled with "@AUTO"
	// selects row 0 and accepts the dialog through the REAL WM_COMMAND
	// handler path (LBN_SELCHANGE -> edit fill -> OK -> path resolution).
	// Only native input delivery is bypassed, and that path is covered
	// by the D+ QMP click tests — this proves the picker logic itself.
	if(!wide && p[7] && !strncmp((const char*)p[7], "@AUTO", 5)){
		u_SendMessageA(cd_list, 0x186 /*LB_SETCURSEL*/, 0, 0);
		cd_dlgproc(dlg, 0x111, 100 | (1 << 16), cd_list);
		cd_dlgproc(dlg, 0x111, 1, 0);
	}
	// modal loop: the app's own pump is suspended for the duration
	unsigned m[8];
	while(!cd_done){
		if(u_GetMessageA(m, 0, 0, 0) <= 0) break;
		u_DispatchMessageA(m);
	}
	u_DestroyWindow(dlg);
	if(!cd_ok) return 0;
	if(wide){
		unsigned short* ws = (unsigned short*)p[7];
		unsigned cap = p[8];
		int n = strlen(outbuf); if((unsigned)n >= cap) n = cap - 1;
		for(int i = 0; i < n; i++) ws[i] = (unsigned char)outbuf[i];
		ws[n] = 0;
	} else {
		strncpy((char*)p[7], outbuf, p[8] - 1);
		((char*)p[7])[p[8] - 1] = 0;
	}
	(void)ofn_flags;
	return 1;
}
static int STDCALL cd_GetOpenFileNameA(void* ofn){ return cd_filedlg(ofn, 0); }
static int STDCALL cd_GetSaveFileNameA(void* ofn){ return cd_filedlg(ofn, 0); }
static int STDCALL cd_GetOpenFileNameW(void* ofn){ return cd_filedlg(ofn, 1); }
static int STDCALL cd_GetSaveFileNameW(void* ofn){ return cd_filedlg(ofn, 1); }
// ---- gdi32: printing stubs + W wrappers ---------------------------------------
static int STDCALL g_StartDocW(unsigned dc, const void* di){ return 0; }
static int STDCALL g_SetMapMode(unsigned dc, int m){ return 1; }
static int STDCALL g_TextOutW(unsigned dc, int x, int y,
		const unsigned short* s, int n){
	char buf[512];
	if(n < 0) n = wb_wstrlen(s);
	if(n > 500) n = 500;
	for(int i = 0; i < n; i++) buf[i] = (char)s[i];
	buf[n] = 0;
	return g_TextOutA(dc, x, y, buf, n);
}
static int STDCALL g_GetTextExtentPoint32W(unsigned dc,
		const unsigned short* s, int n, void* pt){
	char buf[512];
	if(n < 0) n = wb_wstrlen(s);
	if(n > 500) n = 500;
	for(int i = 0; i < n; i++) buf[i] = (char)s[i];
	return g_GetTextExtentPoint32A(dc, buf, n, pt);
}
static unsigned STDCALL g_CreateFontIndirectW(const void* lf){
	return g_CreateFontIndirectA(lf);
}
static int STDCALL g_ExtTextOutW(unsigned dc, int x, int y, unsigned o,
		const void* rc, const unsigned short* s, unsigned len, const void* dx){
	char buf[512];
	if(len > 500) len = 500;
	for(unsigned i = 0; i < len; i++) buf[i] = (char)s[i];
	return g_ExtTextOutA(dc, x, y, o, rc, buf, len, dx);
}
static int STDCALL g_DrawTextW(unsigned dc, const unsigned short* s, int len,
		void* rcp, unsigned fl){
	char buf[512];
	if(len < 0) len = (int)wb_wstrlen(s);
	if(len > 500) len = 500;
	for(int i = 0; i < len; i++) buf[i] = (char)s[i];
	buf[len] = 0;
	return g_DrawTextA(dc, buf, len, rcp, fl);
}
// ---- comctl32: status window ---------------------------------------------------
static unsigned STDCALL c_CreateStatusWindowW(unsigned style,
		const unsigned short* txt, unsigned parent, unsigned id){
	unsigned ch = u_CreateWindowExA(0, (unsigned)"msctls_statusbar32", 0,
		style | 0x40000000 | 0x10000000,
		0, 0, 0, 22, parent, id, 0, 0);
	if(ch && txt)
		u_SendMessageA(ch, 0x40B /*SB_SETTEXTW*/, 0, (unsigned)txt);
	return ch;
}
static unsigned STDCALL c_CreateStatusWindowA(unsigned style,
		const char* txt, unsigned parent, unsigned id){
	unsigned ch = u_CreateWindowExA(0, (unsigned)"msctls_statusbar32", 0,
		style | 0x40000000 | 0x10000000,
		0, 0, 0, 22, parent, id, 0, 0);
	if(ch && txt)
		u_SendMessageA(ch, 0x401 /*SB_SETTEXTA*/, 0, (unsigned)txt);
	return ch;
}
static int STDCALL c_InitCommonControls(void){ return 1; }
static int STDCALL c_InitCommonControlsEx(const void* icc){ return 1; }
static unsigned STDCALL c_CreateToolbarExA(unsigned hwnd, unsigned ws,
		unsigned id, int nbmp, unsigned bmpmod, unsigned bmpid,
		const void* btns, int nbtn, int bwx, int bwy, int bbx, int bby,
		unsigned tbsz){
	unsigned ch = u_CreateWindowExA(0, (unsigned)"ToolbarWindow32", 0,
		ws | 0x40000000 | 0x10000000, 0, 0, 0, 0, hwnd, id, 0, 0);
	if(ch){
		u_SendMessageA(ch, 0x41E, tbsz, 0);
		if(btns && nbtn > 0)
			u_SendMessageA(ch, 0x414, (unsigned)nbtn, (unsigned)btns);
	}
	return ch;
}
static unsigned STDCALL c_CreateToolbarExW(unsigned hwnd, unsigned ws,
		unsigned id, int nbmp, unsigned bmpmod, unsigned bmpid,
		const void* btns, int nbtn, int bwx, int bwy, int bbx, int bby,
		unsigned tbsz){
	return c_CreateToolbarExA(hwnd, ws, id, nbmp, bmpmod, bmpid,
	                          btns, nbtn, bwx, bwy, bbx, bby, tbsz);
}
// ---- comdlg32 W variants + stubs ----------------------------------------------
static int STDCALL c_GetOpenFileNameW(void* ofn){
	unsigned* o = (unsigned*)ofn;
	char* a = (char*)o[7];
	unsigned short* w = (unsigned short*)o[7];
	char tmp[260]; unsigned nmax = o[8];
	o[7] = (unsigned)tmp;
	int r = wb_filedlg(o, 0);
	if(r) wb_a2w(tmp, w, nmax);
	o[7] = (unsigned)a;
	return r;
}
static int STDCALL c_GetSaveFileNameW(void* ofn){
	unsigned* o = (unsigned*)ofn;
	char* a = (char*)o[7];
	unsigned short* w = (unsigned short*)o[7];
	char tmp[260]; unsigned nmax = o[8];
	o[7] = (unsigned)tmp;
	int r = wb_filedlg(o, 1);
	if(r) wb_a2w(tmp, w, nmax);
	o[7] = (unsigned)a;
	return r;
}
static int STDCALL c_GetFileTitleW(const unsigned short* f, unsigned short* t, unsigned n){
	char fb[260];
	wb_w2a(f, fb, sizeof(fb));
	const char* b = strrchr(fb, '\\');
	b = b ? b + 1 : fb;
	char no[64];
	strncpy(no, b, 63); no[63] = 0;
	char* dot = strrchr(no, '.');
	if(dot) *dot = 0;
	return (int)wb_a2w(no, t, n) - 1;
}
static int STDCALL c_PageSetupDlgW(void* p){ return 0; }
static int STDCALL c_PrintDlgW(void* p){ return 0; }
static int STDCALL c_ChooseFontW(void* cf){ return 0; }
static unsigned STDCALL c_FindTextW(void* fr){ return 0; }
static unsigned STDCALL c_ReplaceTextW(void* fr){ return 0; }
// ---- user32 W + stubs -----------------------------------------------------------
static unsigned STDCALL u_CreateWindowExW(unsigned ex, const unsigned short* cls,
		const unsigned short* title, unsigned style, int x, int y,
		int w, int h, unsigned parent, unsigned menu, unsigned inst, void* p){
	char cb[64], tb[128];
	unsigned c = ((unsigned)cls & 0xFFFF0000)
		? (unsigned)wb_w2a(cls, cb, 64) : (unsigned)cls;
	return u_CreateWindowExA(ex, c, wb_w2a(title, tb, 128),
	                         style, x, y, w, h, parent, menu, inst, p);
}
// CreateWindow{A,W} are NOT CreateWindowEx — the caller pushes 11 args, so
// binding them to the 12-arg Ex handler shifts every parameter.
static unsigned STDCALL u_CreateWindowA(unsigned cls, const char* title,
		unsigned style, int x, int y, int w, int h,
		unsigned parent, unsigned menu, unsigned inst, void* p){
	return u_CreateWindowExA(0, cls, title, style, x, y, w, h,
	                         parent, menu, inst, p);
}
static unsigned STDCALL u_CreateWindowW(const unsigned short* cls,
		const unsigned short* title, unsigned style, int x, int y,
		int w, int h, unsigned parent, unsigned menu, unsigned inst, void* p){
	return u_CreateWindowExW(0, cls, title, style, x, y, w, h,
	                         parent, menu, inst, p);
}
static unsigned STDCALL u_RegisterClassExW(const void* wc){
	// WNDCLASSEXW: cbSize,style,proc,cbCls,cbWnd,hInst,hIcon,hCursor,
	//              hbrBg,lpszMenu,lpszClass,hIconSm
	const unsigned* u = (const unsigned*)wc;
	char cb[64];
	wb_w2a((const unsigned short*)u[10], cb, 64);
	for(int i = 0; i < WB_MAXCLS; i++)
		if(!wb_cls[i].name[0]){
			strncpy(wb_cls[i].name, cb, 31);
			wb_cls[i].wndproc = u[2];
			wb_cls[i].style = u[1];
			wb_cls[i].menu_name = u[9];
			return i + 1;
		}
	return 0;
}
// WNDCLASSW: style,proc,cbCls,cbWnd,hInst,hIcon,hCursor,hbrBg,lpszMenu,
//            lpszClass — same field order as WNDCLASSA but the name is wide.
static unsigned STDCALL u_RegisterClassW(const void* wc){
	const unsigned* p = (const unsigned*)wc;
	char cb[64];
	wb_w2a((const unsigned short*)p[9], cb, 64);
	for(int i = 0; i < WB_MAXCLS; i++)
		if(!wb_cls[i].name[0]){
			strncpy(wb_cls[i].name, cb, 31);
			wb_cls[i].wndproc = p[1];
			wb_cls[i].style = p[0];
			wb_cls[i].menu_name = p[8];
			return i + 1;
		}
	return 0;
}
// W callers hand builtin (narrow-string) controls an lp converted to ANSI —
// mirrors USER32's per-window IsWindowUnicode thunking; our builtin controls
// are always ANSI while an app's W-registered wndproc sees the original lp.
static unsigned wb_conv_lp_w(wb_win_t* w, unsigned msg, unsigned lp){
	if(!w || !lp) return lp;
	if(w->cls < 0 || !wb_cls[w->cls].builtin) return lp;
	if(msg != 0x0C /*WM_SETTEXT*/ && msg != 0xC2 /*EM_REPLACESEL*/)
		return lp;
	// rotating bufs: a wndproc may SendMessageW reentrantly inside
	// WM_SETTEXT — a single static buffer would clobber in-flight text
	static char cvt[8][1024];
	static int cvt_i;
	char* b = cvt[cvt_i++ & 7];
	wb_w2a((const unsigned short*)lp, b, sizeof(cvt[0]));
	return (unsigned)b;
}
static int STDCALL u_SendMessageW(unsigned h, unsigned m, unsigned wp, unsigned lp){
	wb_win_t* w = wb_find(h);
	if(w && m == 0x0D /*WM_GETTEXT*/ &&
	   w->cls >= 0 && wb_cls[w->cls].builtin){
		char tb[512]; tb[0] = 0;
		wb_call_wndproc(w, m, sizeof(tb) - 1, (unsigned)tb);
		return wb_a2w(tb, (unsigned short*)lp, (int)wp > 0 ? wp : 0) - 1;
	}
	return wb_call_wndproc(w, m, wp, wb_conv_lp_w(w, m, lp));
}
static int STDCALL u_DefWindowProcW(unsigned h, unsigned m, unsigned wp, unsigned lp){
	// Default processing — must NOT re-enter the window's own wndproc
	// (SendMessage semantics would recurse forever). Builtins get their
	// stock handling; app windows get the ANSI default (0).
	wb_win_t* w = wb_find(h);
	if(!w) return 0;
	if(w->cls >= 0 && wb_cls[w->cls].builtin)
		return wb_builtin_proc(w, m, wp, wb_conv_lp_w(w, m, lp));
	return u_DefWindowProcA(h, m, wp, lp);
}
static int STDCALL u_SetWindowTextW(unsigned h, const unsigned short* t){
	char tb[512];
	wb_w2a(t, tb, sizeof(tb));
	wb_win_t* w = wb_find(h);
	if(w && w->parent < 0){
		printf("WINTITLE: %s\n", tb);
		if(w->handle) wb_native_title(w->handle, tb);
	}
	return wb_call_wndproc(w, 0x0C, 0, wb_conv_lp_w(w, 0x0C, (unsigned)t));
}
static int STDCALL u_GetWindowTextW(unsigned h, unsigned short* b, int n){
	wb_win_t* w = wb_find(h);
	// Non-builtin (app) wndprocs write the wide buffer themselves.
	if(w && !(w->cls >= 0 && wb_cls[w->cls].builtin))
		return wb_call_wndproc(w, 0x0D, n, (unsigned)b);
	char tb[512]; tb[0] = 0;
	wb_call_wndproc(w, 0x0D, sizeof(tb) - 1, (unsigned)tb);
	return (int)wb_a2w(tb, b, n) - 1;
}
static int STDCALL u_GetWindowTextLengthW(unsigned h){
	wb_win_t* w = wb_find(h);
	if(w && !(w->cls >= 0 && wb_cls[w->cls].builtin))
		return wb_call_wndproc(w, 0x0E, 0, 0);
	char tb[512]; tb[0] = 0;
	wb_call_wndproc(w, 0x0D, sizeof(tb) - 1, (unsigned)tb);
	return (int)strlen(tb);
}
static int STDCALL u_MessageBoxW(unsigned h, const unsigned short* t,
		const unsigned short* c, unsigned f){
	char tb[512], cb[128];
	return u_MessageBoxA(h, wb_w2a(t, tb, 512), wb_w2a(c, cb, 128), f);
}
static int STDCALL u_GetDlgItemTextW(unsigned d, int id, unsigned short* b, int n){
	char tb[512]; tb[0] = 0;
	u_SendDlgItemMessageA(d, id, 0x0D, sizeof(tb) - 1, (unsigned)tb);
	return (int)wb_a2w(tb, b, n) - 1;
}
static int STDCALL u_SetDlgItemTextW(unsigned d, int id, const unsigned short* t){
	char tb[512];
	return (int)u_SendDlgItemMessageA(d, id, 0x0C, 0,
	                                (unsigned)wb_w2a(t, tb, sizeof(tb)));
}
static int STDCALL u_LoadStringW(unsigned h, unsigned id, unsigned short* b, int n){
	char tb[512];
	int l = u_LoadStringA(h, id, tb, sizeof(tb));
	return l > 0 ? (int)wb_a2w(tb, b, n) - 1 : 0;
}
static unsigned STDCALL u_DialogBoxParamW(unsigned i, const unsigned short* nm,
		unsigned p, unsigned pr, unsigned init){
	if(nm && ((unsigned)nm & 0xFFFF0000)){
		char cb[64];
		wb_w2a(nm, cb, sizeof(cb));
		return u_DialogBoxParamA(i, (unsigned)cb, p, pr, init);
	}
	return u_DialogBoxParamA(i, (unsigned)nm, p, pr, init);
}
static int STDCALL u_IsDialogMessageW(unsigned d, unsigned* m){
	return u_IsDialogMessageA(d, m);
}
static unsigned STDCALL u_LoadAcceleratorsW(unsigned h, const unsigned short* n){
	unsigned nm = (unsigned)n;
	if(((unsigned)n & 0xFFFF0000)){
		char cb[64]; wb_w2a(n, cb, sizeof(cb)); nm = (unsigned)cb;
	}
	return u_LoadAcceleratorsA(h, nm);
}
static unsigned STDCALL u_LoadMenuW(unsigned h, const unsigned short* n){
	unsigned nm = (unsigned)n;
	if(((unsigned)n & 0xFFFF0000)){
		char cb[64]; wb_w2a(n, cb, sizeof(cb)); nm = (unsigned)cb;
	}
	return u_LoadMenuA(h, nm);
}
static unsigned STDCALL u_LoadCursorW(unsigned h, unsigned id){ return 0xC001; }
static unsigned STDCALL u_LoadIconW(unsigned h, unsigned id){ return 0xC002; }
static unsigned STDCALL u_MonitorFromRect(const void* r, unsigned f){ return 0xE001; }
static int STDCALL u_GetMonitorInfoW(unsigned m, void* mi){
	unsigned* u = (unsigned*)mi;
	u[0] = 40;
	u[1] = 0; u[2] = 0; u[3] = 640; u[4] = 480;       // rcMonitor
	u[5] = 0; u[6] = 0; u[7] = 640; u[8] = 480;      // rcWork
	u[9] = 1;                                        // PRIMARY
	return 1;
}
static int STDCALL u_GetWindowRect(unsigned h, void* rc){
	wb_win_t* w = wb_find(h);
	if(!w) return 0;
	unsigned* u = (unsigned*)rc;
	u[0] = w->x; u[1] = w->y; u[2] = w->x + w->w; u[3] = w->y + w->h;
	return 1;
}
static int STDCALL u_SetRect(void* rc, int l, int t, int r, int b){
	unsigned* u = (unsigned*)rc;
	u[0] = l; u[1] = t; u[2] = r; u[3] = b;
	return 1;
}
// ---- rect helpers (ReactOS solitaire surface) ------------------------------
static int STDCALL u_SetWindowLongW(unsigned h, int idx, unsigned v);
extern int vsnprintf(char*, unsigned, const char*, void*);
static int STDCALL u_CopyRect(void* d, const void* s){
	unsigned* u = (unsigned*)d; const unsigned* v = (const unsigned*)s;
	u[0] = v[0]; u[1] = v[1]; u[2] = v[2]; u[3] = v[3];
	return 1;
}
static int STDCALL u_InflateRect(void* rc, int dx, int dy){
	int* u = (int*)rc;
	u[0] -= dx; u[1] -= dy; u[2] += dx; u[3] += dy;
	return 1;
}
static int STDCALL u_OffsetRect(void* rc, int dx, int dy){
	int* u = (int*)rc;
	u[0] += dx; u[1] += dy; u[2] += dx; u[3] += dy;
	return 1;
}
static int STDCALL u_IntersectRect(void* d, const void* a, const void* b){
	int* u = (int*)d; const int* x = (const int*)a, *y = (const int*)b;
	int l = x[0] > y[0] ? x[0] : y[0], t = x[1] > y[1] ? x[1] : y[1];
	int r = x[2] < y[2] ? x[2] : y[2], bt = x[3] < y[3] ? x[3] : y[3];
	if(r < l || bt < t){ l = t = r = bt = 0; }
	u[0] = l; u[1] = t; u[2] = r; u[3] = bt;
	return r > l || bt > t;
}
// PtInRect: POINT is passed BY VALUE — two dword stack args (x then y).
static int STDCALL u_PtInRect(const void* rc, int px, int py){
	const int* u = (const int*)rc;
	return px >= u[0] && px < u[2] && py >= u[1] && py < u[3];
}
static int STDCALL u_CheckRadioButton(unsigned dlg, int first, int last, int check){
	(void)dlg; (void)first; (void)last; (void)check;
	return 1;   // radio group state is cosmetic for solitaire's dialogs
}
static int STDCALL u_SetWindowLongA(unsigned h, int idx, unsigned v){
	return u_SetWindowLongW(h, idx, v);
}
// wvsprintfA — cdecl varargs-in-a-buffer formatting (wsprintf's worker).
static int CDECL u_wvsprintfA(char* out, const char* fmt, void* args){
	extern int vsnprintf(char*, unsigned, const char*, void*);
	int n = vsnprintf(out, 1024, fmt, args);
	return n < 0 ? 0 : n;
}
static int STDCALL k_lstrlenA(const char* s){ return s ? (int)strlen(s) : 0; }
static unsigned short* STDCALL k_lstrcpyW(unsigned short* d, const unsigned short* s){
	unsigned short* r = d;
	while((*d++ = *s++)) {}
	return r;
}
// gdi32 small additions: brushes/clip/org — cosmetic for card rendering.
static unsigned STDCALL g_CreatePatternBrush(unsigned bmp){
	return g_CreateSolidBrush(0x808080);   // pattern ignored; solid stand-in
}
static int STDCALL g_ExcludeClipRect(unsigned dc, int l, int t, int r, int b){
	wb_dc_t* s=wb_dc_state(dc);
	if(!s) return 0;
	wb_clip_exclude(s,l,t,r,b);
	return wb_clip_type(s);
}
static int STDCALL g_SetBrushOrgEx(unsigned dc, int x, int y, void* old){
	(void)dc; (void)x; (void)y;
	if(old){ unsigned* o = (unsigned*)old; o[0] = 0; o[1] = 0; }
	return 1;
}
static int STDCALL u_DrawIconEx(unsigned dc, int x, int y, unsigned icon,
		int w, int h, unsigned step, unsigned br, unsigned flags){
	(void)dc; (void)x; (void)y; (void)icon; (void)w; (void)h;
	(void)step; (void)br; (void)flags;
	return 1;   // icons are decorative; solitaire's cards come from cards.dll
}
// ---- PE resources: walk the in-memory image's .rsrc tree --------------------
// Sections are mapped at their RVAs, so a resource RVA is a plain base+rva
// pointer. Layout: root dir (types) -> id dir (names) -> language dir ->
// data entry {rva,size}. This covers bitmaps today and is the base for
// icons/cursors/dialogs/menus later.
static unsigned char* wb_modres_entry(unsigned char* dir, unsigned id){
	unsigned nn = *(unsigned short*)(dir + 12);
	unsigned ni = *(unsigned short*)(dir + 14);
	unsigned char* e = dir + 16;
	for(unsigned i = 0; i < nn + ni; i++, e += 8){
		unsigned name = *(unsigned*)e;
		if(!(name & 0x80000000) && (name & 0xFFFF) == id) return e;
	}
	return 0;
}
static unsigned char* wb_modres_find(unsigned char* base, unsigned type,
		unsigned id, unsigned* outsz){
	if(!base) return 0;
	unsigned peoff = *(unsigned*)(base + 0x3C);
	if(peoff > 0x1000) return 0;
	unsigned char* pe = base + peoff;
	if(pe[0] != 'P' || pe[1] != 'E') return 0;
	unsigned rrva = *(unsigned*)(pe + 24 + 96 + 2 * 8);
	if(!rrva) return 0;
	unsigned char* root = base + rrva;
	unsigned char* e1 = wb_modres_entry(root, type);
	if(!e1) return 0;
	unsigned off = *(unsigned*)(e1 + 4);
	if(!(off & 0x80000000)) return 0;
	unsigned char* e2 = wb_modres_entry(root + (off & 0x7FFFFFFF), id);
	if(!e2) return 0;
	off = *(unsigned*)(e2 + 4);
	if(!(off & 0x80000000)) return 0;
	unsigned char* d3 = root + (off & 0x7FFFFFFF);
	off = *(unsigned*)(d3 + 16 + 4);            // first language entry
	if(off & 0x80000000) return 0;
	unsigned char* de = root + off;
	if(outsz) *outsz = *(unsigned*)(de + 4);
	return base + *(unsigned*)de;
}
// LoadBitmapA — the workhorse for cards.dll: RT_BITMAP data is a packed
// BITMAPINFO (header + palette + pixels, no file header). Convert through
// the DIB->ARGB decoder into the 32bpp bitmap object model.
static unsigned STDCALL u_LoadBitmapA(unsigned hinst, const char* name){
	unsigned char* base = hinst ? (unsigned char*)hinst : (unsigned char*)img_base;
	if((unsigned)name & 0xFFFF0000) return 0;   // string ids unsupported (rare)
	unsigned id = (unsigned)name & 0xFFFF;
	unsigned sz = 0;
	unsigned char* data = wb_modres_find(base, 2 /*RT_BITMAP*/, id, &sz);
	if(!data){ printf("SOLTRACE: LoadBitmap id=%u MISS\n", id); return 0; }
	printf("SOLTRACE: LoadBitmap id=%u ok sz=%u\n", id, sz);
	int w = *(int*)(data + 4), h = *(int*)(data + 8);
	int topdown = h < 0; if(h < 0) h = -h;
	unsigned b = g_bmp_create(w, h);
	if(!b) return 0;
	unsigned hdrsz = *(unsigned*)data;
	unsigned bpp = *(unsigned short*)(data + 14);
	unsigned clrused = *(unsigned*)(data + 32);
	unsigned ncol = clrused ? clrused : (bpp <= 8 ? (1u << bpp) : 0);
	const void* bits = data + hdrsz + ncol * 4;
	int iw = 0, ih = 0;
	unsigned* img = wb_dib_argb(data, bits, &iw, &ih, 0, 0xFFFFu);
	if(img){
		unsigned cw = (unsigned)w < (unsigned)iw ? (unsigned)w : (unsigned)iw;
		unsigned ch = (unsigned)h < (unsigned)ih ? (unsigned)h : (unsigned)ih;
		for(unsigned y = 0; y < ch; y++){
			unsigned sy = topdown ? y : y;      // decoder emits top-down rows
			memcpy((unsigned*)b + 3 + y * (unsigned)w,
			       img + sy * (unsigned)iw, cw * 4);
		}
		free(img);
	}
	return b;
}
static int STDCALL u_SetWindowLongW(unsigned h, int idx, unsigned v){
	wb_win_t* w = wb_find(h);
	if(!w) return 0;
	unsigned old;
	switch(idx){
	case -4:  old = w->wndproc; w->wndproc = v; return old;   // WNDPROC
	case -16: old = w->style;   w->style = v;   return old;   // STYLE
	case -12: old = w->menu;    w->menu = v;    return old;   // ID
	case -21: case 0: old = w->udata; w->udata = v; return old; // USERDATA/extra[0]
	default:  return 0;
	}
}
static int STDCALL u_SetProcessDefaultLayout(unsigned l){ return 1; }
static unsigned STDCALL u_RegisterWindowMessageW(const unsigned short* s){
	static unsigned seq = 0xC000;
	return seq++;
}
static int STDCALL u_IsClipboardFormatAvailable(unsigned f){
	return f == 1 ? (wb_clip_len > 0) : 0;    // CF_TEXT
}
static unsigned STDCALL u_BeginDeferWindowPos(int n){ return 0xD001; }
static unsigned STDCALL u_DeferWindowPos(unsigned hd, unsigned h, unsigned ins,
		int x, int y, int w, int hh, unsigned f){
	u_MoveWindow(h, x, y, w, hh, !(f & 0x10));
	return hd;
}
static int STDCALL u_EndDeferWindowPos(unsigned hd){ return 1; }
static unsigned STDCALL u_CallWindowProcW(unsigned p, unsigned h,
		unsigned m, unsigned wp, unsigned lp){
	return p ? ((WB_WNDPROC)p)(h, m, wp, lp) : 0;
}
static int STDCALL u_WinHelpW(unsigned h, const void* f, unsigned c, unsigned d){ return 0; }
static int STDCALL u_PostMessageW(unsigned h, unsigned m, unsigned wp, unsigned lp){
	wb_post(h, m, wp, lp);
	return 1;
}
static int STDCALL u_GetMessageW(unsigned* m, unsigned h, unsigned lo, unsigned hi){
	static int first = 0;
	if(!first){ first = 1; printf("SOLTRACE: GetMessageW entered\n"); }
	return wb_getmsg(m, 1, 1);
}
static int STDCALL u_DispatchMessageW(const unsigned* m){
	if(m[1] == 0x113 && m[3])
		return ((WB_WNDPROC)m[3])(m[0], 0x113, m[2], (unsigned)clock());
	wb_win_t* t = wb_find(m[0]);
	return t ? wb_call_wndproc(t, m[1], m[2], wb_conv_lp_w(t, m[1], m[3])) : 0;
}
static unsigned STDCALL u_GetMenuW(unsigned h){ return u_GetMenu(h); }

// ---- clipboard api (CF_TEXT over the shared wb_clip store) -----------------
static unsigned STDCALL u_GetDlgItem(unsigned dlg, int id);
static int STDCALL u_OpenClipboard(unsigned h){ return 1; }
static int STDCALL u_CloseClipboard(void){ return 1; }
static int STDCALL u_EmptyClipboard(void){ wb_clip_len = 0; return 1; }
static unsigned STDCALL u_SetClipboardData(unsigned fmt, unsigned hg){
	if(fmt != 1 /*CF_TEXT*/ || !hg) return 0;
	const char* s = (const char*)hg;          // HGLOBAL = flat pointer
	wb_clip_len = strlen(s);
	if(wb_clip_len > 65535) wb_clip_len = 65535;
	memcpy(wb_clip, s, wb_clip_len);
	return hg;
}
static unsigned STDCALL u_GetClipboardData(unsigned fmt){
	if(fmt != 1 || !wb_clip_len) return 0;
	char* p = k_GlobalAlloc(0, wb_clip_len + 1);
	if(!p) return 0;
	memcpy(p, wb_clip, wb_clip_len); p[wb_clip_len] = 0;
	return (unsigned)p;
}
// ---- keyboard state ---------------------------------------------------------
static int STDCALL u_GetKeyboardState(unsigned char* st){
	memset(st, 0, 256);
	st[16] = (wb_mods & 1) ? 0x80 : 0;   // VK_SHIFT
	st[17] = (wb_mods & 2) ? 0x80 : 0;   // VK_CONTROL
	st[18] = (wb_mods & 4) ? 0x80 : 0;   // VK_MENU
	return 1;
}
static int STDCALL u_GetAsyncKeyState(int vk){
	if((vk == 16 && (wb_mods & 1)) || (vk == 17 && (wb_mods & 2)) ||
	   (vk == 18 && (wb_mods & 4)))
		return (short)0x8000;
	return 0;
}
static unsigned STDCALL u_GetKeyboardLayout(unsigned tid){ return 0x0409; }
static unsigned STDCALL u_MapVirtualKeyExA(unsigned c, unsigned mt, unsigned hkl){
	switch(mt){
	case 0: case 1: case 3: return c;          // VK<->VSC approx
	case 2:                                    // MAPVK_VK_TO_CHAR
		if(c >= 'A' && c <= 'Z') return c + 32;
		if(c >= '0' && c <= '9') return c;
		return 0;
	}
	return 0;
}
static unsigned STDCALL u_MapVirtualKeyExW(unsigned c, unsigned mt, unsigned hkl){
	return u_MapVirtualKeyExA(c, mt, hkl);
}
static int STDCALL u_ToAsciiEx(unsigned vk, unsigned scan,
	const unsigned char* st, unsigned short* out, unsigned flags, unsigned hkl){
	int sh = st ? (st[16] & 0x80) : (wb_mods & 1);
	unsigned c = 0;
	if(vk >= 'A' && vk <= 'Z') c = sh ? vk : vk + 32;
	else if(vk >= '0' && vk <= '9') c = sh ? ")!@#$%^&*("[vk - '0'] : vk;
	else if(vk >= 0x60 && vk <= 0x69) c = '0' + vk - 0x60;   // numpad
	else if(vk == 0x6A) c = '*'; else if(vk == 0x6B) c = '+';
	else if(vk == 0x6D) c = '-'; else if(vk == 0x6E) c = '.';
	else if(vk == 0x6F) c = '/';
	else if(vk == 32) c = ' ';
	else if(vk == 13) c = '\r';
	else if(vk == 9) c = '\t';
	else if(vk == 0xBA) c = sh ? ':' : ';';
	else if(vk == 0xBB) c = sh ? '+' : '=';
	else if(vk == 0xBC) c = sh ? '<' : ',';
	else if(vk == 0xBD) c = sh ? '_' : '-';
	else if(vk == 0xBE) c = sh ? '>' : '.';
	else if(vk == 0xBF) c = sh ? '?' : '/';
	else if(vk == 0xC0) c = sh ? '~' : '`';
	else if(vk == 0xDB) c = sh ? '{' : '[';
	else if(vk == 0xDC) c = sh ? '|' : '\\';
	else if(vk == 0xDD) c = sh ? '}' : ']';
	else if(vk == 0xDE) c = sh ? '"' : '\'';
	if(!c) return 0;
	*out = (unsigned short)c;
	return 1;
}
// ---- window misc ------------------------------------------------------------
static unsigned STDCALL u_GetParent(unsigned h){
	wb_win_t* w = wb_find(h);
	return (w && w->parent >= 0) ? wb_hwnd(&wb_win[w->parent]) : 0;
}
static unsigned STDCALL u_GetWindowLongA(unsigned h, int idx){
	wb_win_t* w = wb_find(h);
	if(!w) return 0;
	switch(idx){
	case -4:  return w->wndproc;
	case -16: return w->style;
	case -20: return w->exstyle;
	case -12: return w->menu;
	case -21: case 0: return w->udata;
	default:  return 0;
	}
}
static unsigned STDCALL u_GetWindowLongW(unsigned h, int idx){
	return u_GetWindowLongA(h, idx);
}
static int STDCALL u_GetClassNameA(unsigned h, char* b, int n){
	wb_win_t* w = wb_find(h);
	if(!w || w->cls < 0 || !b || n <= 0) return 0;
	snprintf(b, n, "%s", wb_cls[w->cls].name);
	return (int)strlen(b);
}
static int STDCALL u_IsWindowEnabled(unsigned h){
	wb_win_t* w = wb_find(h);
	return w ? !(w->style & 0x08000000 /*WS_DISABLED*/) : 0;
}
static unsigned STDCALL u_SendDlgItemMessageA(unsigned dlg, int id,
	unsigned msg, unsigned wp, unsigned lp);
static unsigned STDCALL u_SendDlgItemMessageW(unsigned dlg, int id,
	unsigned msg, unsigned wp, unsigned lp);
// DrawFrameControl: types DFC_CAPTION=1 DFC_MENU=2 DFC_SCROLL=3 DFC_BUTTON=4;
// DFCS_PUSHED=0x200 DFCS_CHECKED=0x400 DFCS_INACTIVE=0x100. Draw a bevel box.
static int STDCALL u_DrawFrameControl(unsigned hdc, int* rc,
	unsigned type, unsigned st){
	if(!rc || (type & 0xFFFF) != 4) return 1;      // only buttons matter
	int x = rc[0], y = rc[1], w = rc[2] - x, h = rc[3] - y;
	unsigned base = (st & 0x400) ? 0xD0D0D0 : 0xF0F0F0;
	unsigned hi = 0xFFFFFF, mid = 0x808080, dk = 0x404040;
	if(st & 0x200){ unsigned t = hi; hi = dk; dk = t; }   // pushed flip
	wb_dc_fill(hdc, x, y, w, h, base);
	wb_dc_fill(hdc, x, y, w, 1, hi); wb_dc_fill(hdc, x, y, 1, h, hi);
	wb_dc_fill(hdc, x + w - 1, y, 1, h, dk);
	wb_dc_fill(hdc, x, y + h - 1, w, 1, dk);
	wb_dc_fill(hdc, x + w - 2, y + 1, 1, h - 2, mid);
	wb_dc_fill(hdc, x + 1, y + h - 2, w - 2, 1, mid);
	return 1;
}
static int STDCALL u_DrawStateA(unsigned hdc, unsigned br, unsigned proc,
	unsigned lp, unsigned wp, int x, int y, int w, int h, unsigned f){
	return 1;
}
// ---- profile strings (tiny in-memory "app|key" store) -----------------------
typedef struct { char a[24], k[24], v[96]; } wb_prof_t;
static wb_prof_t wb_prof[32];
static int STDCALL k_WriteProfileStringA(const char* a, const char* k,
	const char* v){
	if(!a || !k) return 0;
	for(unsigned i = 0; i < 32; i++)
		if(wb_prof[i].k[0] && !strcmp(wb_prof[i].a, a) &&
		   !strcmp(wb_prof[i].k, k)){
			if(v) snprintf(wb_prof[i].v, sizeof(wb_prof[i].v), "%s", v);
			else wb_prof[i].k[0] = 0;           // delete
			return 1;
		}
	if(!v) return 1;
	for(unsigned i = 0; i < 32; i++)
		if(!wb_prof[i].k[0]){
			snprintf(wb_prof[i].a, 24, "%s", a);
			snprintf(wb_prof[i].k, 24, "%s", k);
			snprintf(wb_prof[i].v, 96, "%s", v);
			return 1;
		}
	return 0;
}
static unsigned STDCALL k_GetProfileStringA(const char* a, const char* k,
	const char* def, char* out, unsigned n){
	if(!out || !n) return 0;
	const char* v = def ? def : "";
	if(a && k)
		for(unsigned i = 0; i < 32; i++)
			if(wb_prof[i].k[0] && !strcmp(wb_prof[i].a, a) &&
			   !strcmp(wb_prof[i].k, k)){ v = wb_prof[i].v; break; }
	snprintf(out, n, "%s", v);
	return strlen(out);
}
static int STDCALL k_GetStartupInfoA(void* si){
	memset(si, 0, 68); *(unsigned*)si = 68; return 1;
}
static unsigned STDCALL k_GlobalLock(unsigned h){ return h; }
static int STDCALL k_GlobalUnlock(unsigned h){ return 1; }
// ---- msvcrt extras ------------------------------------------------------------
static void* CDECL m__onexit(void* f){ return f; }   // registered, not run
static char* CDECL m__strupr(char* s){
	for(char* p = s; *p; p++) *p = (char)toupper((unsigned char)*p);
	return s;
}
static char* CDECL m__strlwr(char* s){
	for(char* p = s; *p; p++) *p = (char)tolower((unsigned char)*p);
	return s;
}
static void CDECL m__lock(int i){ (void)i; }
static void CDECL m__unlock(int i){ (void)i; }
// _spawnvp/_cwait — real child processes. .exe targets run under a fresh
// WINEBOX.ELF (same route as CreateProcess); anything else spawns directly
// (ELF apps are launchable on their own). _P_WAIT waits via SYS_WAIT;
// _P_NOWAIT returns the pid as the "handle"; _P_OVERLAY waits then exits
// with the child's status (the caller never returns, matching execvp).
static int wb_spawn_child(const char* name, const char* const* av){
	char args[512]; int o = 0;
	for(int i = 1; av && av[i] && o < (int)sizeof args - 2; i++){
		if(o) args[o++] = ' ';
		int al = (int)strlen(av[i]);
		if(o + al >= (int)sizeof args) break;
		memcpy(args + o, av[i], al); o += al;
	}
	args[o] = 0;
	int nl = (int)strlen(name);
	int is_exe = nl > 4 && !strcasecmp(name + nl - 4, ".exe");
	if(is_exe){
		char fspath[256], wargs[512];
		if(wb_pe_path(name, fspath, sizeof fspath) < 0){ w_errno_var = 2; return -1; }
		snprintf(wargs, sizeof wargs, "%s %s", fspath, args);
		return spawn("/APPS/WINEBOX.ELF", wargs);
	}
	int pid = spawn(name, args[0] ? args : 0);
	if(pid < 0){
		char cand[256];
		snprintf(cand, sizeof cand, "/APPS/%s", name);
		pid = spawn(cand, args[0] ? args : 0);
		if(pid < 0){
			snprintf(cand, sizeof cand, "/APPS/%s.ELF", name);
			pid = spawn(cand, args[0] ? args : 0);
		}
	}
	if(pid < 0) w_errno_var = 2;
	return pid;
}
static int CDECL m__spawnvp(int mode, const char* name, const char* const* av){
	if(!name || !*name){ w_errno_var = 22; return -1; }
	int pid = wb_spawn_child(name, av);
	if(pid < 0) return -1;
	if(mode == 1 || mode == 3 || mode == 4) return pid;   // _P_NOWAIT*/_P_DETACH
	int st = 0;
	while(waitpid(pid, &st, 0) == 0) __syscall1(SYS_PROCESS_SLEEP, 1);
	if(mode == 2) w_exit(st);                             // _P_OVERLAY
	return st;                                            // _P_WAIT
}
static int CDECL m__cwait(int* st, int pid, int action){
	(void)action;
	if(pid <= 0){ w_errno_var = 3; return -1; }
	int s = 0;
	while(waitpid(pid, &s, 0) == 0) __syscall1(SYS_PROCESS_SLEEP, 1);
	if(st) *st = s;
	return pid;
}
static char*    w_acmdln_v;              // _acmdln data export (char*)
static unsigned w_winmajor_v = 6;        // _winmajor data export
static int CDECL m_vsprintf(char* b, const char* f, void* ap){
	return vsnprintf(b, 0x100000, f, ap);
}
static int CDECL m_raise(int s){ return 0; }
// msvcrt ctype data: _ctype-style flag table, _pctype points past the -1 slot
static unsigned short wb_ctype[258];
static unsigned short* wb_pctype_ptr = wb_ctype + 1;   // _pctype is ushort**
static int wb_mb_cur_max = 1;
static void wb_ctype_init(void){
	wb_ctype[0] = 0;
	for(int c = 0; c <= 256; c++){
		unsigned f = 0;
		if(c <= 255){
			if(isupper(c)) f |= 0x01;
			if(islower(c)) f |= 0x02;
			if(isdigit(c)) f |= 0x04;
			if(isspace(c)) f |= 0x08;
			if(ispunct(c)) f |= 0x10;
			if(iscntrl(c)) f |= 0x20;
			if(c == ' ' || c == '\t') f |= 0x40;
			if(isxdigit(c)) f |= 0x80;
		}
		wb_ctype[c + 1] = (unsigned short)f;
	}
}
static int CDECL m__isctype(int c, unsigned mask){
	if(c < -1 || c > 255) return 0;
	return wb_ctype[c + 1] & mask;
}
// __dllonexit(fn, &start, &end): append fn to the crt onexit array
static void* CDECL m___dllonexit(void* f, void*** start, void*** end){
	if(start && end){
		unsigned n = (unsigned)(*end - *start);
		void** nt = realloc(*start, (n + 1) * sizeof(void*));
		if(nt){ nt[n] = f; *start = nt; *end = nt + n + 1; }
	}
	return f;
}
// minimal fscanf over MSFILE: %[l][d i u x o s c f e g n]
static int CDECL m_fscanf(MSFILE* f, const char* fmt, ...){
	void** ap = (void**)(&fmt + 1);
	int done = 0;
	while(*fmt){
		if(isspace((unsigned char)*fmt)){
			int c; while((c = w_fgetc(f)) != EOF && isspace(c));
			if(c != EOF) w_ungetc(c, f);
			fmt++; continue;
		}
		if(*fmt != '%'){
			int c = w_fgetc(f);
			if(c != (unsigned char)*fmt){ if(c != EOF) w_ungetc(c, f); break; }
			fmt++; continue;
		}
		fmt++;
		int suppress = 0, mod = 0;
		if(*fmt == '*'){ suppress = 1; fmt++; }
		unsigned width = 0;
		while(isdigit((unsigned char)*fmt)) width = width * 10 + (*fmt++ - '0');
		if(*fmt == 'l'){ if(*++fmt == 'l'){ fmt++; mod = 2; } else mod = 1; }
		else if(*fmt == 'h'){ fmt++; mod = 3; }
		else if(*fmt == 'I' && fmt[1] == '6' && fmt[2] == '4'){ fmt += 3; mod = 2; }
		int conv = *fmt++;
		if(!width) width = 1000000;
		if(conv != 'c' && conv != '[' && conv != 'n'){
			int c; while((c = w_fgetc(f)) != EOF && isspace(c));
			if(c != EOF) w_ungetc(c, f);
		}
		switch(conv){
		case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
			int c = w_fgetc(f), neg = 0; unsigned n = 0;
			if((c == '+' || c == '-') && n < width){ neg = c == '-'; n++; c = w_fgetc(f); }
			unsigned base = (conv == 'x' || conv == 'X') ? 16 : conv == 'o' ? 8 : 10;
			if(conv == 'i'){
				if(c == '0'){ c = w_fgetc(f); n++;
					if(c == 'x' || c == 'X'){ base = 16; c = w_fgetc(f); n++; }
					else base = 8;
				} else base = 10;
			}
			unsigned long long v = 0; int any = 0;
			while(c != EOF && n < width){
				int dg = c >= '0' && c <= '9' ? c - '0'
				       : c >= 'a' && c <= 'f' ? c - 'a' + 10
				       : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
				if(dg >= (int)base) break;
				v = v * base + (unsigned)dg; n++; any = 1; c = w_fgetc(f);
			}
			if(c != EOF) w_ungetc(c, f);
			if(!any) return done;
			if(!suppress){
				long long sv = neg ? -(long long)v : (long long)v;
				if(mod == 2) *(long long*)*ap = sv;
				else if(mod == 1) *(long*)*ap = (long)sv;
				else if(mod == 3) *(short*)*ap = (short)sv;
				else *(int*)*ap = (int)sv;
				ap++; done++;
			}
			break; }
		case 's': {
			char* o = suppress ? 0 : (char*)*ap; unsigned n = 0;
			int c = w_fgetc(f);
			while(c != EOF && n < width && !isspace(c)){
				if(o) o[n] = (char)c;
				n++; c = w_fgetc(f);
			}
			if(c != EOF) w_ungetc(c, f);
			if(!n) return done;
			if(o){ o[n] = 0; ap++; done++; }
			break; }
		case 'c': {
			unsigned n = width > 1000000 ? 1 : width;
			char* o = suppress ? 0 : (char*)*ap; unsigned got = 0;
			while(got < n){
				int c = w_fgetc(f);
				if(c == EOF) break;
				if(o) o[got] = (char)c;
				got++;
			}
			if(!got) return done;
			if(o){ ap++; done++; }
			break; }
		case 'f': case 'e': case 'g': {
			char buf[128]; unsigned n = 0; int c = w_fgetc(f);
			while(c != EOF && n < width && n < 127 &&
			      (isdigit(c) || c == '+' || c == '-' || c == '.' ||
			       c == 'e' || c == 'E')){
				buf[n++] = (char)c; c = w_fgetc(f);
			}
			if(c != EOF) w_ungetc(c, f);
			buf[n] = 0;
			if(!n) return done;
			if(!suppress){
				double dv = strtod(buf, 0);
				if(mod == 1) *(double*)*ap = dv;
				else *(float*)*ap = (float)dv;
				ap++; done++;
			}
			break; }
		case 'n':
			break;
		default:
			return done;
		}
	}
	return done;
}
// ---- kernel32 atom table -----------------------------------------------------
static char wb_atoms[64][32];
static unsigned STDCALL k_AddAtomA(const char* s){
	if(!s) return 0;
	for(unsigned i = 0; i < 64; i++)
		if(wb_atoms[i][0] && !strcmp(wb_atoms[i], s)) return 0xC000 + i;
	for(unsigned i = 0; i < 64; i++)
		if(!wb_atoms[i][0]){
			snprintf(wb_atoms[i], 32, "%s", s);
			return 0xC000 + i;
		}
	return 0;
}
static unsigned short STDCALL k_FindAtomA(const char* s){
	if(!s) return 0;
	for(unsigned i = 0; i < 64; i++)
		if(wb_atoms[i][0] && !strcmp(wb_atoms[i], s))
			return (unsigned short)(0xC000 + i);
	return 0;
}
static unsigned STDCALL k_GetAtomNameA(unsigned a, char* b, int n){
	if(a < 0xC000 || a >= 0xC040 || !wb_atoms[a - 0xC000][0] || !b || n <= 0)
		return 0;
	snprintf(b, n, "%s", wb_atoms[a - 0xC000]);
	return strlen(b);
}

// ---- dialog plumbing ------------------------------------------------------
// cycle focus to the next/prev child of dlg (skips STATIC)
// can this control take focus via Tab/arrows? skip static chrome;
// app-registered classes (cls<0 or non-builtin) count as focusable
static int wb_dlg_tabstop(wb_win_t* c){
	if(c->cls < 0) return 1;
	const char* nm = wb_cls[c->cls].name;
	if(!strcmp(nm, "STATIC") || !strcmp(nm, "SCROLLBAR") ||
	   !strcmp(nm, "msctls_statusbar32") || !strcmp(nm, "ToolbarWindow32"))
		return 0;
	return 1;
}
static void wb_dlg_cycle(wb_win_t* d, int dir){
	int di = (int)(d - wb_win);
	int n = 0, kids[WB_MAXWIN], cur = -1, any_ts = 0;
	for(int i = 0; i < WB_MAXWIN; i++){
		wb_win_t* c = &wb_win[i];
		if(c->used && c->parent == di && wb_dlg_tabstop(c) &&
		   (c->style & 0x10000 /*WS_TABSTOP*/))
			any_ts = 1;
	}
	for(int i = 0; i < WB_MAXWIN; i++){
		wb_win_t* c = &wb_win[i];
		if(c->used && c->parent == di && wb_dlg_tabstop(c) &&
		   (!any_ts || (c->style & 0x10000)))
			kids[n++] = i;
	}
	if(!n) return;
	for(int i = 0; i < n; i++)
		if(wb_hwnd(&wb_win[kids[i]]) == wb_focus_hwnd){ cur = i; break; }
	cur = (cur < 0) ? 0 : (cur + dir + n) % n;
	wb_focus_hwnd = wb_hwnd(&wb_win[kids[cur]]);
	wb_win[kids[cur]].need_paint = 1;
}
static int STDCALL u_IsDialogMessageA(unsigned dlg, unsigned* msg){
	wb_win_t* d = wb_find(dlg);
	if(!d || !msg) return 0;
	unsigned m = msg[1], vk = msg[2];
	if(m != 0x100 && m != 0x104) return 0;             // KEYDOWN/SYSKEYDOWN
	wb_win_t* fc = wb_find(wb_focus_hwnd);
	int dc = fc ? wb_call_wndproc(fc, 0x87, vk, (unsigned)msg) : 0;
	if(vk == 9){                                          // Tab
		if(dc & 0x02) return 0;                           // control wants tabs
		wb_dlg_cycle(d, (wb_mods & 1) ? -1 : 1);
		return 1;
	}
	if(vk == 13){                                         // Enter → focused btn/defid
		unsigned id = 1;
		if(fc && fc->parent >= 0 && fc->cls >= 0 &&
		   wb_cls[fc->cls].name[0] == 'B')
			id = fc->menu;                            // focused button
		else if(d->defid) id = d->defid;              // DM_SETDEFID default
		wb_post(wb_hwnd(d), 0x111, id, 0);
		return 1;
	}
	if(vk == 27){                                         // Esc → cancel
		wb_post(wb_hwnd(d), 0x111, 2, 0);
		return 1;
	}
	if(vk >= 37 && vk <= 40){                             // arrows
		if(dc & 0x01) return 0;                           // control wants them
		wb_dlg_cycle(d, (vk == 39 || vk == 40) ? 1 : -1);
		return 1;
	}
	if(vk == ' ' && fc && fc->parent >= 0 && fc->cls >= 0 &&
	   wb_cls[fc->cls].name[0] == 'B'){
		wb_post(wb_focus_hwnd, 0xF5 /*BM_CLICK*/, 0, 0);
		return 1;
	}
	return 0;
}
static unsigned STDCALL u_GetDlgItem(unsigned dlg, int id){
	wb_win_t* d = wb_find(dlg);
	if(!d) return 0;
	int di = (int)(d - wb_win);
	for(int i = 0; i < WB_MAXWIN; i++)
		if(wb_win[i].used && wb_win[i].parent == di &&
		   (int)wb_win[i].menu == id)
			return wb_hwnd(&wb_win[i]);
	return 0;
}
static unsigned STDCALL u_GetNextDlgTabItem(unsigned dlg, unsigned ctl, int prev){
	wb_win_t* d = wb_find(dlg);
	if(!d) return 0;
	int di = (int)(d - wb_win);
	int n = 0, kids[WB_MAXWIN], cur = 0, any_ts = 0;
	for(int i = 0; i < WB_MAXWIN; i++)
		if(wb_win[i].used && wb_win[i].parent == di &&
		   wb_dlg_tabstop(&wb_win[i]) && (wb_win[i].style & 0x10000))
			any_ts = 1;
	for(int i = 0; i < WB_MAXWIN; i++)
		if(wb_win[i].used && wb_win[i].parent == di &&
		   wb_dlg_tabstop(&wb_win[i]) &&
		   (!any_ts || (wb_win[i].style & 0x10000)))
			kids[n++] = i;
	if(!n) return 0;
	if(ctl){
		for(int i = 0; i < n; i++)
			if(wb_hwnd(&wb_win[kids[i]]) == ctl){ cur = i; break; }
	}
	cur = (cur + (prev ? -1 : 1) + n) % n;
	return wb_hwnd(&wb_win[kids[cur]]);
}
static unsigned STDCALL u_SendDlgItemMessageA(unsigned dlg, int id,
		unsigned msg, unsigned wp, unsigned lp){
	wb_win_t* w = wb_find(u_GetDlgItem(dlg, id));
	return w ? (unsigned)wb_call_wndproc(w, msg, wp, lp) : 0;
}
static unsigned STDCALL u_SendDlgItemMessageW(unsigned dlg, int id,
		unsigned msg, unsigned wp, unsigned lp){
	wb_win_t* w = wb_find(u_GetDlgItem(dlg, id));
	if(w && msg == 0x0D /*WM_GETTEXT*/ &&
	   w->cls >= 0 && wb_cls[w->cls].builtin){
		char tb[512]; tb[0] = 0;
		wb_call_wndproc(w, msg, sizeof(tb) - 1, (unsigned)tb);
		return wb_a2w(tb, (unsigned short*)lp,
		              (int)wp > 0 ? wp : 0) - 1;
	}
	return w ? (unsigned)wb_call_wndproc(w, msg, wp,
	                                 wb_conv_lp_w(w, msg, lp)) : 0;
}
static int STDCALL u_GetDlgItemTextA(unsigned dlg, int id, char* b, unsigned n){
	return (int)u_SendDlgItemMessageA(dlg, id, 0x0D, n, (unsigned)b);
}
static int STDCALL u_SetDlgItemTextA(unsigned dlg, int id, const char* s){
	return (int)u_SendDlgItemMessageA(dlg, id, 0x0C, 0, (unsigned)s);
}
static unsigned STDCALL u_GetDlgItemInt(unsigned dlg, int id, int* err, int sgn){
	char b[32]; b[0] = 0;
	u_GetDlgItemTextA(dlg, id, b, sizeof(b));
	int v = atoi(b);
	if(err) *err = (b[0] != 0 && (v != 0 || b[0] == '0'));
	return (unsigned)v;
}
static int STDCALL u_SetDlgItemInt(unsigned dlg, int id, unsigned v, int sgn){
	char b[24];
	snprintf(b, sizeof(b), sgn ? "%d" : "%u", v);
	return u_SetDlgItemTextA(dlg, id, b);
}
static unsigned STDCALL u_CheckDlgButton(unsigned dlg, int id, unsigned st){
	return u_SendDlgItemMessageA(dlg, id, 0xF1 /*BM_SETCHECK*/, st, 0);
}
static unsigned STDCALL u_IsDlgButtonChecked(unsigned dlg, int id){
	return u_SendDlgItemMessageA(dlg, id, 0xF0 /*BM_GETCHECK*/, 0, 0);
}

// ---- font metrics (fixed 8x10 cell) ---------------------------------------
static int STDCALL g_GetTextMetricsA(unsigned dc, void* tm){
	unsigned* u = (unsigned*)tm;
	memset(tm, 0, 56);
	u[0] = 12; u[1] = 10; u[2] = 2;             // height, ascent, descent
	u[3] = 2;                                    // internal leading
	u[5] = 8; u[6] = 8;                          // ave/max char width
	return 1;
}
static int STDCALL g_GetTextExtentPoint32A(unsigned dc, const char* s,
                                           int len, void* ptp);
static int STDCALL g_GetCharWidthA(unsigned dc, unsigned a, unsigned b,
                                   void* out){
	unsigned* u = (unsigned*)out;
	for(unsigned i = a; i <= b && i - a < 256; i++) u[i - a] = 8;
	return 1;
}
static unsigned STDCALL u_GetDialogBaseUnits(void){ return 0x00100008; }

// ---- RT_DIALOG template engine ---------------------------------------------
// All reads bounded by [p, lim); returns partial hwnd or 0 on violation.
static const unsigned char* wb_dlg_skipres(const unsigned char* s,
                                           const unsigned char* lim){
	if(s + 4 > lim) return 0;
	if(*(const unsigned short*)s == 0xFFFF) return s + 4;
	while(s + 2 <= lim && *(const unsigned short*)s) s += 2;
	return s + 2 <= lim ? s + 2 : 0;
}
static unsigned wb_dlg_create(const void* tmpl, unsigned tsz,
                              unsigned parent, unsigned dlgproc,
                              unsigned initp){
	const unsigned char* p = (const unsigned char*)tmpl;
	const unsigned char* lim = p + tsz;
	if(tsz < 18) return 0;
	int ex = (*(const unsigned short*)p == 1 &&
	          *(const unsigned short*)(p + 2) == 0xFFFF);
	unsigned style, exstyle, nitems;
	int x, y, cx, cy;
	const unsigned char* q;
	if(ex){
		if(tsz < 26) return 0;
		style = *(const unsigned*)(p + 12);
		exstyle = *(const unsigned*)(p + 8);
		nitems = *(const unsigned short*)(p + 16);
		x = *(const short*)(p+18); y = *(const short*)(p+20);
		cx = *(const short*)(p+22); cy = *(const short*)(p+24);
		q = p + 26;
	} else {
		style = *(const unsigned*)p;
		exstyle = *(const unsigned*)(p + 4);
		nitems = *(const unsigned short*)(p + 8);
		x = *(const short*)(p+10); y = *(const short*)(p+12);
		cx = *(const short*)(p+14); cy = *(const short*)(p+16);
		q = p + 18;
	}
	if(!(q = wb_dlg_skipres(q, lim))) return 0;   // menu
	if(!(q = wb_dlg_skipres(q, lim))) return 0;   // class
	char dtitle[64]; dtitle[0] = 0;
	if(q + 2 > lim) return 0;
	if(*(const unsigned short*)q != 0xFFFF){
		int k = 0;
		while(q + 2 <= lim && *(const unsigned short*)q){
			if(k < 62) dtitle[k++] = (char)*(const unsigned short*)q;
			q += 2;
		}
		if(q + 2 > lim) return 0;
		dtitle[k] = 0; q += 2;
	} else q = wb_dlg_skipres(q, lim);
	if(!q) return 0;
	if(style & 0x40 /*DS_SETFONT*/){
		if(q + 2 > lim) return 0;
		q += 2;                                   // point size
		if(ex){ if(q + 4 > lim) return 0; q += 4; }  // weight,italic,charset
		while(q + 2 <= lim && *(const unsigned short*)q) q += 2;
		if(q + 2 > lim) return 0;
		q += 2;
	}
	unsigned hwnd = u_CreateWindowExA(exstyle, 0,
		dtitle[0] ? dtitle : "dlg",
		(style | 0x00C00000 /*WS_CAPTION*/ | 0x10000000) & ~0xC3u,
		x * 2, y * 2, cx * 2, cy * 2, parent, 0, 0, 0);
	if(!hwnd) return 0;
	wb_win_t* dw = wb_find(hwnd);
	dw->wndproc = dlgproc; dw->dlgproc = dlgproc;
	for(unsigned i = 0; i < nitems; i++){
		q = p + (((unsigned)(q - p) + 3) & ~3u);
		if(q >= lim) return hwnd;                 // items ran out early
		unsigned istyle, iex;
		int ix, iy, icx, icy, iid;
		if(ex){
			if(q + 24 > lim) return hwnd;
			q += 4;
			iex = *(const unsigned*)q; istyle = *(const unsigned*)(q+4);
			ix = *(const short*)(q+8); iy = *(const short*)(q+10);
			icx = *(const short*)(q+12); icy = *(const short*)(q+14);
			iid = (int)(*(const unsigned*)(q+16) & 0xFFFF);
			q += 20;
		} else {
			if(q + 18 > lim) return hwnd;
			istyle = *(const unsigned*)q; iex = *(const unsigned*)(q+4);
			ix = *(const short*)(q+8); iy = *(const short*)(q+10);
			icx = *(const short*)(q+12); icy = *(const short*)(q+14);
			iid = *(const unsigned short*)(q+16);
			q += 18;
		}
		if(q + 4 > lim) return hwnd;
		const char* cn = "STATIC";
		char cbuf[32], tbuf[64];
		if(*(const unsigned short*)q == 0xFFFF){
			static const char* ac[6] = {"BUTTON","EDIT","STATIC",
				"LISTBOX","SCROLLBAR","COMBOBOX"};
			unsigned ord = *(const unsigned short*)(q+2);
			if(ord >= 0x80 && ord <= 0x85) cn = ac[ord - 0x80];
			q += 4;
		} else {
			int k = 0;
			while(q + 2 <= lim && *(const unsigned short*)q){
				if(k < 30) cbuf[k++] = (char)*(const unsigned short*)q;
				q += 2;
			}
			if(q + 2 > lim) return hwnd;
			cbuf[k] = 0; q += 2;
			cn = cbuf;
		}
		if(q + 2 > lim) return hwnd;
		tbuf[0] = 0;
		if(*(const unsigned short*)q == 0xFFFF){
			if(q + 4 > lim) return hwnd;
			snprintf(tbuf, 63, "#%u", *(const unsigned short*)(q+2));
			q += 4;
		} else {
			int k = 0;
			while(q + 2 <= lim && *(const unsigned short*)q){
				if(k < 60) tbuf[k++] = (char)*(const unsigned short*)q;
				q += 2;
			}
			if(q + 2 > lim) return hwnd;
			tbuf[k] = 0; q += 2;
		}
		if(q + 2 > lim) return hwnd;
		unsigned cd = *(const unsigned short*)q;
		q += 2;
		if(cd > (unsigned)(lim - q)) return hwnd;
		q += cd;
		unsigned ch = u_CreateWindowExA(iex, (unsigned)cn, tbuf,
			istyle | 0x40000000 /*WS_CHILD*/ | 0x10000000, ix * 2, iy * 2,
			icx * 2, icy * 2, hwnd, iid, 0, 0);
		if(ch && tbuf[0])
			wb_call_wndproc(wb_find(ch), 0x0C /*WM_SETTEXT*/,
			                0, (unsigned)tbuf);
	}
	return hwnd;
}
// Template size for Indirect callers: real alloc size if tracked,
// else a 64KB backstop (dialog templates are small).
static unsigned wb_dlg_tsize(const void* tmpl){
	unsigned n = wb_a_size((void*)tmpl);
	return n ? n : 65536;
}
static unsigned wb_dlg_modal(unsigned hwnd, unsigned initp){
	wb_win_t* w = wb_find(hwnd);
	if(!w) return 0;
	w->dlgdone = 0; w->dlgret = 0;
	wb_call_wndproc(w, 0x110 /*WM_INITDIALOG*/, 0, initp);
	w->need_paint = 1;
	while(!w->dlgdone && w->used){
		unsigned m[7];
		if(!wb_getmsg(m, 1, 1)){ w->dlgdone = 1; break; }
		if(u_IsDialogMessageA(hwnd, m)) continue;
		wb_win_t* t = wb_find(m[0]);
		if(t) wb_call_wndproc(t, m[1], m[2], m[3]);
	}
	return (unsigned)w->dlgret;
}
static int STDCALL u_DialogBoxIndirectParamA(unsigned tmpl, unsigned parent,
		unsigned proc, unsigned init){
	unsigned hwnd = wb_dlg_create((const void*)tmpl, wb_dlg_tsize((void*)tmpl),
	                              parent, proc, init);
	return hwnd ? (int)wb_dlg_modal(hwnd, init) : -1;
}
static int STDCALL u_DialogBoxParamA(unsigned inst, unsigned name,
		unsigned parent, unsigned proc, unsigned init){
	unsigned dva, sz;
	if(!wb_res_get(5 /*RT_DIALOG*/, name, &dva, &sz)) return -1;
	unsigned hwnd = wb_dlg_create(wb_resptr(dva), sz, parent, proc, init);
	return hwnd ? (int)wb_dlg_modal(hwnd, init) : -1;
}
static unsigned STDCALL u_CreateDialogIndirectParamA(unsigned tmpl,
		unsigned parent, unsigned proc, unsigned init){
	unsigned hwnd = wb_dlg_create((const void*)tmpl, wb_dlg_tsize((void*)tmpl),
	                              parent, proc, init);
	wb_win_t* w = wb_find(hwnd);
	if(w) wb_call_wndproc(w, 0x110, 0, init);
	return hwnd;
}
static unsigned u_CreateDialogIndirectParamA_(unsigned tmpl, unsigned tsz,
		unsigned parent, unsigned proc, unsigned init){
	unsigned hwnd = wb_dlg_create((const void*)tmpl, tsz, parent, proc, init);
	wb_win_t* w = wb_find(hwnd);
	if(w) wb_call_wndproc(w, 0x110, 0, init);
	return hwnd;
}
static unsigned STDCALL u_CreateDialogParamA(unsigned inst, unsigned name,
		unsigned parent, unsigned proc, unsigned init){
	unsigned dva, sz;
	if(!wb_res_get(5, name, &dva, &sz)) return 0;
	return u_CreateDialogIndirectParamA_((unsigned)wb_resptr(dva), sz,
	                                     parent, proc, init);
}
static int STDCALL u_EndDialog(unsigned dlg, int r){
	wb_win_t* w = wb_find(dlg);
	if(w){ w->dlgdone = 1; w->dlgret = r; }
	return 1;
}
static int STDCALL u_GetDlgCtrlID(unsigned hwnd){
	wb_win_t* w = wb_find(hwnd);
	return (w && w->parent >= 0) ? (int)w->menu : 0;
}
static int STDCALL u_MessageBoxA(unsigned parent, const char* text,
        const char* title, unsigned type){
	printf("MSGBOX: %s: %s\n", title ? title : "", text ? text : "");
	return 1;                                    // IDOK default
}

// menus — flat in-memory objects; bar drawn at top of client area
static unsigned STDCALL u_CreateMenu(void){
	for(int i = 0; i < 8; i++)
		if(!wb_menu[i].used){ wb_menu[i].used = 1; wb_menu[i].n = 0; return wb_mhandle(&wb_menu[i]); }
	return 0;
}
static unsigned STDCALL u_CreatePopupMenu(void){ return u_CreateMenu(); }
static int STDCALL u_AppendMenuA(unsigned m, unsigned fl, unsigned id, const char* s){
	wb_menu_t* mm = wb_mfind(m);
	if(!mm || mm->n >= 16) return 0;
	unsigned k = mm->n++;
	mm->it[k].id = 0; mm->it[k].sub = 0; mm->it[k].fl = 0;
	if(fl & 0x800){ mm->it[k].fl = 1; return 1; }  // MF_SEPARATOR
	if(fl & 0x10) mm->it[k].sub = id;              // MF_POPUP: id = hSubMenu
	else          mm->it[k].id = id;
	if(fl & 3) mm->it[k].fl |= 2;                  // GRAYED/DISABLED
	if(fl & 8) mm->it[k].fl |= 4;                  // CHECKED
	strncpy(mm->it[k].str, s ? s : "?", 23);
	return 1;
}
static int STDCALL u_AppendMenuW(unsigned m, unsigned fl, unsigned id,
                                 const unsigned short* s){
	char tb[64];
	return u_AppendMenuA(m, fl, id, s ? wb_w2a(s, tb, sizeof(tb)) : 0);
}
static int STDCALL u_SetMenu(unsigned hwnd, unsigned m){
	wb_win_t* w = wb_find(hwnd);
	if(!w) return 0;
	w->menu = m;
	w->need_paint = 1;
	return 1;
}
static unsigned STDCALL u_GetMenu(unsigned hwnd){
	wb_win_t* w = wb_find(hwnd);
	return w ? w->menu : 0;
}
static unsigned STDCALL u_GetSubMenu(unsigned m, int i){
	wb_menu_t* mm = wb_mfind(m);
	return (mm && i >= 0 && i < (int)mm->n) ? mm->it[i].sub : 0;
}
static int STDCALL u_DestroyMenu(unsigned m){
	wb_menu_t* mm = wb_mfind(m);
	if(mm) mm->used = 0;
	return 1;
}
// EnableMenuItem/CheckMenuItem — find by position (MF_BYPOSITION) or command id
static int wb_menu_item_op(unsigned m, unsigned id, unsigned fl,
                           unsigned setf, unsigned clrf){
	wb_menu_t* mm = wb_mfind(m);
	if(!mm) return -1;
	if(fl & 0x400){                               // MF_BYPOSITION
		if(id >= mm->n) return -1;
		mm->it[id].fl = (mm->it[id].fl | setf) & ~clrf;
		return 0;
	}
	for(unsigned i = 0; i < mm->n; i++)
		if(mm->it[i].id == id && mm->it[i].id){
			mm->it[i].fl = (mm->it[i].fl | setf) & ~clrf;
			return 0;
		}
	return -1;
}
static int STDCALL u_EnableMenuItem(unsigned m, unsigned id, unsigned fl){
	int gray = (fl & 3) ? 2 : 0;
	return wb_menu_item_op(m, id, fl, gray, 2) == 0;
}
static int STDCALL u_CheckMenuItem(unsigned m, unsigned id, unsigned fl){
	int chk = (fl & 8) ? 4 : 0;
	return wb_menu_item_op(m, id, fl, chk, 4) == 0;
}
static unsigned STDCALL u_GetMenuItemID(unsigned m, int i){
	wb_menu_t* mm = wb_mfind(m);
	return (mm && i >= 0 && i < (int)mm->n) ? mm->it[i].id : (unsigned)-1;
}
static int STDCALL u_GetMenuItemCount(unsigned m){
	wb_menu_t* mm = wb_mfind(m);
	return mm ? (int)mm->n : -1;
}
// index of `id` in mm honoring BYPOSITION, or -1
static int wb_menu_idx(unsigned m, unsigned id, unsigned fl){
	wb_menu_t* mm = wb_mfind(m);
	if(!mm) return -1;
	if(fl & 0x400) return id < mm->n ? (int)id : -1;   // MF_BYPOSITION
	for(unsigned i = 0; i < mm->n; i++)
		if(mm->it[i].id == id && mm->it[i].id) return (int)i;
	return -1;
}
static int STDCALL u_InsertMenuA(unsigned m, unsigned pos, unsigned fl,
                                 unsigned id, const char* s){
	wb_menu_t* mm = wb_mfind(m);
	if(!mm || mm->n >= 16) return 0;
	int at = (fl & 0x400) ? (int)pos : wb_menu_idx(m, pos, 0);
	if(at < 0) at = (int)mm->n;
	memmove(&mm->it[at + 1], &mm->it[at],
	        (mm->n - at) * sizeof(mm->it[0]));
	mm->n++;
	mm->it[at].id = 0; mm->it[at].sub = 0; mm->it[at].fl = 0;
	if(fl & 0x800){ mm->it[at].fl = 1; return 1; }
	if(fl & 0x10) mm->it[at].sub = id; else mm->it[at].id = id;
	if(fl & 3) mm->it[at].fl |= 2;
	if(fl & 8) mm->it[at].fl |= 4;
	strncpy(mm->it[at].str, s ? s : "?", 23);
	return 1;
}
static int STDCALL u_InsertMenuW(unsigned m, unsigned pos, unsigned fl,
                                 unsigned id, const unsigned short* s){
	char tb[64];
	return u_InsertMenuA(m, pos, fl, id, s ? wb_w2a(s, tb, sizeof(tb)) : 0);
}
static int STDCALL u_RemoveMenu(unsigned m, unsigned id, unsigned fl){
	wb_menu_t* mm = wb_mfind(m);
	int i = wb_menu_idx(m, id, fl);
	if(!mm || i < 0) return 0;
	memmove(&mm->it[i], &mm->it[i + 1],
	        (mm->n - i - 1) * sizeof(mm->it[0]));
	mm->n--;
	return 1;
}
static int STDCALL u_DeleteMenu(unsigned m, unsigned id, unsigned fl){
	return u_RemoveMenu(m, id, fl);
}
static int STDCALL u_ModifyMenuA(unsigned m, unsigned pos, unsigned fl,
                                 unsigned id, const char* s){
	int i = wb_menu_idx(m, pos, fl);
	wb_menu_t* mm = wb_mfind(m);
	if(!mm || i < 0) return 0;
	mm->it[i].fl &= ~7;
	if(fl & 0x10) mm->it[i].sub = id; else mm->it[i].id = id;
	if(fl & 0x800) mm->it[i].fl |= 1;
	if(fl & 3) mm->it[i].fl |= 2;
	if(fl & 8) mm->it[i].fl |= 4;
	if(s) strncpy(mm->it[i].str, s, 23);
	return 1;
}
static int STDCALL u_ModifyMenuW(unsigned m, unsigned pos, unsigned fl,
                                 unsigned id, const unsigned short* s){
	char tb[64];
	return u_ModifyMenuA(m, pos, fl, id, s ? wb_w2a(s, tb, sizeof(tb)) : 0);
}
static int STDCALL u_GetMenuStringA(unsigned m, unsigned id, char* b,
                                    int n, unsigned fl){
	int i = wb_menu_idx(m, id, fl);
	wb_menu_t* mm = wb_mfind(m);
	if(!mm || i < 0 || !b || n <= 0) return 0;
	int l = (int)strlen(mm->it[i].str);
	if(l >= n) l = n - 1;
	memcpy(b, mm->it[i].str, l); b[l] = 0;
	return l;
}
static int STDCALL u_GetMenuStringW(unsigned m, unsigned id,
                                    unsigned short* b, int n, unsigned fl){
	int i = wb_menu_idx(m, id, fl);
	wb_menu_t* mm = wb_mfind(m);
	if(!mm || i < 0 || !b || n <= 0) return 0;
	return (int)wb_a2w(mm->it[i].str, b, n) - 1;
}
static unsigned STDCALL u_GetMenuState(unsigned m, unsigned id, unsigned fl){
	int i = wb_menu_idx(m, id, fl);
	wb_menu_t* mm = wb_mfind(m);
	if(!mm || i < 0) return (unsigned)-1;
	unsigned r = 0;
	if(mm->it[i].fl & 1) r |= 0x800;                  // SEPARATOR
	if(mm->it[i].fl & 2) r |= 3;                      // GRAYED|DISABLED
	if(mm->it[i].fl & 4) r |= 8;                      // CHECKED
	if(mm->it[i].sub) r |= 0x10 | ((unsigned)mm->n << 8);
	return r;
}
static int STDCALL u_HiliteMenuItem(unsigned hwnd, unsigned m,
                                    unsigned i, unsigned fl){
	wb_win_t* w = wb_find(hwnd);
	if(w) wb_draw_menubar(w);
	return 1;
}
static unsigned STDCALL u_GetSystemMenu(unsigned hwnd, int rev){ return 0; }
// MENUITEMINFO{A,W}: cbSize,fMask,fType,fState,wID,hSubMenu,hbmpChecked,
//                    hbmpUnchecked,dwItemData,dwTypeData,cch,hbmpItem
static int STDCALL u_SetMenuItemInfoA(unsigned m, unsigned id, int bypos,
                                      const void* mii){
	int i = wb_menu_idx(m, id, bypos ? 0x400 : 0);
	wb_menu_t* mm = wb_mfind(m);
	const unsigned* p = (const unsigned*)mii;
	if(!mm || i < 0) return 0;
	unsigned mask = p[1];
	if(mask & 0x02){                                   // MIIM_STATE
		unsigned st = p[3];
		mm->it[i].fl &= ~6;
		if(st & 3) mm->it[i].fl |= 2;                  // GRAYED/DISABLED
		if(st & 8) mm->it[i].fl |= 4;                  // CHECKED
	}
	if(mask & 0x10) mm->it[i].id = p[4];               // MIIM_ID
	if(mask & 0x04) mm->it[i].sub = p[5];              // MIIM_SUBMENU
	if(mask & 0x40 && p[9])                            // MIIM_TYPE/string
		strncpy(mm->it[i].str, (const char*)p[9], 23);
	return 1;
}
static int STDCALL u_SetMenuItemInfoW(unsigned m, unsigned id, int bypos,
                                      const void* mii){
	const unsigned* p = (const unsigned*)mii;
	if(p[1] & 0x40 && p[9]){
		char tb[64];
		wb_w2a((const unsigned short*)p[9], tb, sizeof(tb));
		unsigned tmp[13];
		memcpy(tmp, p, sizeof(tmp));
		tmp[9] = (unsigned)tb;
		return u_SetMenuItemInfoA(m, id, bypos, tmp);
	}
	return u_SetMenuItemInfoA(m, id, bypos, mii);
}
static int STDCALL u_GetMenuItemInfoA(unsigned m, unsigned id, int bypos,
                                      void* mii){
	int i = wb_menu_idx(m, id, bypos ? 0x400 : 0);
	wb_menu_t* mm = wb_mfind(m);
	unsigned* p = (unsigned*)mii;
	if(!mm || i < 0) return 0;
	unsigned mask = p[1];
	if(mask & 1)   p[2] = (mm->it[i].fl & 1) ? 0x800 : 0;  // MIIM_TYPE
	if(mask & 2)   p[3] = ((mm->it[i].fl & 2) ? 3 : 0)
	                    | ((mm->it[i].fl & 4) ? 8 : 0);
	if(mask & 0x10) p[4] = mm->it[i].id;
	if(mask & 4)   p[5] = mm->it[i].sub;
	if((mask & 1) && p[9] && p[10]){
		int l = (int)strlen(mm->it[i].str);
		if((unsigned)l >= p[10]) l = (int)p[10] - 1;
		memcpy((char*)p[9], mm->it[i].str, l);
		((char*)p[9])[l] = 0;
		p[10] = l;
	}
	return 1;
}
static int STDCALL u_GetMenuItemInfoW(unsigned m, unsigned id, int bypos,
                                      void* mii){
	unsigned* p = (unsigned*)mii;
	unsigned mask = p[1];
	int r = u_GetMenuItemInfoA(m, id, bypos, mii);
	if(r && (mask & 1) && p[9] && p[10]){              // widen string back
		char tb[64];
		strncpy(tb, (char*)p[9], 63); tb[63] = 0;
		p[10] = wb_a2w(tb, (unsigned short*)p[9], p[10] + 1) - 1;
	}
	return r;
}
static int STDCALL u_InsertMenuItemA(unsigned m, unsigned id, int bypos,
                                     const void* mii){
	const unsigned* p = (const unsigned*)mii;
	return u_InsertMenuA(m, id,
	                     (bypos ? 0x400 : 0) | (p[1] & 4 ? 0x10 : 0) |
	                     ((p[2] & 0x800) ? 0x800 : 0),
	                     (p[1] & 4) ? p[5] : p[4],
	                     (const char*)p[9]);
}
static int STDCALL u_InsertMenuItemW(unsigned m, unsigned id, int bypos,
                                     const void* mii){
	const unsigned* p = (const unsigned*)mii;
	char tb[64];
	unsigned ustr = 0;
	if(p[9]){ wb_w2a((const unsigned short*)p[9], tb, 64); ustr = (unsigned)tb; }
	unsigned tmp[13];
	memcpy(tmp, p, sizeof(tmp));
	tmp[9] = ustr;
	return u_InsertMenuItemA(m, id, bypos, tmp);
}
static int STDCALL u_SetMenuDefaultItem(unsigned m, unsigned id, unsigned fl){
	return 1;
}
static unsigned STDCALL u_GetMenuDefaultItem(unsigned m, int bypos,
                                           unsigned fl){ return (unsigned)-1; }
static void wb_draw_menubar(wb_win_t* w){
	wb_menu_t* mm = wb_mfind(w->menu);
	if(!mm || !w->handle) return;
	wb_native_fill(w->handle, 0, 0, w->w, WB_MENUH, 0xE8E8E8);
	wb_native_fill(w->handle, 0, WB_MENUH - 1, w->w, 1, 0x909090);
	int x = 6;
	for(unsigned i = 0; i < mm->n; i++){
		char buf[24];
		wb_mstrip(mm->it[i].str, buf);
		int iw = wb_bar_iw(mm->it[i].str);
		if(wb_dd.owner == wb_hwnd(w) && wb_dd.bar == (int)i){
			wb_native_fill(w->handle, x - 4, 1, iw - 8, WB_MENUH - 2, 0x3465A4);
			wb_native_text(w->handle, x, 4, buf, 0xFFFFFF);
		} else {
			wb_native_text(w->handle, x, 4, buf,
			               mm->it[i].fl & 2 ? 0x909090 : 0);
		}
		x += iw;
	}
}
static int STDCALL u_DrawMenuBar(unsigned hwnd){
	wb_win_t* w = wb_find(hwnd);
	if(w) wb_draw_menubar(w);
	return 1;
}
// TrackPopupMenu — modal popup at client coords; returns the chosen cmd id.
static int STDCALL u_TrackPopupMenu(unsigned m, unsigned fl, int x, int y,
                                  int r, unsigned hwnd, unsigned rcb){
	wb_win_t* w = wb_find(hwnd);
	wb_win_t* top = wb_top(w, 0, 0);
	wb_menu_t* sm = wb_mfind(m);
	if(!top || !sm || !sm->n) return 0;
	unsigned mw = 4;
	for(unsigned i = 0; i < sm->n; i++){
		unsigned l = (unsigned)wb_mlen(sm->it[i].str) * 8;
		if(l > mw) mw = l;
	}
	wb_dd.owner = wb_hwnd(top); wb_dd.bar = -2; wb_dd.sub = m;
	wb_dd.sel = -1; wb_dd.sel_id = 0;
	wb_dd.px = x; wb_dd.py = y;
	wb_dd.pw = (int)mw + 36; wb_dd.ph = (int)sm->n * WB_DDH + 6;
	if(wb_dd.px + wb_dd.pw > top->w) wb_dd.px = top->w - wb_dd.pw;
	if(wb_dd.py + wb_dd.ph > top->h) wb_dd.py = top->h - wb_dd.ph;
	wb_draw_dropdown(top);
#ifndef WINBOX_HOST
	while(wb_dd.bar == -2){                       // modal until select/dismiss
		wb_pump_native();
		__syscall1(W32_SC_SLEEP, 1);
	}
#endif
	return (int)wb_dd.sel_id;
}
static unsigned STDCALL u_SetFocus(unsigned hwnd){ return wb_set_focus(hwnd); }
static unsigned STDCALL u_GetFocus(void){ return wb_focus_hwnd; }
static unsigned STDCALL u_SetCapture(unsigned hwnd){
	unsigned old = wb_capture ? wb_hwnd(wb_capture) : 0;
	wb_capture = wb_find(hwnd);
	return old;
}
static int STDCALL u_ReleaseCapture(void){ wb_capture = 0; return 1; }
static unsigned STDCALL u_GetCapture(void){
	return wb_capture ? wb_hwnd(wb_capture) : 0;
}

// ws2_32 — real sockets over the SYS_SOCK_* kernel calls. Kernel fd numbers
// double as SOCKET handles; the kernel fds carry no O_NONBLOCK flag, so
// FIONBIO state is tracked here per handle.
static int wsa_last_err;
static unsigned char wsock_fl[64];            // bit0 = nonblocking (FIONBIO)

static int s_err(int e){                       // kernel -errno -> WSA code
	switch(-e){
	case 11:  return 10035;                    // EAGAIN  -> WSAEWOULDBLOCK
	case 111: return 10061;                    // ECONNREFUSED
	case 107: return 10057;                    // ENOTCONN
	case 32:  return 10054;                    // EPIPE   -> WSAECONNRESET
	case 9:   return 10038;                    // EBADF   -> WSAENOTSOCK
	case 2:   return 11001;                    // ENOENT  -> WSAHOST_NOT_FOUND
	case 97:  return 10047;                    // EAFNOSUPPORT
	case 98:  return 10048;                    // EADDRINUSE
	case 105: return 10055;                    // ENOBUFS
	default:  return 10022;                    // EINVAL
	}
}
static int s_fail(int e){ wsa_last_err = s_err(e); return -1; }
static unsigned s_fails(int e){ wsa_last_err = s_err(e); return (unsigned)-1; }
static int s_nb(unsigned fd){ return fd < 64 && (wsock_fl[fd] & 1); }
static void wsa_yield(void){ __syscall1(SYS_PROCESS_YIELD, 0); }

static int STDCALL s_WSAStartup(unsigned v, void* d){
	memset(d, 0, 400);
	*(unsigned short*)d = 0x0202;              // wVersion
	*(unsigned short*)((char*)d + 2) = 0x0202; // wHighVersion
	wsa_last_err = 0;
	return 0;
}
static int STDCALL s_WSACleanup(void){ return 0; }
static unsigned STDCALL s_WSASocketA(int af, int t, int p, void* i, unsigned g, unsigned f);
static int STDCALL s_WSAGetLastError(void){ return wsa_last_err; }
static void STDCALL s_WSASetLastError(int e){ wsa_last_err = e; }
static int STDCALL s_WSAEventSelect(unsigned s, unsigned e, long m){ return -1; }
static int STDCALL s_WSAEnumNetworkEvents(unsigned s, unsigned e, void* n){ return -1; }
static unsigned STDCALL s___WSAFDIsSet(unsigned s, void* set){
	const unsigned* f = (const unsigned*)set;
	if(!f) return 0;
	for(unsigned i = 0; i < f[0] && i < 64; i++)
		if(f[i + 1] == s) return 1;
	return 0;
}
static unsigned STDCALL s_socket(int af, int t, int p){
	long r = (long)__syscall3(SYS_SOCK_SOCKET, (unsigned)af, (unsigned)t,
	                        (unsigned)p);
	if(r < 0) return s_fails((int)r);
	if(r < 64) wsock_fl[r] = 0;
	return (unsigned)r;
}
static unsigned STDCALL s_WSASocketA(int af, int t, int p, void* i, unsigned g, unsigned f){
	return s_socket(af, t, p);
}
static int STDCALL s_connect(unsigned fd, const void* sa, int len){
	for(int i = 0; i < 40000; i++){
		long r = (long)__syscall3(SYS_SOCK_CONNECT, fd, (unsigned)sa, 0);
		if(r == 0) return 0;
		if(r == -11){
			if(s_nb(fd)){ wsa_last_err = 10035; return -1; }
			wsa_yield(); continue;
		}
		return s_fail((int)r);
	}
	wsa_last_err = 10060;                      // WSAETIMEDOUT
	return -1;
}
static int STDCALL s_bind(unsigned fd, const void* sa, int len){
	long r = (long)__syscall3(SYS_SOCK_BIND, fd, (unsigned)sa, 0);
	return r < 0 ? s_fail((int)r) : 0;
}
static int STDCALL s_listen(unsigned fd, int backlog){
	long r = (long)__syscall3(SYS_SOCK_LISTEN, fd, (unsigned)backlog, 0);
	return r < 0 ? s_fail((int)r) : 0;
}
static unsigned STDCALL s_accept(unsigned fd, void* sa, int* len){
	for(int i = 0; i < 40000; i++){
		long r = (long)__syscall3(SYS_SOCK_ACCEPT, fd, 0, 0);
		if(r >= 0){
			if(r < 64) wsock_fl[r] = 0;
			if(sa) memset(sa, 0, len ? *len : 16);
			if(len) *len = 16;
			return (unsigned)r;
		}
		if(r == -11){
			if(s_nb(fd)){ wsa_last_err = 10035; return (unsigned)-1; }
			wsa_yield(); continue;
		}
		return s_fails((int)r);
	}
	wsa_last_err = 10060;
	return (unsigned)-1;
}
static int STDCALL s_send(unsigned fd, const void* buf, int len, int fl){
	for(int i = 0; i < 40000; i++){
		long r = (long)__syscall3(SYS_SOCK_SEND, fd, (unsigned)buf,
		                        (unsigned)len);
		if(r >= 0) return (int)r;
		if(r == -11){
			if(s_nb(fd)){ wsa_last_err = 10035; return -1; }
			wsa_yield(); continue;
		}
		return s_fail((int)r);
	}
	wsa_last_err = 10060;
	return -1;
}
static int STDCALL s_recv(unsigned fd, void* buf, int len, int fl){
	for(int i = 0; i < 40000; i++){
		long r = (long)__syscall3(SYS_SOCK_RECV, fd, (unsigned)buf,
		                        (unsigned)len);
		if(r >= 0) return (int)r;
		if(r == -11){
			if(s_nb(fd)){ wsa_last_err = 10035; return -1; }
			wsa_yield(); continue;
		}
		return s_fail((int)r);
	}
	wsa_last_err = 10060;
	return -1;
}
static int STDCALL s_sendto(unsigned fd, const void* buf, int len, int fl,
                            const void* to, int tl){
	long r = (long)__syscall5(SYS_SOCK_SENDTO, fd, (unsigned)buf,
	                        (unsigned)len, (unsigned)to, 0);
	return r < 0 ? s_fail((int)r) : (int)r;
}
static int STDCALL s_recvfrom(unsigned fd, void* buf, int len, int fl,
                              void* from, int* flen){
	for(int i = 0; i < 40000; i++){
		long r = (long)__syscall5(SYS_SOCK_RECVFROM, fd, (unsigned)buf,
		                        (unsigned)len, (unsigned)from, 0);
		if(r >= 0){ if(flen) *flen = 16; return (int)r; }
		if(r == -11){
			if(s_nb(fd)){ wsa_last_err = 10035; return -1; }
			wsa_yield(); continue;
		}
		return s_fail((int)r);
	}
	wsa_last_err = 10060;
	return -1;
}
static int STDCALL s_closesocket(unsigned fd){
	long r = (long)__syscall1(SYS_CLOSE, fd);
	if(fd < 64) wsock_fl[fd] = 0;
	return r < 0 ? s_fail((int)r) : 0;
}
static int STDCALL s_shutdown(unsigned fd, int how){
	long r = (long)__syscall3(SYS_SOCK_SHUTDOWN, fd, (unsigned)how, 0);
	return r < 0 ? s_fail((int)r) : 0;
}
// winsock fd_set: { unsigned count; SOCKET handles[64] } — kernel takes a
// 32-bit readiness bitmask, so translate both ways.
static void fdset_to_mask(void* set, unsigned* mask, unsigned* maxfd){
	*mask = 0;
	const unsigned* f = (const unsigned*)set;
	if(!f) return;
	for(unsigned i = 0; i < f[0] && i < 64; i++){
		unsigned h = f[i + 1];
		if(h < 32){ *mask |= 1u << h; if(h + 1 > *maxfd) *maxfd = h + 1; }
	}
}
static void mask_to_fdset(void* set, unsigned mask){
	if(!set) return;
	unsigned* f = (unsigned*)set;
	unsigned n = 0;
	for(unsigned i = 0; i < 32; i++)
		if(mask & (1u << i)) f[++n] = i;
	f[0] = n;
}
static int STDCALL s_select(int nfds, void* rfds, void* wfds, void* efds,
                            const void* tvp){
	unsigned rm, wm, mx = 0;
	fdset_to_mask(rfds, &rm, &mx);
	fdset_to_mask(wfds, &wm, &mx);
	unsigned end = ~0u;
	if(tvp){
		const unsigned* tv = (const unsigned*)tvp;
		unsigned ms = tv[0] * 1000u + tv[1] / 1000u;
		end = k_GetTickCount() + (ms ? ms : 1);
	}
	for(;;){
		unsigned r_out = rm, w_out = wm;
		long n = (long)__syscall3(SYS_SOCK_SELECT, mx, (unsigned)&r_out,
		                        (unsigned)&w_out);
		if(n > 0){
			mask_to_fdset(rfds, r_out);
			mask_to_fdset(wfds, w_out);
			mask_to_fdset(efds, 0);
			return (int)n;
		}
		if(n < 0 && n != -11) return s_fail((int)n);
		if(tvp && (int)(k_GetTickCount() - end) >= 0){
			mask_to_fdset(rfds, 0); mask_to_fdset(wfds, 0);
			mask_to_fdset(efds, 0);
			return 0;
		}
		wsa_yield();
	}
}
static int STDCALL s_ioctlsocket(unsigned fd, long cmd, unsigned* argp){
	switch((unsigned)cmd){
	case 0x8004667E:                           // FIONBIO
		if(fd < 64){
			if(argp && *argp) wsock_fl[fd] |= 1; else wsock_fl[fd] &= ~1;
		}
		return 0;
	case 0x4004667F: {                         // FIONREAD — approx via select
		unsigned m = 0, mx = 0;
		unsigned tmp[2] = { 1, fd };
		fdset_to_mask(tmp, &m, &mx);
		long n = (long)__syscall3(SYS_SOCK_SELECT, mx, (unsigned)&m, 0);
		if(argp) *argp = (n > 0 && (m & (1u << fd))) ? 1 : 0;
		return 0;
	}
	case 0x4004667D:                           // SIOCATMARK
		if(argp) *argp = 0;
		return 0;
	}
	return 0;
}
static int STDCALL s_setsockopt(unsigned fd, int lv, int op,
                                const void* v, int n){ return 0; }
static int STDCALL s_getsockopt(unsigned fd, int lv, int op,
                                void* v, int* n){
	if(v && n && *n >= 4) *(unsigned*)v = 0;
	return 0;
}
static int STDCALL s_getsockname(unsigned fd, void* sa, int* len){
	long r = (long)__syscall3(SYS_SOCK_GETNAME, fd, 0, (unsigned)sa);
	if(r < 0) return s_fail((int)r);
	if(len) *len = 16;
	return 0;
}
static int STDCALL s_getpeername(unsigned fd, void* sa, int* len){
	long r = (long)__syscall3(SYS_SOCK_GETNAME, fd, 1, (unsigned)sa);
	if(r < 0) return s_fail((int)r);
	if(len) *len = 16;
	return 0;
}
static int STDCALL s_gethostname(char* b, int n){
	const char* h = "GEMINI"; strncpy(b, h, n); if(n) b[n - 1] = 0; return 0;
}
typedef struct { char* name; char** aliases; short atype, alen; char** alist; }
	wb_hostent_t;
static unsigned STDCALL s_inet_addr(const char* s);
static void* STDCALL s_gethostbyname(const char* name){
	static wb_hostent_t he;
	static char* al[2];
	static char* noalias[1];
	static unsigned ip;
	static char nm[128];
	if(!name) return 0;
	ip = s_inet_addr(name);              // dotted-quad resolves locally
	if(ip != 0xFFFFFFFFu){
		strncpy(nm, name, 127); nm[127] = 0;
		he.name = nm; he.aliases = noalias; he.atype = 2; he.alen = 4;
		al[0] = (char*)&ip; al[1] = 0; he.alist = al;
		return &he;
	}
	for(int i = 0; i < 40000; i++){
		long r = (long)__syscall3(SYS_SOCK_DNS, (unsigned)name,
		                        (unsigned)&ip, 0);
		if(r == 0){
			strncpy(nm, name, 127); nm[127] = 0;
			he.name = nm; he.aliases = noalias; he.atype = 2; he.alen = 4;
			al[0] = (char*)&ip; al[1] = 0; he.alist = al;
			return &he;
		}
		if(r != -11){ wsa_last_err = s_err((int)r); return 0; }
		wsa_yield();
	}
	wsa_last_err = 10060;
	return 0;
}
static void* STDCALL s_gethostbyaddr(const void* a, int l, int t){ return 0; }
typedef struct { char* name; char** aliases; short port; char* proto; }
	wb_servent_t;
static void* STDCALL s_getservbyname(const char* name, const char* proto){
	static wb_servent_t se;
	static char nm[16], pr[8];
	struct { const char* n; unsigned short p; } t[] = {
		{"http", 80}, {"https", 443}, {"ftp", 21}, {"ftp-data", 20},
		{"domain", 53}, {"dns", 53}, {"gopher", 70}, {"telnet", 23},
		{"smtp", 25}, {"pop3", 110}, {"nntp", 119}, {0, 0}
	};
	if(!name) return 0;
	for(int i = 0; t[i].n; i++){
		if(!stricmp(name, t[i].n)){
			strncpy(nm, t[i].n, 15); nm[15] = 0;
			strncpy(pr, proto ? proto : "tcp", 7); pr[7] = 0;
			se.name = nm; se.aliases = 0;
			se.port = (short)((t[i].p >> 8) | ((t[i].p & 0xFF) << 8));
			se.proto = pr;
			return &se;
		}
	}
	return 0;
}
static void* STDCALL s_getservbyport(int port, const char* proto){
	static wb_servent_t se;
	static char nm[16], pr[8];
	unsigned p = (unsigned short)port;
	p = ((p & 0xFF) << 8) | (p >> 8);          // to host order
	const char* n = p == 80 ? "http" : p == 443 ? "https" :
	                p == 21 ? "ftp" : p == 53 ? "domain" : 0;
	if(!n) return 0;
	strncpy(nm, n, 15); nm[15] = 0;
	strncpy(pr, proto ? proto : "tcp", 7); pr[7] = 0;
	se.name = nm; se.aliases = 0; se.port = (short)port; se.proto = pr;
	return &se;
}
static unsigned STDCALL s_inet_addr(const char* s){
	unsigned a, b, c, d; char e;
	if(!s || sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &e) != 4)
		return 0xFFFFFFFFu;
	if(a > 255 || b > 255 || c > 255 || d > 255) return 0xFFFFFFFFu;
	return a | (b << 8) | (c << 16) | (d << 24);
}
static char* STDCALL s_inet_ntoa(unsigned in){
	static char b[16];
	snprintf(b, 16, "%u.%u.%u.%u", in & 255, (in >> 8) & 255,
	         (in >> 16) & 255, (in >> 24) & 255);
	return b;
}
static unsigned short STDCALL s_htons(unsigned short v){ return (v >> 8) | (v << 8); }
static unsigned STDCALL s_htonl(unsigned v){
	return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24);
}
static unsigned short STDCALL s_ntohs(unsigned short v){ return s_htons(v); }
static unsigned STDCALL s_ntohl(unsigned v){ return s_htonl(v); }
static int STDCALL s_sockfail(void){ return -1; }
/* getaddrinfo: node may be a dotted quad or hostname; hints->{flags,family,
   socktype,proto}. One 48-byte block per result: addrinfo[32] + sockaddr_in[16]
   so freeaddrinfo is a single free. */
static int STDCALL s_getaddrinfo(const char* node, const char* serv,
                                 const unsigned* hints, void** res){
	if(!res) return 10022;
	*res = 0;
	unsigned ip = 0;
	int fam = 2, st = 1, proto = 6;
	if(hints){
		if(hints[1] && hints[1] != 23) fam = hints[1];
		if(hints[2]) st = hints[2];
		if(hints[3]) proto = hints[3];
	}
	if(!node){
		ip = 0;                            // AI_PASSIVE-ish: 0.0.0.0
	} else {
		ip = s_inet_addr(node);
		if(ip == 0xFFFFFFFFu){
			int ok = 0;
			for(int i = 0; i < 40000; i++){
				long r = (long)__syscall3(SYS_SOCK_DNS, (unsigned)node,
				                        (unsigned)&ip, 0);
				if(r == 0){ ok = 1; break; }
				if(r != -11){ wsa_last_err = s_err((int)r); return 11001; }
				wsa_yield();
			}
			if(!ok){ wsa_last_err = 10060; return 11001; }
		}
	}
	unsigned short nport = 0;
	if(serv){
		int p = atoi(serv);
		if(p > 0) nport = s_htons((unsigned short)p);
		else {
			wb_servent_t* se = s_getservbyname(serv, proto == 17 ? "udp" : "tcp");
			if(se) nport = (unsigned short)se->port;
		}
	}
	unsigned* ai = (unsigned*)malloc(48);
	if(!ai){ wsa_last_err = 8; return 11004; }
	memset(ai, 0, 48);
	ai[1] = fam; ai[2] = st; ai[3] = proto;
	ai[4] = 16; ai[6] = (unsigned)(ai + 8);
	unsigned short* sa = (unsigned short*)(ai + 8);
	sa[0] = (unsigned short)fam;
	sa[1] = nport;
	((unsigned*)(ai + 8))[1] = ip;
	*res = ai;
	return 0;
}
static int STDCALL s_freeaddrinfo(void* ai){
	while(ai){
		unsigned* nxt = ((unsigned**)ai)[7];
		free(ai);
		ai = nxt;
	}
	return 0;
}
static int STDCALL s_getnameinfo(const void* sa, unsigned salen,
                                 char* host, unsigned hlen,
                                 char* serv, unsigned slen, int flags){
	const unsigned short* s = (const unsigned short*)sa;
	if(host && hlen){
		unsigned ip = ((const unsigned*)sa)[1];
		snprintf(host, hlen, "%u.%u.%u.%u", ip & 255, (ip >> 8) & 255,
		         (ip >> 16) & 255, (ip >> 24) & 255);
	}
	if(serv && slen)
		snprintf(serv, slen, "%u", (unsigned)s_ntohs(s[1]));
	return 0;
}

// ntdll forwards
static void* STDCALL n_RtlAllocateHeap(unsigned h, unsigned f, unsigned n){ return k_HeapAlloc(h, f, n); }
static int STDCALL n_RtlFreeHeap(unsigned h, unsigned f, void* p){ return k_HeapFree(h, f, p); }
static unsigned STDCALL n_RtlMultiByteToUnicodeN(unsigned short* d, unsigned dl, unsigned* res, const char* s, unsigned sl){
	unsigned i = 0;
	for(; i < sl && i * 2 < dl; i++) d[i] = (unsigned char)s[i];
	if(res)*res = i * 2;
	return 0;
}
static unsigned STDCALL n_RtlUnicodeToOemN(char* d, unsigned dl, unsigned* res, const unsigned short* s, unsigned sl){
	unsigned i = 0;
	for(; i * 2 < sl && i < dl; i++) d[i] = s[i] < 0x80 ? (char)s[i] : '?';
	if(res)*res = i;
	return 0;
}
static void STDCALL n_RtlNop(void){}
static void STDCALL n_AcquireSRWLockExclusive(void* p){}
static void STDCALL n_ReleaseSRWLockExclusive(void* p){}

// msvcrt
static void* CDECL m__errno(void){ return &w_errno_var; }
static void* CDECL m___p___argv(void){ return &w_argv; }
static void* CDECL m___p___initenv(void){ return &w_environ; }
static void* CDECL m___p__environ(void){ return &w_environ; }
static void* CDECL m___p___mb_cur_max(void){ return &w_mb_cur_max; }
static void* CDECL m___p__commode(void){ return &w_commode; }
static void* CDECL m___p__fmode(void){ return &w_fmode; }
static void* CDECL m___p__timezone(void){ return &w_timezone_v; }
static void* CDECL m___p__iob(void){ return w_iob; }
static int CDECL m___getmainargs(int* argc, char*** argv, char*** env, int wild, void* si){
	*argc = w_argc; *argv = w_argv; *env = w_environ;
	return 0;
}
static unsigned short** w_wargv;
static int CDECL m___wgetmainargs(int* argc, unsigned short*** argv, unsigned short*** env, int wild, void* si){
	*argc = w_argc;
	static unsigned short* args[64];
	static unsigned short strs[64][256];
	for(int i = 0; i < w_argc && i < 64; i++){
		int j = 0;
		while(w_argv[i][j] && j < 255){ strs[i][j] = (unsigned char)w_argv[i][j]; j++; }
		strs[i][j] = 0;
		args[i] = strs[i];
	}
	*argv = args;
	static unsigned short* envp2[2];
	static unsigned short ee[2];
	envp2[0] = ee; envp2[1] = 0;
	*env = envp2;
	return 0;
}
static void CDECL m___set_app_type(int t){}
static void CDECL m___setusermatherr(void* f){}
static int CDECL m__initterm(void** begin, void** end){
	for(void** p = begin; p < end; p++)
		if(*p) ((void(*)(void))*p)();
	return 0;
}
static void CDECL m__controlfp(unsigned n, unsigned m){}
static int CDECL m__XcptFilter(int code, void* p){ return 0; }
static void* CDECL m__except_handler4_common(void* a, void* b, void* c, void* d, void* e, void* f){ return 0; }
static void CDECL m__amsg_exit(int code){ w_exit(code); }
static void CDECL m__cexit(void){}
static void CDECL m_exit(int code){ w_exit((unsigned)code); }
static void CDECL m__exit(int code){ w_exit((unsigned)code); }
static void CDECL m_abort(void){ w_exit(134); }
static int CDECL m_atexit(void* f){ return 0; }
static void* CDECL m_signal(int sig, void* h){ return 0; }

static int CDECL m__open(const char* p, int flags, int mode){ return open(p, flags); }
static int CDECL m__close(int fd){ return close(fd); }
static int CDECL m__read(int fd, void* b, unsigned n){ return (int)read(fd, b, n); }
static int CDECL m__write(int fd, const void* b, unsigned n){ return (int)write(fd, b, n); }
static long long CDECL m__lseeki64(int fd, long long off, int whence){ return (long long)lseek(fd, (int)off, whence); }
static int CDECL m__lseek(int fd, int off, int whence){ return (int)lseek(fd, off, whence); }
static long long CDECL m__telli64(int fd){ return (long long)lseek(fd, 0, 1); }
static int CDECL m__isatty(int fd){ return fd <= 2; }
static int CDECL m__unlink(const char* p){ return unlink(p); }
static int CDECL m__mkdir(const char* p){ return mkdir(p, 0777); }
static int CDECL m__rmdir(const char* p){ return rmdir(p); }
static int CDECL m__chdir(const char* p){ return chdir(p); }
static int CDECL m__chmod(const char* p, int m){ return 0; }
static int CDECL m__access(const char* p, int m){
	int fd = open(p, O_RDONLY);
	if(fd < 0) return -1;
	close(fd);
	return 0;
}
// ---- wide-char path + stream variants (msvcrt _w* family) -----------------
static MSFILE* CDECL m__wfopen(const unsigned short* p, const unsigned short* m){
	char pb[256], mb[16];
	wb_w2a(p, pb, sizeof(pb)); wb_w2a(m, mb, sizeof(mb));
	return w_fopen(pb, mb);
}
static int CDECL m__wopen(const unsigned short* p, int flags, int mode){
	char pb[256]; wb_w2a(p, pb, sizeof(pb));
	return open(pb, flags);
}
static int CDECL m__wcreat(const unsigned short* p, int m){
	char pb[256]; wb_w2a(p, pb, sizeof(pb));
	return open(pb, O_WRONLY | O_CREAT | O_TRUNC);
}
static int CDECL m__wunlink(const unsigned short* p){
	char pb[256]; wb_w2a(p, pb, sizeof(pb)); return unlink(pb);
}
static int CDECL m__wrename(const unsigned short* o, const unsigned short* n){
	char ob[256], nb[256];
	wb_w2a(o, ob, sizeof(ob)); wb_w2a(n, nb, sizeof(nb));
	return rename(ob, nb);
}
static int CDECL m__wmkdir(const unsigned short* p){
	char pb[256]; wb_w2a(p, pb, sizeof(pb)); return mkdir(pb, 0777);
}
static int CDECL m__wrmdir(const unsigned short* p){
	char pb[256]; wb_w2a(p, pb, sizeof(pb)); return rmdir(pb);
}
static int CDECL m__wchdir(const unsigned short* p){
	char pb[256]; wb_w2a(p, pb, sizeof(pb)); return chdir(pb);
}
static int CDECL m__wchmod(const unsigned short* p, int m){ return 0; }
static int CDECL m__waccess(const unsigned short* p, int m){
	char pb[256]; wb_w2a(p, pb, sizeof(pb)); return m__access(pb, m);
}
static int CDECL m__wstat64i32(const unsigned short* p, void* st){
	memset(st, 0, 64); return 0;
}
static int CDECL m__wstat64(const unsigned short* p, void* st){
	memset(st, 0, 80); return 0;
}
static unsigned short* CDECL m__wgetcwd(unsigned short* b, int n){
	wb_a2w("/APPDATA", b, n);
	return b;
}
static unsigned short* CDECL m__wfullpath(unsigned short* out,
                                        const unsigned short* p, unsigned n){
	char pb[256], ob[256];
	wb_w2a(p, pb, sizeof(pb));
	if(pb[0] == '/' || pb[1] == ':'){ strncpy(ob, pb, sizeof(ob)); ob[sizeof(ob) - 1] = 0; }
	else snprintf(ob, sizeof(ob), "/APPDATA/%s", pb);
	wb_a2w(ob, out, n);
	return out;
}
static unsigned short* CDECL m__wgetenv(const unsigned short* n){
	char nb[64]; wb_w2a(n, nb, sizeof(nb));
	const char* v = getenv(nb);
	static unsigned short wb[512];
	if(!v) return 0;
	wb_a2w(v, wb, 512);
	return wb;
}
static int CDECL m_fputws(const unsigned short* s, MSFILE* f){
	char nb[2048]; wb_w2a(s, nb, sizeof(nb));
	return w_fputs(nb, f);
}
static unsigned short* CDECL m_fgetws(unsigned short* s, int n, MSFILE* f){
	char nb[2048];
	if(n > (int)sizeof(nb)) n = sizeof(nb);
	if(!w_fgets(nb, n, f)) return 0;
	wb_a2w(nb, s, n);
	return s;
}
static int CDECL m_getwc(MSFILE* f){ return w_fgetc(f); }
static int CDECL m_putwc(int c, MSFILE* f){ return w_fputc(c, f); }
static int CDECL m_ungetwc(int c, MSFILE* f){ return w_ungetc(c, f); }
static int CDECL m_fwide(MSFILE* f, int m){ return m; }
static double CDECL m_difftime(long long a, long long b){
	return (double)(a - b);
}
static void CDECL m_perror(const char* s){
	printf("%s: %s\n", s ? s : "error", "win32 crt error");
}
static char* CDECL m__getcwd(char* b, int n){ strcpy(b, "/APPDATA"); return b; }
static char* CDECL m__fullpath(char* out, const char* p, unsigned n){
	if(p[0] == '/' || p[1] == ':'){ strncpy(out, p, n); out[n - 1] = 0; return out; }
	snprintf(out, n, "/APPDATA/%s", p);
	return out;
}
static int CDECL m__fileno(MSFILE* f){ return f->_file; }
static MSFILE* CDECL m__fdopen(int fd, const char* mode){
	MSFILE* f = iob_alloc();
	if(!f) return 0;
	f->_file = fd;
	f->_flag = M_IORW;
	return f;
}
static int CDECL m__get_osfhandle(int fd){ return fd; }
static int CDECL m__open_osfhandle(int h, int flags){ return h; }
static int CDECL m__pipe(int* fds, unsigned sz, int mode){ return pipe(fds); }
static int CDECL m__dup(int fd){ return dup(fd); }
static int CDECL m__dup2(int a, int b){ return dup2(a, b); }
static int CDECL m__getpid(void){ return (int)getpid(); }
static int CDECL m__umask(int m){ return 0; }
static int CDECL m__setmode(int fd, int m){ return 0; }
static int CDECL m__putenv(const char* s){
	char kv[256];
	strncpy(kv, s, 255); kv[255] = 0;
	char* eq = strchr(kv, '=');
	if(!eq) return -1;
	*eq = 0;
	return setenv(kv, eq + 1, 1);
}
static int CDECL m__spawnve(int mode, const char* p, char* const* a, char* const* e){
	(void)e;
	return m__spawnvp(mode, p, (const char* const*)a);
}
// system(): no cmd.exe — the closest shell is busybox-w32's sh. The kernel
// argline splitter is whitespace-only (no quoting), so the command goes
// into a script file and busybox runs `sh file` — real shell semantics
// (pipes, redirects, &&). Falls back to first-token direct exec without it.
static int CDECL m_system(const char* cmd){
	if(!cmd || !*cmd) return 0;
	char probe[256];
	if(wb_pe_path("BUSYBOX.EXE", probe, sizeof probe) == 0){
		int fd = open("/APPDATA/WBSYSTEM.TMP", O_WRONLY | O_CREAT | O_TRUNC);
		if(fd >= 0){
			write(fd, cmd, strlen(cmd));
			write(fd, "\n", 1);
			close(fd);
			char args[512];
			snprintf(args, sizeof args, "%s sh /APPDATA/WBSYSTEM.TMP", probe);
			int pid = spawn("/APPS/WINEBOX.ELF", args);
			if(pid >= 0){
				int st = 0;
				while(waitpid(pid, &st, 0) == 0) __syscall1(SYS_PROCESS_SLEEP, 1);
				return st;
			}
		}
	}
	char buf[256]; const char* av[8];
	strncpy(buf, cmd, sizeof buf - 1); buf[sizeof buf - 1] = 0;
	int n = 0; char* s = buf;
	while(*s && n < 7){
		while(*s == ' ') s++;
		if(!*s) break;
		av[n++] = s;
		while(*s && *s != ' ') s++;
		if(*s) *s++ = 0;
	}
	av[n] = 0;
	int pid = wb_spawn_child(av[0], av);
	if(pid < 0) return -1;
	int st = 0;
	while(waitpid(pid, &st, 0) == 0) __syscall1(SYS_PROCESS_SLEEP, 1);
	return st;
}
static int CDECL m__wsystem(const unsigned short* cmd){
	char a[256];
	if(!cmd) return 0;
	wb_w2a(cmd, a, sizeof a);
	return m_system(a);
}
static int CDECL m__creat(const char* p, int m){ return open(p, O_WRONLY | O_CREAT | O_TRUNC); }
static char* CDECL m__mktemp(char* t){ return t; }
static long long CDECL m__mktime64(void* tm){ return (long long)time(0); }
static void* CDECL m__gmtime64(const long long* t){ static struct tm g; memset(&g,0,sizeof g); return &g; }
static void* CDECL m__localtime64(const long long* t){ static struct tm l; memset(&l,0,sizeof l); return &l; }
static void CDECL m__tzset(void){}
static int CDECL m__getch(void){
	char c;
#ifndef WINBOX_HOST
	int r = (int)__syscall3(SYS_READ, 0, (unsigned)&c, 1);
	if(r == -11) return -1;
	return r == 1 ? (unsigned char)c : -1;
#else
	return read(0, &c, 1) == 1 ? (unsigned char)c : -1;
#endif
}
static int CDECL m__getche(void){ return m__getch(); }
static int CDECL m_stat(const char* p, void* st){ memset(st, 0, 64); return -1; }
static int CDECL m__stat64i32(const char* p, void* st){ memset(st, 0, 64); return 0; }
static int CDECL m__fstat64i32(int fd, void* st){ memset(st, 0, 64); return 0; }
static int CDECL m__setjmp3(void* env, int x){ return setjmp(env); }
static void* CDECL m_bsearch(const void* key, const void* base, unsigned n,
                             unsigned sz, int (*cmp)(const void*, const void*)){
	const unsigned char* b = (const unsigned char*)base;
	unsigned lo = 0, hi = n;
	while(lo < hi){
		unsigned mid = (lo + hi) >> 1;
		int c = cmp(key, b + mid * sz);
		if(!c) return (void*)(b + mid * sz);
		if(c < 0) hi = mid; else lo = mid + 1;
	}
	return 0;
}
static int CDECL m_putc(int c, MSFILE* f){ return w_fputc(c, f); }
static char* CDECL m__ctime64(const long long* t){
	static char buf[32];
	time_t tt = (time_t)*t;
	struct tm* tm = gmtime(&tt);
	if(!tm){ strcpy(buf, "Thu Jan  1 00:00:00 1970"); return buf; }
	strftime(buf, 32, "%a %b %d %H:%M:%S %Y", tm);
	return buf;
}
static char wb_lc_dot[] = ".";
static char wb_lc_empty[] = "";
// msvcrt struct lconv: 10 char* fields then 8 char fields = 48 bytes
typedef struct { char *decimal_point, *thousands_sep, *grouping,
	*int_curr_symbol, *currency_symbol, *mon_decimal_point,
	*mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
	char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space,
	n_cs_precedes, n_sep_by_space, p_sign_posn, n_sign_posn; } wb_lconv_t;
static wb_lconv_t wb_lconv;
static void wb_lconv_fill(wb_lconv_t* l){
	l->decimal_point = wb_lc_dot;
	l->thousands_sep = l->grouping = l->int_curr_symbol =
	l->currency_symbol = l->mon_decimal_point = l->mon_thousands_sep =
	l->mon_grouping = l->positive_sign = l->negative_sign = wb_lc_empty;
	l->int_frac_digits = l->frac_digits = l->p_cs_precedes =
	l->p_sep_by_space = l->n_cs_precedes = l->n_sep_by_space =
	l->p_sign_posn = l->n_sign_posn = 127;
}
static void* CDECL m_localeconv(void){
	if(!wb_lconv.decimal_point) wb_lconv_fill(&wb_lconv);
	return &wb_lconv;
}
static char* CDECL m_strerror(int e){ return (char*)"win32 crt error"; }
static unsigned short CDECL m_towupper(unsigned short c){
	return (c >= 'a' && c <= 'z') ? (unsigned short)(c - 32) : c;
}
static char* CDECL m_setlocale(int c, const char* l){ return (char*)"C"; }

// wide-string helpers used via the map for names that exist in the binary
static int CDECL m_wcslen(const unsigned short* s){ return utf16len(s); }
static unsigned short* CDECL m_wcscpy(unsigned short* d, const unsigned short* s){
	int i = 0;
	while((d[i] = s[i])) i++;
	return d;
}
static int CDECL m_wcsncmp(const unsigned short* a, const unsigned short* b, unsigned n){
	unsigned i = 0;
	while(i < n && a[i] && a[i] == b[i]) i++;
	return i == n ? 0 : (a[i] < b[i] ? -1 : 1);
}
static int CDECL m__wcsnicmp(const unsigned short* a, const unsigned short* b, unsigned n){
	unsigned i = 0;
	while(i < n && a[i]){
		unsigned short ca = a[i] >= 'A' && a[i] <= 'Z' ? a[i] + 32 : a[i];
		unsigned short cb = b[i] >= 'A' && b[i] <= 'Z' ? b[i] + 32 : b[i];
		if(ca != cb) return ca < cb ? -1 : 1;
		i++;
	}
	return 0;
}
static int CDECL m__wcsicmp(const unsigned short* a, const unsigned short* b){
	return m__wcsnicmp(a, b, 0x40000000);
}
static unsigned long CDECL m__ultow(unsigned long v, unsigned short* b, int base){
	char tmp[32];
	if(base == 16) sprintf(tmp, "%x", (unsigned)v);
	else if(base == 8) sprintf(tmp, "%o", (unsigned)v);
	else sprintf(tmp, "%u", (unsigned)v);
	int i = 0;
	while(tmp[i]){ b[i] = (unsigned char)tmp[i]; i++; }
	b[i] = 0;
	return (unsigned long)b;
}
static unsigned CDECL m_wcscpy_s(unsigned short* d, unsigned n, const unsigned short* s){
	if(!n) return 22;
	m_wcscpy(d, s);
	return 0;
}
static unsigned CDECL m_wcscat_s(unsigned short* d, unsigned n, const unsigned short* s){
	int l = utf16len(d);
	m_wcscpy(d + l, s);
	return 0;
}
static unsigned CDECL m_strcpy_s(char* d, unsigned n, const char* s){
	if(!n) return 22;
	strncpy(d, s, n);
	d[n - 1] = 0;
	return 0;
}

// ---------------------------------------------------------------- import table

// ---------------------------------------------------------------- Tier-3 console expansion
// Directory/path/env atoms most console tools import. Wine box paths map
// onto the GEMFS "/" namespace; writes still hit the /APPDATA sandbox
// through the same libc calls the ELF personality uses.

static unsigned STDCALL k_GetCurrentDirectoryA(unsigned n, char* b){
	const char* d = "/APPDATA";
	unsigned l = (unsigned)strlen(d);
	if(n > l){ memcpy(b, d, l + 1); return l; }
	return l + 1;                                  // required incl. NUL
}
static unsigned STDCALL k_GetCurrentDirectoryW(unsigned n, unsigned short* b){
	const char* d = "/APPDATA";
	unsigned l = (unsigned)strlen(d);
	if(n > l){ for(unsigned i = 0; i <= l; i++) b[i] = (unsigned short)d[i]; return l; }
	return l + 1;
}
static int STDCALL k_SetCurrentDirectoryA(const char* p){ return chdir(p) == 0; }
static int STDCALL k_SetCurrentDirectoryW(const unsigned short* p){
	char a[260]; unsigned i;
	for(i = 0; i < sizeof(a) - 1 && p[i]; i++) a[i] = (char)p[i];
	a[i] = 0;
	return chdir(a) == 0;
}
// No long/8.3 distinction in GEMFS — identity copies.
static unsigned STDCALL k_GetLongPathNameA(const char* s, char* b, unsigned n){
	unsigned l = (unsigned)strlen(s);
	if(n > l){ memcpy(b, s, l + 1); return l; }
	return l + 1;
}
static unsigned STDCALL k_GetLongPathNameW(const unsigned short* s, unsigned short* b, unsigned n){
	unsigned l = 0; while(s[l]) l++;
	if(n > l){ memcpy(b, s, (l + 1) * 2); return l; }
	return l + 1;
}
static unsigned STDCALL k_GetShortPathNameA(const char* s, char* b, unsigned n){
	return k_GetLongPathNameA(s, b, n);
}
static unsigned STDCALL k_GetShortPathNameW(const unsigned short* s, unsigned short* b, unsigned n){
	return k_GetLongPathNameW(s, b, n);
}
static unsigned STDCALL k_ExpandEnvironmentStringsA(const char* s, char* b, unsigned n){
	unsigned o = 0;
	while(*s && o + 1 < n){
		if(*s == '%'){
			const char* e = strchr(s + 1, '%');
			if(e){
				char name[64];
				unsigned nl = (unsigned)(e - s - 1);
				if(nl < sizeof(name)){
					memcpy(name, s + 1, nl); name[nl] = 0;
					const char* v = getenv(name);
					if(v){ while(*v && o + 1 < n) b[o++] = *v++; }
					s = e + 1;
					continue;
				}
			}
		}
		b[o++] = *s++;
	}
	if(o < n) b[o] = 0;
	return o + 1;
}
static unsigned STDCALL k_ExpandEnvironmentStringsW(const unsigned short* s, unsigned short* b, unsigned n){
	char a[1024]; char out[2048];
	unsigned i;
	for(i = 0; i < sizeof(a) - 1 && s[i]; i++) a[i] = (char)s[i];
	a[i] = 0;
	unsigned need = k_ExpandEnvironmentStringsA(a, out, sizeof(out));
	for(i = 0; i + 1 < n && i < need; i++) b[i] = (unsigned short)out[i];
	if(i < n) b[i] = 0;
	return need;
}
// SearchPath: check each dir in PATH (default /APPS) for the file.
static unsigned STDCALL k_SearchPathA(const char* path, const char* file,
                                      const char* ext, unsigned n, char* b, char** part){
	(void)ext; (void)part;
	const char* sp = (path && *path) ? path : getenv("PATH");
	char flat[512];
	if(!sp || !*sp) sp = "/APPS";
	unsigned o = 0;
	while(*sp && o + 1 < sizeof(flat) - 1){
		if(*sp == ';' || *sp == ':') flat[o++] = ' '; else flat[o++] = *sp;
		sp++;
	}
	flat[o] = 0;
	char try[280];
	const char* p = flat;
	while(*p){
		while(*p == ' ') p++;
		const char* e = p;
		while(*e && *e != ' ') e++;
		unsigned dl = (unsigned)(e - p);
		if(dl && dl + strlen(file) + 2 < sizeof(try)){
			memcpy(try, p, dl); try[dl] = 0;
			if(try[dl - 1] != '/' && try[dl - 1] != '\\') strcat(try, "/");
			strcat(try, file);
			int fd = open(try, O_RDONLY);
			if(fd >= 0){
				close(fd);
				unsigned l = (unsigned)strlen(try);
				if(n > l){ memcpy(b, try, l + 1); return l; }
				return l + 1;
			}
		}
		p = (*e) ? e + 1 : e;
	}
	// Fall back to the file itself (cwd-relative).
	int fd = open(file, O_RDONLY);
	if(fd >= 0){
		close(fd);
		unsigned l = (unsigned)strlen(file);
		if(n > l){ memcpy(b, file, l + 1); return l; }
		return l + 1;
	}
	return 0;
}

// Interlocked* — single CPU + cooperative scheduler: plain ops are atomic
// in practice. CRT init paths depend on these heavily.
static long STDCALL k_InterlockedIncrement(long* p){ return ++*p; }
static long STDCALL k_InterlockedDecrement(long* p){ return --*p; }
static long STDCALL k_InterlockedExchange(long* p, long v){ long o = *p; *p = v; return o; }
static long STDCALL k_InterlockedExchangeAdd(long* p, long v){ long o = *p; *p += v; return o; }
static long STDCALL k_InterlockedCompareExchange(long* p, long v, long c){
	long o = *p; if(o == c) *p = v; return o;
}
static void* STDCALL k_InterlockedCompareExchangePointer(void** p, void* v, void* c){
	void* o = *p; if(o == c) *p = v; return o;
}

// Threads: SYS_THREAD_CREATE(entry, arg, ustack_top) shares the address
// space — exactly CreateThread's model. Each thread's user stack used to
// leak: the thread dies inside SYS_PROCESS_EXIT without returning to the
// shim. Dead stacks are reclaimed lazily: every CreateThread first sweeps
// the pool for records whose tid SYS_WAIT reports dead, pushes those stacks
// onto a lock-free freelist, and the freelist is popped before malloc. The
// exiting thread never frees its own stack — a push before SYS_PROCESS_EXIT
// finishes would hand a still-executing stack to the next CreateThread.
#define WB_THR_POOL   160
#define WB_THR_DEFSTK (128 * 1024)

typedef struct {
	unsigned fn, arg;
	void*  stk;
	unsigned stksz;
	unsigned tid;                        // kernel tid, for joins + sweeps
	volatile unsigned in_use;            // 0=free 2=initializing 1=live
} wb_thr_boot_t;
static wb_thr_boot_t wb_thr_pool[WB_THR_POOL];

typedef struct { void* next; unsigned size; } wb_stk_node;

// Lock-free LIFO freelist. The head packs {ptr, tag} into 8 bytes and is
// updated with cmpxchg8b — the tag kills the ABA case where a pop reads a
// stale next pointer after a pop+push cycle lands head on the same node.
// The node itself lives in the first 8 bytes of the dead stack block.
static volatile unsigned long long wb_stk_head64;   // {tag:32 | ptr:32}
#define WB_TAG_STEP (1ull << 32)

static void wb_stk_push(void* s, unsigned sz){
	wb_stk_node* n = (wb_stk_node*)s;
	unsigned long long o, nw;
	n->size = sz;
	do {
		o = wb_stk_head64;
		n->next = (void*)(unsigned)o;
		nw = (o & 0xFFFFFFFF00000000ull) + WB_TAG_STEP | (unsigned)s;
	} while(!__sync_bool_compare_and_swap(&wb_stk_head64, o, nw));
}
static void* wb_stk_pop(unsigned stksz){
	unsigned long long o, nw;
	for(;;){
		o = wb_stk_head64;
		void* h = (void*)(unsigned)o;
		if(!h) return 0;
		if(((wb_stk_node*)h)->size < stksz) return 0;   // head too small
		nw = (o & 0xFFFFFFFF00000000ull) + WB_TAG_STEP |
		     (unsigned)((wb_stk_node*)h)->next;
		if(__sync_bool_compare_and_swap(&wb_stk_head64, o, nw))
			return h;
	}
}

// Thread entry trampoline (cdecl: arg at [esp+4]). After fn returns the
// thread exits — its record and stack stay in_use until a later
// CreateThread's sweep confirms the tid is dead via SYS_WAIT.
static void CDECL wb_thread_boot(wb_thr_boot_t* b){
	unsigned fn = b->fn, arg = b->arg;
	unsigned rc = ((unsigned (*)(void*))fn)((void*)arg);
	__syscall1(SYS_PROCESS_EXIT, rc);
	for(;;) __syscall1(SYS_PROCESS_SLEEP, 1000000);
}

static unsigned STDCALL k_CreateThread(void* sa, unsigned stack, unsigned fn,
                                       void* arg, unsigned flags, unsigned* tid){
	(void)sa; (void)flags;
	unsigned stksz = stack ? stack : WB_THR_DEFSTK;
	// Sweep dead-tid records first: every dead thread keeps in_use=1 until
	// a create confirms via SYS_WAIT that the tid is gone, then CAS-frees
	// the record and pushes its stack. Because only confirmed-dead stacks
	// are pushed, a reissued stack can never still be executing.
	// in_use==2 records are being filled by a concurrent create — their
	// fields are stale, so they must be left alone entirely.
	for(int i = 0; i < WB_THR_POOL; i++){
		wb_thr_boot_t* b = &wb_thr_pool[i];
		if(b->in_use == 1 && b->tid &&
		   (int)__syscall1(SYS_WAIT, b->tid) != -11)
			if(__sync_bool_compare_and_swap(&b->in_use, 1, 0))
				wb_stk_push(b->stk, b->stksz);
	}
	// Claim with CAS(0->2). A record in state 2 is invisible to the
	// sweep — its fields aren't written yet, so no observer can act on
	// stale stk/tid and free it mid-fill.
	wb_thr_boot_t* b = 0;
	for(int i = 0; i < WB_THR_POOL; i++)
		if(__sync_bool_compare_and_swap(&wb_thr_pool[i].in_use, 0, 2)){
			b = &wb_thr_pool[i]; break;
		}
	if(!b) return 0;
	char* stk = (char*)wb_stk_pop(stksz);
	if(!stk) stk = malloc(stksz);
	if(!stk){ b->in_use = 0; return 0; }
	b->fn = fn; b->arg = (unsigned)arg; b->stk = stk;
	b->stksz = stksz; b->tid = 0;
	unsigned t = (unsigned)__syscall3(SYS_THREAD_CREATE,
	                                  (unsigned)wb_thread_boot, (unsigned)b,
	                                  (unsigned)(stk + stksz));
	if((int)t <= 0){ b->in_use = 0; wb_stk_push(stk, stksz); return 0; }
	b->tid = t;
	// Publish last: the record went 0->2->1, so concurrent sweeps only
	// ever observe fully-written fields. If the new thread already exited
	// during this window, the dead-tid sweep reclaims it on a later create.
	__sync_lock_test_and_set(&b->in_use, 1);
	if(tid) *tid = t;
	return 0x6000 + t;                             // pseudo thread handle
}
static void STDCALL k_ExitThread(unsigned code){
	__syscall1(SYS_PROCESS_EXIT, code);            // kills this thread only
	for(;;) __syscall1(SYS_PROCESS_SLEEP, 1000000);
}
static int STDCALL k_GetThreadPriority(unsigned h){ (void)h; return 0; }
static int STDCALL k_SetThreadPriority(unsigned h, int p){ (void)h; (void)p; return 1; }
static int STDCALL k_SuspendThread(unsigned h){ (void)h; return 0; }
static int STDCALL k_ResumeThread(unsigned h){ (void)h; return 1; }
static int STDCALL k_GetExitCodeThread(unsigned h, unsigned* out){
	if(!out) return 0;
	if(h >= 0x6000 && h < 0x6000 + 0x1000){
		int r = (int)__syscall1(SYS_WAIT, h - 0x6000);
		if(r == -11){ *out = 0x103; return 1; }        // STILL_ACTIVE
		*out = (r == -3) ? 0 : (unsigned)r;          // already reaped
		return 1;
	}
	*out = 0; return 1;
}

// ---------------------------------------------------------------------------
// Real sync objects. Everything below lives in this process's shared
// address space — all winebox threads share the page directory, so plain
// structs + CAS claims + sleep-poll blocking give real Win32 semantics.
// Handle tags: 0x7100+i mutex, 0x7200+i event, 0x7300+i semaphore,
// 0x6000+tid thread (joins via SYS_WAIT).
#define WB_SYNC_MAX 16
#define WB_H_MTX 0x7100
#define WB_H_EVT 0x7200
#define WB_H_SEM 0x7300
#define WB_WAIT_TIMEOUT    0x102
#define WB_WAIT_ABANDONED  0x80
#define WB_WAIT_INFINITE   0xFFFFFFFFu
#define WB_POLL_MS 55                        // one 18Hz tick

typedef struct { volatile unsigned used, owner; unsigned count;
                 char name[32]; } wb_mtx_t;
typedef struct { volatile unsigned used, sig; unsigned manual;
                 char name[32]; } wb_evt_t;
typedef struct { volatile unsigned used, count; unsigned max;
                 char name[32]; } wb_sem_t;
static wb_mtx_t wb_mtx[WB_SYNC_MAX];
static wb_evt_t wb_evt[WB_SYNC_MAX];
static wb_sem_t wb_sem[WB_SYNC_MAX];
// CloseHandle on a sync object frees its slot. winebox handles are
// process-global (not per-proc refcounted), so this matches what single-
// process apps observe; named objects simply become re-creatable.
static void wb_sync_close(unsigned h){
	if(h >= WB_H_MTX && h < WB_H_MTX + WB_SYNC_MAX) wb_mtx[h - WB_H_MTX].used = 0;
	else if(h >= WB_H_EVT && h < WB_H_EVT + WB_SYNC_MAX) wb_evt[h - WB_H_EVT].used = 0;
	else if(h >= WB_H_SEM && h < WB_H_SEM + WB_SYNC_MAX) wb_sem[h - WB_H_SEM].used = 0;
}

static void wb_namecpy(char* d, const char* s){
	if(!s){ d[0] = 0; return; }
	unsigned i = 0;
	while(i < 31 && s[i]){ d[i] = s[i]; i++; }
	d[i] = 0;
}
static int wb_nameeq(const char* a, const char* b){
	if(!b || !b[0]) return 0;
	for(int i = 0; i < 32; i++){
		if(a[i] != b[i]) return 0;
		if(!a[i]) return 1;
	}
	return 1;
}

// -- mutex: owner tid + recursion count; abandoned takeover via SYS_WAIT --
// Yield a few times before sleeping: critical sections are microscopic,
// so most contended waits resolve in a couple of deschedulings rather
// than a whole 55ms tick.
#define WB_SPIN 8
static unsigned wb_mtx_wait(wb_mtx_t* m, unsigned ms){
	unsigned self = wb_tid(), waited = 0;
	for(;;){
		unsigned o = m->owner;
		if(!o && __sync_bool_compare_and_swap(&m->owner, 0, self)){
			m->count = 1; return 0;
		}
		if(o == self){ m->count++; return 0; }
		// Owner dead while holding → WAIT_ABANDONED takeover.
		if(o && (int)__syscall1(SYS_WAIT, o) != -11 &&
		   __sync_bool_compare_and_swap(&m->owner, o, self)){
			m->count = 1; return WB_WAIT_ABANDONED;
		}
		if(!ms) return WB_WAIT_TIMEOUT;
		if(ms != WB_WAIT_INFINITE && waited >= ms) return WB_WAIT_TIMEOUT;
		for(int s = 0; s < WB_SPIN; s++){
			__syscall1(SYS_PROCESS_YIELD, 0);
			if(!m->owner) break;
		}
		if(!m->owner) continue;
		wb_sleep_ms(WB_POLL_MS); waited += WB_POLL_MS;
	}
}
static unsigned STDCALL k_CreateMutexA(void* sa, int own, const char* n){
	(void)sa;
	if(n) for(int i = 0; i < WB_SYNC_MAX; i++)
		if(wb_mtx[i].used && wb_nameeq(wb_mtx[i].name, n)) return WB_H_MTX + i;
	for(int i = 0; i < WB_SYNC_MAX; i++)
		if(__sync_bool_compare_and_swap(&wb_mtx[i].used, 0, 1)){
			wb_mtx[i].owner = 0; wb_mtx[i].count = 0;
			wb_namecpy(wb_mtx[i].name, n);
			if(own){ wb_mtx[i].owner = wb_tid(); wb_mtx[i].count = 1; }
			return WB_H_MTX + i;
		}
	return 0;
}
static unsigned STDCALL k_OpenMutexA(unsigned acc, int inh, const char* n){
	(void)acc; (void)inh;
	if(!n) return 0;
	for(int i = 0; i < WB_SYNC_MAX; i++)
		if(wb_mtx[i].used && wb_nameeq(wb_mtx[i].name, n)) return WB_H_MTX + i;
	return 0;
}
static int STDCALL k_ReleaseMutex(unsigned h){
	if(h < WB_H_MTX || h >= WB_H_MTX + WB_SYNC_MAX) return 0;
	wb_mtx_t* m = &wb_mtx[h - WB_H_MTX];
	if(!m->used || m->owner != wb_tid()) return 0;   // owner-only release
	if(--m->count == 0) m->owner = 0;
	return 1;
}

// -- event: manual flag + sig state; auto-reset claims via CAS -----------
static unsigned wb_evt_create(int manual, int init, const char* n){
	if(n) for(int i = 0; i < WB_SYNC_MAX; i++)
		if(wb_evt[i].used && wb_nameeq(wb_evt[i].name, n)) return WB_H_EVT + i;
	for(int i = 0; i < WB_SYNC_MAX; i++)
		if(__sync_bool_compare_and_swap(&wb_evt[i].used, 0, 1)){
			wb_evt[i].manual = manual ? 1 : 0;
			wb_evt[i].sig = init ? 1 : 0;
			wb_namecpy(wb_evt[i].name, n);
			return WB_H_EVT + i;
		}
	return 0;
}
static int wb_evt_set(unsigned h, int v){
	if(h < WB_H_EVT || h >= WB_H_EVT + WB_SYNC_MAX) return 0;
	wb_evt_t* e = &wb_evt[h - WB_H_EVT];
	if(!e->used) return 0;
	e->sig = v ? 1 : 0;
	return 1;
}
static int wb_evt_pulse(unsigned h){
	if(h < WB_H_EVT || h >= WB_H_EVT + WB_SYNC_MAX) return 0;
	wb_evt_t* e = &wb_evt[h - WB_H_EVT];
	if(!e->used) return 0;
	e->sig = 1; wb_sleep_ms(0); e->sig = 0;          // wake pollers, reset
	return 1;
}
static unsigned STDCALL k_OpenEventA(unsigned acc, int inh, const char* n){
	(void)acc; (void)inh;
	if(!n) return 0;
	for(int i = 0; i < WB_SYNC_MAX; i++)
		if(wb_evt[i].used && wb_nameeq(wb_evt[i].name, n)) return WB_H_EVT + i;
	return 0;
}
static unsigned wb_evt_wait(wb_evt_t* e, unsigned ms){
	unsigned waited = 0;
	for(;;){
		if(e->manual){ if(e->sig) return 0; }
		else if(e->sig && __sync_bool_compare_and_swap(&e->sig, 1, 0)) return 0;
		if(!ms) return WB_WAIT_TIMEOUT;
		if(ms != WB_WAIT_INFINITE && waited >= ms) return WB_WAIT_TIMEOUT;
		wb_sleep_ms(WB_POLL_MS); waited += WB_POLL_MS;
	}
}

// -- semaphore: count + max ----------------------------------------------
static unsigned STDCALL k_CreateSemaphoreA(void* sa, long init, long max, const char* n){
	(void)sa;
	if(max <= 0 || init < 0 || init > max) return 0;
	if(n) for(int i = 0; i < WB_SYNC_MAX; i++)
		if(wb_sem[i].used && wb_nameeq(wb_sem[i].name, n)) return WB_H_SEM + i;
	for(int i = 0; i < WB_SYNC_MAX; i++)
		if(__sync_bool_compare_and_swap(&wb_sem[i].used, 0, 1)){
			wb_sem[i].count = (unsigned)init; wb_sem[i].max = (unsigned)max;
			wb_namecpy(wb_sem[i].name, n);
			return WB_H_SEM + i;
		}
	return 0;
}
static unsigned STDCALL k_OpenSemaphoreA(unsigned acc, int inh, const char* n){
	(void)acc; (void)inh;
	if(!n) return 0;
	for(int i = 0; i < WB_SYNC_MAX; i++)
		if(wb_sem[i].used && wb_nameeq(wb_sem[i].name, n)) return WB_H_SEM + i;
	return 0;
}
static int STDCALL k_ReleaseSemaphore(unsigned h, long n, long* prev){
	if(h < WB_H_SEM || h >= WB_H_SEM + WB_SYNC_MAX || n <= 0) return 0;
	wb_sem_t* s = &wb_sem[h - WB_H_SEM];
	if(!s->used) return 0;
	unsigned c;
	do {
		c = s->count;
		if(prev) *prev = c;
		if(c + (unsigned)n > s->max) return 0;
	} while(!__sync_bool_compare_and_swap(&s->count, c, c + (unsigned)n));
	return 1;
}
static unsigned wb_sem_wait(wb_sem_t* s, unsigned ms){
	unsigned waited = 0;
	for(;;){
		unsigned c = s->count;
		if(c && __sync_bool_compare_and_swap(&s->count, c, c - 1)) return 0;
		if(!ms) return WB_WAIT_TIMEOUT;
		if(ms != WB_WAIT_INFINITE && waited >= ms) return WB_WAIT_TIMEOUT;
		for(int y = 0; y < WB_SPIN; y++){
			__syscall1(SYS_PROCESS_YIELD, 0);
			if(s->count) break;
		}
		if(s->count) continue;
		wb_sleep_ms(WB_POLL_MS); waited += WB_POLL_MS;
	}
}

// -- thread join: poll SYS_WAIT — returns exit code, -EAGAIN alive, or
//    -ESRCH when the zombie is gone (already reaped = also "dead") -------
static unsigned wb_thr_wait(unsigned tid, unsigned ms){
	unsigned waited = 0;
	for(;;){
		if((int)__syscall1(SYS_WAIT, tid) != -11) return 0;
		if(!ms) return WB_WAIT_TIMEOUT;
		if(ms != WB_WAIT_INFINITE && waited >= ms) return WB_WAIT_TIMEOUT;
		wb_sleep_ms(WB_POLL_MS); waited += WB_POLL_MS;
	}
}

// Unified dispatcher behind WaitForSingleObject/WaitForMultipleObjects.
static unsigned wb_wait_obj(unsigned h, unsigned ms){
	if(h >= WB_H_PROC && h < WB_H_PROC + WB_PROC_MAX){
		wb_proc_t* p = &wb_proc[h - WB_H_PROC];
		if(p->pid <= 0) return 0;
		unsigned waited = 0;
		for(;;){
			if(wb_proc_done(p)) return 0;                    // WAIT_OBJECT_0
			if(!ms) return 0x102;                            // WAIT_TIMEOUT
			if(ms != 0xFFFFFFFFu && waited >= ms) return 0x102;
			wb_sleep_ms(55); waited += 55;
		}
	}
	if(h >= 0x6000 && h < 0x6000 + 0x1000) return wb_thr_wait(h - 0x6000, ms);
	if(h >= WB_H_MTX && h < WB_H_MTX + WB_SYNC_MAX){
		wb_mtx_t* m = &wb_mtx[h - WB_H_MTX];
		return m->used ? wb_mtx_wait(m, ms) : 0;
	}
	if(h >= WB_H_EVT && h < WB_H_EVT + WB_SYNC_MAX){
		wb_evt_t* e = &wb_evt[h - WB_H_EVT];
		return e->used ? wb_evt_wait(e, ms) : 0;
	}
	if(h >= WB_H_SEM && h < WB_H_SEM + WB_SYNC_MAX){
		wb_sem_t* s = &wb_sem[h - WB_H_SEM];
		return s->used ? wb_sem_wait(s, ms) : 0;
	}
	return 0;   // unknown handle type: legacy stub semantics (instant)
}

// Misc console/system atoms.
static void STDCALL k_GetNativeSystemInfo(void* si){
	k_GetSystemInfo(si);
}
static int STDCALL k_SetConsoleTitleW(const unsigned short* s){
	char a[128]; unsigned i;
	for(i = 0; i < sizeof(a) - 1 && s[i]; i++) a[i] = (char)s[i];
	a[i] = 0;
	return k_SetConsoleTitleA(a);
}
static int STDCALL k_FlushConsoleInputBuffer(unsigned h){ (void)h; return 1; }
static unsigned STDCALL k_GetLargestConsoleWindowSize(unsigned h){
	(void)h; return (60u << 16) | 200u;              // COORD 200x60
}
static int STDCALL k_SetConsoleWindowInfo(unsigned h, int abs_, const void* r){
	(void)h; (void)abs_; (void)r; return 1;
}
static int STDCALL k_ScrollConsoleScreenBufferA(unsigned h, const void* sr,
                                                const void* cr, unsigned d, const void* f){
	(void)h; (void)sr; (void)cr; (void)d; (void)f; return 1;
}
static int STDCALL k_GetConsoleSelectionInfo(void* info){
	memset(info, 0, 20); return 1;
}
static int STDCALL k_ReadConsoleOutputA(unsigned h, void* b, unsigned bs,
                                      unsigned bc, void* r){
	(void)h; (void)b; (void)bs; (void)bc; (void)r; return 0;
}
static int STDCALL k_WriteConsoleOutputA(unsigned h, const void* b, unsigned bs,
                                       unsigned bc, void* r){
	(void)h; (void)b; (void)bs; (void)bc; (void)r; return 1;
}
static int STDCALL k_GetComputerNameExA(int t, char* b, unsigned* n){
	(void)t;
	const char* s = "GEMINI";
	unsigned l = (unsigned)strlen(s) + 1;
	if(b && *n >= l){ memcpy(b, s, l); *n = l - 1; return 1; }
	*n = l; return 0;
}

// msvcrt thread entry points — CDECL wrappers over the kernel32 path.
static unsigned CDECL m__beginthreadex(void* sa, unsigned stack, unsigned fn,
                                       void* arg, unsigned flags, unsigned* tid){
	return k_CreateThread(sa, stack, fn, arg, flags, tid);
}
static void CDECL m__endthreadex(unsigned code){ k_ExitThread(code); }
static unsigned CDECL m__beginthread(unsigned fn, unsigned stack, void* arg){
	return k_CreateThread(0, stack, fn, arg, 0, 0);
}
static void CDECL m__endthread(void){ k_ExitThread(0); }

static const imp_t imports[] = {
	{"GetStdHandle", k_GetStdHandle}, {"SetStdHandle", k_GetStdHandle},
	{"WriteFile", k_WriteFile}, {"ReadFile", k_ReadFile},
	{"WriteConsoleW", k_WriteConsoleW}, {"WriteConsoleA", k_WriteConsoleA},
	{"ReadConsoleA", k_ReadConsoleA}, {"ReadConsoleW", k_ReadConsoleA},
	{"CreateFileA", k_CreateFileA}, {"CreateFileW", k_CreateFileW},
	{"CloseHandle", k_CloseHandle},
	{"GetFileSize", k_GetFileSize}, {"GetFileSizeEx", k_GetFileSizeEx},
	{"SetFilePointer", k_SetFilePointer}, {"SetFilePointerEx", k_SetFilePointer},
	{"SetEndOfFile", k_SetEndOfFile}, {"GetFileType", k_GetFileType},
	{"GetFileAttributesA", k_GetFileAttributesA}, {"GetFileAttributesW", k_GetFileAttributesW},
	{"GetFileAttributesExA", k_GetFileAttributesExA}, {"GetFileAttributesExW", k_GetFileAttributesExW},
	{"SetFileAttributesA", k_SetFileAttributesA}, {"SetFileAttributesW", k_SetFileAttributesW},
	{"FlushFileBuffers", k_FlushFileBuffers},
	{"GetFileInformationByHandle", k_GetFileInformationByHandle},
	{"GetFullPathNameA", k_GetFullPathNameA}, {"GetFullPathNameW", k_GetFullPathNameW},
	{"GetProcessHeap", k_GetProcessHeap},
	{"HeapAlloc", k_HeapAlloc}, {"HeapFree", k_HeapFree}, {"HeapReAlloc", k_HeapReAlloc},
	{"HeapSize", k_HeapSize}, {"HeapCreate", k_HeapCreate}, {"HeapDestroy", k_HeapDestroy},
	{"HeapSetInformation", k_HeapSetInformation}, {"HeapValidate", k_HeapValidate},
	{"LocalFree", k_LocalFree}, {"LocalAlloc", k_GlobalAlloc},
	{"GlobalAlloc", k_GlobalAlloc}, {"GlobalFree", k_GlobalFree},
	{"LocalSize", k_LocalSize}, {"GlobalSize", k_LocalSize},
	{"VirtualAlloc", k_VirtualAlloc}, {"VirtualFree", k_VirtualFree},
	{"VirtualProtect", k_VirtualProtect}, {"VirtualQuery", k_VirtualQuery},
	{"GetModuleHandleA", k_GetModuleHandleA}, {"GetModuleHandleW", k_GetModuleHandleW},
	{"GetProcAddress", k_GetProcAddress},
	{"FindResourceA", k_FindResourceA}, {"FindResourceW", k_FindResourceA},
	{"SizeofResource", k_SizeofResource}, {"LoadResource", k_LoadResource},
	{"LockResource", k_LockResource},
	{"GetModuleHandleExA", k_GetModuleHandleExA}, {"GetModuleHandleExW", k_GetModuleHandleExA},
	{"LoadLibraryA", k_LoadLibraryA}, {"LoadLibraryW", k_LoadLibraryW},
	{"LoadLibraryExA", k_LoadLibraryExA}, {"LoadLibraryExW", k_LoadLibraryExW},
	{"FreeLibrary", k_FreeLibrary},
	{"GetModuleFileNameA", k_GetModuleFileNameA}, {"GetModuleFileNameW", k_GetModuleFileNameW},
	{"GetTickCount", k_GetTickCount}, {"GetTickCount64", k_GetTickCount},
	{"QueryPerformanceCounter", k_QueryPerformanceCounter},
	{"QueryPerformanceFrequency", k_QueryPerformanceFrequency},
	{"Sleep", k_Sleep}, {"SleepEx", k_Sleep},
	{"GetSystemTimeAsFileTime", k_GetSystemTimeAsFileTime},
	{"GetSystemTime", k_GetSystemTime}, {"SystemTimeToFileTime", k_SystemTimeToFileTime},
	{"FileTimeToSystemTime", k_FileTimeToSystemTime}, {"GetLocalTime", k_GetLocalTime},
	{"FileTimeToLocalFileTime", k_FileTimeToLocalFileTime},
	{"GetSystemInfo", k_GetSystemInfo}, {"GlobalMemoryStatusEx", k_GlobalMemoryStatusEx},
	{"GetVersionExA", k_GetVersionExA}, {"GetVersionExW", k_GetVersionExA},
	{"GetVersion", k_GetVersion}, {"IsProcessorFeaturePresent", k_IsProcessorFeaturePresent},
	{"GetCurrentProcess", k_GetCurrentProcess},
	{"GetCurrentProcessId", k_GetCurrentProcessId},
	{"GetCurrentThreadId", k_GetCurrentThreadId},
	{"GetCurrentThread", k_GetCurrentThread},
	{"TerminateProcess", k_TerminateProcess}, {"ExitProcess", k_ExitProcess},
	{"GetExitCodeProcess", k_GetExitCodeProcess},
	{"CreateProcessA", k_CreateProcessA}, {"CreateProcessW", k_CreateProcessW},
	{"WinExec", k_WinExec},
	{"OpenProcess", k_OpenProcess}, {"GetProcessId", k_GetProcessId},
	{"SetErrorMode", k_SetErrorMode}, {"RaiseException", k_RaiseException},
	{"SetUnhandledExceptionFilter", k_SetUnhandledExceptionFilter},
	{"UnhandledExceptionFilter", k_UnhandledExceptionFilter},
	{"SetLastError", k_SetLastError}, {"GetLastError", k_GetLastError},
	{"FormatMessageA", k_FormatMessageA}, {"FormatMessageW", k_FormatMessageW},
	{"InitializeCriticalSection", k_InitializeCriticalSection},
	{"DeleteCriticalSection", k_DeleteCriticalSection},
	{"EnterCriticalSection", k_EnterCriticalSection},
	{"LeaveCriticalSection", k_LeaveCriticalSection},
	{"InitializeCriticalSectionEx", k_InitializeCriticalSectionEx},
	{"InitializeCriticalSectionAndSpinCount", k_InitializeCriticalSectionEx},
	{"TryEnterCriticalSection", k_TryEnterCriticalSection},
	{"TlsAlloc", k_TlsAlloc}, {"TlsSetValue", k_TlsSetValue},
	{"TlsGetValue", k_TlsGetValue}, {"TlsFree", k_TlsFree},
	{"GetEnvironmentVariableA", k_GetEnvironmentVariableA},
	{"GetEnvironmentVariableW", k_GetEnvironmentVariableW},
	{"SetEnvironmentVariableA", k_SetEnvironmentVariableA},
	{"SetEnvironmentVariableW", k_SetEnvironmentVariableW},
	{"GetEnvironmentStringsA", k_GetEnvironmentStringsA},
	{"GetEnvironmentStrings", k_GetEnvironmentStringsA},
	{"GetEnvironmentStringsW", k_GetEnvironmentStringsA},
	{"FreeEnvironmentStringsA", k_FreeEnvironmentStringsA},
	{"FreeEnvironmentStringsW", k_FreeEnvironmentStringsA},
	{"GetCommandLineA", k_GetCommandLineA}, {"GetCommandLineW", k_GetCommandLineW},
	{"GetConsoleMode", k_GetConsoleMode}, {"SetConsoleMode", k_SetConsoleMode},
	{"GetConsoleCP", k_GetConsoleCP}, {"GetConsoleOutputCP", k_GetConsoleOutputCP},
	{"SetConsoleCP", k_SetConsoleCP}, {"SetConsoleOutputCP", k_SetConsoleOutputCP},
	{"GetConsoleScreenBufferInfo", k_GetConsoleScreenBufferInfo},
	{"SetConsoleCursorPosition", k_SetConsoleCursorPosition},
	{"SetConsoleTextAttribute", k_SetConsoleTextAttribute},
	{"GetNumberOfConsoleInputEvents", k_GetNumberOfConsoleInputEvents},
	{"ReadConsoleInputA", k_ReadConsoleInputA}, {"ReadConsoleInputW", k_ReadConsoleInputA},
	{"PeekConsoleInputW", k_PeekConsoleInputW}, {"PeekConsoleInputA", k_PeekConsoleInputW},
	{"FillConsoleOutputCharacterA", k_FillConsoleOutputCharacterA},
	{"FillConsoleOutputCharacterW", k_FillConsoleOutputCharacterA},
	{"FillConsoleOutputAttribute", k_FillConsoleOutputAttribute},
	{"GetConsoleTitleA", k_GetConsoleTitleA}, {"SetConsoleTitleA", k_SetConsoleTitleA},
	{"CreateConsoleScreenBuffer", k_CreateConsoleScreenBuffer},
	{"SetConsoleActiveScreenBuffer", k_SetConsoleActiveScreenBuffer},
	{"SetConsoleScreenBufferSize", k_SetConsoleScreenBufferSize},
	{"SetConsoleCtrlHandler", k_SetConsoleCtrlHandler},
	{"GenerateConsoleCtrlEvent", k_GenerateConsoleCtrlEvent},
	{"AreFileApisANSI", k_AreFileApisANSI}, {"SetFileApisToANSI", k_SetFileApisToANSI},
	{"SetFileApisToOEM", k_SetFileApisToANSI},
	{"GetCPInfo", k_GetCPInfo}, {"IsValidCodePage", k_IsValidCodePage},
	{"GetACP", k_GetACP}, {"GetOEMCP", k_GetOEMCP},
	{"MultiByteToWideChar", k_MultiByteToWideChar},
	{"WideCharToMultiByte", k_WideCharToMultiByte},
	{"CompareStringW", k_CompareStringW},
	{"GetStringTypeW", k_GetStringTypeW}, {"GetStringTypeA", k_GetStringTypeW},
	{"LCMapStringW", k_LCMapStringW},
	{"CreateEventA", k_CreateEventA}, {"CreateEventW", k_CreateEventA},
	{"SetEvent", k_SetEvent}, {"ResetEvent", k_ResetEvent},
	{"PulseEvent", k_PulseEvent},
	{"GetExitCodeThread", k_GetExitCodeThread},
	{"WaitForSingleObject", k_WaitForSingleObject},
	{"WaitForMultipleObjects", k_WaitForMultipleObjects},
	{"MsgWaitForMultipleObjects", k_MsgWaitForMultipleObjects},
	{"GetOverlappedResult", k_GetOverlappedResult},
	{"DeviceIoControl", k_DeviceIoControl}, {"PeekNamedPipe", k_PeekNamedPipe},
	{"CreatePipe", k_CreatePipe}, {"CreateNamedPipeA", k_CreateNamedPipeA},
	{"DuplicateHandle", k_DuplicateHandle},
	{"SetHandleInformation", k_SetHandleInformation},
	{"GetHandleInformation", k_GetHandleInformation},
	{"GetTempPathA", k_GetTempPathA}, {"GetTempPathW", k_GetTempPathW},
	{"GetTempPath2A", k_GetTempPathA}, {"GetTempPath2W", k_GetTempPathA},
	{"GetTempFileNameA", k_GetTempFileNameA}, {"GetTempFileNameW", k_GetTempFileNameW},
	{"GetSystemDirectoryA", k_GetSystemDirectoryA}, {"GetSystemDirectoryW", k_GetSystemDirectoryW},
	{"GetWindowsDirectoryA", k_GetWindowsDirectoryA}, {"GetWindowsDirectoryW", k_GetWindowsDirectoryW},
	{"GetDiskFreeSpaceA", k_GetDiskFreeSpaceA}, {"GetDiskFreeSpaceW", k_GetDiskFreeSpaceA},
	{"GetDiskFreeSpaceExA", k_GetDiskFreeSpaceExA}, {"GetDiskFreeSpaceExW", k_GetDiskFreeSpaceExA},
	{"GetDriveTypeA", k_GetDriveTypeA}, {"GetDriveTypeW", k_GetDriveTypeA},
	{"GetLogicalDrives", k_GetLogicalDrives},
	{"GetVolumeInformationA", k_GetVolumeInformationA}, {"GetVolumeInformationW", k_GetVolumeInformationA},
	{"GetCompressedFileSizeA", k_GetCompressedFileSizeA},
	{"DeleteFileA", k_DeleteFileA}, {"DeleteFileW", k_DeleteFileW},
	{"MoveFileExA", k_MoveFileExA}, {"MoveFileExW", k_MoveFileExW},
	{"MoveFileA", k_MoveFileExA}, {"MoveFileW", k_MoveFileW},
	{"MoveFileWithProgressA", k_MoveFileExA},
	{"CreateDirectoryA", k_CreateDirectoryA}, {"CreateDirectoryW", k_CreateDirectoryW},
	{"RemoveDirectoryA", k_RemoveDirectoryA}, {"RemoveDirectoryW", k_RemoveDirectoryW},
	{"CopyFileA", k_CopyFileA}, {"CopyFileW", k_CopyFileW},
	{"GetFileTime", k_GetFileTime}, {"SetFileTime", k_SetFileTime},
	{"LockFileEx", k_LockFileEx}, {"UnlockFile", k_UnlockFile}, {"LockFile", k_LockFileEx},
	{"GetComputerNameA", k_GetComputerNameA}, {"GetComputerNameW", k_GetComputerNameW},
	{"GetUserNameA", k_GetUserNameA}, {"GetUserNameW", k_GetUserNameW},
	{"GetUserDefaultLCID", k_GetUserDefaultLCID},
	{"IsDBCSLeadByte", k_IsDBCSLeadByte}, {"IsDBCSLeadByteEx", k_IsDBCSLeadByteEx},
	{"IsWow64Process", k_IsWow64Process}, {"SetThreadUILanguage", k_SetThreadUILanguage},
	{"EncodePointer", k_EncodePointer}, {"DecodePointer", k_DecodePointer},
	{"FindFirstVolumeW", k_FindFirstVolumeW}, {"FindNextVolumeW", k_FindNextVolumeW},
	{"FindVolumeClose", k_FindVolumeClose},
	{"CreateToolhelp32Snapshot", k_CreateToolhelp32Snapshot},
	{"Process32First", k_Process32First}, {"Process32Next", k_Process32Next},
	{"GetProcessAffinityMask", k_GetProcessAffinityMask},
	{"GetProcessTimes", k_GetProcessTimes}, {"ReadProcessMemory", k_ReadProcessMemory},
	{"CreateRemoteThread", k_CreateRemoteThread},
	{"CreateFileMappingA", k_CreateFileMappingA}, {"CreateFileMappingW", k_CreateFileMappingA},
	{"MapViewOfFile", k_MapViewOfFile}, {"UnmapViewOfFile", k_UnmapViewOfFile},
	{"SetSystemTime", k_SetSystemTime}, {"ReadDirectoryChangesW", k_ReadDirectoryChangesW},
	{"FreeConsole", k_FreeConsole}, {"AllocConsole", k_AllocConsole},
	{"AttachConsole", k_AttachConsole},
	{"FindFirstFileA", k_FindFirstFileA}, {"FindFirstFileW", k_FindFirstFileW},
	{"FindNextFileA", k_FindNextFileA}, {"FindNextFileW", k_FindNextFileA},
	{"FindClose", k_FindClose},
	{"GetCurrentDirectoryA", k_GetCurrentDirectoryA},
	{"GetCurrentDirectoryW", k_GetCurrentDirectoryW},
	{"SetCurrentDirectoryA", k_SetCurrentDirectoryA},
	{"SetCurrentDirectoryW", k_SetCurrentDirectoryW},
	{"GetLongPathNameA", k_GetLongPathNameA}, {"GetLongPathNameW", k_GetLongPathNameW},
	{"GetShortPathNameA", k_GetShortPathNameA}, {"GetShortPathNameW", k_GetShortPathNameW},
	{"ExpandEnvironmentStringsA", k_ExpandEnvironmentStringsA},
	{"ExpandEnvironmentStringsW", k_ExpandEnvironmentStringsW},
	{"SearchPathA", k_SearchPathA},
	{"InterlockedIncrement", k_InterlockedIncrement},
	{"InterlockedDecrement", k_InterlockedDecrement},
	{"InterlockedExchange", k_InterlockedExchange},
	{"InterlockedExchangeAdd", k_InterlockedExchangeAdd},
	{"InterlockedCompareExchange", k_InterlockedCompareExchange},
	{"InterlockedCompareExchangePointer", k_InterlockedCompareExchangePointer},
	{"CreateThread", k_CreateThread}, {"ExitThread", k_ExitThread},
	{"GetThreadPriority", k_GetThreadPriority}, {"SetThreadPriority", k_SetThreadPriority},
	{"SuspendThread", k_SuspendThread}, {"ResumeThread", k_ResumeThread},
	{"CreateMutexA", k_CreateMutexA}, {"CreateMutexW", k_CreateMutexA},
	{"OpenMutexA", k_OpenMutexA}, {"OpenMutexW", k_OpenMutexA},
	{"ReleaseMutex", k_ReleaseMutex},
	{"CreateSemaphoreA", k_CreateSemaphoreA}, {"CreateSemaphoreW", k_CreateSemaphoreA},
	{"OpenSemaphoreA", k_OpenSemaphoreA}, {"OpenSemaphoreW", k_OpenSemaphoreA},
	{"ReleaseSemaphore", k_ReleaseSemaphore},
	{"OpenEventA", k_OpenEventA}, {"OpenEventW", k_OpenEventA},
	{"GetNativeSystemInfo", k_GetNativeSystemInfo},
	{"SetConsoleTitleW", k_SetConsoleTitleW},
	{"FlushConsoleInputBuffer", k_FlushConsoleInputBuffer},
	{"GetLargestConsoleWindowSize", k_GetLargestConsoleWindowSize},
	{"SetConsoleWindowInfo", k_SetConsoleWindowInfo},
	{"ScrollConsoleScreenBufferA", k_ScrollConsoleScreenBufferA},
	{"ScrollConsoleScreenBufferW", k_ScrollConsoleScreenBufferA},
	{"GetConsoleSelectionInfo", k_GetConsoleSelectionInfo},
	{"ReadConsoleOutputA", k_ReadConsoleOutputA},
	{"WriteConsoleOutputA", k_WriteConsoleOutputA},
	{"GetComputerNameExA", k_GetComputerNameExA}, {"GetComputerNameExW", k_GetComputerNameExA},
	// advapi32
	{"RegOpenKeyExW", a_RegOpenKeyExW}, {"RegOpenKeyExA", a_RegOpenKeyExA},
	{"RegOpenKeyExW2", a_RegOpenKeyExW},
	{"RegOpenKeyW", a_RegOpenKeyW}, {"RegOpenKeyA", a_RegOpenKeyA},
	{"RegCreateKeyExW", a_RegCreateKeyExW},
	{"RegCreateKeyExA", a_RegCreateKeyExA},
	{"RegSetValueExW", a_RegSetValueExW}, {"RegSetValueExA", a_RegSetValueExA},
	{"RegQueryValueExW", a_RegQueryValueExW}, {"RegQueryValueExA", a_RegQueryValueExA},
	{"RegCloseKey", a_RegCloseKey},
	{"OpenProcessToken", a_OpenProcessToken},
	{"GetTokenInformation", a_GetTokenInformation},
	{"SetTokenInformation", a_SetTokenInformation},
	{"DuplicateToken", a_DuplicateToken}, {"CheckTokenMembership", a_CheckTokenMembership},
	{"EqualSid", a_EqualSid}, {"GetSecurityInfo", a_GetSecurityInfo},
	{"AccessCheck", a_AccessCheck},
	{"CryptAcquireContextA", a_CryptAcquireContextA}, {"CryptAcquireContextW", a_CryptAcquireContextA},
	{"CryptGenRandom", a_CryptGenRandom}, {"CryptReleaseContext", a_CryptReleaseContext},
	{"SystemFunction036", a_SystemFunction036},
	{"SaferCreateLevel", a_SaferCreateLevel},
	{"SaferComputeTokenFromLevel", a_SaferComputeTokenFromLevel},
	// user32
	{"GetConsoleWindow", u_GetConsoleWindow}, {"ShowWindow", u_ShowWindow},
	{"IsWindowVisible", u_IsWindowVisible}, {"IsIconic", u_IsIconic},
	{"IsWindow", u_IsWindow},
	{"MessageBoxA", u_MessageBoxA}, {"MessageBoxW", u_MessageBoxW},
	{"PeekMessageA", u_PeekMessageA}, {"PeekMessageW", u_PeekMessageA},
	{"TranslateMessage", u_TranslateMessage},
	{"LoadAcceleratorsW", u_LoadAcceleratorsW},
	{"LoadAcceleratorsA", u_LoadAcceleratorsA},
	{"TranslateAcceleratorW", u_TranslateAcceleratorW},
	{"TranslateAcceleratorA", u_TranslateAcceleratorA},
	{"DispatchMessageA", u_DispatchMessageA}, {"DispatchMessageW", u_DispatchMessageW},
	{"GetMessageA", u_GetMessageA}, {"GetMessageW", u_GetMessageW},
	{"SendMessageA", u_SendMessageA}, {"PostMessageA", u_PostMessageA},
	{"PostMessageW", u_PostMessageA}, {"SendMessageW", u_SendMessageW},
	{"PostQuitMessage", u_PostQuitMessage},
	{"RegisterClassA", u_RegisterClassA}, {"RegisterClassExA", u_RegisterClassExA},
	{"RegisterClassW", u_RegisterClassW}, {"RegisterClassExW", u_RegisterClassExW},
	{"CreateWindowExA", u_CreateWindowExA}, {"CreateWindowExW", u_CreateWindowExW},
	{"CreateWindowA", u_CreateWindowA}, {"CreateWindowW", u_CreateWindowW},
	{"UpdateWindow", u_UpdateWindow},
	{"DefWindowProcA", u_DefWindowProcA}, {"DefWindowProcW", u_DefWindowProcW},
	{"BeginPaint", u_BeginPaint}, {"EndPaint", u_EndPaint},
	{"InvalidateRect", u_InvalidateRect}, {"ValidateRect", u_ValidateRect},
	{"GetClientRect", u_GetClientRect},
	{"SetWindowTextA", u_SetWindowTextA}, {"SetWindowTextW", u_SetWindowTextW},
	{"GetWindowTextA", u_GetWindowTextA}, {"GetWindowTextW", u_GetWindowTextW},
	{"GetWindowTextLengthW", u_GetWindowTextLengthW},
	{"GetSystemMetrics", u_GetSystemMetrics},
	{"LoadCursorA", u_LoadCursorA}, {"LoadCursorW", u_LoadCursorW},
	{"LoadIconA", u_LoadIconA}, {"LoadIconW", u_LoadIconW},
	{"SetCursor", u_SetCursor},
	{"GetDC", u_GetDC}, {"GetDCEx", u_GetDC}, {"GetWindowDC", u_GetDC},
	{"ImmGetContext", i_ImmGetContext}, {"ImmReleaseContext", i_ImmReleaseContext},
	{"ImmSetCompositionWindow", i_ImmSetCompositionWindow}, {"ImmIsIME", i_ImmIsIME},
	{"ReleaseDC", u_ReleaseDC},
	{"GetFocus", u_GetFocus}, {"GetForegroundWindow", u_GetForegroundWindow},
	{"IsDialogMessageA", u_IsDialogMessageA},
	{"IsDialogMessageW", u_IsDialogMessageW},
	{"GetDlgItem", u_GetDlgItem},
	{"GetNextDlgTabItem", u_GetNextDlgTabItem},
	{"GetNextDlgGroupItem", u_GetNextDlgTabItem},
	{"SendDlgItemMessageA", u_SendDlgItemMessageA},
	{"SendDlgItemMessageW", u_SendDlgItemMessageW},
	{"GetDlgItemTextA", u_GetDlgItemTextA},
	{"GetDlgItemTextW", u_GetDlgItemTextW},
	{"SetDlgItemTextA", u_SetDlgItemTextA},
	{"SetDlgItemTextW", u_SetDlgItemTextW},
	{"GetDlgItemInt", u_GetDlgItemInt},
	{"SetDlgItemInt", u_SetDlgItemInt},
	{"CheckDlgButton", u_CheckDlgButton},
	{"IsDlgButtonChecked", u_IsDlgButtonChecked},
	{"GetTextMetricsA", g_GetTextMetricsA},
	{"GetTextMetricsW", g_GetTextMetricsA},
	{"GetTextExtentPoint32A", g_GetTextExtentPoint32A},
	{"GetCharWidthA", g_GetCharWidthA},
	{"GetDialogBaseUnits", u_GetDialogBaseUnits},
	{"DialogBoxIndirectParamA", u_DialogBoxIndirectParamA},
	{"DialogBoxIndirectParamW", u_DialogBoxIndirectParamA},
	{"DialogBoxParamA", u_DialogBoxParamA},
	{"DialogBoxParamW", u_DialogBoxParamW},
	{"CreateDialogIndirectParamA", u_CreateDialogIndirectParamA},
	{"CreateDialogIndirectParamW", u_CreateDialogIndirectParamA},
	{"CreateDialogParamA", u_CreateDialogParamA},
	{"CreateDialogParamW", u_CreateDialogParamA},
	{"EndDialog", u_EndDialog},
	{"GetDlgCtrlID", u_GetDlgCtrlID},
	{"GetDesktopWindow", u_GetDesktopWindow},
	{"DestroyWindow", u_DestroyWindow},
	{"ScreenToClient", u_ScreenToClient}, {"ClientToScreen", u_ClientToScreen},
	{"EnableWindow", u_EnableWindow},
	{"MoveWindow", u_MoveWindow}, {"SetWindowPos", u_SetWindowPos},
	{"RedrawWindow", u_RedrawWindow},
	{"GetSysColor", u_GetSysColor},
	{"CreateMenu", u_CreateMenu}, {"CreatePopupMenu", u_CreatePopupMenu},
	{"AppendMenuA", u_AppendMenuA}, {"AppendMenuW", u_AppendMenuW},
	{"SetMenu", u_SetMenu}, {"GetMenu", u_GetMenu},
	{"GetSubMenu", u_GetSubMenu}, {"DestroyMenu", u_DestroyMenu},
	{"GetMenuItemCount", u_GetMenuItemCount},
	{"InsertMenuA", u_InsertMenuA}, {"InsertMenuW", u_InsertMenuW},
	{"RemoveMenu", u_RemoveMenu}, {"DeleteMenu", u_DeleteMenu},
	{"ModifyMenuA", u_ModifyMenuA}, {"ModifyMenuW", u_ModifyMenuW},
	{"GetMenuStringA", u_GetMenuStringA}, {"GetMenuStringW", u_GetMenuStringW},
	{"GetMenuState", u_GetMenuState},
	{"HiliteMenuItem", u_HiliteMenuItem},
	{"GetSystemMenu", u_GetSystemMenu},
	{"SetMenuItemInfoA", u_SetMenuItemInfoA},
	{"SetMenuItemInfoW", u_SetMenuItemInfoW},
	{"GetMenuItemInfoA", u_GetMenuItemInfoA},
	{"GetMenuItemInfoW", u_GetMenuItemInfoW},
	{"InsertMenuItemA", u_InsertMenuItemA},
	{"InsertMenuItemW", u_InsertMenuItemW},
	{"SetMenuDefaultItem", u_SetMenuDefaultItem},
	{"GetMenuDefaultItem", u_GetMenuDefaultItem},
	{"DrawMenuBar", u_DrawMenuBar}, {"TrackPopupMenu", u_TrackPopupMenu},
	{"TrackPopupMenuEx", u_TrackPopupMenu},
	{"EnableMenuItem", u_EnableMenuItem}, {"CheckMenuItem", u_CheckMenuItem},
	{"GetMenuItemID", u_GetMenuItemID},
	{"LoadMenuA", u_LoadMenuA}, {"LoadMenuW", u_LoadMenuW},
	{"LoadMenuIndirectA", u_LoadMenuIndirectA},
	{"LoadMenuIndirectW", u_LoadMenuIndirectA},
	{"LoadAcceleratorsA", u_LoadAcceleratorsA},
	{"LoadAcceleratorsW", u_LoadAcceleratorsW},
	{"TranslateAcceleratorA", u_TranslateAcceleratorA},
	{"TranslateAcceleratorW", u_TranslateAcceleratorA},
	{"LoadStringA", u_LoadStringA}, {"LoadStringW", u_LoadStringW},
	{"LoadImageA", u_LoadImageA}, {"LoadImageW", u_LoadImageA},
	{"SetTimer", u_SetTimer}, {"KillTimer", u_KillTimer}, {"SetFocus", u_SetFocus},
	{"SetCapture", u_SetCapture}, {"ReleaseCapture", u_ReleaseCapture},
	{"GetCapture", u_GetCapture},
	// gdi32
	{"GetStockObject", g_GetStockObject}, {"SelectObject", g_SelectObject},
	{"DeleteObject", g_DeleteObject}, {"DeleteDC", g_DeleteDC},
	{"CreateSolidBrush", g_CreateSolidBrush}, {"CreatePen", g_CreatePen},
	{"CreateFontIndirectA", g_CreateFontIndirectA},
	{"CreateFontIndirectW", g_CreateFontIndirectW},
	{"CreateCompatibleDC", g_CreateCompatibleDC},
	{"SetTextColor", g_SetTextColor}, {"SetBkColor", g_SetBkColor},
	{"SetBkMode", g_SetBkMode}, {"GetDeviceCaps", g_GetDeviceCaps},
	{"SetPixel", g_SetPixel}, {"SetPixelV", g_SetPixelV},
	{"GetPixel", g_GetPixel},
	{"TextOutA", g_TextOutA}, {"TextOutW", g_TextOutW},
	{"ExtTextOutA", g_ExtTextOutA}, {"ExtTextOutW", g_ExtTextOutW},
	{"DrawTextA", g_DrawTextA}, {"DrawTextW", g_DrawTextW},
	{"FillRect", g_FillRect}, {"Rectangle", g_Rectangle},
	{"Ellipse", g_Ellipse},
	{"BitBlt", g_BitBlt}, {"StretchBlt", g_StretchBlt}, {"PatBlt", g_PatBlt},
	{"CreateCompatibleBitmap", g_CreateCompatibleBitmap},
	{"CreateBitmap", g_CreateBitmap},
	{"SelectClipRgn", g_SelectClipRgn},
	{"IntersectClipRect", g_IntersectClipRect},
	{"CreateRectRgn", g_CreateRectRgn}, {"GetClipBox", g_GetClipBox},
	{"GetObjectA", g_GetObjectA}, {"GetObjectW", g_GetObjectA},
	{"MoveToEx", g_MoveToEx}, {"LineTo", g_LineTo},
	{"GetSysColorBrush", g_GetSysColorBrush},
	{"SetDIBitsToDevice", g_SetDIBitsToDevice}, {"StretchDIBits", g_StretchDIBits},
	{"SetDIBits", g_SetDIBits}, {"GetDIBits", g_GetDIBits},
	{"CreateDIBitmap", g_CreateDIBitmap}, {"CreateDIBSection", g_CreateDIBSection},
	{"SaveDC", g_SaveDC}, {"RestoreDC", g_RestoreDC},
	{"SetWindowOrgEx", g_SetWindowOrgEx}, {"SetViewportOrgEx", g_SetViewportOrgEx},
	{"GetWindowOrgEx", g_GetWindowOrgEx}, {"GetViewportOrgEx", g_GetViewportOrgEx},
	{"SetWindowExtEx", g_SetWindowExtEx}, {"SetViewportExtEx", g_SetViewportExtEx},
	{"GetWindowExtEx", g_GetWindowExtEx}, {"GetViewportExtEx", g_GetViewportExtEx},
	{"ExtSelectClipRgn", g_ExtSelectClipRgn},
	{"DPtoLP", g_DPtoLP}, {"LPtoDP", g_LPtoDP}, {"GetDCOrgEx", g_GetDCOrgEx},
	{"SetWorldTransform", g_SetWorldTransform},
	{"ModifyWorldTransform", g_ModifyWorldTransform},
	{"SetGraphicsMode", g_SetGraphicsMode}, {"GdiFlush", g_GdiFlush},
	{"SetTextAlign", g_SetTextAlign}, {"SetStretchBltMode", g_SetStretchBltMode},
	{"CreateFontA", g_CreateFontA}, {"ExtCreatePen", g_ExtCreatePen},
	{"EnumFontFamiliesA", g_EnumFontFamiliesA},
	{"EnumFontFamiliesW", g_EnumFontFamiliesW},
	{"EnumFontFamiliesExA", g_EnumFontFamiliesExA},
	{"EnumFontFamiliesExW", g_EnumFontFamiliesExW},
	{"EnumFontsA", g_EnumFontsA}, {"EnumFontsW", g_EnumFontsW},
	{"CreateDCA", g_CreateDCA}, {"CreateDCW", g_CreateDCA},
	{"CreatePalette", g_CreatePalette}, {"SelectPalette", g_SelectPalette},
	{"RealizePalette", g_RealizePalette}, {"UpdateColors", g_UpdateColors},
	{"CreatePolygonRgn", g_CreatePolygonRgn}, {"CombineRgn", g_CombineRgn},
	{"EqualRgn", g_EqualRgn}, {"OffsetRgn", g_OffsetRgn},
	{"GetRgnBox", g_GetRgnBox}, {"RectInRegion", g_RectInRegion},
	{"Polyline", g_Polyline}, {"Polygon", g_Polygon},
	{"PolyPolygon", g_PolyPolygon},
	{"Arc", g_Arc}, {"Pie", g_Pie},
	{"StartDocA", g_StartDocA}, {"EndDoc", g_EndDoc},
	{"StartPage", g_StartPage}, {"EndPage", g_EndPage},
	{"AbortDoc", g_AbortDoc}, {"SetAbortProc", g_SetAbortProc},
	// user32 additions
	{"GetCursorPos", u_GetCursorPos}, {"GetKeyState", u_GetKeyState},
	{"GetClipboardOwner", u_GetClipboardOwner}, {"MessageBeep", u_MessageBeep},
	{"PostThreadMessageA", u_PostThreadMessageA},
	{"SetActiveWindow", u_SetActiveWindow},
	{"SetForegroundWindow", u_SetForegroundWindow},
	{"BringWindowToTop", u_BringWindowToTop}, {"OpenIcon", u_OpenIcon},
	{"AdjustWindowRectEx", u_AdjustWindowRectEx},
	{"MapWindowPoints", u_MapWindowPoints},
	{"WindowFromPoint", u_WindowFromPoint},
	{"SystemParametersInfoA", u_SysParamsInfo},
	{"GetUpdateRgn", u_GetUpdateRgn}, {"ValidateRgn", u_ValidateRgn},
	// comctl32
	{"_TrackMouseEvent", u__TrackMouseEvent},
	// ole32
	{"OleInitialize", o_OleInitialize}, {"OleUninitialize", o_OleUninitialize},
	{"CoCreateInstance", o_CoCreateInstance},
	{"CoInitializeEx", o_CoInitializeEx},
	{"CoTaskMemAlloc", o_CoTaskMemAlloc}, {"CoTaskMemFree", o_CoTaskMemFree},
	{"RegisterDragDrop", o_RegisterDragDrop}, {"DoDragDrop", o_DoDragDrop},
	{"ReleaseStgMedium", o_ReleaseStgMedium},
	// shell32
	{"SHBrowseForFolderA", sh_BrowseForFolderA},
	// comdlg32
	{"GetOpenFileNameA", cd_GetOpenFileNameA},
	{"GetSaveFileNameA", cd_GetSaveFileNameA},
	{"GetOpenFileNameW", cd_GetOpenFileNameW},
	{"GetSaveFileNameW", cd_GetSaveFileNameW},
	{"SHGetMalloc", sh_GetMalloc}, {"SHGetPathFromIDListA", sh_GetPathFromIDListA},
	// kernel32 additions
	{"lstrcmpA", k_lstrcmpA}, {"lstrcmpiA", k_lstrcmpiA},
	{"GetLocaleInfoA", k_GetLocaleInfoA},
	// msvcrt additions
	{"_chsize", m__chsize}, {"_execvp", m__execvp},
	{"ctime", m_ctime}, {"rewind", m_rewind},
	{"mbstowcs", m_mbstowcs}, {"wcstombs", m_wcstombs},
	{"_setjmp", m__setjmp},
	{"_stat", m__stat}, {"_fstat", m__fstat},
	{"_stati64", m__stati64}, {"_fstati64", m__fstati64},
	{"_findfirst", m__findfirst}, {"_findnext", m__findnext},
	{"_findclose", m__findclose},
	{"_sys_nerr", &wb_sys_nerr_v, 1}, {"__lc_codepage", &wb_lc_codepage_v, 1},
	{"acos", acos}, {"asin", asin}, {"atan", atan}, {"atan2", atan2},
	{"ceil", ceil}, {"cos", cos}, {"sin", sin}, {"tan", tan},
	{"sqrt", sqrt}, {"pow", pow}, {"log", log}, {"log10", log10},
	{"exp", exp}, {"fabs", fabs}, {"floor", floor}, {"fmod", fmod},
	{"gmtime", gmtime}, {"localtime", localtime}, {"mktime", mktime},
	{"time", time}, {"difftime", difftime},
	// comdlg32
	{"GetOpenFileNameA", c_GetOpenFileNameA}, {"GetOpenFileNameW", c_GetOpenFileNameW},
	{"GetSaveFileNameA", c_GetSaveFileNameA}, {"GetSaveFileNameW", c_GetSaveFileNameW},
	{"CommDlgExtendedError", c_CommDlgExtendedError},
	{"ChooseColorA", c_ChooseColorA}, {"ChooseColorW", c_ChooseColorA},
	{"ChooseFontA", c_ChooseFontA}, {"ChooseFontW", c_ChooseFontW},
	{"PrintDlgA", c_PrintDlgA}, {"PrintDlgW", c_PrintDlgW},
	{"FindTextA", c_FindTextA}, {"FindTextW", c_FindTextW},
	// ws2_32
	{"WSAStartup", s_WSAStartup}, {"WSACleanup", s_WSACleanup},
	{"WSASocketA", s_WSASocketA}, {"WSAGetLastError", s_WSAGetLastError},
	{"WSASetLastError", s_WSASetLastError}, {"WSAEventSelect", s_WSAEventSelect},
	{"WSAEnumNetworkEvents", s_WSAEnumNetworkEvents}, {"__WSAFDIsSet", s___WSAFDIsSet},
	{"socket", s_socket}, {"accept", s_accept}, {"bind", s_bind},
	{"closesocket", s_closesocket}, {"connect", s_connect},
	{"listen", s_listen}, {"recv", s_recv}, {"send", s_send},
	{"select", s_select}, {"setsockopt", s_setsockopt},
	{"shutdown", s_shutdown}, {"getsockopt", s_getsockopt},
	{"getsockname", s_getsockname}, {"getpeername", s_getpeername},
	{"ioctlsocket", s_ioctlsocket}, {"sendto", s_sendto},
	{"recvfrom", s_recvfrom},
	{"gethostname", s_gethostname}, {"gethostbyaddr", s_gethostbyaddr},
	{"gethostbyname", s_gethostbyname},
	{"getservbyname", s_getservbyname}, {"getservbyport", s_getservbyport},
	{"getaddrinfo", s_getaddrinfo}, {"freeaddrinfo", s_freeaddrinfo},
	{"getnameinfo", s_getnameinfo},
	{"inet_addr", s_inet_addr}, {"inet_ntoa", s_inet_ntoa},
	{"htons", s_htons}, {"htonl", s_htonl},
	{"ntohs", s_ntohs}, {"ntohl", s_ntohl},
	// ntdll
	{"RtlAllocateHeap", n_RtlAllocateHeap}, {"RtlFreeHeap", n_RtlFreeHeap},
	{"RtlMultiByteToUnicodeN", n_RtlMultiByteToUnicodeN},
	{"RtlUnicodeToOemN", n_RtlUnicodeToOemN}, {"RtlUnwind", n_RtlUnwind},
	{"AcquireSRWLockExclusive", n_AcquireSRWLockExclusive},
	{"ReleaseSRWLockExclusive", n_ReleaseSRWLockExclusive},
	{"InitializeSRWLock", n_RtlNop},
	{"SleepConditionVariableSRW", n_RtlNop}, {"WakeAllConditionVariable", n_RtlNop},
	// msvcrt — crt plumbing
	{"_errno", m__errno}, {"__p___argv", m___p___argv},
	{"__p___initenv", m___p___initenv}, {"__p__environ", m___p__environ},
	{"__p___mb_cur_max", m___p___mb_cur_max}, {"__p__commode", m___p__commode},
	{"__p__fmode", m___p__fmode}, {"__p__timezone", m___p__timezone},
	{"__p__iob", m___p__iob},
	{"__getmainargs", m___getmainargs}, {"__wgetmainargs", m___wgetmainargs},
	{"__set_app_type", m___set_app_type}, {"__setusermatherr", m___setusermatherr},
	{"_initterm", m__initterm}, {"_initterm_e", m__initterm},
	{"_controlfp", m__controlfp}, {"_XcptFilter", m__XcptFilter},
	{"_except_handler4_common", m__except_handler4_common},
	{"_except_handler3", m_except_handler3},
	{"_except_handler4", m_except_handler4},
	{"__CxxFrameHandler3", m_cxx_frame_handler3},
	{"__global_unwind2", m_global_unwind2},
	{"__local_unwind2", m_local_unwind2},
	{"_RtlUnwind", n_RtlUnwind},
	{"_amsg_exit", m__amsg_exit}, {"_cexit", m__cexit},
	{"exit", m_exit}, {"_exit", m__exit}, {"abort", m_abort},
	{"atexit", m_atexit}, {"signal", m_signal},
	{"_filbuf", w_filbuf}, {"_flsbuf", w_flsbuf},
	{"_open", m__open}, {"_close", m__close}, {"_read", m__read}, {"_write", m__write},
	{"_lseeki64", m__lseeki64}, {"_telli64", m__telli64}, {"_lseek", m__lseek},
	{"_isatty", m__isatty}, {"_unlink", m__unlink}, {"_mkdir", m__mkdir},
	{"_rmdir", m__rmdir}, {"_chdir", m__chdir}, {"_chmod", m__chmod},
	{"_access", m__access}, {"_getcwd", m__getcwd}, {"_fullpath", m__fullpath},
	{"_fileno", m__fileno}, {"_fdopen", m__fdopen},
	{"_get_osfhandle", m__get_osfhandle}, {"_open_osfhandle", m__open_osfhandle},
	{"_pipe", m__pipe}, {"_dup", m__dup}, {"_dup2", m__dup2},
	{"_getpid", m__getpid}, {"_umask", m__umask}, {"_setmode", m__setmode},
	{"_putenv", m__putenv}, {"_spawnve", m__spawnve}, {"_wsystem", m__wsystem},
	{"_beginthreadex", m__beginthreadex}, {"_endthreadex", m__endthreadex},
	{"_beginthread", m__beginthread}, {"_endthread", m__endthread},
	{"system", m_system}, {"_creat", m__creat}, {"_mktemp", m__mktemp},
	{"_mktime64", m__mktime64}, {"_gmtime64", m__gmtime64},
	{"_localtime64", m__localtime64}, {"_tzset", m__tzset},
	{"_getch", m__getch}, {"_getche", m__getche},
	{"_stat64i32", m__stat64i32}, {"_fstat64i32", m__fstat64i32},
	{"_setjmp3", m__setjmp3},
	{"setlocale", m_setlocale}, {"localeconv", m_localeconv},
	{"strerror", m_strerror}, {"towupper", m_towupper},
	{"wcslen", m_wcslen}, {"wcscpy", m_wcscpy}, {"wcsncmp", m_wcsncmp},
	{"_wcsnicmp", m__wcsnicmp}, {"_wcsicmp", m__wcsicmp},
	{"_ultow", m__ultow}, {"wcscpy_s", m_wcscpy_s}, {"wcscat_s", m_wcscat_s},
	{"strcpy_s", m_strcpy_s},
	// msvcrt streams (our own MSFILE impls — the PE passes msvcrt-shaped FILEs)
	{"fopen", w_fopen}, {"fclose", w_fclose}, {"fread", w_fread},
	{"fwrite", w_fwrite}, {"fseek", w_fseek}, {"ftell", w_ftell},
	{"fgets", w_fgets}, {"fputs", w_fputs}, {"fputc", w_fputc},
	{"fgetc", w_fgetc}, {"getc", w_fgetc},
	{"fprintf", w_fprintf}, {"vfprintf", w_vfprintf}, {"vprintf", w_vprintf},
	{"feof", w_feof}, {"ferror", w_ferror}, {"clearerr", w_clearerr},
	{"ungetc", w_ungetc}, {"setbuf", w_setbuf}, {"setvbuf", w_setvbuf},
	{"fflush", w_fflush}, {"puts", w_puts},
	// plain libc — our impls are cdecl but names match; stdcall callers push
	// a fixed arg count and these never `ret n` — fine on i386 since gcc
	// emits cdecl `ret` for these regardless of how the caller cleans up.
	{"malloc", malloc}, {"calloc", calloc}, {"realloc", realloc}, {"free", free},
	{"memcpy", memcpy}, {"memmove", memmove}, {"memset", memset},
	{"memchr", memchr}, {"memcmp", memcmp},
	{"strcpy", strcpy}, {"strncpy", strncpy}, {"strcat", strcat},
	{"strcmp", strcmp}, {"strncmp", strncmp}, {"strchr", strchr},
	{"strrchr", strrchr}, {"strstr", strstr}, {"strspn", strspn},
	{"strcspn", strcspn}, {"strpbrk", strpbrk}, {"strlen", strlen},
	{"strtok", strtok}, {"strtol", strtol}, {"strtoul", strtoul},
	{"atof", atof}, {"atoi", atoi}, {"atol", atoi},
	{"tolower", tolower}, {"toupper", toupper},
	{"isalpha", isalpha}, {"isdigit", isdigit}, {"isalnum", isalnum},
	{"isspace", isspace}, {"isprint", isprint}, {"isgraph", isgraph},
	{"islower", islower}, {"isupper", isupper}, {"ispunct", ispunct},
	{"iscntrl", iscntrl}, {"isxdigit", isxdigit},
	{"_isctype", m__isctype},
	{"_pctype", (void*)&wb_pctype_ptr, 1},
	{"__mb_cur_max", (void*)&wb_mb_cur_max, 1},
	{"sprintf", sprintf}, {"snprintf", snprintf}, {"vsnprintf", vsnprintf},
	{"_snprintf", snprintf},
	{"vsprintf", m_vsprintf},
	{"sscanf", sscanf}, {"fscanf", m_fscanf},
	{"printf", printf}, {"putchar", putchar},
	{"raise", m_raise},
	{"getenv", getenv}, {"strdup", strdup}, {"_strdup", strdup},
	{"_strupr", m__strupr}, {"_onexit", m__onexit}, {"onexit", m__onexit},
	{"__dllonexit", m___dllonexit},
	{"_iob", (void*)w_iob, 1},
	{"_stricmp", strcasecmp}, {"_strnicmp", strncasecmp},
	{"strcoll", strcmp}, {"_stricoll", strcasecmp}, {"_strncoll", strncasecmp},
	{"_strnicoll", strncasecmp}, {"_strncnt", strncasecmp},
	{"rename", rename}, {"remove", unlink},
	{"qsort", qsort}, {"bsearch", m_bsearch},
	{"rand", rand}, {"srand", srand}, {"clock", clock}, {"time", time},
	{"_ctime64", m__ctime64}, {"_ctime32", m__ctime64},
	{"_vsnprintf", vsnprintf},
	{"strftime", strftime}, {"ldexp", ldexp}, {"longjmp", longjmp},
	{"putc", m_putc}, {"_putchar", putchar},
	{"abs", abs}, {"labs", abs}, {"terminate", m_abort},
	{"?terminate@@YAXXZ", m_abort},
	{"__time64_t", time},
	// wide msvcrt
	{"_snwprintf", m__snwprintf}, {"swprintf", m_swprintf},
	{"_vsnwprintf", m__vsnwprintf}, {"_wtoi", m__wtoi},
	{"wcscmp", m_wcscmp}, {"wcsncmp", m_wcsncmp},
	{"_wcsnicmp", m__wcsnicmp}, {"wcscpy", m_wcscpy},
	{"wcsncpy", m_wcsncpy}, {"wcscat", m_wcscat},
	{"wcslen", m_wcslen}, {"wcsrchr", m_wcsrchr},
	{"iswctype", m_iswctype}, {"_assert", m__assert},
	{"_amsg_exit", m__amsg_exit}, {"_cexit", m__cexit},
	{"_fpreset", m__fpreset}, {"__set_app_type", m__set_app_type},
	{"__setusermatherr", m__setusermatherr},
	{"__lconv_init", m__lconv_init}, {"__winitenv", m__winitenv},
	{"_ftol", m__ftol}, {"_initterm", m__initterm},
	{"__wgetmainargs", m___wgetmainargs},
	{"_wcmdln", &wb_wcmdln_p, 1},
	{"_acmdln", &w_acmdln_v, 1}, {"_fmode", &w_fmode, 1},
	{"__initenv", &w_environ, 1}, {"_winmajor", &w_winmajor_v, 1},
	{"_strlwr", m__strlwr}, {"_lock", m__lock}, {"_unlock", m__unlock},
	{"_spawnvp", m__spawnvp}, {"_cwait", m__cwait},
	{"strtod", strtod},
	{"signal", m_signal},
	// wide-char file path + stream family
	{"_wfopen", m__wfopen}, {"_wopen", m__wopen},
	{"_wcreat", m__wcreat}, {"_wunlink", m__wunlink},
	{"_wremove", m__wunlink}, {"_wrename", m__wrename},
	{"_wmkdir", m__wmkdir}, {"_wrmdir", m__wrmdir},
	{"_wchdir", m__wchdir}, {"_wchmod", m__wchmod},
	{"_waccess", m__waccess}, {"_wstat64i32", m__wstat64i32},
	{"_wstat64", m__wstat64}, {"_wstat", m__wstat64i32},
	{"_wgetcwd", m__wgetcwd}, {"_wfullpath", m__wfullpath},
	{"_wgetenv", m__wgetenv}, {"fputws", m_fputws},
	{"_fputws", m_fputws}, {"fgetws", m_fgetws},
	{"_fgetws", m_fgetws}, {"getwc", m_getwc}, {"_getwc", m_getwc},
	{"putwc", m_putwc}, {"_putwc", m_putwc},
	{"ungetwc", m_ungetwc}, {"fwide", m_fwide},
	{"difftime", m_difftime}, {"perror", m_perror},
	// kernel32 W + misc
	{"lstrlenW", k_lstrlenW}, {"lstrlenA", k_lstrlenA},
	{"lstrcpyW", k_lstrcpyW},
	{"MultiByteToWideChar", k_MultiByteToWideChar},
	{"WideCharToMultiByte", k_WideCharToMultiByte},
	{"MulDiv", k_MulDiv}, {"GetStartupInfoW", k_GetStartupInfoW},
	{"GetStartupInfoA", k_GetStartupInfoA},
	{"AddAtomA", k_AddAtomA}, {"FindAtomA", k_FindAtomA},
	{"GetAtomNameA", k_GetAtomNameA},
	{"GetProfileStringA", k_GetProfileStringA},
	{"WriteProfileStringA", k_WriteProfileStringA},
	{"GlobalLock", k_GlobalLock}, {"GlobalUnlock", k_GlobalUnlock},
	{"GetLocalTime", k_GetLocalTime},
	{"GetDateFormatW", k_GetDateFormatW},
	{"GetTimeFormatW", k_GetTimeFormatW},
	{"GetUserDefaultUILanguage", k_GetUserDefaultUILanguage},
	{"FormatMessageW", k_FormatMessageW},
	{"IsTextUnicode", k_IsTextUnicode},
	// advapi32
	{"RegOpenKeyW", a_RegOpenKeyW}, {"RegOpenKeyA", a_RegOpenKeyA},
	{"RegOpenKeyExW", a_RegOpenKeyExW}, {"RegOpenKeyExA", a_RegOpenKeyExA},
	{"RegCreateKeyExW", a_RegCreateKeyExW}, {"RegCreateKeyExA", a_RegCreateKeyExA},
	{"RegSetValueExW", a_RegSetValueExW}, {"RegSetValueExA", a_RegSetValueExA},
	{"RegQueryValueExW", a_RegQueryValueExW}, {"RegQueryValueExA", a_RegQueryValueExA},
	{"RegCloseKey", a_RegCloseKey},
	// shell32
	{"DragAcceptFiles", s_DragAcceptFiles},
	{"DragQueryFileW", s_DragQueryFileW},
	{"DragFinish", s_DragFinish},
	{"SHAddToRecentDocs", s_SHAddToRecentDocs},
	{"ShellAboutW", s_ShellAboutW}, {"ShellExecuteW", s_ShellExecuteW},
	{"ShellExecuteA", s_ShellExecuteA},
	// gdi32
	{"StartDocW", g_StartDocW},
	{"SetMapMode", g_SetMapMode},
	{"GetDeviceCaps", g_GetDeviceCaps}, {"DeleteDC", g_DeleteDC},
	{"TextOutW", g_TextOutW},
	{"GetTextExtentPoint32W", g_GetTextExtentPoint32W},
	{"CreateFontIndirectW", g_CreateFontIndirectW},
	// comctl32
	{"CreateStatusWindowW", c_CreateStatusWindowW},
	{"CreateStatusWindowA", c_CreateStatusWindowA},
	{"CreateStatusWindow", c_CreateStatusWindowA},
	{"InitCommonControls", c_InitCommonControls},
	{"InitCommonControlsEx", c_InitCommonControlsEx},
	{"CreateToolbarEx", c_CreateToolbarExA},
	{"CreateMappedBitmap", u_LoadIconA},
	// comdlg32
	{"GetOpenFileNameW", c_GetOpenFileNameW},
	{"GetSaveFileNameW", c_GetSaveFileNameW},
	{"GetFileTitleW", c_GetFileTitleW},
	{"PageSetupDlgW", c_PageSetupDlgW}, {"PrintDlgW", c_PrintDlgW},
	{"ChooseFontW", c_ChooseFontW}, {"FindTextW", c_FindTextW},
	{"ReplaceTextW", c_ReplaceTextW},
	// user32 W + stubs
	{"CreateWindowExW", u_CreateWindowExW},
	{"SetWindowTextW", u_SetWindowTextW},
	{"GetWindowTextW", u_GetWindowTextW},
	{"GetWindowTextLengthW", u_GetWindowTextLengthW},
	{"MessageBoxW", u_MessageBoxW},
	{"GetDlgItemTextW", u_GetDlgItemTextW},
	{"SetDlgItemTextW", u_SetDlgItemTextW},
	{"LoadStringW", u_LoadStringW},
	{"DialogBoxParamW", u_DialogBoxParamW},
	{"IsDialogMessageW", u_IsDialogMessageW},
	{"LoadAcceleratorsW", u_LoadAcceleratorsW},
	{"LoadMenuW", u_LoadMenuW},
	{"LoadCursorW", u_LoadCursorW}, {"LoadIconW", u_LoadIconW},
	{"MonitorFromRect", u_MonitorFromRect},
	{"GetMonitorInfoW", u_GetMonitorInfoW},
	{"GetWindowRect", u_GetWindowRect}, {"SetRect", u_SetRect},
	{"CopyRect", u_CopyRect}, {"InflateRect", u_InflateRect},
	{"OffsetRect", u_OffsetRect}, {"IntersectRect", u_IntersectRect},
	{"PtInRect", u_PtInRect}, {"CheckRadioButton", u_CheckRadioButton},
	{"SetWindowLongA", u_SetWindowLongA}, {"wvsprintfA", u_wvsprintfA},
	{"DrawIconEx", u_DrawIconEx},
	{"CreatePatternBrush", g_CreatePatternBrush},
	{"ExcludeClipRect", g_ExcludeClipRect},
	{"SetBrushOrgEx", g_SetBrushOrgEx},
	{"LoadBitmapA", u_LoadBitmapA}, {"LoadBitmapW", u_LoadBitmapA},
	{"SetWindowLongW", u_SetWindowLongW},
	{"SetProcessDefaultLayout", u_SetProcessDefaultLayout},
	{"RegisterWindowMessageW", u_RegisterWindowMessageW},
	{"IsClipboardFormatAvailable", u_IsClipboardFormatAvailable},
	{"OpenClipboard", u_OpenClipboard}, {"CloseClipboard", u_CloseClipboard},
	{"EmptyClipboard", u_EmptyClipboard},
	{"SetClipboardData", u_SetClipboardData},
	{"GetClipboardData", u_GetClipboardData},
	{"GetKeyboardState", u_GetKeyboardState},
	{"GetAsyncKeyState", u_GetAsyncKeyState},
	{"GetKeyboardLayout", u_GetKeyboardLayout},
	{"MapVirtualKeyExA", u_MapVirtualKeyExA},
	{"MapVirtualKeyExW", u_MapVirtualKeyExW},
	{"ToAsciiEx", u_ToAsciiEx},
	{"GetParent", u_GetParent},
	{"GetWindowLongA", u_GetWindowLongA},
	{"GetWindowLongW", u_GetWindowLongW},
	{"GetClassNameA", u_GetClassNameA},
	{"IsWindowEnabled", u_IsWindowEnabled},
	{"SendDlgItemMessageA", u_SendDlgItemMessageA},
	{"SendDlgItemMessageW", u_SendDlgItemMessageW},
	{"DrawFrameControl", u_DrawFrameControl},
	{"DrawStateA", u_DrawStateA},
	{"BeginDeferWindowPos", u_BeginDeferWindowPos},
	{"DeferWindowPos", u_DeferWindowPos},
	{"EndDeferWindowPos", u_EndDeferWindowPos},
	{"CheckMenuItem", u_CheckMenuItem},
	{"EnableMenuItem", u_EnableMenuItem},
	{"CallWindowProcW", u_CallWindowProcW},
	{"WinHelpW", u_WinHelpW},
	{"PostMessageW", u_PostMessageW},
	{"SendMessageW", u_SendMessageW},
	{"GetMessageW", u_GetMessageW},
	{"DispatchMessageW", u_DispatchMessageW},
	{0, 0}
};

// unimplemented imports get a generated thunk that names the call and exits.
#define MAX_UNIMPL 512
static char* unimpl_names[MAX_UNIMPL];
static unsigned unimpl_n;
static unsigned char* thunk_pool;
static unsigned thunk_i;

static void CDECL unimpl_report(unsigned idx, unsigned caller){
	const char* nm = (idx < unimpl_n) ? unimpl_names[idx] : "??";
	printf("\nWINEBOX: unimplemented import %s (idx=%u caller=%x)\n",
	       nm, idx, caller);
	trc_dump();
	fflush(stdout);
	w_exit(0xEE);
}
static unsigned make_thunk(unsigned idx){
	unsigned char* t = thunk_pool + thunk_i * 16;
	thunk_i++;
	// mov eax,[esp] ; push eax ; push idx ; jmp unimpl_report
	// -> report(idx, caller_retaddr), real ret sits above caller
	t[0] = 0x8B; t[1] = 0x04; t[2] = 0x24;
	t[3] = 0x50;
	t[4] = 0x68;
	memcpy(t + 5, &idx, 4);
	t[9] = 0xE9;
	int rel = (int)((unsigned char*)unimpl_report - (t + 14));
	memcpy(t + 10, &rel, 4);
	return (unsigned)t;
}

// ---- bound-import call trace ----------------------------------------------
// each bound IAT slot gets a stub: save eax, push caller+idx, record in a
// 16-entry ring, restore, tail-jmp to the real fn. Dumped on unhandled fault.
static const char* trc_names[2048];
static unsigned trc_n;
static unsigned trc_ring[16];
static unsigned trc_ri;
static unsigned char* trc_pool;
static unsigned trc_i;
static void CDECL trc_rec(unsigned idx, unsigned caller){
	(void)caller;
	trc_ring[trc_ri++ & 15] = idx;
}
static void trc_dump(void){
	printf("TRACE last:");
	for(int i = 0; i < 16; i++){
		unsigned idx = trc_ring[(trc_ri + i) & 15];
		if(idx < trc_n) printf(" %s", trc_names[idx]);
	}
	printf("\n");
}
static unsigned make_trace(unsigned idx, unsigned real){
	unsigned char* t = trc_pool + trc_i * 32;
	trc_i++;
	t[0] = 0x50;                          // push eax
	t[1] = 0x8B; t[2] = 0x44; t[3] = 0x24; t[4] = 0x08;
	                                      // mov eax,[esp+8]  (caller ret)
	t[5] = 0x50;                          // push eax (arg2)
	t[6] = 0x68; memcpy(t + 7, &idx, 4);  // push idx (arg1)
	t[11] = 0xE8;
	int rc = (int)((unsigned char*)trc_rec - (t + 16));
	memcpy(t + 12, &rc, 4);               // call trc_rec
	t[16] = 0x83; t[17] = 0xC4; t[18] = 0x08;  // add esp,8
	t[19] = 0x58;                         // pop eax
	t[20] = 0xE9;
	int rj = (int)(real - (unsigned)(t + 25));
	memcpy(t + 21, &rj, 4);               // jmp real
	return (unsigned)t;
}

// ---------------------------------------------------------------- TEB / PEB

static void build_teb(void){
#ifndef WINBOX_HOST
	__syscall1(71, 0);                    // SYS_MAP_LOW_PAGE: linear 0
	__syscall1(71, 0x1000);               // PEB page
#endif
	// the TEB lives at linear 0 (flat fs); hide the constant from gcc, which
	// otherwise proves a null deref and emits ud2 (-fisolate-erroneous-paths)
	unsigned base0;
	__asm__ volatile("" : "=r"(base0) : "0"(0));
	teb = (unsigned char*)base0;
	unsigned* t = (unsigned*)teb;
	t[0x00 / 4] = 0xFFFFFFFFu;              // SEH chain head = none
	t[0x04 / 4] = 0x08800000;               // stack base
	t[0x08 / 4] = 0x087FF000;               // stack limit
	t[0x18 / 4] = 0;                        // self
	t[0x20 / 4] = (unsigned)getpid();       // pid
	t[0x24 / 4] = 1;                        // tid
	t[0x2C / 4] = (unsigned)(teb + 0x800);  // TLS slot array
	t[0x30 / 4] = 0x1000;                   // PEB pointer
	t[0x34 / 4] = 0;                        // last error value
	unsigned base1;
	__asm__ volatile("" : "=r"(base1) : "0"(0x1000));
	unsigned* p = (unsigned*)base1;
	p[2] = (unsigned)img_base;              // PEB.ImageBaseAddress
	tls_slots = (unsigned*)(teb + 0x800);
}

// ---------------------------------------------------------------- loader

// ---- real-DLL modules --------------------------------------------------------
// Import descriptors name a DLL file; when that file actually exists in the
// app's directory (or /APPS) we load it as a second PE32 module instead of
// binding against the builtin table. Exports resolve by name or ordinal and
// DllMain runs DLL_PROCESS_ATTACH once its own imports are bound.
static wb_mod_t* wb_modules;

static void bind_imports(unsigned char* base);
static wb_mod_t* wb_mod_load(const char* dll);

static const char* wb_basename(const char* dll){
	const char* p = strrchr(dll, '/'); p = p ? p + 1 : dll;
	const char* b = strrchr(p, '\\'); return b ? b + 1 : p;
}
static wb_mod_t* wb_mod_find(const char* dll){
	const char* p = wb_basename(dll);
	for(wb_mod_t* m = wb_modules; m; m = m->next)
		if(!strncasecmp(m->name, p, 64)) return m;
	return 0;
}
static wb_mod_t* wb_mod_by_base(unsigned h){
	for(wb_mod_t* m = wb_modules; m; m = m->next)
		if((unsigned)m->base == h) return m;
	return 0;
}
static void* wb_builtin_addr(const char* fn){
	for(int k = 0; imports[k].name; k++)
		if(!strcmp(imports[k].name, fn)) return imports[k].fn;
	return 0;
}
// A forwarded export (rva inside the export dir) is an ASCII "DLL.Func"
// string — resolve it against the target module or the builtin table.
static unsigned wb_exp_fixup(wb_mod_t* m, unsigned rva){
	if(!rva) return 0;
	if(m->exp_sz && rva >= m->exp_rva && rva < m->exp_rva + m->exp_sz){
		const char* s = (const char*)(m->base + rva);
		const char* dot = strrchr(s, '.');
		if(!dot) return 0;
		char dn[96], fn[96];
		unsigned pl = (unsigned)(dot - s);
		if(pl + 5 >= sizeof(dn)) return 0;
		memcpy(dn, s, pl); dn[pl] = 0; strcat(dn, ".DLL");
		snprintf(fn, sizeof(fn), "%s", dot + 1);
		wb_mod_t* t = wb_mod_find(dn);
		if(!t) t = wb_mod_load(dn);
		if(t){
			unsigned char* d = t->base + t->exp_rva;
			unsigned nn = *(unsigned*)(d + 24);
			unsigned* nm = (unsigned*)(t->base + *(unsigned*)(d + 32));
			unsigned short* oo = (unsigned short*)(t->base + *(unsigned*)(d + 36));
			unsigned* fa = (unsigned*)(t->base + *(unsigned*)(d + 28));
			for(unsigned i = 0; i < nn; i++)
				if(!strcmp((const char*)(t->base + nm[i]), fn))
					return wb_exp_fixup(t, fa[oo[i]]);
			return 0;
		}
		return (unsigned)wb_builtin_addr(fn);
	}
	return (unsigned)(m->base + rva);
}
static unsigned wb_exp_byname(wb_mod_t* m, const char* fn){
	if(!m || !m->exp_rva) return 0;
	unsigned char* d = m->base + m->exp_rva;
	unsigned nn = *(unsigned*)(d + 24);
	unsigned* nm = (unsigned*)(m->base + *(unsigned*)(d + 32));
	unsigned short* oo = (unsigned short*)(m->base + *(unsigned*)(d + 36));
	unsigned* fa = (unsigned*)(m->base + *(unsigned*)(d + 28));
	for(unsigned i = 0; i < nn; i++)
		if(!strcmp((const char*)(m->base + nm[i]), fn))
			return wb_exp_fixup(m, fa[oo[i]]);
	return 0;
}
static unsigned wb_exp_byord(wb_mod_t* m, unsigned ord){
	if(!m || !m->exp_rva) return 0;
	unsigned char* d = m->base + m->exp_rva;
	unsigned bo = *(unsigned*)(d + 16);
	unsigned nf = *(unsigned*)(d + 20);
	unsigned* fa = (unsigned*)(m->base + *(unsigned*)(d + 28));
	if(ord < bo || ord - bo >= nf) return 0;
	return wb_exp_fixup(m, fa[ord - bo]);
}
// Map a PE32 file's headers + sections into a fresh user buffer and apply
// base relocations. Returns the aligned image base or NULL.
static unsigned char* wb_map_pe(int fd, unsigned* psize, unsigned* pentry,
                                unsigned* pexp, unsigned* pexpsz){
	unsigned char dos[64];
	if(read(fd, dos, 64) != 64 || dos[0] != 'M' || dos[1] != 'Z') return 0;
	unsigned pe = *(unsigned*)(dos + 0x3C);
	unsigned char coff[24];
	lseek(fd, pe, 0);
	if(read(fd, coff, 24) != 24 || coff[0] != 'P' || coff[1] != 'E') return 0;
	unsigned short nsec = *(unsigned short*)(coff + 6);
	unsigned short optsize = *(unsigned short*)(coff + 20);
	unsigned char* opt = malloc(optsize);
	if(read(fd, opt, optsize) != optsize){ free(opt); return 0; }
	if(*(unsigned short*)opt != 0x10B){ free(opt); return 0; }
	unsigned pref = *(unsigned*)(opt + 28);
	unsigned size = *(unsigned*)(opt + 56);
	unsigned size_hdr = *(unsigned*)(opt + 60);
	unsigned alloc = (size + 0xFFFF) & ~0xFFFFu;
	unsigned char* raw = malloc(alloc + 0x10000);
	if(!raw){ free(opt); return 0; }
	unsigned char* base = (unsigned char*)(((unsigned)raw + 0xFFFF) & ~0xFFFFu);
	memset(base, 0, size);
	unsigned char* sec = malloc(nsec * 40);
	if(read(fd, sec, nsec * 40) != nsec * 40){ free(sec); free(opt); return 0; }
	lseek(fd, 0, 0);
	read(fd, base, size_hdr);
	for(int i = 0; i < nsec; i++){
		unsigned char* s = sec + i * 40;
		unsigned vsize = *(unsigned*)(s + 8), vaddr = *(unsigned*)(s + 12);
		unsigned rawsz = *(unsigned*)(s + 16), rawpt = *(unsigned*)(s + 20);
		if(!vsize || !vaddr || !rawsz || !rawpt) continue;
		lseek(fd, rawpt, 0);
		read(fd, base + vaddr, rawsz > vsize ? vsize : rawsz);
	}
	unsigned r_rva = *(unsigned*)(opt + 96 + 5 * 8);
	long delta = (long)base - (long)pref;
	if(r_rva && delta){
		unsigned char* r = base + r_rva;
		while(r < base + size){
			unsigned page = *(unsigned*)r, sz = *(unsigned*)(r + 4);
			if(!page || sz < 8) break;
			unsigned short* e = (unsigned short*)(r + 8);
			for(unsigned i = 0; i < (sz - 8) / 2; i++){
				if((e[i] >> 12) == 3){
					unsigned* p = (unsigned*)(base + page + (e[i] & 0xFFF));
					*p += (unsigned)delta;
				}
			}
			r += sz;
		}
	}
	*pentry = *(unsigned*)(opt + 16);
	*pexp = *(unsigned*)(opt + 96 + 0 * 8);
	*pexpsz = *(unsigned*)(opt + 96 + 0 * 8 + 4);
	*psize = size;
	free(sec); free(opt);
	return base;
}
// Load a DLL file by name: search app cwd then /APPS (fs names are upper).
// Linked into wb_mods before its imports bind so circular references
// resolve; DllMain gets DLL_PROCESS_ATTACH after binding.
static wb_mod_t* wb_mod_load(const char* dll){
	wb_mod_t* m = wb_mod_find(dll);
	if(m) return m;
	const char* p = wb_basename(dll);
	char path[160];
	int fd = open(p, O_RDONLY);
	if(fd < 0){
		snprintf(path, sizeof(path), "/APPS/%s", p);
		for(char* c = path + 6; *c; c++) *c = (char)toupper((unsigned char)*c);
		fd = open(path, O_RDONLY);
	}
	if(fd < 0) return 0;
	unsigned size = 0, entry = 0, exp = 0, expsz = 0;
	unsigned char* base = wb_map_pe(fd, &size, &entry, &exp, &expsz);
	close(fd);
	if(!base) return 0;
	m = calloc(1, sizeof(*m));
	snprintf(m->name, sizeof(m->name), "%s", p);
	m->base = base; m->size = size; m->entry = entry;
	m->exp_rva = exp; m->exp_sz = expsz;
	m->next = wb_modules; wb_modules = m;
	bind_imports(base);
	if(entry)
		((int (STDCALL *)(unsigned,unsigned,void*))(base + entry))
			((unsigned)base, 1 /*DLL_PROCESS_ATTACH*/, 0);
	printf("WINEBOX: dll %s base=%x size=%x\n", m->name, (unsigned)base, size);
	return m;
}
// Bind one module's import descriptors. A descriptor whose DLL file exists
// resolves through the loaded module's export table; everything else falls
// back to the builtin imports[] table.
static void bind_imports(unsigned char* base){
	unsigned imp_rva = *(unsigned*)(base + *(unsigned*)(base + 0x3C) + 24 + 96 + 8);
	if(!imp_rva) return;
	if(!thunk_pool) thunk_pool = malloc(64 * 1024);
	if(!trc_pool) trc_pool = malloc(64 * 1024);
	unsigned char* d = base + imp_rva;
	while(d < base + *(unsigned*)(base + *(unsigned*)(base + 0x3C) + 24 + 56)){
		unsigned oft = *(unsigned*)d;
		unsigned name_rva = *(unsigned*)(d + 12);
		unsigned iat = *(unsigned*)(d + 16);
		if(!name_rva && !iat) break;
		const char* dll = (const char*)(base + name_rva);
		wb_mod_t* dm = wb_mod_load(dll);
		unsigned* ft = (unsigned*)(base + (oft ? oft : iat));
		unsigned* at = (unsigned*)(base + iat);
		for(int i = 0; ft[i] && i < 4000; i++){
			if(ft[i] & 0x80000000){
				unsigned ord = ft[i] & 0xFFFF;
				unsigned a = dm ? wb_exp_byord(dm, ord) : 0;
				if(a){ at[i] = a; continue; }
				char* nm = malloc(strlen(dll) + 32);
				sprintf(nm, "%s!#%u", dll, ord);
				at[i] = make_thunk(unimpl_n < MAX_UNIMPL ? unimpl_n : 0);
				if(unimpl_n < MAX_UNIMPL) unimpl_names[unimpl_n++] = nm;
			} else {
				const char* fn = (const char*)(base + ft[i] + 2);
				unsigned a = dm ? wb_exp_byname(dm, fn) : 0;
				if(a){ at[i] = a; continue; }
				const imp_t* m = 0;
				for(int k = 0; imports[k].name; k++)
					if(!strcmp(imports[k].name, fn)){ m = &imports[k]; break; }
				if(m){
					void* f = m->fn;
					if(m->data)
						at[i] = (unsigned)f;    // variable import
					else if(trc_n < 2048 && trc_i < 2048){
						trc_names[trc_n] = fn;
						at[i] = make_trace(trc_n++, (unsigned)f);
					} else at[i] = (unsigned)f;
				}
				else {
					char* nm = malloc(strlen(dll) + strlen(fn) + 2);
					sprintf(nm, "%s!%s", dll, fn);
					at[i] = make_thunk(unimpl_n < MAX_UNIMPL ? unimpl_n : 0);
					if(unimpl_n < MAX_UNIMPL) unimpl_names[unimpl_n++] = nm;
				}
			}
		}
		d += 20;
	}
}

static int load_pe(const char* path){
	int fd = open(path, O_RDONLY);
	if(fd < 0){ printf("WINEBOX: cannot open %s\n", path); return -1; }
	unsigned char dos[64];
	if(read(fd, dos, 64) != 64 || dos[0] != 'M' || dos[1] != 'Z'){
		printf("WINEBOX: not an MZ image\n");
		close(fd); return -1;
	}
	unsigned pe = *(unsigned*)(dos + 0x3C);
	unsigned char coff[24];
	lseek(fd, pe, 0);
	if(read(fd, coff, 24) != 24 || coff[0] != 'P' || coff[1] != 'E'){
		printf("WINEBOX: bad PE signature\n");
		close(fd); return -1;
	}
	unsigned short mach = *(unsigned short*)(coff + 4);
	unsigned short nsec = *(unsigned short*)(coff + 6);
	unsigned short optsize = *(unsigned short*)(coff + 20);
	if(mach != 0x14C){ printf("WINEBOX: not i386 (mach %x)\n", mach); close(fd); return -1; }
	unsigned char* opt = malloc(optsize);
	if(read(fd, opt, optsize) != optsize){ close(fd); return -1; }
	if(*(unsigned short*)opt != 0x10B){ printf("WINEBOX: not PE32\n"); close(fd); return -1; }
	img_entry = *(unsigned*)(opt + 16);
	img_pref_base = *(unsigned*)(opt + 28);
	tls_dir = *(unsigned*)(opt + 96 + 9 * 8);
	res_dir = *(unsigned*)(opt + 96 + 2 * 8);
	res_size = *(unsigned*)(opt + 96 + 2 * 8 + 4);
	unsigned pref_base = *(unsigned*)(opt + 28);
	img_size = *(unsigned*)(opt + 56);
	unsigned size_hdr = *(unsigned*)(opt + 60);
	unsigned char* sec = malloc(nsec * 40);
	if(read(fd, sec, nsec * 40) != nsec * 40){ close(fd); return -1; }

	unsigned reloc_rva0 = *(unsigned*)(opt + 96 + 5 * 8);
	unsigned alloc = (img_size + 0xFFFF) & ~0xFFFFu;
	img_base = 0;
#ifndef WINBOX_HOST
	if(!reloc_rva0){
		// IMAGE_FILE_RELOCS_STRIPPED binary — must run at its preferred
		// base. SYS_MAP_LOW_PAGE hands out zeroed user pages at fixed low
		// VAs (below USER_BASE); preferred bases like 0x400000 qualify.
		if(pref_base < 0x08000000u && !(pref_base & 0xFFF)){
			int ok = 1;
			for(unsigned va = pref_base; va < pref_base + alloc; va += 0x1000)
				if((int)__syscall1(71, va) < 0){ ok = 0; break; }
			if(ok) img_base = (unsigned char*)pref_base;
		}
	}
#endif
	if(!img_base){
		unsigned char* raw = malloc(alloc + 0x10000);
		if(!raw){ printf("WINEBOX: image alloc failed\n"); close(fd); return -1; }
		img_base = (unsigned char*)(((unsigned)raw + 0xFFFF) & ~0xFFFFu);
		memset(img_base, 0, img_size);
	}

	lseek(fd, 0, 0);
	read(fd, img_base, size_hdr);
	for(int i = 0; i < nsec; i++){
		unsigned char* s = sec + i * 40;
		unsigned vsize = *(unsigned*)(s + 8);
		unsigned vaddr = *(unsigned*)(s + 12);
		unsigned rawsz = *(unsigned*)(s + 16);
		unsigned rawpt = *(unsigned*)(s + 20);
		if(!vsize || !vaddr) continue;
		if(rawsz && rawpt){
			lseek(fd, rawpt, 0);
			read(fd, img_base + vaddr, rawsz > vsize ? vsize : rawsz);
		}
	}

	// base relocations — dir entry 5
	unsigned reloc_rva = *(unsigned*)(opt + 96 + 5 * 8);
	long delta = (long)img_base - (long)pref_base;
	if(reloc_rva && delta){
		unsigned char* r = img_base + reloc_rva;
		while(r < img_base + img_size){
			unsigned page = *(unsigned*)r, sz = *(unsigned*)(r + 4);
			if(!page || sz < 8) break;
			unsigned short* e = (unsigned short*)(r + 8);
			unsigned cnt = (sz - 8) / 2;
			for(unsigned i = 0; i < cnt; i++){
				unsigned type = e[i] >> 12, off = e[i] & 0xFFF;
				if(type == 3){
					unsigned* p = (unsigned*)(img_base + page + off);
					*p += (unsigned)delta;
				}
			}
			r += sz;
		}
	}

	close(fd);
	// imports — dir entry 1, shared with the DLL module loader. The exe's
	// own descriptors can also resolve through real .DLL files on disk.
	bind_imports(img_base);
	return 0;
}

// TLS directory (PE32 IMAGE_TLS_DIRECTORY32) — assign index 0, copy the raw
// template into a per-thread block, point tls_slots[0] at it, then run the
// callbacks with DLL_PROCESS_ATTACH like a real loader.
static void tls_init(void){
	if(!tls_dir) return;
	unsigned* t = (unsigned*)(img_base + tls_dir);
	unsigned raw_s = t[0], raw_e = t[1], idx_va = t[2], cb_va = t[3];
	if(idx_va) *(unsigned*)idx_va = 0;
	unsigned sz = raw_e - raw_s;
	unsigned char* blk = calloc(1, sz + 16);
	if(!blk) return;
	if(sz) memcpy(blk, (void*)raw_s, sz);
	tls_slots[0] = (unsigned)blk;
	if(cb_va){
		for(unsigned* cb = (unsigned*)cb_va; *cb; cb++)
			((void (STDCALL *)(unsigned,unsigned,void*)) *cb)
				((unsigned)img_base, 1, 0);
	}
}

static void run_pe(void){
	void (*entry)(void) = (void(*)(void))(img_base + img_entry);
	entry();
}

int main(int argc, char** argv){
	printf("WINEBOX: win32 console personality (build B4)\n");
	if(argc < 2){ printf("usage: winebox prog.exe [args]\n"); return 1; }
	strncpy(w_progname, argv[1], 255); w_progname[255] = 0;
	const char* base = strrchr(w_progname, '/');
	if(base) strcpy(w_progname, base + 1);

	w_argc = argc - 1;
	w_argv = argv + 1;
	static char* envp[8] = {"PATH=/APPS", "HOME=/APPDATA", "SYSTEMROOT=C:\\WIN", 0};
	w_environ = envp;
	int o = 0;
	for(int i = 1; i < argc && o < 500; i++){
		o += snprintf(cmdline_buf + o, sizeof(cmdline_buf) - o, "%s ", argv[i]);
	}
	w_acmdln_v = cmdline_buf;
	for(int i = 0; i < MAX_WH; i++) wh_fd[i] = -1;

	file_init(&w_iob[0], 0, M_IOREAD);
	file_init(&w_iob[1], 1, M_IOWRT);
	file_init(&w_iob[2], 2, M_IOWRT);
	wb_ctype_init();

	if(load_pe(argv[1]) < 0) return 1;
	printf("WINEBOX: loaded %s base=%x entry=%x size=%x\n",
	       w_progname, (unsigned)img_base, (unsigned)(img_base + img_entry), img_size);
	if(unimpl_n){
		printf("WINEBOX: %u unbound import(s)\n", unimpl_n);
		for(unsigned i = 0; i < unimpl_n; i++)
			printf("  UNBOUND %s\n", unimpl_names[i]);
	}
	build_teb();
	wb_wcmdln_p = m__wcmdln();
	seh_install();
	wb_builtin_classes();
	tls_init();
	reg_load();

	if(setjmp(exit_env) == 0) run_pe();
	for(wb_mod_t* m = wb_modules; m; m = m->next)   // DLL_PROCESS_DETACH
		if(m->entry)
			((int (STDCALL *)(unsigned,unsigned,void*))(m->base + m->entry))
				((unsigned)m->base, 0, 0);
	reg_save();
	printf("WINEBOX: session done, exit=%d\n", exited);
	return 0;
}
