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
