#include "vesa.h"
#include "util.h"
#include "pic.h"
#include "paging.h"
#include "pmm.h"

// Global framebuffer information
static uint8_t* framebuffer = 0;
static uint32_t screen_width = 0;
static uint32_t screen_height = 0;
static uint32_t pitch = 0;
static uint32_t bpp = 0;
static uint8_t red_mask = 0;
static uint8_t red_position = 0;
static uint8_t green_mask = 0;
static uint8_t green_position = 0;
static uint8_t blue_mask = 0;
static uint8_t blue_position = 0;

// Location where the bootloader stores the physical framebuffer address and mode info
#define VESA_INFO_LOCATION 0x0500

static uint32_t scale_channel(uint32_t value, uint8_t bits) {
    if (bits == 0) return 0;
    if (bits == 8) return value; // Fast path for 32bpp/24bpp standard
    if (bits > 8) return value << (bits - 8);
    // Standard VESA 565 optimization
    if (bits == 5) return (value * 31 + 127) / 255;
    if (bits == 6) return (value * 63 + 127) / 255;
    return (value * ((1u << bits) - 1u) + 127u) / 255u;
}

static uint32_t expand_channel(uint32_t value, uint8_t bits) {
    if (bits == 0) return 0;
    if (bits >= 8) return value & 0xFF;
    if (bits == 5) return (value * 255) / 31;
    if (bits == 6) return (value * 255) / 63;
    uint32_t maxv = (1u << bits) - 1u;
    if (maxv == 0) return 0;
    return (value * 255) / maxv;
}

static uint32_t mask_max(uint8_t bits) {
    if (bits == 0) return 0;
    if (bits >= 32) return 0xFFFFFFFFu;
    return (1u << bits) - 1u;
}

int vbe_set_mode(uint16_t mode) {
    (void)mode;
    serial_write_string("gfx: vbe_set_mode start\r\n");

    vbe_mode_info_t* info = (vbe_mode_info_t*)0x0500;
    if (info->attributes == 0 || info->physbase == 0) {
        serial_write_string("gfx: info invalid\r\n");
        return -1;
    }
    serial_write_string("gfx: info ok\r\n");

    screen_width = info->width;
    screen_height = info->height;
    pitch = info->pitch;
    bpp = info->bpp;
    red_mask = info->red_mask;
    red_position = info->red_position;
    green_mask = info->green_mask;
    green_position = info->green_position;
    blue_mask = info->blue_mask;
    blue_position = info->blue_position;

    framebuffer = (uint8_t*)info->physbase;
    serial_write_string("gfx: dims ");
    serial_write_hex(screen_width);
    serial_write_string("x");
    serial_write_hex(screen_height);
    serial_write_string(" bpp=");
    serial_write_hex(bpp);
    serial_write_string(" masks=");
    serial_write_hex(red_mask);
    serial_write_string("/");
    serial_write_hex(green_mask);
    serial_write_string("/");
    serial_write_hex(blue_mask);
    serial_write_string(" pos=");
    serial_write_hex(red_position);
    serial_write_string("/");
    serial_write_hex(green_position);
    serial_write_string("/");
    serial_write_hex(blue_position);
    serial_write_string("\r\n");
    // Ensure the framebuffer physical range is mapped into the kernel page directory
    // so the kernel can write to the linear address returned by bootloader.
    {
        uint32_t phys = (uint32_t)info->physbase;
        uint32_t fb_size = (uint32_t)info->pitch * (uint32_t)info->height;
        uint32_t page_start = phys & 0xFFFFF000u;
        uint32_t offset = phys & 0xFFFu;
        uint32_t total = offset + fb_size;
        uint32_t pages = (total + PAGE_SIZE - 1) / PAGE_SIZE;
        uint32_t i;
        uint32_t* kdir = paging_get_kernel_directory();
        for (i = 0; i < pages; i++) {
            if (map_page_for_directory(kdir, page_start + i * PAGE_SIZE, page_start + i * PAGE_SIZE, PAGE_PRESENT | PAGE_RW) < 0)
                kernel_panic("gfx: cannot map framebuffer");
        }
    }
    
    serial_write_string("gfx: fb_addr_ready\r\n");
    serial_write_hex((uint32_t)framebuffer); 
    serial_write_string("\r\n");
    // Quick visual test: write a small solid square to the framebuffer
    if (framebuffer && bpp >= 24) {
        serial_write_string("gfx: fb test write start\r\n");
        uint32_t packed = vbe_pack_color(0x00FF0000); // bright red
        uint32_t bytes_per_pixel = get_bytes_per_pixel();
        // draw 32x32 pixels at top-left
        for (uint32_t yy = 0; yy < 32 && yy < screen_height; yy++) {
            uint8_t* row = framebuffer + (yy * pitch);
            for (uint32_t xx = 0; xx < 32 && xx < screen_width; xx++) {
                uint8_t* pixel_ptr = row + (xx * bytes_per_pixel);
                if (bytes_per_pixel == 4) {
                    *(volatile uint32_t*)pixel_ptr = packed;
                } else {
                    for (uint32_t b = 0; b < bytes_per_pixel; b++) {
                        pixel_ptr[b] = (packed >> (b * 8)) & 0xFF;
                    }
                }
            }
        }
        serial_write_string("gfx: fb test write done\r\n");
    }
    
    // Disable hardware cursor (VGA CRTC)
    // Write to index 0x0A (Cursor Start Register) with bit 5 set to disable cursor
    outb(0x3D4, 0x0A);
    outb(0x3D5, 0x20); // Bit 5 = 1 disables cursor
    
    return 0;
}

