#ifndef PAGING_H
#define PAGING_H

#include <stdint.h>

#define PAGE_PRESENT 0x1
#define PAGE_RW      0x2
#define PAGE_USER    0x4

void paging_init();
int map_page(uint32_t virt, uint32_t phys, uint32_t flags);
// Returns -1 on page-table allocation failure. Caller retains the frame.
int map_page_for_directory(uint32_t* directory, uint32_t virt, uint32_t phys, uint32_t flags);
// Release private user pages in an aligned range, including empty page tables.
void paging_unmap_user_range(uint32_t* directory, uint32_t start, uint32_t end);
uint32_t* paging_get_kernel_directory(void);
uint32_t* paging_create_address_space(void);
void paging_load_directory(uint32_t* directory);
void paging_destroy_address_space(uint32_t* directory);

#endif
