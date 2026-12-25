#include "util.h"
#include <stdarg.h>
#include "gui.h"
#include "process.h"
#include "paging.h"
#include "acpi_power.h"

extern uint8_t graphics_initialized;
extern void fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
extern void draw_string(uint32_t x, uint32_t y, const char* str, uint32_t color);

uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a" (ret) : "Nd" (port));
    return ret;
}

void outb(uint16_t port, uint8_t data) {
    __asm__ volatile ("outb %0, %1" : : "a" (data), "Nd" (port));
}

uint16_t inw(uint16_t port) {
    uint16_t ret;
    __asm__ volatile ("inw %1, %0" : "=a" (ret) : "Nd" (port));
    return ret;
}

void outw(uint16_t port, uint16_t data) {
    __asm__ volatile ("outw %0, %1" : : "a" (data), "Nd" (port));
}

uint32_t inl(uint16_t port) {
    uint32_t ret;
    __asm__ volatile ("inl %1, %0" : "=a" (ret) : "Nd" (port));
    return ret;
}

void outl(uint16_t port, uint32_t data) {
    __asm__ volatile ("outl %0, %1" : : "a" (data), "Nd" (port));
}

void* memset(void* dest, int val, size_t count) {
    uint8_t* p = (uint8_t*)dest;
    while (count--) {
        *p++ = (uint8_t)val;
    }
    return dest;
}

void* memcpy(void* dest, const void* src, size_t count) {
    uint8_t* d = (uint8_t*)dest;
    const uint8_t* s = (const uint8_t*)src;
    
    // Optimize for 32-bit aligned copies
    if (((uintptr_t)d % 4 == 0) && ((uintptr_t)s % 4 == 0)) {
        uint32_t* d32 = (uint32_t*)d;
        const uint32_t* s32 = (const uint32_t*)s;
        size_t count32 = count / 4;
        while (count32--) {
            *d32++ = *s32++;
        }
        d = (uint8_t*)d32;
        s = (const uint8_t*)s32;
        count %= 4;
    }

    while (count--) {
        *d++ = *s++;
    }
    return dest;
}

void* memmove(void* dest, const void* src, size_t count) {
    uint8_t* d = (uint8_t*)dest;
    const uint8_t* s = (const uint8_t*)src;
    if (d == s || count == 0) return dest;
    if (d < s || d >= s + count) return memcpy(dest, src, count);
    d += count;
    s += count;
    while (count--) *--d = *--s;
    return dest;
}

int memcmp(const void* left, const void* right, size_t count) {
    const uint8_t* a = (const uint8_t*)left;
    const uint8_t* b = (const uint8_t*)right;
    while (count--) {
        if (*a != *b) return (int)*a - (int)*b;
        a++;
        b++;
    }
    return 0;
}

size_t strlen(const char* text) {
    size_t length = 0;
    if (!text) return 0;
    while (text[length]) length++;
    return length;
}

// Basic VGA text-mode output (used by interrupt handlers when text mode is available)
static uint16_t* vga_buffer = (uint16_t*)0xB8000;
static uint8_t vga_cursor_x = 0;
static uint8_t vga_cursor_y = 0;

static void vga_advance_cursor() {
    vga_cursor_x++;
    if (vga_cursor_x >= 80) {
        vga_cursor_x = 0;
        vga_cursor_y++;
    }
    if (vga_cursor_y >= 25) {
        vga_cursor_y = 0;
    }
}

void vga_print_char(char c) {
    uint16_t color = (0x0F << 8); // white on black
    if (c == '\n') {
        vga_cursor_x = 0;
        vga_cursor_y++;
        if (vga_cursor_y >= 25) vga_cursor_y = 0;
        return;
    }

    uint16_t index = vga_cursor_y * 80 + vga_cursor_x;
    vga_buffer[index] = (uint16_t)c | color;
    vga_advance_cursor();
}

void vga_print_string(const char* s) {
    while (*s) {
        vga_print_char(*s++);
    }
}

