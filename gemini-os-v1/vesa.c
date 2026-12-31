#include "vesa.h"
#include "util.h"
#include "pic.h"
#include "paging.h"
#include "pmm.h"
#include "pixel_blit.h"

// Global framebuffer information
static uint8_t* framebuffer = 0;
static uint32_t framebuffer_phys = 0;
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

#define BGA_INDEX_PORT 0x01CE
#define BGA_DATA_PORT 0x01CF
#define BGA_INDEX_ID 0x0
#define BGA_INDEX_VIRT_WIDTH 0x6
#define BGA_INDEX_VIRT_HEIGHT 0x7
#define BGA_INDEX_X_OFFSET 0x8
#define BGA_INDEX_Y_OFFSET 0x9
#define BGA_INDEX_VIDEO_MEMORY_64K 0xA

static uint8_t bga_flip_active;
static uint8_t bga_visible_index;
static uint8_t bga_back_index = 1;
static uint32_t bga_page_bytes;
static uint8_t bga_vsync_available;
static uint32_t bga_flip_count;
static uint32_t presentation_copy_pixels;
static uint8_t bga_dirty_valid[2];
static uint32_t bga_dirty_x0[2];
static uint32_t bga_dirty_y0[2];
static uint32_t bga_dirty_x1[2];
static uint32_t bga_dirty_y1[2];

static void bga_write(uint16_t index, uint16_t value) {
    outw(BGA_INDEX_PORT, index);
    outw(BGA_DATA_PORT, value);
}

static uint16_t bga_read(uint16_t index) {
    outw(BGA_INDEX_PORT, index);
    return inw(BGA_DATA_PORT);
}

static int vga_retrace_bit(void) {
    return (inb(0x3DA) & 0x08) != 0;
}

static int vga_vsync_probe(void) {
    int initial = vga_retrace_bit();
    for (uint32_t i = 0; i < 200000; i++) {
        if (vga_retrace_bit() != initial) return 1;
    }
    return 0;
}

static void vga_wait_vsync(void) {
    if (!bga_vsync_available) return;
    for (uint32_t i = 0; i < 200000 && vga_retrace_bit(); i++) {
    }
    for (uint32_t i = 0; i < 200000 && !vga_retrace_bit(); i++) {
    }
}

static void bga_copy_pages(uint8_t* dst, const uint8_t* src, uint32_t bytes) {
    pixel_copy_bytes(dst, src, bytes);
}

static void bga_copy_rect(uint8_t dst_page, uint8_t src_page,
                          uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t bytes_per_pixel = bpp / 8;
    uint8_t* dst = framebuffer + (uint32_t)dst_page * bga_page_bytes;
    const uint8_t* src = framebuffer + (uint32_t)src_page * bga_page_bytes;
    for (uint32_t row = y; row < y + h; row++) {
        uint32_t offset = row * pitch + x * bytes_per_pixel;
        uint8_t* drow = dst + offset;
        const uint8_t* srow = src + offset;
        pixel_copy_bytes(drow, srow, w * bytes_per_pixel);
    }
}

static void bga_sync_back_page(void) {
    uint8_t page = bga_back_index;
    if (!bga_dirty_valid[page]) return;
    uint32_t x0 = bga_dirty_x0[page];
    uint32_t y0 = bga_dirty_y0[page];
    uint32_t w = bga_dirty_x1[page] - x0;
    uint32_t h = bga_dirty_y1[page] - y0;
    bga_copy_rect(page, bga_visible_index, x0, y0, w, h);
    presentation_copy_pixels += w * h;
    bga_dirty_valid[page] = 0;
}

