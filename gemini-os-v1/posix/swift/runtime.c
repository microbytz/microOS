/* Minimal single-threaded Embedded Swift support for Gemini user programs. */
#include "../gemkit.h"

typedef unsigned int u32;
typedef unsigned long long u64;
typedef unsigned int size_t;

static u32 canvas_demo_pixels[32 * 16];
u32 *gemini_canvas_demo_buffer(void) { return canvas_demo_pixels; }
typedef struct { int x, y; } swift_canvas_point_t;
static swift_canvas_point_t canvas_demo_triangle[3] = {
    {12, 10}, {16, 10}, {14, 14}
};
static swift_canvas_point_t canvas_demo_outline[4] = {
    {23, 2}, {27, 2}, {27, 6}, {23, 6}
};
static int canvas_demo_intersections[3];
static u32 canvas_demo_padded_sprite[6] = {
    0xabcdef, 0x223344, 0xdeadbeef,
    0x556677, 0x8899aa, 0xdeadbeef
};
static u32 canvas_demo_sprite[4] = {
    0x11aa22, 0x223344, 0x445566, 0x667788
};
static u32 canvas_demo_blit_pixels[4] = {
    0xcc8844, 0x4488cc, 0x4488cc, 0xcc8844
};
static u32 canvas_demo_argb_sprite[1] = {0x80ff0000};
static u32 canvas_demo_partial_scratch[27 * 6];
static unsigned char canvas_demo_coverage[1] = {255};
void *gemini_canvas_demo_triangle(void) { return canvas_demo_triangle; }
void *gemini_canvas_demo_outline(void) { return canvas_demo_outline; }
int *gemini_canvas_demo_intersections(void) { return canvas_demo_intersections; }
u32 *gemini_canvas_demo_padded_sprite(void) { return canvas_demo_padded_sprite; }
u32 *gemini_canvas_demo_sprite(void) { return canvas_demo_sprite; }
u32 *gemini_canvas_demo_blit_pixels(void) { return canvas_demo_blit_pixels; }
u32 *gemini_canvas_demo_argb_sprite(void) { return canvas_demo_argb_sprite; }
u32 *gemini_canvas_demo_partial_scratch(void) {
    return canvas_demo_partial_scratch;
}
unsigned char *gemini_canvas_demo_coverage(void) {
    return canvas_demo_coverage;
}

static int syscall3(u32 n, u32 a, u32 b, u32 c) {
    int r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
__attribute__((noreturn)) static void finish(int status) {
    syscall3(12, status, 0, 0);
    for (;;) {}
}
void *memset(void *dst, int value, size_t n) {
    unsigned char *d=dst;
    for (size_t i=0;i<n;i++) d[i]=(unsigned char)value;
    return dst;
}
void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d=dst; const unsigned char *s=src;
    for (size_t i=0;i<n;i++) d[i]=s[i];
    return dst;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x=a, *y=b;
    for (size_t i=0;i<n;i++) if (x[i]!=y[i]) return x[i]<y[i]?-1:1;
    return 0;
}
void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d=dst; const unsigned char *s=src;
    if (d<s) for (size_t i=0;i<n;i++) d[i]=s[i];
    else while (n) { n--; d[n]=s[n]; }
    return dst;
}
u32 __stack_chk_guard=0x617e93b5;
void __stack_chk_fail(void) { finish(127); }

typedef struct block {
    struct block *next;
    size_t capacity;
    void *user;
} block;
static block *free_blocks;

void *_swift_allocate(size_t size, size_t mask, u64 flags) {
    (void)flags;
    size_t align=mask+1;
    if (align<sizeof(void*)) align=sizeof(void*);
    if (!align || (align & (align-1)) || align>0x100000 ||
        size>0x7fffffff-align-sizeof(block)-sizeof(block*)) finish(127);
    block **link=&free_blocks;
    while (*link) {
        block *b=*link;
        if (b->capacity>=size && !((u32)b->user & (align-1))) {
            *link=b->next;
            ((block**)b->user)[-1]=b;
            return b->user;
        }
        link=&b->next;
    }
    size_t total=(sizeof(block)+sizeof(block*)+align-1+(size?size:1)+15)&~15u;
    int raw=syscall3(22,total,0,0);
    if (raw<0) finish(127);
    block *b=(block*)raw;
    u32 addr=((u32)b+sizeof(block)+sizeof(block*)+align-1)&~(align-1);
    b->capacity=size; b->user=(void*)addr;
    ((block**)b->user)[-1]=b;
    return b->user;
}
void _swift_deallocate(void *ptr, size_t size, size_t mask, u64 flags) {
    (void)size; (void)mask; (void)flags;
    if (ptr) {
        block *b=((block**)ptr)[-1];
        b->next=free_blocks; free_blocks=b;
    }
}
void *_swift_typedAllocate(size_t size, size_t mask, u64 flags, u64 type) {
    (void)type; return _swift_allocate(size,mask,flags);
}
void _swift_typedDeallocate(void *ptr, size_t size, size_t mask, u64 flags, u64 type) {
    (void)type; _swift_deallocate(ptr,size,mask,flags);
}
/* C library surface required by the vendored TrueType renderer when it is
 * linked into a Swift application. malloc/calloc/free reuse the embedded
 * Swift block allocator; the allocation header tracks everything free()
 * needs. floor/ceil are simple truncating implementations - adequate for
 * the small finite values text layout produces, not a general libm. */