// Serial output via COM1 (0x3F8). This is useful for debugging when the display is
// not available or graphics mode is active.
static volatile uint8_t serial_initialized = 0;
#define KERNEL_LOG_CAPACITY 16384u
static char kernel_log[KERNEL_LOG_CAPACITY];
static char kernel_log_snapshot[KERNEL_LOG_CAPACITY + 1];
static uint32_t kernel_log_start = 0;
static uint32_t kernel_log_len = 0;

static uint32_t log_irq_save(void) {
    uint32_t flags;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static void log_irq_restore(uint32_t flags) {
    __asm__ volatile("pushl %0; popfl" :: "r"(flags) : "memory", "cc");
}

void kernel_log_clear(void) {
    uint32_t flags = log_irq_save();
    kernel_log_start = kernel_log_len = 0;
    log_irq_restore(flags);
}

void kernel_log_append(const char* text) {
    if (!text) return;
    uint32_t flags = log_irq_save();
    while (*text) {
        uint32_t pos = (kernel_log_start + kernel_log_len) % KERNEL_LOG_CAPACITY;
        kernel_log[pos] = *text++;
        if (kernel_log_len < KERNEL_LOG_CAPACITY) kernel_log_len++;
        else kernel_log_start = (kernel_log_start + 1) % KERNEL_LOG_CAPACITY;
    }
    log_irq_restore(flags);
}

const char* kernel_log_get(void) {
    uint32_t flags = log_irq_save();
    for (uint32_t i = 0; i < kernel_log_len; i++)
        kernel_log_snapshot[i] = kernel_log[(kernel_log_start + i) % KERNEL_LOG_CAPACITY];
    kernel_log_snapshot[kernel_log_len] = 0;
    log_irq_restore(flags);
    return kernel_log_snapshot;
}

void serial_init(void) {
    // Disable all interrupts
    outb(0x3F8 + 1, 0x00);
    // Enable DLAB (set baud rate divisor)
    outb(0x3F8 + 3, 0x80);
    // Set divisor to 1 (lo byte) 115200 baud
    outb(0x3F8 + 0, 0x01);
    //                  (hi byte)
    outb(0x3F8 + 1, 0x00);
    // 8 bits, no parity, one stop bit
    outb(0x3F8 + 3, 0x03);
    // Enable FIFO, clear them, with 14-byte threshold
    outb(0x3F8 + 2, 0xC7);
    // IRQs enabled, RTS/DSR set
    outb(0x3F8 + 4, 0x0B);
    serial_initialized = 1;
}

static inline int serial_wait_ready(void) {
    // Avoid hard hangs if COM1 isn't present or isn't ready.
    if (!serial_initialized) return 0;

    for (uint32_t i = 0; i < 10000; i++) {
        uint8_t lsr = inb(0x3F8 + 5);
        // Some environments return 0xFF for unmapped ports; treat as "ready".
        if (lsr == 0xFF) return 1;
        if ((lsr & 0x20) != 0) return 1; // THR empty
    }
    return 0;
}

void serial_write_char(char c) {
    if (!serial_wait_ready()) return;
    outb(0x3F8, (uint8_t)c);
}

void serial_write_string(const char* s) {
    kernel_log_append(s);
    while (*s) {
        serial_write_char(*s++);
    }
}

void serial_write_hex(uint32_t n) {
    static const char digits[] = "0123456789ABCDEF";
    char text[11] = {'0', 'x'};
    for (int i = 0; i < 8; i++)
        text[2 + i] = digits[(n >> (28 - 4 * i)) & 15];
    text[10] = 0;
    serial_write_string(text);
}

void serial_write_byte_hex(uint8_t b) {
    const char* hex = "0123456789ABCDEF";
    serial_write_char(hex[(b >> 4) & 0xF]);
    serial_write_char(hex[b & 0xF]);
}

// RTC Helper
static uint8_t rtc_read_reg(uint8_t reg) {
    outb(0x70, reg);
    return inb(0x71);
}

static uint8_t bcd_to_bin(uint8_t bcd) {
    return ((bcd / 16) * 10) + (bcd % 16);
}

static int rtc_is_updating(void) {
    return (rtc_read_reg(0x0A) & 0x80) != 0;
}

void rtc_get_time(uint8_t* hour, uint8_t* minute, uint8_t* second, uint8_t* is_pm) {
    uint8_t sec_a, min_a, hour_a;
    uint8_t sec_b, min_b, hour_b;
    uint8_t reg_b;
    uint8_t pm_flag = 0;

    if (!hour || !minute || !second || !is_pm) {
        return;
    }

    do {
        while (rtc_is_updating()) {
        }

        sec_a = rtc_read_reg(0x00);
        min_a = rtc_read_reg(0x02);
        hour_a = rtc_read_reg(0x04);

        while (rtc_is_updating()) {
        }

        sec_b = rtc_read_reg(0x00);
        min_b = rtc_read_reg(0x02);
        hour_b = rtc_read_reg(0x04);
    } while (sec_a != sec_b || min_a != min_b || hour_a != hour_b);

    reg_b = rtc_read_reg(0x0B);

    if ((reg_b & 0x04) == 0) {
        sec_a = bcd_to_bin(sec_a);
        min_a = bcd_to_bin(min_a);
        pm_flag = hour_a & 0x80;
        hour_a = bcd_to_bin(hour_a & 0x7F);
    } else {
        pm_flag = hour_a & 0x80;
        hour_a &= 0x7F;
    }

    if ((reg_b & 0x02) == 0) {
        if (pm_flag) {
            if (hour_a < 12) {
                hour_a = (uint8_t)(hour_a + 12);
            }
        } else if (hour_a == 12) {
            hour_a = 0;
        }
    }

    *second = sec_a;
    *minute = min_a;
    *hour = hour_a;
    *is_pm = (hour_a >= 12) ? 1 : 0;
}

void rtc_get_date(uint8_t* day, uint8_t* month, uint8_t* year) {
    uint8_t d_a, m_a, y_a;
    uint8_t d_b, m_b, y_b;
    uint8_t reg_b;

    if (!day || !month || !year) return;

    do {
        while (rtc_is_updating()) { }

        d_a = rtc_read_reg(0x07);
        m_a = rtc_read_reg(0x08);
        y_a = rtc_read_reg(0x09);

        while (rtc_is_updating()) { }

        d_b = rtc_read_reg(0x07);
        m_b = rtc_read_reg(0x08);
        y_b = rtc_read_reg(0x09);
    } while (d_a != d_b || m_a != m_b || y_a != y_b);

    reg_b = rtc_read_reg(0x0B);

    if ((reg_b & 0x04) == 0) {
        d_a = bcd_to_bin(d_a);
        m_a = bcd_to_bin(m_a);
        y_a = bcd_to_bin(y_a);
    }

    *day = d_a;
    *month = m_a;
    *year = y_a;
}

// Days since 1970-01-01 (Howard Hinnant's days-from-civil; integer-only).
static uint32_t days_from_civil(uint32_t y, uint32_t m, uint32_t d) {
    y -= m <= 2;
    uint32_t era = y / 400;
    uint32_t yoe = y - era * 400;
    uint32_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

// Enable x87 + SSE so ring-3 binaries compiled by a normal i386 toolchain can
// use real floating point. QEMU exposes FXSR/SSE/SSE2 on any modern machine.
void fpu_init(void) {
    uint32_t cr0, cr4, edx;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1u << 2);          // EM=0 — FPU present
    cr0 |= (1u << 1);           // MP=1
    cr0 |= (1u << 5);           // NE=1 — native FPU error reporting
    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0));
    __asm__ volatile("fninit");

    // CPUID.1:EDX — bit24 FXSR, bit25 SSE, bit26 SSE2
    __asm__ volatile("cpuid" : "=d"(edx) : "a"(1) : "ebx", "ecx");
    if (edx & (1u << 25)) {
        __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
        cr4 |= (1u << 9) | (1u << 10);   // OSFXSR | OSXMMEXCPT
        __asm__ volatile("mov %0, %%cr4" :: "r"(cr4));
    }
}