static void bga_pageflip_init(void) {
    uint16_t id = bga_read(BGA_INDEX_ID);
    serial_write_string("gfx: bga probe id=");
    serial_write_hex(id);
    serial_write_string("\r\n");
    if (id < 0xB0C1 || id > 0xB0C5) return;
    uint32_t bytes_per_pixel = bpp / 8;
    if (!bytes_per_pixel || (pitch % bytes_per_pixel) || !pitch || !screen_height) return;
    if (screen_height > 0xFFFFu / 2u) return;
    uint32_t page_bytes = pitch * screen_height;
    if (!page_bytes || page_bytes > 0xFFFFFFFFu / 2u) return;
    uint32_t video_memory = id >= 0xB0C5 ?
        (uint32_t)bga_read(BGA_INDEX_VIDEO_MEMORY_64K) * 65536u :
        8u * 1024u * 1024u;
    serial_write_string("gfx: bga vmem=");
    serial_write_hex(video_memory);
    serial_write_string(" page=");
    serial_write_hex(page_bytes);
    serial_write_string("\r\n");
    if (page_bytes * 2u > video_memory) return;

    uint32_t phys = framebuffer_phys;
    uint32_t page_start = phys & 0xFFFFF000u;
    uint32_t offset = phys & 0xFFFu;
    uint32_t total = offset + page_bytes * 2u;
    uint32_t pages = (total + PAGE_SIZE - 1) / PAGE_SIZE;
    uint32_t* kdir = paging_get_kernel_directory();
    for (uint32_t i = 0; i < pages; i++) {
        if (map_page_for_directory(kdir, page_start + i * PAGE_SIZE,
                                   page_start + i * PAGE_SIZE,
                                   PAGE_PRESENT | PAGE_RW) < 0)
            return;
    }

    uint16_t virtual_width = (uint16_t)(pitch / bytes_per_pixel);
    bga_write(BGA_INDEX_VIRT_WIDTH, virtual_width);
    bga_write(BGA_INDEX_VIRT_HEIGHT, (uint16_t)(screen_height * 2u));
    bga_write(BGA_INDEX_X_OFFSET, 0);
    bga_write(BGA_INDEX_Y_OFFSET, 0);
    uint16_t virtual_height = bga_read(BGA_INDEX_VIRT_HEIGHT);
    if (bga_read(BGA_INDEX_VIRT_WIDTH) != virtual_width ||
        (uint32_t)virtual_height < screen_height * 2u) {
        serial_write_string("gfx: bga virtual reject vw=");
        serial_write_hex(bga_read(BGA_INDEX_VIRT_WIDTH));
        serial_write_string(" vh=");
        serial_write_hex(virtual_height);
        serial_write_string("\r\n");
        return;
    }

    bga_page_bytes = page_bytes;
    bga_visible_index = 0;
    bga_back_index = 1;
    bga_dirty_valid[0] = 0;
    bga_dirty_valid[1] = 0;
    bga_copy_pages(framebuffer + page_bytes, framebuffer, page_bytes);
    bga_vsync_available = (uint8_t)vga_vsync_probe();
    bga_flip_active = 1;
    serial_write_string("gfx: bga pageflip ready vmem=");
    serial_write_hex(video_memory);
    serial_write_string(" vsync=");
    serial_write_hex(bga_vsync_available);
    serial_write_string("\r\n");
}

void vbe_note_present_copy(uint32_t pixels) {
    presentation_copy_pixels += pixels;
}

uint32_t vbe_presentation_copy_pixels(void) {
    return presentation_copy_pixels;
}

int vbe_bga_pageflip_active(void) {
    return bga_flip_active;
}

void vbe_bga_pageflip_disable(void) {
    bga_flip_active = 0;
}

uint8_t* vbe_bga_back_buffer(void) {
    return framebuffer + (uint32_t)bga_back_index * bga_page_bytes;
}

uint8_t* vbe_bga_visible_buffer(void) {
    return framebuffer + (uint32_t)bga_visible_index * bga_page_bytes;
}

void vbe_bga_note_damage(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (!bga_flip_active || !w || !h) return;
    uint8_t page = bga_visible_index;
    uint32_t x1 = x + w;
    uint32_t y1 = y + h;
    if (!bga_dirty_valid[page]) {
        bga_dirty_x0[page] = x;
        bga_dirty_y0[page] = y;
        bga_dirty_x1[page] = x1;
        bga_dirty_y1[page] = y1;
        bga_dirty_valid[page] = 1;
        return;
    }
    if (x < bga_dirty_x0[page]) bga_dirty_x0[page] = x;
    if (y < bga_dirty_y0[page]) bga_dirty_y0[page] = y;
    if (x1 > bga_dirty_x1[page]) bga_dirty_x1[page] = x1;
    if (y1 > bga_dirty_y1[page]) bga_dirty_y1[page] = y1;
}

