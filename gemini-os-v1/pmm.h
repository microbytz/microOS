#ifndef PMM_H
#define PMM_H

#include <stdint.h>
#include <stddef.h>

#define PAGE_SIZE 4096
#define MAX_MEM_MB 256
#define MAX_PAGES (MAX_MEM_MB * 1024 * 1024 / PAGE_SIZE)
#define BITMAP_SIZE (MAX_PAGES / 8)

void pmm_init(uint32_t start_addr);
void* pmm_alloc_page();
uint32_t pmm_free_count(void);
void* pmm_alloc_low_page();
void* pmm_alloc_low_pages(uint32_t count);
void pmm_free_page(void* addr);
void* pmm_alloc_pages(uint32_t count);
void pmm_free_pages(void* addr, uint32_t count);

#endif