void rtc_now(rtc_time_t* out) {
    if (!out) return;
    uint8_t is_pm, day, month, year;
    rtc_get_time(&out->hour, &out->minute, &out->second, &is_pm);
    rtc_get_date(&day, &month, &year);
    out->year = (uint16_t)(2000 + year);   // CMOS year is 2 digits
    out->month = month;
    out->day = day;
    out->epoch = days_from_civil(out->year, month, day) * 86400u
               + (uint32_t)out->hour * 3600u
               + (uint32_t)out->minute * 60u
               + out->second;
}

int util_strcmp(const char* s1, const char* s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return *(const unsigned char*)s1 - *(const unsigned char*)s2;
}

int util_strncmp(const char* s1, const char* s2, size_t n) {
    while (n > 0 && *s1 && (*s1 == *s2)) {
        s1++;
        s2++;
        n--;
    }
    if (n == 0) return 0;
    return *(const unsigned char*)s1 - *(const unsigned char*)s2;
}

void util_memset(void* ptr, int value, size_t num) {
    unsigned char* p = (unsigned char*)ptr;
    while (num--) {
        *p++ = (unsigned char)value;
    }
}

int util_atoi(const char* str) {
    int result = 0;
    int sign = 1;
    
    // Skip whitespace
    while (*str == ' ') str++;
    
    // Handle sign
    if (*str == '-') {
        sign = -1;
        str++;
    } else if (*str == '+') {
        str++;
    }
    
    // Parse integer
    while (*str >= '0' && *str <= '9') {
        result = result * 10 + (*str - '0');
        str++;
    }
    
    return sign * result;
}