void *malloc(size_t size) { return _swift_allocate(size, 15, 0); }
void free(void *ptr) { _swift_deallocate(ptr, 0, 15, 0); }
void *calloc(size_t n, size_t size) {
    if (size && n > 0x7fffffffu / size) return 0;
    size_t total = n * size;
    void *p = _swift_allocate(total, 15, 0);
    if (p) memset(p, 0, total);
    return p;
}
double floor(double x) {
    if (!(x == x) || x > 9.0e15 || x < -9.0e15) return x;
    long long i = (long long)x;
    double f = (double)i;
    return f > x ? f - 1.0 : f;
}
double ceil(double x) {
    if (!(x == x) || x > 9.0e15 || x < -9.0e15) return x;
    long long i = (long long)x;
    double f = (double)i;
    return f < x ? f + 1.0 : f;
}
float floorf(float x) { return (float)floor((double)x); }
float ceilf(float x) { return (float)ceil((double)x); }
size_t strlen(const char *str) {
    const char *p = str;
    while (*p) p++;
    return (size_t)(p - str);
}
double fabs(double x) { return x < 0.0 ? -x : x; }
float fabsf(float x) { return x < 0.0f ? -x : x; }
double sqrt(double x) {
    double result;
    __asm__ volatile("fsqrt" : "=t"(result) : "0"(x));
    return result;
}
/* Truncating remainder: exact for the moderate magnitudes text rasterization
 * produces; not a correctly-rounded libm fmod. */
double fmod(double x, double y) {
    if (y == 0.0) return 0.0;
    long long q = (long long)(x / y);
    return x - (double)q * y;
}
/* x^y = 2^(y*log2(x)) through x87 fyl2x/f2xm1/fscale. Valid for positive x;
 * negative bases are outside what stb_truetype requests (it signs the cube
 * root itself) and yield 0 here. */
double pow(double x, double y) {
    if (x == 0.0) return y > 0.0 ? 0.0 : 1.0;
    if (x < 0.0) return 0.0;
    double result;
    __asm__ volatile(
        "fyl2x\n\t"
        "fld %%st(0)\n\t"
        "frndint\n\t"
        "fsubr %%st(0), %%st(1)\n\t"
        "f2xm1\n\t"
        "fld1\n\t"
        "faddp %%st(0), %%st(1)\n\t"
        "fscale\n\t"
        "fstp %%st(1)\n\t"
        : "=t"(result)
        : "0"(x), "u"(y)
        : "st(1)");
    return result;
}

/* cos is x87-native; inputs in the cubic solver are a few radians at most,
 * inside the accurate fcos range. acos(x) = atan2(sqrt(1-x^2), x) through
 * fpatan, which computes atan2(st1, st0). */
double cos(double x) {
    double result;
    __asm__ volatile("fcos" : "=t"(result) : "0"(x));
    return result;
}
double acos(double x) {
    double opposite = sqrt(1.0 - x * x);
    double result;
    __asm__ volatile("fpatan" : "=t"(result) : "0"(x), "u"(opposite) : "st(1)");
    return result;
}

/* Test-font loading over raw syscalls. The buffers are static so embedded
 * Swift code can reach them through plain pointer accessors; the font
 * handle storage is 48 machine words as the SDK requires. */
static int syscall5_(u32 n, u32 a, u32 b, u32 c, u32 d, u32 e) {
    int r;
    register u32 esi __asm__("esi") = d;
    register u32 edi __asm__("edi") = e;
    __asm__ volatile("int $0x80" : "=a"(r)
        : "a"(n), "b"(a), "c"(b), "d"(c), "r"(esi), "r"(edi) : "memory");
    return r;
}
#define SWIFT_SYS_READ 25u
#define SWIFT_SYS_OPEN 26u
#define SWIFT_SYS_CLOSE 27u
#define SWIFT_FONT_CAP (192u * 1024u)
static unsigned char swift_font_bytes[SWIFT_FONT_CAP];
static u32 swift_font_size;
static u32 swift_ttf_storage[48];
static u32 swift_ttf_canvas_pixels[64 * 20];
unsigned char *gemini_swift_font_data(void) { return swift_font_bytes; }
u32 gemini_swift_font_size(void) { return swift_font_size; }
u32 *gemini_swift_ttf_storage(void) { return swift_ttf_storage; }
u32 *gemini_swift_ttf_canvas(void) { return swift_ttf_canvas_pixels; }
u32 gemini_swift_load_font(void) {
    static const char path[] = "/APPS/VERDANA.TTF";
    int fd = syscall5_(SWIFT_SYS_OPEN, (u32)(uintptr_t)path, 0, 0, 0, 0);
    if (fd < 0) return 0;
    u32 total = 0;
    while (total < SWIFT_FONT_CAP) {
        int n = syscall5_(SWIFT_SYS_READ, (u32)fd,
            (u32)(uintptr_t)(swift_font_bytes + total), SWIFT_FONT_CAP - total, 0, 0);
        if (n <= 0) break;
        total += (u32)n;
    }
    syscall5_(SWIFT_SYS_CLOSE, (u32)fd, 0, 0, 0, 0);
    swift_font_size = total;
    return total;
}