int vbe_is_bgr888(void) {
    return (bpp == 24 || bpp == 32) &&
        ((red_mask == 8 && green_mask == 8 && blue_mask == 8 &&
          red_position == 16 && green_position == 8 && blue_position == 0) ||
         (red_mask == 0 && green_mask == 0 && blue_mask == 0));
}

uint32_t vbe_pack_color(uint32_t rgb) {
    if (red_mask == 0 && green_mask == 0 && blue_mask == 0) {
        if (bpp == 16) {
            uint32_t r = (rgb >> 16) & 0xFF;
            uint32_t g = (rgb >> 8) & 0xFF;
            uint32_t b = rgb & 0xFF;
            return (((r >> 3) & 0x1F) << 11) |
                   (((g >> 2) & 0x3F) << 5) |
                   ((b >> 3) & 0x1F);
        }
        return rgb;
    }

    uint32_t r = scale_channel((rgb >> 16) & 0xFF, red_mask);
    uint32_t g = scale_channel((rgb >> 8) & 0xFF, green_mask);
    uint32_t b = scale_channel(rgb & 0xFF, blue_mask);
    return (r << red_position) | (g << green_position) | (b << blue_position);
}

uint32_t vbe_unpack_pixel(const uint8_t* pixel, uint32_t bytes_per_pixel) {
    if (!pixel || bytes_per_pixel == 0) return 0;

    uint32_t packed = 0;
    if (bytes_per_pixel == 4) {
        packed = *(const uint32_t*)pixel;
    } else {
        for (uint32_t i = 0; i < bytes_per_pixel; i++) {
            packed |= (uint32_t)pixel[i] << (i * 8);
        }
    }

    if (red_mask == 0 && green_mask == 0 && blue_mask == 0) {
        if (bpp == 16) {
            uint32_t r5 = (packed >> 11) & 0x1F;
            uint32_t g6 = (packed >> 5) & 0x3F;
            uint32_t b5 = packed & 0x1F;
            uint32_t r = (r5 * 255) / 31;
            uint32_t g = (g6 * 255) / 63;
            uint32_t b = (b5 * 255) / 31;
            return (r << 16) | (g << 8) | b;
        }
        if (bytes_per_pixel >= 3) {
            uint32_t b = packed & 0xFF;
            uint32_t g = (packed >> 8) & 0xFF;
            uint32_t r = (packed >> 16) & 0xFF;
            return (r << 16) | (g << 8) | b;
        }
        return packed & 0xFFFFFF;
    }

    uint32_t r = expand_channel((packed >> red_position) & mask_max(red_mask), red_mask);
    uint32_t g = expand_channel((packed >> green_position) & mask_max(green_mask), green_mask);
    uint32_t b = expand_channel((packed >> blue_position) & mask_max(blue_mask), blue_mask);
    return (r << 16) | (g << 8) | b;
}

void* get_framebuffer() {
    return framebuffer;
}

uint32_t get_screen_width() { return screen_width; }
uint32_t get_screen_height() { return screen_height; }
uint32_t get_bytes_per_pixel() { return bpp / 8; }
uint32_t get_pitch() { return pitch; }