void kernel_panic(const char* message) {
    cli();
    kernel_log_append("\n*** KERNEL PANIC ***\n");
    if (message) {
        kernel_log_append(message);
        kernel_log_append("\n");
    }
    
    // Print to serial for debugging
    serial_write_string("PANIC: ");
    serial_write_string(message);
    serial_write_string("\r\n");

    // Try to show panic on both VGA and graphics
    vga_print_string("\n*** KERNEL PANIC ***\n");
    if (message) {
        vga_print_string(message);
        vga_print_string("\n");
    }
    vga_print_string("System halted. Press R to reboot or T for text mode recovery.\n");

    if (graphics_initialized) {
        fill_rect(0, 0, 1024, 768, COLOR_RED);
        draw_string(40, 40, "KERNEL PANIC", COLOR_WHITE);
        if (message) {
            draw_string(40, 70, message, COLOR_WHITE);
        }
        draw_string(40, 120, "Press R to reboot", COLOR_WHITE);
        draw_string(40, 140, "Press T for text mode recovery", COLOR_WHITE);
    }

    // Wait for user input for recovery option
    extern int keyboard_has_char();
    extern char keyboard_getchar();
    
    while (1) {
        if (keyboard_has_char()) {
            char c = keyboard_getchar();
            if (c == 'r' || c == 'R') {
                // Reboot
                extern void power_restart();
                power_restart();
            } else if (c == 't' || c == 'T') {
                // Text mode recovery - disable graphics and show terminal
                graphics_initialized = 0;
                vga_print_string("\n=== TEXT MODE RECOVERY ===\n");
                vga_print_string("Graphics disabled. Running in text mode.\n");
                vga_print_string("Type 'help' for available commands.\n");
                vga_print_string("> ");
                
                // Simple text mode recovery loop
                char input[128];
                int pos = 0;
                util_memset(input, 0, sizeof(input));
                
                while (1) {
                    if (keyboard_has_char()) {
                        c = keyboard_getchar();
                        if (c == '\n') {
                            vga_print_string("\n");
                            input[pos] = '\0';
                            
                            // Simple recovery commands with process management
                            if (util_strcmp(input, "help") == 0) {
                                vga_print_string("Available commands:\n");
                                vga_print_string("  help     - Show this help\n");
                                vga_print_string("  log      - View kernel log\n");
                                vga_print_string("  reboot   - Reboot system\n");
                                vga_print_string("  ps       - List running processes\n");
                                vga_print_string("  kill <pid>- Terminate process\n");
                                vga_print_string("  restart  - Attempt to restart desktop\n");
                            } else if (util_strcmp(input, "log") == 0) {
                                vga_print_string("=== KERNEL LOG ===\n");
                                const char* log = kernel_log_get();
                                if (log) {
                                    // Print first 500 chars of log
                                    for (int i = 0; i < 500 && log[i]; i++) {
                                        char tmp[2] = {log[i], '\0'};
                                        vga_print_string(tmp);
                                    }
                                } else {
                                    vga_print_string("(No log available)\n");
                                }
                            } else if (util_strcmp(input, "reboot") == 0) {
                                extern void power_restart();
                                power_restart();
                            } else if (util_strcmp(input, "ps") == 0) {
                                vga_print_string("PID  NAME           STATE\n");
                                vga_print_string("---  -------------  ------\n");
                                const process_t* table = process_get_table();
                                int count = process_get_table_count();
                                for (int i = 0; i < count; i++) {
                                    // Check if process is valid (not terminated and has a PID)
                                    if (table[i].pid > 0) {
                                        char pid_str[8];
                                        util_itoa((int)table[i].pid, pid_str, 8);
                                        vga_print_string(pid_str);
                                        vga_print_string("    ");
                                        vga_print_string(table[i].name);
                                        vga_print_string("  ");
                                        if (table[i].state == 1) vga_print_string("RUNNING\n");
                                        else if (table[i].state == 0) vga_print_string("READY\n");
                                        else if (table[i].state == 2) vga_print_string("BLOCKED\n");
                                        else vga_print_string("TERMINATED\n");
                                    }
                                }
                            } else if (util_strncmp(input, "kill ", 5) == 0) {
                                int pid = util_atoi(input + 5);
                                if (pid > 0) {
                                    extern void process_terminate(uint32_t pid);
                                    process_terminate((uint32_t)pid);
                                    vga_print_string("Process terminated\n");
                                } else {
                                    vga_print_string("Usage: kill <pid>\n");
                                }
                            } else if (util_strcmp(input, "restart") == 0) {
                                vga_print_string("Attempting to restart desktop...\n");
                                vga_print_string("(Desktop restart requires GUI reinit - not fully implemented)\n");
                                vga_print_string("Use 'reboot' for full system restart\n");
                            } else if (pos > 0) {
                                vga_print_string("Unknown command: ");
                                vga_print_string(input);
                                vga_print_string("\n");
                            }
                            
                            vga_print_string("> ");
                            pos = 0;
                            util_memset(input, 0, sizeof(input));
                        } else if (c == '\b') {
                            if (pos > 0) {
                                pos--;
                                vga_print_string("\b \b");
                            }
                        } else if (pos < 127) {
                            input[pos++] = c;
                            char tmp[2] = {c, '\0'};
                            vga_print_string(tmp);
                        }
                    }
                    __asm__ volatile("hlt");
                }
            }
        }
        __asm__ volatile("hlt");
    }
}

