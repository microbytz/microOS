#ifndef UTIL_H
#define UTIL_H

#include <stddef.h>
#include <stdint.h>

void* memset(void* dest, int val, size_t count);
void* memcpy(void* dest, const void* src, size_t count);
void* memmove(void* dest, const void* src, size_t count);
int memcmp(const void* left, const void* right, size_t count);
size_t strlen(const char* text);

// I/O port access
uint8_t inb(uint16_t port);
void outb(uint16_t port, uint8_t data);
uint16_t inw(uint16_t port);
void outw(uint16_t port, uint16_t data);
uint32_t inl(uint16_t port);
void outl(uint16_t port, uint32_t data);

// VGA text output
void vga_print_char(char c);
void vga_print_string(const char* s);

// Serial output
void serial_init(void);
void serial_write_char(char c);
void serial_write_string(const char* s);
void serial_write_hex(uint32_t n);
void serial_write_byte_hex(uint8_t b);

// Simple delay (spin) helper
void delay(uint32_t count);

// RTC Clock
uint8_t rtc_get_second();
uint8_t rtc_get_minute();
uint8_t rtc_get_hour();
void rtc_get_time(uint8_t* hour, uint8_t* minute, uint8_t* second, uint8_t* is_pm);
void rtc_get_date(uint8_t* day, uint8_t* month, uint8_t* year);

// Wall-clock snapshot for user apps (SYS_RTC_TIME). `epoch` is seconds since
// 1970-01-01 UTC (assumes 20yy — CMOS reports a 2-digit year).
typedef struct {
    uint16_t year;   // 2000-based full year (e.g. 2025)
    uint8_t  month;  // 1-12
    uint8_t  day;    // 1-31
    uint8_t  hour;   // 0-23
    uint8_t  minute; // 0-59
    uint8_t  second; // 0-59
    uint8_t  _pad;
    uint32_t epoch;
} rtc_time_t;
void rtc_now(rtc_time_t* out);
void fpu_init(void);   // enable x87/SSE for ring-3 binaries

// String functions
int util_strcmp(const char* s1, const char* s2);
int util_strncmp(const char* s1, const char* s2, size_t n);
char* util_strcpy(char* dest, const char* src, ...);
char* util_strcat(char* dest, const char* src, ...);
int util_strlen(const char* s);
void util_memset(void* ptr, int value, size_t num);
int util_atoi(const char* str);
void util_itoa(int value, char* str, size_t len);

// Byte-order helpers (network <-> host)
uint16_t util_htons(uint16_t x);
uint16_t util_ntohs(uint16_t x);
uint32_t util_htonl(uint32_t x);
uint32_t util_ntohl(uint32_t x);

// Kernel fatal error helper
void kernel_panic(const char* message);

// Kernel log buffer
void kernel_log_append(const char* text);
const char* kernel_log_get(void);
void kernel_log_clear(void);

// Interrupt control
static inline void cli(void) {
    __asm__ volatile ("cli");
}
static inline void sti(void) {
    __asm__ volatile ("sti");
}

// Power management functions
void power_shutdown(void);
void power_restart(void);
void power_init(void);

// Validate a user-supplied pointer/length is mapped and user-accessible
// Returns 1 if valid, 0 otherwise.
int user_mem_check(const void* ptr, uint32_t len);
int user_mem_check_write(const void* ptr, uint32_t len);
// Copy helpers: copy from user-space into kernel buffer.
// Returns 1 on success, 0 on failure.
int copy_from_user(void* dst, const void* src, uint32_t len);
// Copy a NUL-terminated string from user-space into dst (size maxlen).
// Returns number of bytes copied (excluding NUL) or -1 on error.
int copy_string_from_user(char* dst, const char* src, uint32_t maxlen);

// Copy kernel memory to a user-space destination. Returns 1 on success, 0 on failure.
int copy_to_user(void* dst, const void* src, uint32_t len);

// Returns 1 if the pointer refers to user-space memory for the current
// process (i.e. the page is present and has the PAGE_USER bit set).
// Returns 0 otherwise.
int is_user_pointer(const void* ptr);

// Bounded string copy/concat helpers
size_t util_strlcpy(char* dest, const char* src, size_t size);
size_t util_strlcat(char* dest, const char* src, size_t size);

// DMA buffer cache coherency (flush before TX, invalidate before RX read)
void util_dma_flush(const void* addr, uint32_t len);
void util_dma_invalidate(const void* addr, uint32_t len);

// Internet checksum over data in wire (big-endian) byte order
uint16_t util_checksum(const uint8_t* data, uint32_t length);

#endif