/* GUI bridge used by Gemini.swift. The C shim keeps syscall packing and
 * pointer types outside the embedded Swift surface. */
u32 gemini_gui_win_create(int x, int y, u32 width, u32 height, const unsigned char *title) {
    return (u32)(uintptr_t)gk_win_create(x,y,(int)width,(int)height,(const char*)title);
}
u32 gemini_gui_win_create_content(int x, int y, u32 width, u32 height, const unsigned char *title) {
    return (u32)(uintptr_t)gk_win_create_content(x,y,(int)width,(int)height,(const char*)title);
}
int gemini_gui_fill_rect(u32 win, int x, int y, u32 width, u32 height, u32 color) {
    return gk_fill_rect((gk_win_t)(uintptr_t)win,x,y,width,height,color);
}
int gemini_gui_draw_string(u32 win, int x, int y, const unsigned char *text, u32 color) {
    return gk_draw_string((gk_win_t)(uintptr_t)win,x,y,(const char*)text,color);
}
int gemini_gui_set_pixel(u32 win, int x, int y, u32 color) {
    return gk_set_pixel((gk_win_t)(uintptr_t)win,x,y,color);
}
int gemini_gui_blit(u32 win, int x, int y, u32 width, u32 height, const u32 *pixels) {
    return gk_blit((gk_win_t)(uintptr_t)win,x,y,width,height,pixels);
}
int gemini_gui_read_pixels(u32 win, int x, int y, u32 width, u32 height, u32 *pixels) {
    return gk_read_pixels((gk_win_t)(uintptr_t)win,x,y,width,height,pixels);
}
int gemini_gui_poll_event(u32 win, void *event) {
    return gk_poll_event((gk_win_t)(uintptr_t)win,(gk_event_t*)event);
}
int gemini_gui_set_title(u32 win, const unsigned char *title) {
    return gk_win_set_title((gk_win_t)(uintptr_t)win,(const char*)title);
}
int gemini_gui_set_geometry(u32 win, int x, int y, u32 width, u32 height) {
    return gk_win_set_geometry((gk_win_t)(uintptr_t)win,x,y,width,height);
}
int gemini_gui_set_content_geometry(u32 win, int x, int y, u32 width, u32 height) {
    return gk_win_set_content_geometry((gk_win_t)(uintptr_t)win,x,y,width,height);
}
int gemini_gui_win_state(u32 win, u32 operation) {
    return gk_win_state((gk_win_t)(uintptr_t)win,operation);
}
u32 gemini_gui_ticks(void) { return gk_ticks(); }
void gemini_gui_sleep_ms(u32 ms) { gk_sleep_ms(ms); }
int gemini_gui_beep(u32 freq_hz) { return gk_beep(freq_hz); }

void gemini_write(const unsigned char *bytes, size_t count) {
    syscall3(24,1,(u32)bytes,count);
}

u64 __udivmoddi4(u64 n, u64 d, u64 *r) {
    u64 q=0, rem=0;
    for (int i=63;i>=0;i--) {
        rem=(rem<<1)|((n>>i)&1);
        if (rem>=d) { rem-=d; q|=((u64)1<<i); }
    }
    if (r) *r=rem;
    return q;
}
long long __divmoddi4(long long n, long long d, long long *r) {
    int ns=n<0, ds=d<0;
    u64 un=ns?-(u64)n:(u64)n;
    u64 ud=ds?-(u64)d:(u64)d;
    u64 ur, uq=__udivmoddi4(un,ud,&ur);
    if (ns^ds) uq=(u64)-(long long)uq;
    if (ns) ur=(u64)-(long long)ur;
    if (r) *r=(long long)ur;
    return (long long)uq;
}
long long __divdi3(long long n, long long d) {
    long long r;
    return __divmoddi4(n,d,&r);
}
u64 __udivdi3(u64 n, u64 d) {
    u64 r;
    return __udivmoddi4(n,d,&r);
}
long long __moddi3(long long n, long long d) {
    long long r;
    __divmoddi4(n,d,&r);
    return r;
}
u64 __umoddi3(u64 n, u64 d) {
    u64 r;
    __udivmoddi4(n,d,&r);
    return r;
}

extern int gemini_swift_main(void);
__attribute__((noreturn)) void _start(void) {
    finish(gemini_swift_main());
}