void util_itoa(int value, char* str, size_t len) {
    if (len == 0) return;

    // Unsigned magnitude — handles INT_MIN without the -value overflow.
    unsigned int u;
    int sign = 0;
    if (value < 0) {
        sign = 1;
        u = 0u - (unsigned int)value;
    } else {
        u = (unsigned int)value;
    }

    char temp[32];
    int i = 0;
    do {
        temp[i++] = (char)('0' + (u % 10));
        u /= 10;
    } while (u && i < 30);

    size_t si = 0;
    if (sign && si + 1 < len) str[si++] = '-';
    while (i > 0 && si + 1 < len) str[si++] = temp[--i];
    str[si] = '\0';
}

// Byte-order helpers (network <-> host)
uint16_t util_htons(uint16_t x) {
    return (uint16_t)((x << 8) | (x >> 8));
}

uint16_t util_ntohs(uint16_t x) {
    return util_htons(x);
}

uint32_t util_htonl(uint32_t x) {
    return ((x & 0x000000FFU) << 24) |
           ((x & 0x0000FF00U) << 8)  |
           ((x & 0x00FF0000U) >> 8)  |
           ((x & 0xFF000000U) >> 24);
}

uint32_t util_ntohl(uint32_t x) {
    return util_htonl(x);
}

void util_dma_flush(const void* addr, uint32_t len) {
    if (!addr || len == 0) return;
    uintptr_t p = (uintptr_t)addr & ~(uintptr_t)63u;
    uintptr_t end = (uintptr_t)addr + len;
    while (p < end) {
        __asm__ volatile("clflush (%0)" : : "r"(p) : "memory");
        p += 64;
    }
    __asm__ volatile("mfence" ::: "memory");
}

