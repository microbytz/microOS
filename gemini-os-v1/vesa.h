#ifndef VESA_H
#define VESA_H

#include <stdint.h>

// VESA BIOS Extensions structures
#ifdef __GNUC__
#define PACKED __attribute__((packed))
#else
#define PACKED
#pragma pack(push, 1)
#endif

typedef struct {
    uint16_t attributes;
    uint8_t  winA, winB;
    uint16_t granularity;
    uint16_t winsize;
    uint16_t segmentA, segmentB;
    uint32_t realFctPtr;
    uint16_t pitch;
    uint16_t width, height;
    uint8_t  wchar, ychar, planes, bpp, banks;
    uint8_t  memory_model, bank_size, image_pages;
    uint8_t  reserved0;
    uint8_t  red_mask, red_position;
    uint8_t  green_mask, green_position;
    uint8_t  blue_mask, blue_position;
    uint8_t  rsv_mask, rsv_position;
    uint8_t  directcolor_attributes;
    uint32_t physbase;
    uint32_t reserved1;
    uint16_t reserved2;
} PACKED vbe_mode_info_t;

#ifndef __GNUC__
#pragma pack(pop)
#endif

// VBE functions
int vbe_get_mode_info(uint16_t mode, vbe_mode_info_t* info);
int vbe_set_mode(uint16_t mode);
int vbe_is_deep_color(void);
int vbe_is_bgr888(void);
uint32_t vbe_pack_color(uint32_t rgb);
uint32_t vbe_unpack_pixel(const uint8_t* pixel, uint32_t bytes_per_pixel);

// High-precision deep-color pipeline: 16 bits per channel end to end,
// quantized exactly once at the display mode's channel width.
uint32_t vbe_pack_color16(uint32_t r16, uint32_t g16, uint32_t b16);
void vbe_unpack_pixel16(const uint8_t* pixel, uint32_t bytes_per_pixel,
                        uint32_t* r16, uint32_t* g16, uint32_t* b16);
int vbe_deepcolor_precision_selftest(void);
void vbe_fill_gradient16(uint32_t x0, uint32_t y0, uint32_t w, uint32_t h,
                         uint32_t r_a, uint32_t g_a, uint32_t b_a,
                         uint32_t r_b, uint32_t g_b, uint32_t b_b,
                         int vertical);
void vbe_deepcolor_hw_test(void);

// Framebuffer access
void* get_framebuffer();
uint32_t get_screen_width();
uint32_t get_screen_height();
uint32_t get_bytes_per_pixel();
uint32_t get_pitch();

void vbe_note_present_copy(uint32_t pixels);
uint32_t vbe_presentation_copy_pixels(void);
int vbe_bga_pageflip_active(void);
void vbe_bga_pageflip_disable(void);
uint8_t* vbe_bga_back_buffer(void);
uint8_t* vbe_bga_visible_buffer(void);
void vbe_bga_note_damage(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void vbe_bga_present(void);

#endif
