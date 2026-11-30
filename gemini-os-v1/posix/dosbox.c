// dosbox.c — DOS environment on top of the 8086tiny CPU core.
//
// Loads a .COM/.EXE into emulated memory, builds a PSP, stubs the IVT with
// IRETs, and services int 10h/16h/1Ah/20h/21h/33h natively in C (dos_int)
// instead of vectoring to BIOS code — like DOSBox's internal handlers.
// Files map to our fs; console I/O maps to stdin/stdout; the B800 text
// surface is real emulated memory rendered out as text rows.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <ctype.h>
#ifndef DOSBOX_HOST
#include <glibc_min.h>           // raw non-blocking syscall access
#endif
#ifdef DOSBOX_HOST
// host-side test build: run real DOS binaries on the dev machine
#include <io.h>
#include <direct.h>
#include <sys/stat.h>
#include <windows.h>
#define usleep(u) Sleep((u)/1000 + 1)
#define mkdir(p,m) _mkdir(p)
#define DT_DIR 4
#define DT_REG 8
struct DIR_ { void* h; int first; char dir[256]; struct dirent* c; };
struct dirent { char d_name[256]; unsigned char d_type; };
typedef struct DIR_ DIR;
static struct dirent g_de;
static DIR* opendir(const char* p){
	DIR* d = malloc(sizeof(DIR));
	strcpy(d->dir, p);
	strcat(d->dir, "\\*");
	d->first = 1; d->c = &g_de; return d;
}
static struct dirent* readdir(DIR* d){
	WIN32_FIND_DATAA w;
	if(d->first){ d->first = 0;
		d->h = FindFirstFileA(d->dir, &w);
		if(d->h == INVALID_HANDLE_VALUE) return 0;
	} else if(!FindNextFileA(d->h, &w)) return 0;
	strcpy(g_de.d_name, w.cFileName);
	g_de.d_type = (w.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 4 : 8;
	return &g_de;
}
static int closedir(DIR* d){ if(d->h) FindClose(d->h); free(d); return 0; }
struct tms { long tms_utime, tms_stime; };
static long times(struct tms* t){ t->tms_utime = t->tms_stime = 0;
	return (long)(GetTickCount() / 55); }
struct timeval { long tv_sec, tv_usec; };
static int gettimeofday(struct timeval* tv, void* z){
	FILETIME ft; GetSystemTimeAsFileTime(&ft);
	unsigned long long t = ((unsigned long long)ft.dwHighDateTime<<32)|ft.dwLowDateTime;
	t /= 10; tv->tv_usec = (long)(t % 1000000); tv->tv_sec = (long)(t/1000000) - 11644473600L;
	return 0;
}
#define rmdir(p) _rmdir(p)
#define open(p,f) _open(p, (f)|_O_BINARY)
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// ---- emulator globals (8086tiny.c) ----
extern unsigned char mem[], *regs8;
extern unsigned short *regs16, reg_ip;
extern char pc_interrupt(unsigned char n);
extern void dos86_setup(void);
extern int  dos86_exec(void);
extern unsigned int inst_counter;

#define REG_AX 0
#define REG_CX 1
#define REG_DX 2
#define REG_BX 3
#define REG_SP 4
#define REG_BP 5
#define REG_SI 6
#define REG_DI 7
#define REG_ES 8
#define REG_CS 9
#define REG_SS 10
#define REG_DS 11
#define REG_AL 0
#define REG_AH 1
#define REG_CL 2
#define REG_CH 3
#define REG_DL 4
#define REG_DH 5
#define REG_BL 6
#define REG_BH 7
#define FLAG_CF 40
#define FLAG_ZF 43
#define FLAG_IF 46

#define PHYS(seg,off) (16u * (unsigned)(seg) + (unsigned short)(off))
#define R8(i)  regs8[i]
#define W16(a) (*(unsigned short*)((char*)mem + (a)))
#define VID_BASE 0xB8000
#define KBD_IVT_PAGE 0x7000

// ---- DOS state ----
#define PSP_SEG     0x0100
#define MEMTOP_PARA 0x9FFF          // ~640KB-1 para
#define MAX_DOS_FD  20

static int   dos_fds[MAX_DOS_FD];   // dos handle -> host fd, -1 = free, -2 = closed
static unsigned int    dta_addr;           // linear addr of DTA
static unsigned short cur_drive = 2;      // C:
static unsigned char  dosp_exit_code;
static int   cursor_col, cursor_row;      // int10 cursor
static unsigned char  cur_attr = 0x07;
static unsigned char  video_mode = 3;     // 80x25 text
static unsigned short mcb_start;          // first MCB paragraph
static unsigned short last_find_attr;
static DIR   *find_dir;
static char  find_pattern[80];
static char  find_dirpath[192];
static char  dos_cwd[128] = "\\";
static unsigned short kbd_q[64];   // scan<<8 | ascii
static int   kbd_head, kbd_tail;
static int   kbd_fd = 0;             // stdin, or a <file script
static int   esc_state;              // 0 none, 1 ESC, 2 CSI, 3 SS3
static unsigned esc_num;

// ascii -> PC scan code (make codes, key row/letter/digit layout)
static unsigned char kbd_scan(unsigned char c){
	static const unsigned char dig[10] = {11,2,3,4,5,6,7,8,9,10};
	static const char* lrow = "asdfghjkl;'`\\zxcvbnm,./";
	static const unsigned char lscan[] = {
		30,31,32,33,34,35,36,37,38,39,40,41,43,44,45,46,47,48,49,50,51,52,53};
	if(c >= 'a' && c <= 'z'){
		static const char* qrow = "qwertyuiop";
		const char* p = strchr(qrow, c);
		if(p) return 16 + (p - qrow);
		p = strchr(lrow, c);
		if(p) return lscan[p - lrow];
		return 30;
	}
	if(c >= 'A' && c <= 'Z') return kbd_scan(c + 32);
	if(c >= '0' && c <= '9') return dig[c - '0'];
	switch(c){
	case '\r': case '\n': return 28;
	case '\b': return 14;
	case '\t': return 15;
	case ' ':  return 57;
	case 0x1B: return 1;
	case '-': case '_': return 12;
	case '=': case '+': return 13;
	case '[': case '{': return 26;
	case ']': case '}': return 27;
	case ';': case ':': return 39;
	case '\'': case '"': return 40;
	case '`': case '~': return 41;
	case '\\': case '|': return 43;
	case ',': case '<': return 51;
	case '.': case '>': return 52;
	case '/': case '?': return 53;
	}
	return 57;
}
unsigned char int9_q[64];           // scancodes pending an IRQ1 delivery
int int9_h, int9_t;                 // exported for the emulator's int9 hook
unsigned port_reads[1024];          // per-port read counters for the heartbeat
static void kbd_push(unsigned short e){
	int n = (kbd_tail + 1) & 63;
	if(n != kbd_head){ kbd_q[kbd_tail] = e; kbd_tail = n; }
	int m = (int9_t + 1) & 63;
	if(m != int9_h){ int9_q[int9_t] = (unsigned char)(e >> 8); int9_t = m; }
	// Mirror into the BIOS kbd buffer (0x41E..0x43D, head=read 0x41A,
	// tail=write 0x41C) so programs that read the BDA directly — instead
	// of int 16h — see input too. Skip it once the app has hooked int9:
	// its own handler will populate the buffer from port 0x60 reads.
	if(W16(4 * 9 + 2) == KBD_IVT_PAGE){
		unsigned tail = W16(0x41C), nxt = tail + 2;
		if(nxt >= 0x3E) nxt = 0x1E;
		if(nxt != W16(0x41A)){ W16(0x400 + tail) = e; W16(0x41C) = nxt; }
	}
}
// extended-key scan codes (set 1): arrows/home/end/pgup/pgdn/ins/del/f-keys
static void kbd_esc(unsigned char c){
	if(esc_state == 3){                  // SS3: ESC O <char>
		if(c >= 'P' && c <= 'S'){ kbd_push((0x3B + c - 'P') << 8); }
		else if(c >= 'Q' && c <= 'Z'){ /* numpad */ }
		esc_state = 0;
		return;
	}
	if(esc_state == 1){                  // after bare ESC
		if(c == '['){ esc_state = 2; esc_num = 0; return; }
		if(c == 'O'){ esc_state = 3; return; }
		kbd_push(0x0100 | 0x1B);         // lone ESC = Escape key
		esc_state = 0;
		kbd_push((unsigned short)kbd_scan(c) << 8 | c);  // c is a real key too
		return;
	}
	// esc_state == 2: inside CSI, collecting digits
	if(c >= '0' && c <= '9'){
		if(esc_num < 1000) esc_num = esc_num * 10 + (c - '0');
		return;
	}
	if(c == ';') return;
	unsigned scan = 0;
	if(c == '~'){
		static const unsigned char t[] = {0,47,82,83,79,73,81};
		if(esc_num >= 1 && esc_num <= 6) scan = t[esc_num];
		else if(esc_num >= 11 && esc_num <= 15) scan = 0x3B + esc_num - 11;
		else if(esc_num >= 17 && esc_num <= 21) scan = 0x3F + esc_num - 17;
		else if(esc_num == 23 || esc_num == 24) scan = 0x43 + esc_num - 23;
	} else {
		switch(c){
		case 'A': scan = 0x48; break;    // up
		case 'B': scan = 0x50; break;    // down
		case 'C': scan = 0x4D; break;    // right
		case 'D': scan = 0x4B; break;    // left
		case 'H': scan = 0x47; break;    // home
		case 'F': scan = 0x4F; break;    // end
		case 'Z': scan = 0x0F; break;    // shift-tab (backtab)
		}
	}
	if(scan) kbd_push(scan << 8);
	esc_state = 0;
}
static void kbd_feed(unsigned char c){
	if(esc_state) { kbd_esc(c); return; }
	if(c == 0x1B){ esc_state = 1; return; }
	kbd_push((unsigned short)kbd_scan(c) << 8 | c);
}
static int   kbd_eof;                // script exhausted -> cycle q<cr>y<cr>
static int   kbd_cyc;
static unsigned long poll_n;
static char poll_ch;
void dump_screen(void);
int          dos_scripted;           // exported for the emulator's inst cap
#ifdef DOSBOX_HOST
int   dbdump;
#endif

// ---------------- helpers ----------------

static int dos_dead;
#ifdef DOS_DBG_PC
void dos_debug_pc(void){
	printf("[pc %x:%x op=%x ds=%x es=%x]\n", regs16[REG_CS], reg_ip,
	       mem[16*regs16[REG_CS] + reg_ip], regs16[REG_DS], regs16[REG_ES]);
	fflush(stdout);
}
#endif
static void dos_exit(unsigned char code){
	dosp_exit_code = code;
	dos_dead = 1;
	regs16[REG_CS] = 0;
	reg_ip = 0;                     // CS:IP=0:0 -> dos86_exec returns
}

static void set_cf_ret(unsigned short v, int cf){
	regs16[REG_AX] = v;
	regs8[FLAG_CF] = cf;
}

// translate "C:\DIR\FILE" / "\path" / "rel" / "/host/abs" -> a host fs path.
// The DOS "disk" (drive-letter paths and backslash-absolute paths) maps to
// DOSROOT (/APPDATA on-device, ./APPDATA for the host build); forward-slash
// absolute paths pass through to the real fs so programs can read /APPS.
#ifdef DOSBOX_HOST
#define DOSROOT "APPDATA\\"
#define APPSROOT "APPS\\"
#else
#define DOSROOT "/APPDATA/"
#define APPSROOT "/APPS/"
#endif
static void xlat_path(const char* dos, char* out){
	const char* p = dos;
	char* o = out;
	if(*p == '/'){                       // host-absolute passthrough
		while(*p){ *o++ = *p++; }
		*o = 0;
		return;
	}
	if(p[0] && p[1] == ':'){             // drive letter selects the disk
		char drv = (char)toupper((unsigned char)*p);
		p += 2;
		if(drv == 'D'){                  // D: = the read-only /APPS disk
			strcpy(out, APPSROOT);
			o = out + strlen(out);
			if(*p == '\\') p++;
			while(*p){ *o++ = (*p == '\\') ? '/' : *p; p++; }
			*o = 0;
			return;
		}
	}
	strcpy(out, DOSROOT);
	o = out + strlen(out);
	if(*p == '\\') p++;                  // \abs on current drive -> appdata
	while(*p){ *o++ = (*p == '\\') ? '/' : *p; p++; }
	*o = 0;
}

// get a zero-terminated string from emulated DS:DX
static void get_str(unsigned int addr, char* out, int max){
	int i = 0;
	while(i < max - 1 && mem[addr + i]) out[i] = mem[addr + i], i++;
	out[i] = 0;
}

static int dos_fd_alloc(int hostfd){
	for(int i = 5; i < MAX_DOS_FD; i++)
		if(dos_fds[i] == -1){ dos_fds[i] = hostfd; return i; }
	return -1;
}

// ---------------- BIOS data area ----------------
// Real DOS programs read BDA fields directly (cols, rows, CRT base, kbd
// buffer pointers). Populate the standard 0x400 block.

static void bda_init(void){
	mem[0x449] = 3;              // video mode: 80x25 color text
	W16(0x44A) = 80;             // columns
	W16(0x44C) = 80 * 25 * 2;    // page size bytes
	W16(0x44E) = 0;              // active page offset
	W16(0x450) = 0;              // cursor pos page 0 (row0 col0)
	W16(0x452) = 0;              // ... pages 1-7 zeroed already
	W16(0x460) = 0x0B0C;         // cursor end/start scan lines
	mem[0x462] = 0;              // active page
	W16(0x463) = 0x3D4;          // CRT controller base (color)
	W16(0x46C) = 0;              // tick counter lo (bumped by int 8/1A)
	W16(0x46E) = 0;              // tick counter hi
	mem[0x471] = 0;              // break flag
	W16(0x480) = 0x003E;         // kbd buffer end offset (from 0x400)
	W16(0x482) = 0x001E;         // kbd buffer start offset
	mem[0x484] = 24;             // screen rows - 1
	mem[0x485] = 16;             // char height pixels
	mem[0x487] = 0;              // display flags
	W16(0x41A) = 0x001E;         // kbd buffer head
	W16(0x41C) = 0x001E;         // kbd buffer tail
}

// ---------------- memory (MCB) allocator ----------------
// Blocks: [id 'M'/'Z'][owner psp][size paras][11 bytes rsvd] at para boundary.

static void mcb_init(unsigned short after_para){
	mcb_start = after_para;      // first para AFTER the loaded image
	unsigned a = PHYS(mcb_start, 0);
	mem[a] = 'Z';                    // single free block
	W16(a + 1) = 0;                  // owner 0 = free
	W16(a + 3) = MEMTOP_PARA - mcb_start;
}

static unsigned short mcb_alloc(unsigned short paras){
	unsigned short cur = mcb_start;
	while(cur < MEMTOP_PARA){
		unsigned a = PHYS(cur, 0);
		unsigned char id = mem[a];
		unsigned short owner = W16(a + 1), size = W16(a + 3);
		if(!owner && size >= paras){
			if(size > paras + 1){    // split: new free block keeps chain id
				unsigned na = PHYS(cur + paras + 1, 0);
				mem[na] = id;
				W16(na + 1) = 0;
				W16(na + 3) = size - paras - 1;
				mem[a] = 'M';
				W16(a + 3) = paras;
			}
			W16(a + 1) = PSP_SEG;          // owner = our PSP seg
			return cur + 1;
		}
		if(id == 'Z') break;
		cur += size + 1;
	}
	return 0;
}

static int mcb_free(unsigned short data_para){
	unsigned a = PHYS(data_para - 1, 0);
	if(mem[a] != 'M' && mem[a] != 'Z') return -1;
	W16(a + 1) = 0;
	return 0;
}

// ---------------- keyboard ----------------

// raw console poll — bypass libc read()'s EAGAIN-retry so we never block
// the emulated CPU waiting for keys
static int dos_readkey_nb(void){
#ifdef DOSBOX_HOST
	return read(kbd_fd, &poll_ch, 1);
#else
	if(kbd_fd == 0)
		return (int)__syscall3(SYS_READ, 0, (uint32_t)&poll_ch, 1);
	return read(kbd_fd, &poll_ch, 1);
#endif
}

void dos_kbd_poll(void){
	while(dos_readkey_nb() == 1){
		poll_n = 0;
		kbd_feed((unsigned char)poll_ch);
	}
	if(kbd_fd != 0 && !kbd_eof){
		// probe EOF: a script file returns 0 at end
		if(dos_readkey_nb() == 0) kbd_eof = 1;
		else kbd_feed((unsigned char)poll_ch);
	}
	if(kbd_eof && kbd_head == kbd_tail && kbd_cyc < 120){
		// keep feeding a quit-ish response so line editors can exit
		static const char tail_seq[] = {'q', '\r', 'y', '\r'};
		kbd_feed(tail_seq[kbd_cyc++ & 3]);
	}
	// safety: in scripted-input mode, once the script AND the quit-cycle are
	// both exhausted, a wedged app gets cut off after a while
	if(kbd_fd != 0 && kbd_eof && kbd_cyc >= 120){
		if(++poll_n > 2500){
			printf("\nDOSBOX: input wait limit, terminating\n");
			dos_exit(0xFE);
		}
	}
#ifdef DOSBOX_HOST
	// DBDUMP=1: live text-screen dump + pc heartbeat every ~2000 polls
	{
		static int dp;
		if(dbdump && ++dp % 200 == 0){
			fprintf(stderr, "[ports]");
			for(int p = 0; p < 1024; p++)
				if(port_reads[p]) fprintf(stderr, " %x=%u", p, port_reads[p]);
			fprintf(stderr, "\n");
			memset(port_reads, 0, sizeof(port_reads));
			unsigned pa = PHYS(regs16[REG_CS], reg_ip);
			fprintf(stderr, "[pc %x:%x i%u] %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n"
			                "      ax=%x bx=%x cx=%x dx=%x si=%x di=%x bp=%x ds=%x es=%x flags=%x\n",
			        regs16[REG_CS], reg_ip, inst_counter,
			        mem[pa],   mem[pa+1], mem[pa+2], mem[pa+3],
			        mem[pa+4], mem[pa+5], mem[pa+6], mem[pa+7],
			        mem[pa+8], mem[pa+9], mem[pa+10],mem[pa+11],
			        mem[pa+12],mem[pa+13],mem[pa+14],mem[pa+15],
			        regs16[0], regs16[3], regs16[1], regs16[2],
			        regs16[6], regs16[7], regs16[5],
			        regs16[11], regs16[8],
			        regs16[10]);
			unsigned sp = PHYS(regs16[10], regs16[4]);
			unsigned bp = PHYS(regs16[10], regs16[5]);
			fprintf(stderr, "      ss=%x sp=%x bp=[%02x %02x %02x %02x %02x %02x %02x %02x]"
			                " ivt8=%x:%x ivt9=%x:%x ivt1c=%x:%x ivt16=%x:%x\n",
			        regs16[10], regs16[4],
			        mem[bp-24], mem[bp-23], mem[bp-22], mem[bp-21],
			        mem[bp-6], mem[bp-5], mem[bp-4], mem[bp-3],
			        W16(4*8+2), W16(4*8), W16(4*9+2), W16(4*9),
			        W16(4*0x1c+2), W16(4*0x1c), W16(4*0x16+2), W16(4*0x16));
			unsigned cell = PHYS(regs16[11], regs16[3] + regs16[6]);
			unsigned pt = PHYS(0x5c6f, 0xbacc);   // the lds site
			fprintf(stderr, "      [bx+si]=%02x %02x %02x %02x cell=%x"
			        " insn=%02x %02x %02x %02x %02x %02x %02x %02x\n",
			        mem[cell], mem[cell+1], mem[cell+2], mem[cell+3], cell,
			        mem[pt], mem[pt+1], mem[pt+2], mem[pt+3],
			        mem[pt+4], mem[pt+5], mem[pt+6], mem[pt+7]);
			dump_screen();
		}
	}
#endif
}

static int kbd_getch(void){          // blocking-ish; returns scan<<8|ascii
	while(!dos_dead){
		if(kbd_head != kbd_tail){
			unsigned short c = kbd_q[kbd_head];
			kbd_head = (kbd_head + 1) & 63;
			return c;
		}
		dos_kbd_poll();
		if(kbd_head != kbd_tail) continue;
#ifdef DOS_DBG_PC
		{
			static int wn;
			if(!(++wn & 0x3FF)){
				fprintf(stderr, "[getch wait n=%d eof=%d cyc=%d pn=%lu]\n",
				        wn, kbd_eof, kbd_cyc, poll_n);
				fflush(stderr);
			}
		}
#endif
		usleep(2000);
	}
	return 0;
}

// console/stdin reads: take queued keys first (dos_kbd_poll fills the ring
// from kbd_fd), then fall back to the fd directly — keeps the key queue and
// stream reads in sync when input is scripted via "dosbox app <file".
static int con_read(unsigned addr, unsigned cnt){
	unsigned n = 0;
	while(n < cnt && kbd_head != kbd_tail){
		unsigned char c = (unsigned char)kbd_q[kbd_head];
		kbd_head = (kbd_head + 1) & 63;
		if(!c) continue;                 // skip scan-only keys (F-keys etc)
		mem[addr + n++] = c;
	}
	if(n < cnt){
#ifdef DOSBOX_HOST
		int r = read(kbd_fd, mem + addr + n, cnt - n);
#else
		int r = (kbd_fd == 0)
			? (int)__syscall3(SYS_READ, 0, addr + n, cnt - n)
			: (int)read(kbd_fd, mem + addr + n, cnt - n);
#endif
		if(r > 0) n += r;
	}
	return (int)n;
}

// DOS-style wildcard match: * and ?, case-insensitive
static int pat_match(const char* pat, const char* str){
	const char* sp = 0, *ss = 0;
	while(*str){
		if(*pat == '?' ||
		   toupper((unsigned char)*pat) == toupper((unsigned char)*str)){
			pat++; str++;
		}
		else if(*pat == '*'){ sp = ++pat; ss = str; }
		else if(sp){ pat = sp; str = ++ss; }
		else return 0;
	}
	while(*pat == '*') pat++;
	return !*pat;
}

// fill the classic 43-byte DTA from a findfirst/next hit
static void dos_fill_sfn_dta(struct dirent* de){
	memset(mem + dta_addr, 0, 43);
	mem[dta_addr + 21] = (de->d_type == DT_DIR) ? 0x10 : 0x20;
	char fp[256];
	snprintf(fp, sizeof(fp), "%s/%s", find_dirpath, de->d_name);
	struct stat st;
	if(stat(fp, &st) == 0){
		mem[dta_addr + 26] = st.st_size & 0xFFFF;
		mem[dta_addr + 28] = (st.st_size >> 16) & 0xFFFF;
	}
	int i = 0;
	while(de->d_name[i] && i < 12){
		mem[dta_addr + 30 + i] = toupper((unsigned char)de->d_name[i]);
		i++;
	}
	mem[dta_addr + 30 + i] = 0;
}

// fill the LFN (714E/714F) find buffer at ES:DI — WIN32_FIND_DATA layout
static void dos_fill_lfn_buf(struct dirent* de){
	unsigned b = PHYS(regs16[REG_ES], regs16[REG_DI]);
	memset(mem + b, 0, 318);
	*(unsigned*)(mem + b) = (de->d_type == DT_DIR) ? 0x10 : 0x20;
	char fp[256];
	snprintf(fp, sizeof(fp), "%s/%s", find_dirpath, de->d_name);
	struct stat st;
	if(stat(fp, &st) == 0)
		*(unsigned*)(mem + b + 32) = st.st_size;
	int i = 0;
	while(de->d_name[i] && i < 259){ mem[b + 44 + i] = de->d_name[i]; i++; }
	// short 8.3 alias
	i = 0;
	while(de->d_name[i] && i < 12){
		mem[b + 304 + i] = toupper((unsigned char)de->d_name[i]);
		i++;
	}
}

// DOS device names open like files. Pseudo-fd encodings in dos_fds:
#define FD_CON_IN   (-10)
#define FD_CON_OUT  (-11)
#define FD_DEV_NULL (-12)
#define FD_DEV_PRN  (-13)
static int dev_kind(const char* n){
	const char* b = n;
	for(const char* p = n; *p; p++)
		if(*p == '\\' || *p == '/' || *p == ':') b = p + 1;
	char buf[8];
	int i = 0;
	while(b[i] && b[i] != '.' && b[i] != ':' && b[i] != ' ' && i < 7){
		buf[i] = (char)tolower((unsigned char)b[i]);
		i++;
	}
	buf[i] = 0;
	if(!strcmp(buf, "con")) return 1;
	if(!strcmp(buf, "nul")) return 2;
	if(!strcmp(buf, "prn") || !strncmp(buf, "lpt", 3)) return 3;
	if(!strcmp(buf, "aux") || !strncmp(buf, "com", 3)) return 4;
	return 0;
}

// ---------------- int handlers ----------------

static void h21_file_io(unsigned char ah){
	char path[192], name[256];
	unsigned short seg = regs16[REG_DS], ofs = regs16[REG_DX];
	get_str(PHYS(seg, ofs), name, sizeof(name));
	xlat_path(name, path);
#ifdef DOSBOX_HOST
	if(ah >= 0x39 || (ah >= 0x0E && ah <= 0x29))
		fprintf(stderr, "[dos21 ah%02X '%s' -> '%s']\n", ah, name, path);
#endif

	switch(ah){
	case 0x3C: case 0x5B:            // create
	case 0x3D: {                     // open
		int dv = dev_kind(name);
		if(dv){                          // DOS device pseudo-file
			int pf = (dv == 2) ? FD_DEV_NULL
			       : (dv == 3) ? FD_DEV_PRN
			       : (dv == 1 && (regs8[REG_AL] & 3) == 0) ? FD_CON_IN
			       : FD_CON_OUT;
			if(ah == 0x3C || ah == 0x5B){ set_cf_ret(0x50, 1); break; }
			int dh = dos_fd_alloc(pf);
			if(dh < 0){ set_cf_ret(4, 1); break; }
			set_cf_ret(dh, 0);
			break;
		}
		int fl = O_RDWR | O_CREAT;
		if(ah == 0x3D) fl = regs8[REG_AL] & 3;
		int fd = open(path, fl);
		if(fd < 0){ set_cf_ret((unsigned short)-fd, 1); break; }
		int dh = dos_fd_alloc(fd);
		if(dh < 0){ close(fd); set_cf_ret(4, 1); break; }
		set_cf_ret(dh, 0);
		break; }
	case 0x3E: {                     // close
		unsigned h = regs16[REG_BX];
		if(h < 5 || h >= MAX_DOS_FD || dos_fds[h] == -1){ set_cf_ret(6, 1); break; }
		if(dos_fds[h] >= 0) close(dos_fds[h]);
		dos_fds[h] = -1;
		set_cf_ret(0, 0);
		break; }
	case 0x3F: {                     // read
		unsigned h = regs16[REG_BX];
		if(h >= MAX_DOS_FD || dos_fds[h] == -1){ set_cf_ret(6, 1); break; }
		int fd = dos_fds[h];
		unsigned addr = PHYS(regs16[REG_DS], regs16[REG_DX]);
		unsigned cnt = regs16[REG_CX];
		int n;
		if(fd == FD_CON_IN || fd == FD_CON_OUT || fd == 0){ n = con_read(addr, cnt); }
		else if(fd == FD_DEV_NULL || fd == FD_DEV_PRN){ n = 0; }
		else n = read(fd, mem + addr, cnt);
		if(n < 0){ set_cf_ret((unsigned short)-n, 1); break; }
#ifdef DOS_DBG_PC
		printf("[read h=%u n=%d at %x: %02x %02x %02x %02x]\n",
		       h, n, addr, mem[addr], mem[addr+1], mem[addr+2], mem[addr+3]);
#endif
		set_cf_ret(n, 0);
		break; }
	case 0x40: {                     // write
		unsigned h = regs16[REG_BX];
		int fd = (h < MAX_DOS_FD && dos_fds[h] != -1) ? dos_fds[h]
		                                            : (h <= 4 ? 1 : -1);
		if(fd == -1){ set_cf_ret(6, 1); break; }
		unsigned addr = PHYS(regs16[REG_DS], regs16[REG_DX]);
		unsigned cnt = regs16[REG_CX];
		int n;
		if(fd == FD_CON_OUT || fd == FD_CON_IN){ n = write(1, mem + addr, cnt); }
		else if(fd == FD_DEV_NULL || fd == FD_DEV_PRN){ n = (int)cnt; }
		else n = write(fd, mem + addr, cnt);
		if(n < 0){ set_cf_ret((unsigned short)-n, 1); break; }
		set_cf_ret(n, 0);
		break; }
	case 0x42: {                     // lseek
		unsigned h = regs16[REG_BX];
		if(h >= MAX_DOS_FD || dos_fds[h] == -1 || dos_fds[h] < 0){
			set_cf_ret(6, 1); break;
		}
		long off = ((long)regs16[REG_CX] << 16) | regs16[REG_DX];
		long r = lseek(dos_fds[h], off, regs8[REG_AL]);
		if(r < 0){ set_cf_ret(1, 1); break; }
		regs16[REG_DX] = (unsigned short)(r >> 16);
		set_cf_ret((unsigned short)r, 0);
		break; }
	case 0x56: {                     // rename: DS:DX old, ES:DI new
		char o[192], n[192], nb[256];
		get_str(PHYS(regs16[REG_ES], regs16[REG_DI]), nb, sizeof(nb));
		xlat_path(nb, n);
		int r = rename(path, n);
		set_cf_ret(r < 0 ? 5 : 0, r < 0);
		break; }
	case 0x43:                       // attrib: read -> CX=0 ok
		set_cf_ret(0, 0); regs16[REG_CX] = 0;
		break;
	}
}

static void h21(unsigned char ah){
	unsigned a;
	switch(ah){
	case 0x00: dos_exit(0); break;
	case 0x01:                       // char input + echo
		a = kbd_getch() & 0xFF;
		regs8[REG_AL] = a;
		write(1, &a, 1);
		break;
	case 0x02: {                     // char output
		char c = regs8[REG_DL];
		write(1, &c, 1);
		break; }
	case 0x05: break;                // printer out — drop
	case 0x06:                       // direct console i/o
		if(regs8[REG_DL] == 0xFF){
			dos_kbd_poll();
			if(kbd_head != kbd_tail){
				char c = (char)kbd_q[kbd_head];
				kbd_head = (kbd_head + 1) & 63;
				regs8[REG_AL] = c; regs8[FLAG_ZF] = 0;
			} else { regs8[REG_AL] = 0; regs8[FLAG_ZF] = 1; }
		} else {
			char c = regs8[REG_DL];
			write(1, &c, 1);
		}
		break;
	case 0x07: case 0x08:            // unbuffered char input
		regs8[REG_AL] = (char)(kbd_getch() & 0xFF);
		break;
		case 0x09: {                     // print $-terminated string
#ifdef DOSBOX_HOST
		fprintf(stderr, "[ah09]\n");
#endif
		unsigned addr = PHYS(regs16[REG_DS], regs16[REG_DX]);
		while(mem[addr] != '$'){
			char c = mem[addr++];
			write(1, &c, 1);
		}
		break; }
	case 0x0A: {                     // buffered input
		unsigned addr = PHYS(regs16[REG_DS], regs16[REG_DX]);
		unsigned max = mem[addr];
		unsigned i = 0;
		for(;;){
			int c = kbd_getch() & 0xFF;
			if(dos_dead || c == 0x0D || c == '\n') break;
			char cc = c;
			write(1, &cc, 1);            // echo
			if(i < max) mem[addr + 2 + i++] = cc;
		}
		mem[addr + 1] = i;
		char nl = '\n'; write(1, &nl, 1);
		break; }
	case 0x0B:                       // check stdin
		dos_kbd_poll();
		regs8[REG_AL] = (kbd_head != kbd_tail) ? 0xFF : 0;
		break;
	case 0x0C:                       // flush buffers + input
		kbd_head = kbd_tail = 0;
		h21(regs8[REG_AL]);
		break;
	case 0x19: regs8[REG_AL] = cur_drive; break;        // get drive
	case 0x1A: dta_addr = PHYS(regs16[REG_DS], regs16[REG_DX]); break;
	case 0x2F:                       // get DTA -> ES:BX
		regs16[REG_ES] = dta_addr >> 4;
		regs16[REG_BX] = dta_addr & 0xF;
		break;
	case 0x25:                       // set vector
		W16(4 * regs8[REG_AL]) = regs16[REG_DX];
		W16(4 * regs8[REG_AL] + 2) = regs16[REG_DS];
		break;
	case 0x35:                       // get vector
		regs16[REG_BX] = W16(4 * regs8[REG_AL]);
		regs16[REG_ES] = W16(4 * regs8[REG_AL] + 2);
		break;
	case 0x2A: {                     // get date
		struct timeval tv; gettimeofday(&tv, 0);
		time_t tt = tv.tv_sec; struct tm* t = gmtime(&tt);
		regs16[REG_CX] = t ? t->tm_year + 1900 : 1980;
		regs8[REG_DH] = t ? t->tm_mon + 1 : 1;
		regs8[REG_DL] = t ? t->tm_mday : 1;
		regs8[REG_AL] = t ? t->tm_wday : 0;
		break; }
	case 0x2C: {                     // get time
		struct timeval tv; gettimeofday(&tv, 0);
		time_t tt = tv.tv_sec; struct tm* t = gmtime(&tt);
		regs8[REG_CH] = t ? t->tm_hour : 0;
		regs8[REG_CL] = t ? t->tm_min : 0;
		regs8[REG_DH] = t ? t->tm_sec : 0;
		regs8[REG_DL] = tv.tv_usec / 10000;
		break; }
	case 0x2D: set_cf_ret(0, 0); break;                // set time — pretend ok
	case 0x30: regs8[REG_AL] = 5; regs8[REG_AH] = 0;   // dos version 5.0
	         regs16[REG_BX] = 0; regs16[REG_CX] = 0; break;
	case 0x39: case 0x3A: {          // mkdir / rmdir
		char path[192], name[256];
		get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), name, sizeof(name));
		xlat_path(name, path);
		int r = (ah == 0x39) ? mkdir(path, 0) : rmdir(path);
		set_cf_ret(r < 0 ? 5 : 0, r < 0);
		break; }
	case 0x3B: {                     // chdir
		char path[192], name[256];
		get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), name, sizeof(name));
		xlat_path(name, path);
		int r = chdir(path);
		if(r == 0){ strcpy(dos_cwd, name); }
		set_cf_ret(r < 0 ? 3 : 0, r < 0);
		break; }
	case 0x44:                       // ioctl — minimal
		if(regs8[REG_AL] == 0){
			unsigned h = regs16[REG_BX];
			int isdev = (h < 5) ||
			    (h < MAX_DOS_FD && dos_fds[h] <= -10);
			regs16[REG_DX] = isdev ? 0x80D3 : 0x0002;
			set_cf_ret(regs16[REG_DX], 0);
		} else set_cf_ret(0, 0);
		break;
	case 0x45: {                     // dup handle
		unsigned h = regs16[REG_BX];
		int dh = (h < MAX_DOS_FD && dos_fds[h] != -1) ? dos_fd_alloc(dos_fds[h]) : -1;
		set_cf_ret(dh < 0 ? 6 : dh, dh < 0);
		break; }
	case 0x46: {                     // dup2
		unsigned h = regs16[REG_BX], nh = regs16[REG_CX];
		if(h < MAX_DOS_FD && nh < MAX_DOS_FD){
			if(dos_fds[nh] >= 0) close(dos_fds[nh]);
			dos_fds[nh] = dos_fds[h];
		}
		set_cf_ret(0, 0);
		break; }
	case 0x47: {                     // get cwd (DL=drive, DS:SI=buf)
		unsigned a2 = PHYS(regs16[REG_DS], regs16[REG_SI]);
		const char* p = dos_cwd;
		if(*p == '/') p++;
		int i = 0; while(*p && i < 63) mem[a2 + i++] = *p++;
		mem[a2 + i] = 0;
		set_cf_ret(0, 0);
		break; }
	case 0x48: {                     // alloc paras
		unsigned short seg = mcb_alloc(regs16[REG_BX]);
		if(!seg){ set_cf_ret(8, 1); regs16[REG_BX] = MEMTOP_PARA - mcb_start; }
		else set_cf_ret(seg, 0);
		break; }
	case 0x49: {                     // free
		int r = mcb_free(regs16[REG_ES]);
		set_cf_ret(r < 0 ? 9 : 0, r < 0);
		break; }
	case 0x4A:                       // resize — always succeed
		set_cf_ret(0, 0); break;
	case 0x4C: dos_exit(regs8[REG_AL]); break;
	case 0x4E: {                     // findfirst
		char path[192], name[256];
		get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), name, sizeof(name));
		xlat_path(name, path);
		if(find_dir) closedir(find_dir);
		// split dir/pattern
		char* sl = strrchr(path, '/');
		char* bs = strrchr(path, '\\');
		if(bs && (!sl || bs > sl)) sl = bs;
		strcpy(find_pattern, sl ? sl + 1 : path);
		char dir[192];
		if(sl){ *sl = 0; strcpy(dir, path); } else strcpy(dir, "/");
		find_dir = opendir(dir[0] ? dir : "/");
		last_find_attr = regs16[REG_CX];
		if(!find_dir){ set_cf_ret(18, 1); break; }
		strcpy(find_dirpath, dir);
		/* fallthrough */
	}
	case 0x4F: {                     // findnext
		if(!find_dir){ set_cf_ret(18, 1); break; }
		struct dirent* de;
		int found = 0;
		while((de = readdir(find_dir))){
			if(pat_match(find_pattern, de->d_name)){ found = 1; break; }
		}
		if(!found){ set_cf_ret(18, 1); break; }
		dos_fill_sfn_dta(de);
		set_cf_ret(0, 0);
		break; }
	case 0x50:                       // set PSP — record only
	case 0x51: case 0x62:            // get PSP
		regs16[REG_BX] = PSP_SEG;
		set_cf_ret(0, 0);
		break;
	case 0x57: set_cf_ret(0, 0); break;                // file datetime — ok
	case 0x5A: {                     // create temp — alias create
		h21_file_io(0x3C);
		break; }
	case 0x65:                       // ext country info — unsupported
		set_cf_ret(0x7100, 1); break;
	case 0x71: {                     // LFN API (Win95/FreeDOS): AL = subfn
		switch(regs8[REG_AL]){
		case 0x39: case 0x3A: {      // mkdir/rmdir LFN
			char name[256], path[192];
			get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), name, sizeof(name));
			xlat_path(name, path);
			int r = (regs8[REG_AL] == 0x39) ? mkdir(path, 0) : rmdir(path);
			set_cf_ret(r < 0 ? 5 : 0, r < 0);
			break; }
		case 0x3B: {                 // chdir LFN
			char name[256], path[192];
			get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), name, sizeof(name));
			xlat_path(name, path);
			int r = chdir(path);
			set_cf_ret(r < 0 ? 3 : 0, r < 0);
			break; }
		case 0x41: {                 // delete file LFN
			char name[256], path[192];
			get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), name, sizeof(name));
			xlat_path(name, path);
			int r = remove(path);
			set_cf_ret(r < 0 ? 2 : 0, r < 0);
			break; }
		case 0x43: {                 // get/set attrib LFN (BL=0 get)
			char name[256], path[192];
			get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), name, sizeof(name));
			xlat_path(name, path);
			struct stat st;
			int r = stat(path, &st);
			if(r == 0){ regs16[REG_CX] = 0x20; regs16[REG_DX] = st.st_size & 0xFFFF; }
			set_cf_ret(r < 0 ? 2 : 0, r < 0);
			break; }
		case 0x47: {                 // get cwd LFN — DS:SI buf
			unsigned a2 = PHYS(regs16[REG_DS], regs16[REG_SI]);
			const char* p = dos_cwd; if(*p == '/') p++;
			int i = 0; while(*p && i < 63) mem[a2 + i++] = *p++;
			mem[a2 + i] = 0;
			set_cf_ret(0, 0);
			break; }
		case 0x56: {                 // rename LFN
			char o[192], n[192], na[256], nb[256];
			get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), na, sizeof(na));
			get_str(PHYS(regs16[REG_ES], regs16[REG_DI]), nb, sizeof(nb));
			xlat_path(na, o); xlat_path(nb, n);
			int r = rename(o, n);
			set_cf_ret(r < 0 ? 5 : 0, r < 0);
			break; }
		case 0x60: {                 // truename — canonicalize to "X:\..."
			char name[256];
			get_str(PHYS(regs16[REG_DS], regs16[REG_SI]), name, sizeof(name));
			unsigned out = PHYS(regs16[REG_ES], regs16[REG_DI]);
			const char* p = name;
			int i = 0;
			if(*p == '/'){                     // host-absolute: keep as-is
				while(*p && i < 127) mem[out + i++] = *p++;
				mem[out + i] = 0;
				set_cf_ret(0, 0);
				break;
			}
			if(p[0] && p[1] == ':'){            // drive already present
				mem[out + i++] = toupper((unsigned char)p[0]);
				mem[out + i++] = ':';
				p += 2;
				if(*p != '\\' && *p != '/') mem[out + i++] = '\\';
			} else {
				mem[out + i++] = 'C'; mem[out + i++] = ':';
				mem[out + i++] = '\\';
				if(*p == '\\' || *p == '/') p++;
			}
			while(*p && i < 127){
				char c = (*p == '/') ? '\\' : *p;
				mem[out + i++] = toupper((unsigned char)c);
				p++;
			}
			mem[out + i] = 0;
			set_cf_ret(0, 0);
			break; }
		case 0x6C: {                 // extended open/create
			char name[256], path[192];
			get_str(PHYS(regs16[REG_DS], regs16[REG_SI]), name, sizeof(name));
			xlat_path(name, path);
			unsigned fl = regs16[REG_BX] & 3;
			if(regs16[REG_DX] & 0x10) fl |= O_CREAT;
			else if(regs16[REG_DX] & 2) fl |= O_CREAT;
			int fd = open(path, fl);
			if(fd < 0){ set_cf_ret(2, 1); break; }
			int dh = dos_fd_alloc(fd);
			if(dh < 0){ close(fd); set_cf_ret(4, 1); break; }
			regs16[REG_CX] = 1;      // opened existing
			set_cf_ret(dh, 0);
			break; }
		case 0x4E: {                 // findfirst LFN
			char name[256], path[192];
			get_str(PHYS(regs16[REG_DS], regs16[REG_DX]), name, sizeof(name));
			xlat_path(name, path);
#ifdef DOSBOX_HOST
			fprintf(stderr, "[714E spec='%s' buf=%x:%x]\n", name,
			        regs16[REG_ES], regs16[REG_DI]);
#endif
			if(find_dir) closedir(find_dir);
			char* sl = strrchr(path, '/');
			char* bs = strrchr(path, '\\');
			if(bs && (!sl || bs > sl)) sl = bs;
			strcpy(find_pattern, sl ? sl + 1 : path);
			char dir[192];
			if(sl){ *sl = 0; strcpy(dir, path); } else strcpy(dir, "/");
			find_dir = opendir(dir[0] ? dir : "/");
			if(!find_dir){ set_cf_ret(18, 1); break; }
			strcpy(find_dirpath, dir);
			struct dirent* de;
			int found = 0;
			while((de = readdir(find_dir)))
				if(pat_match(find_pattern, de->d_name)){ found = 1; break; }
			if(!found){ set_cf_ret(18, 1); break; }
			dos_fill_lfn_buf(de);
#ifdef DOSBOX_HOST
			{
				unsigned b = PHYS(regs16[REG_ES], regs16[REG_DI]);
				fprintf(stderr, "[lfnbuf @%x:", b);
				for(int z = 0; z < 80; z++)
					fprintf(stderr, " %02x", mem[b + z]);
				fprintf(stderr, " name='%s' sfn='%s']\n",
				        mem + b + 44, mem + b + 304);
			}
#endif
			set_cf_ret(1, 0);        // AX = find handle (we keep one)
			break; }
		case 0x4F: {                 // findnext LFN
			if(!find_dir){ set_cf_ret(18, 1); break; }
			struct dirent* de;
			int found = 0;
			while((de = readdir(find_dir)))
				if(pat_match(find_pattern, de->d_name)){ found = 1; break; }
			if(!found){ set_cf_ret(18, 1); break; }
			dos_fill_lfn_buf(de);
			set_cf_ret(0, 0);
			break; }
		case 0xA0: {                 // get volume info — report FAT, LFN ok
			unsigned out = PHYS(regs16[REG_ES], regs16[REG_DI]);
			memset(mem + out, 0, 32);
			memcpy(mem + out, "FAT", 3);
			regs16[REG_BX] = 0x4002; // LFN supported
			regs16[REG_CX] = 255;    // max filename
			regs16[REG_DX] = 260;    // max path
			set_cf_ret(0, 0);
			break; }
		case 0xA1:                   // findclose
			if(find_dir){ closedir(find_dir); find_dir = 0; }
			set_cf_ret(0, 0);
			break;
		default:
			set_cf_ret(0x7100, 1);   // unsupported -> CF + "fn not supported"
			break;
		}
		break; }
	default:
#ifdef DOSBOX_HOST
		fprintf(stderr, "[unhandled ax%x bx%x dx%x]\n",
		        regs16[REG_AX], regs16[REG_BX], regs16[REG_DX]);
#endif
		h21_file_io(ah);
		break;
	}
}

static void h10(unsigned char ah){
	unsigned a;
	switch(ah){
	case 0x00:                       // set mode
		video_mode = regs8[REG_AL];
		cursor_col = cursor_row = 0;
		if(video_mode == 3) memset(mem + VID_BASE, 0, 80 * 25 * 2);
		break;
	case 0x01: break;                // cursor shape — accept
	case 0x02:                       // set cursor
		cursor_row = regs8[REG_DH];
		cursor_col = regs8[REG_DL];
		break;
	case 0x03:                       // get cursor
		regs8[REG_DH] = cursor_row;
		regs8[REG_DL] = cursor_col;
		regs8[REG_CH] = 6; regs8[REG_CL] = 7;
		break;
	case 0x06: case 0x07: {          // scroll window
		int n = regs8[REG_AL] ? regs8[REG_AL] : 25;
		int t = regs8[REG_CH], l = regs8[REG_CL];
		int b = regs8[REG_DH], r = regs8[REG_DL];
		unsigned char fill = regs8[REG_BH];
		if(ah == 0x06)
			for(int y = t; y <= b; y++)
				for(int x = l; x <= r; x++){
					unsigned dst = VID_BASE + 2 * (y * 80 + x);
					unsigned src = VID_BASE + 2 * ((y + n) * 80 + x);
					mem[dst] = (y + n <= b) ? mem[src] : ' ';
					mem[dst + 1] = (y + n <= b) ? mem[src + 1] : fill;
				}
		else
			for(int y = b; y >= t; y--)
				for(int x = l; x <= r; x++){
					unsigned dst = VID_BASE + 2 * (y * 80 + x);
					unsigned src = VID_BASE + 2 * ((y - n) * 80 + x);
					mem[dst] = (y - n >= t) ? mem[src] : ' ';
					mem[dst + 1] = (y - n >= t) ? mem[src + 1] : fill;
				}
		break; }
	case 0x08:                       // read char+attr at cursor
		a = VID_BASE + 2 * (cursor_row * 80 + cursor_col);
		regs8[REG_AL] = mem[a];
		regs8[REG_AH] = mem[a + 1];
		break;
	case 0x09: case 0x0A: {          // write char(+attr) n times
		unsigned c = regs8[REG_AL], n = regs16[REG_CX] ? regs16[REG_CX] : 1;
		unsigned char at = (ah == 0x09) ? regs8[REG_BL] : mem[VID_BASE + 2 * (cursor_row * 80 + cursor_col) + 1];
		for(unsigned i = 0; i < n && cursor_col < 80; i++){
			a = VID_BASE + 2 * (cursor_row * 80 + cursor_col);
			mem[a] = c; mem[a + 1] = at;
			cursor_col++;
		}
		break; }
	case 0x0E: {                     // teletype
		char c = regs8[REG_AL];
		write(1, &c, 1);
		if(c == '\r') cursor_col = 0;
		else if(c == '\n'){ cursor_col = 0; if(++cursor_row >= 25) cursor_row = 24; }
		else if(c == '\b'){ if(cursor_col) cursor_col--; }
		else if(c == 7){}
		else {
			a = VID_BASE + 2 * (cursor_row * 80 + cursor_col);
			mem[a] = c; mem[a + 1] = regs8[REG_BL] ? regs8[REG_BL] : cur_attr;
			if(++cursor_col >= 80){ cursor_col = 0; if(++cursor_row >= 25) cursor_row = 24; }
		}
		break; }
	case 0x0F: regs8[REG_AL] = video_mode; regs8[REG_AH] = 80; regs8[REG_BH] = 0; break;
	case 0x13: {                     // write string ES:BP, len CX, attr BL, DH:DL pos
		cursor_row = regs8[REG_DH]; cursor_col = regs8[REG_DL];
		unsigned addr = PHYS(regs16[REG_ES], regs16[REG_BP]);
		for(unsigned i = 0; i < regs16[REG_CX]; i++){
			char c = mem[addr + i * ((regs8[REG_AL] & 2) ? 2 : 1)];
			a = VID_BASE + 2 * (cursor_row * 80 + cursor_col);
			mem[a] = c; mem[a + 1] = regs8[REG_BL];
			if(++cursor_col >= 80){ cursor_col = 0; if(++cursor_row >= 25) cursor_row = 24; }
		}
		break; }
	default: break;
	}
}