void util_dma_invalidate(const void* addr, uint32_t len) {
    util_dma_flush(addr, len);
}

uint16_t util_checksum(const uint8_t* data, uint32_t length) {
    uint32_t sum = 0;
    if (!data) return 0;
    for (uint32_t i = 0; i + 1 < length; i += 2) {
        sum += ((uint16_t)data[i] << 8) | (uint16_t)data[i + 1];
    }
    if (length & 1) {
        sum += (uint16_t)data[length - 1] << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (uint16_t)~sum;
}


char* util_strcpy(char* dest, const char* src, ...) {
    char* d = dest;
    while ((*d++ = *src++));
    return dest;
}

char* util_strcat(char* dest, const char* src, ...) {
    char* d = dest;
    while (*d) d++;
    while ((*d++ = *src++));
    return dest;
}

int util_strlen(const char* s) {
    int len = 0;
    while (s[len]) len++;
    return len;
}

size_t util_strlcpy(char* dest, const char* src, size_t size) {
    size_t src_len = (size_t)util_strlen(src);
    if (size == 0) return src_len;
    size_t copy_len = (src_len >= size) ? size - 1 : src_len;
    size_t i;
    for (i = 0; i < copy_len; i++) dest[i] = src[i];
    dest[copy_len] = '\0';
    return src_len;
}

size_t util_strlcat(char* dest, const char* src, size_t size) {
    size_t dest_len = (size_t)util_strlen(dest);
    size_t src_len = (size_t)util_strlen(src);
    if (dest_len >= size) return size + src_len;
    size_t copy_len = size - dest_len - 1;
    size_t i;
    for (i = 0; i < copy_len && src[i]; i++) dest[dest_len + i] = src[i];
    dest[dest_len + i] = '\0';
    return dest_len + src_len;
}

// Check effective permissions at both paging levels for every touched page.
static int user_mem_check_access(const void* ptr, uint32_t len, int write) {
    if (!ptr) return 0;
    if (!len) return 1;
    uint32_t start = (uint32_t)ptr;
    uint32_t end = start + len;
    if (end < start) return 0;
    uint32_t* dir = (uint32_t*)process_get_page_directory();
    if (!dir || dir == paging_get_kernel_directory()) return !write && dir != 0;
    uint32_t need = PAGE_PRESENT | PAGE_USER | (write ? PAGE_RW : 0);
    for (uint32_t a = start; a < end;) {
        uint32_t pde = dir[a >> 22];
        if ((pde & need) != need) return 0;
        uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000u);
        if ((pt[(a >> 12) & 0x3FF] & need) != need) return 0;
        uint32_t next = ((a >> 12) + 1) << 12;
        if (next <= a) break;
        a = next;
    }
    return 1;
}

int user_mem_check(const void* ptr, uint32_t len) {
    return user_mem_check_access(ptr, len, 0);
}

int user_mem_check_write(const void* ptr, uint32_t len) {
    return user_mem_check_access(ptr, len, 1);
}

int is_user_pointer(const void* ptr) {
    if (!ptr) return 0;

    uint32_t addr = (uint32_t)ptr;
    uint32_t dir_addr = process_get_page_directory();
    uint32_t* dir = (uint32_t*)dir_addr;
    uint32_t* kdir = paging_get_kernel_directory();

    // If current directory is the kernel directory, there is no user space
    if (dir == kdir) return 0;

    uint32_t pd_index = addr >> 22;
    uint32_t pt_index = (addr >> 12) & 0x03FF;
    uint32_t pde = dir[pd_index];
    if (!(pde & PAGE_PRESENT)) return 0;
    if (!(pde & PAGE_USER)) return 0;   // ring-3 needs USER on BOTH levels
    uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
    uint32_t pte = pt[pt_index];
    if (!(pte & PAGE_PRESENT)) return 0;
    return (pte & PAGE_USER) ? 1 : 0;
}

