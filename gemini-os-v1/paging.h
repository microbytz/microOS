#ifndef PAGING_H
#define PAGING_H

#include <stdint.h>

#define PAGE_PRESENT 0x1
#define PAGE_RW      0x2
#define PAGE_USER    0x4

void paging_init();
void map_page(uint32_t virt, uint32_t phys, uint32_t flags);
void map_page_for_directory(uint32_t* directory, uint32_t virt, uint32_t phys, uint32_t flags);
uint32_t* paging_get_kernel_directory(void);
uint32_t* paging_create_address_space(void);
void paging_load_directory(uint32_t* directory);
void paging_destroy_address_space(uint32_t* directory);

#endif