static void h16(unsigned char ah){
	switch(ah){
	case 0x00: case 0x10: {          // get keystroke: AL=ascii AH=scan
		regs16[REG_AX] = (unsigned short)kbd_getch();
		break; }
	case 0x01: case 0x11:            // status: ZF + AX = peeked key
		dos_kbd_poll();
		if(kbd_head != kbd_tail){
			regs8[FLAG_ZF] = 0;
			regs16[REG_AX] = kbd_q[kbd_head];
		} else regs8[FLAG_ZF] = 1;
		break;
	case 0x02: case 0x12: regs8[REG_AL] = 0; break;      // shift flags
	case 0x05: case 0x06: {          // push into queue: CH=scan CL=ascii
		kbd_push((unsigned short)regs8[REG_CH] << 8 | regs8[REG_CL]);
		break; }
	default: break;
	}
}

static void h1A(unsigned char ah){
	struct tms t;
	times(&t);
	unsigned ticks = t.tms_utime + t.tms_stime;
	switch(ah){
	case 0x00:                       // tick count
		regs16[REG_CX] = ticks >> 16;
		regs16[REG_DX] = ticks & 0xFFFF;
		regs8[REG_AL] = 0;
		break;
	case 0x02: {                     // RTC time BCD
		struct timeval tv; gettimeofday(&tv, 0);
		time_t tt = tv.tv_sec; struct tm* tm2 = gmtime(&tt);
		regs8[REG_CH] = tm2 ? ((tm2->tm_hour / 10) << 4) | (tm2->tm_hour % 10) : 0;
		regs8[REG_CL] = tm2 ? ((tm2->tm_min / 10) << 4) | (tm2->tm_min % 10) : 0;
		regs8[REG_DH] = tm2 ? ((tm2->tm_sec / 10) << 4) | (tm2->tm_sec % 10) : 0;
		break; }
	case 0x04: {                     // RTC date BCD
		struct timeval tv; gettimeofday(&tv, 0);
		time_t tt = tv.tv_sec; struct tm* tm2 = gmtime(&tt);
		regs8[REG_CL] = tm2 ? (((tm2->tm_year + 1900) / 100) << 4) | (((tm2->tm_year + 1900) / 100) % 10) : 0x19;
		regs8[REG_DH] = tm2 ? ((tm2->tm_mon + 1) / 10 << 4) | ((tm2->tm_mon + 1) % 10) : 1;
		regs8[REG_DL] = tm2 ? ((tm2->tm_mday / 10) << 4) | (tm2->tm_mday % 10) : 1;
		break; }
	default: break;
	}
}