void vbe_bga_present(void) {
    if (!bga_flip_active) return;
    vga_wait_vsync();
    uint16_t offset = (uint16_t)((uint32_t)bga_back_index * screen_height);
    bga_write(BGA_INDEX_Y_OFFSET, offset);
    if (!bga_flip_count && bga_read(BGA_INDEX_Y_OFFSET) == offset) {
        serial_write_string("gfx: bga first flip\r\n");
    }
    bga_flip_count++;
    bga_visible_index = bga_back_index;
    bga_back_index ^= 1;
    bga_sync_back_page();
}

uint32_t vbe_pack_color(uint32_t rgb);
uint32_t vbe_unpack_pixel(const uint8_t* pixel, uint32_t bytes_per_pixel);

static int vbe_deepcolor_conversion_selftest(void) {
    uint8_t saved_bpp = bpp;
    uint8_t saved_rm = red_mask, saved_gm = green_mask, saved_bm = blue_mask;
    uint8_t saved_rp = red_position, saved_gp = green_position, saved_bp = blue_position;
    bpp = 32;
    red_mask = 10; green_mask = 10; blue_mask = 10;
    red_position = 20; green_position = 10; blue_position = 0;
    uint32_t white = vbe_pack_color(0x00FFFFFF);
    uint32_t black = vbe_pack_color(0x00000000);
    uint32_t red = vbe_pack_color(0x00FF0000);
    uint8_t pixel[4];
    pixel[0] = (uint8_t)red;
    pixel[1] = (uint8_t)(red >> 8);
    pixel[2] = (uint8_t)(red >> 16);
    pixel[3] = (uint8_t)(red >> 24);
    uint32_t roundtrip = vbe_unpack_pixel(pixel, 4);
    int ok = white == 0x3FFFFFFFu && black == 0 &&
             red == 0x3FF00000u && roundtrip == 0x00FF0000u;
    bpp = saved_bpp;
    red_mask = saved_rm; green_mask = saved_gm; blue_mask = saved_bm;
    red_position = saved_rp; green_position = saved_gp; blue_position = saved_bp;
    return ok;
}

// Location where the bootloader stores the physical framebuffer address and mode info
#define VESA_INFO_LOCATION 0x0500

static uint32_t scale_channel(uint32_t value, uint8_t bits) {
    if (bits == 0) return 0;
    if (bits == 8) return value;
    if (bits > 8 && bits <= 16) {
        return (value * ((1u << bits) - 1u) + 127u) / 255u;
    }
    if (bits > 16) return value << (bits - 8);
    if (bits == 5) return (value * 31 + 127) / 255;
    if (bits == 6) return (value * 63 + 127) / 255;
    return (value * ((1u << bits) - 1u) + 127u) / 255u;
}

static uint32_t expand_channel(uint32_t value, uint8_t bits) {
    if (bits == 0) return 0;
    if (bits == 8) return value & 0xFF;
    if (bits > 8 && bits <= 16) {
        uint32_t maxv = (1u << bits) - 1u;
        return (value * 255u + maxv / 2u) / maxv;
    }
    if (bits > 16) return value >> (bits - 8);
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

    int deepconvert_ok = vbe_deepcolor_conversion_selftest();
    serial_write_string("gfx: color_depth deep=");
    serial_write_hex((uint32_t)vbe_is_deep_color());
    serial_write_string(" convert=");
    serial_write_hex((uint32_t)deepconvert_ok);
    serial_write_string("\r\n");
    framebuffer = (uint8_t*)info->physbase;
    framebuffer_phys = info->physbase;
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
    
    bga_pageflip_init();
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

int vbe_is_deep_color(void) {
    return bpp == 32 && red_mask >= 10 && green_mask >= 10 && blue_mask >= 10;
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