int copy_from_user(void* dst, const void* src, uint32_t len) {
    if (!dst || !src) return 0;
    if (len == 0) return 1;
    if (!user_mem_check(src, len)) return 0;
    memcpy(dst, src, len);
    return 1;
}

int copy_string_from_user(char* dst, const char* src, uint32_t maxlen) {
    if (!dst || !src || maxlen == 0) return -1;
    uint32_t i = 0;
    const char* p = src;
    while (i < maxlen - 1) {
        if (!user_mem_check(p, 1)) return -1;
        char c = *p;
        dst[i] = c;
        if (c == '\0') return (int)i;
        i++;
        p++;
    }
    dst[i] = '\0';
    return (int)i;
}

int copy_to_user(void* dst, const void* src, uint32_t len) {
    if (!dst || !src) return 0;
    if (!len) return 1;
    if (!user_mem_check_write(dst, len)) return 0;
    memcpy(dst, src, len);
    return 1;
}

uint8_t rtc_get_second() {
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;
    uint8_t is_pm = 0;
    rtc_get_time(&hour, &minute, &second, &is_pm);
    return second;
}

uint8_t rtc_get_minute() {
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;
    uint8_t is_pm = 0;
    rtc_get_time(&hour, &minute, &second, &is_pm);
    return minute;
}

uint8_t rtc_get_hour() {
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;
    uint8_t is_pm = 0;
    rtc_get_time(&hour, &minute, &second, &is_pm);
    return hour;
}

// External filesystem sync function
extern int fs_sync(void);
void power_init(void) { acpi_init_power(); }

void power_shutdown(void) {
    // Sync filesystem before shutdown
    serial_write_string("Shutting down...\r\n");
    fs_sync();
    serial_write_string("Filesystem synced.\r\n");
    
    // Disable interrupts
    cli();
    serial_write_string("Interrupts disabled.\r\n");
    
    (void)acpi_poweroff();
    // Try ACPI shutdown (various common ports)
    outw(0xB004, 0x2000); // Older QEMU/Bochs (16-bit write)
    outw(0x0604, 0x2000);  // Newer QEMU (16-bit write)
    outw(0x4004, 0x3400); // VirtualBox (16-bit write)
    
    // Fallback: Magic shutdown for QEMU (if -device isa-debug-exit is used)
    outb(0x501, 0x31);
    
    // Fallback: halt CPU
    serial_write_string("Halting CPU.\r\n");
    __asm__ volatile ("hlt");
    
    // Infinite loop
    while (1) {
        __asm__ volatile ("hlt");
    }
}

void power_restart(void) {
    // Sync filesystem before restart
    serial_write_string("Restarting...\r\n");
    fs_sync();
    serial_write_string("Filesystem synced.\r\n");
    
    // Disable interrupts
    cli();
    serial_write_string("Interrupts disabled.\r\n");

    acpi_reset();
    // Try a full system reset (QEMU/modern chipsets) via reset control port 0xCF9
    // 0x02 = system reset, 0x04 = full reset; 0x06 triggers full reset.
    outb(0xCF9, 0x02);
    outb(0xCF9, 0x06);
    
    // Keyboard controller reset
    uint8_t temp;
    
    // Disable keyboard
    outb(0x64, 0xAD);
    
    // Read from keyboard controller
    do {
        temp = inb(0x64);
    } while (temp & 0x02);
    
    // Write reset command to keyboard controller data port
    outb(0x64, 0xFE);
    
    // If that fails, try triple fault
    serial_write_string("Attempting triple fault...\r\n");
    __asm__ volatile ("lidt %0" : : "m"((uint16_t[3]){0, 0, 0}));
    __asm__ volatile ("int $3");
    
    // Infinite loop (should never reach here)
    while (1) {
        __asm__ volatile ("hlt");
    }
}