// Called by the CPU at every INT n — return 1 when the DOS layer handled it
// natively (no IVT vectoring, no stack push), 0 to fall through to a real
// interrupt via the (stubbed) IVT.
char dos_int(unsigned char n){
#if defined(DOSBOX_HOST) || defined(DOS_DBG_PC)
	{
		static unsigned tn;
		if(tn < 3000){
			tn++;
#ifdef DOSBOX_HOST
			fprintf(stderr,
#else
			printf(
#endif
			        "[i%x ax%x bx%x cx%x dx%x ds=%x]\n", n,
			        regs16[REG_AX], regs16[REG_BX], regs16[REG_CX],
			        regs16[REG_DX], regs16[REG_DS]);
		}
	}
#endif
	switch(n){
	case 0x20: dos_exit(0); return 1;
	case 0x21: h21(regs8[REG_AH]); return 1;
	case 0x10: h10(regs8[REG_AH]); return 1;
	case 0x16: h16(regs8[REG_AH]); return 1;
	case 0x1A: h1A(regs8[REG_AH]); return 1;
	case 0x33: {                     // mouse: present, no real position/buttons
		switch(regs8[REG_AH]){
		case 0: regs16[REG_AX] = 0xFFFF; regs16[REG_BX] = 2; break; // reset
		case 3: regs16[REG_BX] = 0; regs16[REG_CX] = 320; regs16[REG_DX] = 100; break;
		}
		return 1; }
	default: return 0;
	}
}

// ---------------- loaders ----------------

static void build_ivt(void){
	// an IRET at 0x7000:0000 for every unhandled vector
	memset(mem + PHYS(KBD_IVT_PAGE, 0), 0xCF, 256);
	for(int i = 0; i < 256; i++){
		W16(4 * i) = 0;
		W16(4 * i + 2) = KBD_IVT_PAGE;
	}
}

// environment block: a few vars + double-NUL + program path (real DOS puts
// the exe's own pathname after the env strings — self-locating programs
// (Microsoft overlay stubs) read it to reopen their own file).
static const char* g_progname;          // program path for the env block
static void build_env(unsigned short seg){
	unsigned p = PHYS(seg, 0);
	static const char* vars =
		"PATH=D:\\\0PROMPT=$p$g\0COMSPEC=D:\\COMMAND.COM\0\0";
	memset(mem + p, 0, 0x100);
	unsigned i = 0;
	for(; vars[i] || vars[i + 1]; i++) mem[p + i] = vars[i];
	// program full pathname follows the double-NUL
	const char* s = (g_progname && *g_progname) ? g_progname : "D:\\PROG.EXE";
	for(i = 0; s[i] && i < 0xC0; i++) mem[p + 0x40 + i] = s[i];
	mem[p + 0x40 + i] = 0;
	mem[p + 0x40 + i + 1] = 0;
}
static void build_psp(unsigned short seg, const char* tail){
	unsigned p = PHYS(seg, 0);
	memset(mem + p, 0, 0x100);
	mem[p] = 0xCD; mem[p + 1] = 0x20;          // int 20h
	W16(p + 2) = MEMTOP_PARA;                  // top of memory
	mem[p + 5] = 0x9A; W16(p + 6) = 0; W16(p + 8) = KBD_IVT_PAGE;  // far call
	mem[p + 0x50] = 0xCD; mem[p + 0x51] = 0x21; mem[p + 0x52] = 0xCB; // int21;retf
	build_env(seg - 0x20);                     // env block at PSP-0x20
	W16(p + 0x2C) = seg - 0x20;                // env seg
	// command tail at 0x80
	if(tail && *tail){
		int i = 0; while(tail[i] && i < 126){ mem[p + 0x81 + i] = tail[i]; i++; }
		mem[p + 0x80] = i;
		mem[p + 0x81 + i] = 0x0D;
	}
	dta_addr = PHYS(seg, 0x80);
}

static int load_com(int fd, unsigned long size, const char* tail){
	if(size > 0xFE00) return -1;
	unsigned seg = PSP_SEG;
	read(fd, mem + PHYS(seg, 0x100), size);
	build_psp(seg, tail);
	regs16[REG_CS] = regs16[REG_DS] = regs16[REG_ES] = regs16[REG_SS] = seg;
	regs16[REG_SP] = 0xFFFE;
	reg_ip = 0x100;
	regs16[REG_AX] = regs16[REG_BX] = regs16[REG_CX] = regs16[REG_DX] = 0;
	regs16[REG_SI] = regs16[REG_DI] = regs16[REG_BP] = 0;
	regs8[FLAG_IF] = 1;
	// first free para = PSP:0100 image end rounded up to a paragraph
	return seg + 0x10 + ((size + 15) >> 4);
}

static int load_exe(int fd, unsigned long size, const char* tail){
	unsigned char hdr[32];
	lseek(fd, 0, 0);
	if(read(fd, hdr, 32) != 32 || hdr[0] != 'M' || hdr[1] != 'Z') return -1;
	unsigned hdr_paras = *(unsigned short*)(hdr + 8);
	unsigned load_seg = PSP_SEG + 0x10;
	lseek(fd, hdr_paras * 16, 0);
	unsigned long img = size - hdr_paras * 16;
	read(fd, mem + PHYS(load_seg, 0), img > 0x90000 ? 0x90000 : img);
	// relocs
	unsigned nrel = *(unsigned short*)(hdr + 6);
	unsigned relp = *(unsigned short*)(hdr + 24);
	for(unsigned i = 0; i < nrel; i++){
		lseek(fd, relp + 4 * i, 0);
		unsigned char r[4];
		read(fd, r, 4);
		unsigned off = *(unsigned short*)r, rseg = *(unsigned short*)(r + 2);
		W16(PHYS(load_seg + rseg, off)) += load_seg;
	}
	build_psp(PSP_SEG, tail);
	regs16[REG_CS] = load_seg + *(unsigned short*)(hdr + 22);
	reg_ip = *(unsigned short*)(hdr + 20);
	regs16[REG_SS] = load_seg + *(unsigned short*)(hdr + 14);
	regs16[REG_SP] = *(unsigned short*)(hdr + 16);
	regs16[REG_DS] = regs16[REG_ES] = PSP_SEG;
	regs16[REG_AX] = regs16[REG_BX] = regs16[REG_CX] = regs16[REG_DX] = 0;
	regs16[REG_SI] = regs16[REG_DI] = regs16[REG_BP] = 0;
	regs8[FLAG_IF] = 1;
	unsigned end = load_seg + ((img + 15) >> 4) + 16;
	return end;
}

// ---------------- screen dump ----------------

void dump_screen(void){
	printf("DOS: --- 80x25 screen ---\n");
	for(int y = 0; y < 25; y++){
		char row[81];
		for(int x = 0; x < 80; x++){
			char c = mem[VID_BASE + 2 * (y * 80 + x)];
			row[x] = (c >= 32 && c < 127) ? c : ' ';
		}
		row[80] = 0;
		// trim trailing spaces
		int e = 79; while(e >= 0 && row[e] == ' ') row[e--] = 0;
		if(row[0]) write(1, row, strlen(row)), write(1, "\n", 1);
	}
}

// ---------------- entry ----------------

int main(int argc, char** argv){
	printf("DOSBOX: 8086 dos environment\n");
	if(argc < 2){ printf("usage: dosbox <file.com|file.exe> [args]\n"); return 1; }

	const char* prog = argv[1];
	g_progname = prog;
	const char* tail = (argc > 2) ? argv[2] : "";
#ifdef DOSBOX_HOST
	dbdump = getenv("DBDUMP") != 0;
#endif
	// "dosbox app <infile" feeds infile as the DOS program's stdin/keyboard
	for(int i = 2; i < argc; i++)
		if(argv[i][0] == '<'){
			kbd_fd = open(argv[i] + 1, O_RDONLY);
			if(kbd_fd < 0){ printf("DOSBOX: cannot open %s\n", argv[i]+1); return 1; }
			dos_scripted = 1;
			if(argv[i] == tail) tail = "";
		}
	if(tail[0] == '<') tail = "";

	char path[192];
	xlat_path(prog, path);
	int fd = open(path, O_RDONLY);
	if(fd < 0){ printf("DOSBOX: cannot open %s\n", path); return 1; }
	long size = lseek(fd, 0, 2);
	lseek(fd, 0, 0);

	for(int i = 0; i < MAX_DOS_FD; i++) dos_fds[i] = -1;
	// scripted input goes through the shared key queue; live stdin stays raw
	dos_fds[0] = (kbd_fd != 0) ? FD_CON_IN : 0;
	dos_fds[1] = 1; dos_fds[2] = 1;

	dos86_setup();
	build_ivt();
	bda_init();

	unsigned first_free;
	int is_exe = 0;
	{
		unsigned char mz[2];
		if(read(fd, mz, 2) == 2 && mz[0] == 'M' && mz[1] == 'Z') is_exe = 1;
		lseek(fd, 0, 0);
	}
	if(is_exe) first_free = load_exe(fd, size, tail);
	else       first_free = load_com(fd, size, tail);
	close(fd);
	if((int)first_free < 0){ printf("DOSBOX: load failed\n"); return 1; }
	mcb_init(first_free);

	printf("DOSBOX: %s loaded (%s, %ld bytes)\n", path,
	       is_exe ? "MZ exe" : "COM", size);
	int r = dos86_exec();
	(void)r;
	printf("DOSBOX: exit code %d (%lu instrs)\n", dosp_exit_code,
	       (unsigned long)inst_counter);
	dump_screen();
	return dosp_exit_code;
}
