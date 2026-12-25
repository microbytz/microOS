#ifndef PIXEL_BLIT_H
#define PIXEL_BLIT_H
#include <stdint.h>
#include <stddef.h>
static inline void pixel_copy_bytes(void *dst, const void *src, size_t bytes) {
#if defined(__i386__) || defined(__x86_64__)
    size_t words = bytes / 4, tail = bytes % 4;
    __asm__ volatile("cld; rep movsl" : "+D"(dst), "+S"(src), "+c"(words) : : "memory");
    __asm__ volatile("rep movsb" : "+D"(dst), "+S"(src), "+c"(tail) : : "memory");
#else
    uint8_t *d = dst; const uint8_t *s = src;
    while (bytes--) *d++ = *s++;
#endif
}
typedef struct __attribute__((packed, may_alias)) { uint32_t value; } pixel_unaligned_u32;
// Window buffers hold native packed colors in 32-bit slots.
static inline void pixel_copy_32_to_24(uint8_t *dst, const uint32_t *src, size_t count) {
    while (count >= 4) {
        uint32_t a = src[0] & 0xFFFFFFu, b = src[1] & 0xFFFFFFu;
        uint32_t c = src[2] & 0xFFFFFFu, d = src[3] & 0xFFFFFFu;
        ((pixel_unaligned_u32 *)(dst + 0))->value = a | (b << 24);
        ((pixel_unaligned_u32 *)(dst + 4))->value = (b >> 8) | (c << 16);
        ((pixel_unaligned_u32 *)(dst + 8))->value = (c >> 16) | (d << 8);
        dst += 12; src += 4; count -= 4;
    }
    while (count--) {
        uint32_t p = *src++;
        *dst++ = (uint8_t)p; *dst++ = (uint8_t)(p >> 8); *dst++ = (uint8_t)(p >> 16);
    }
}
#endif
