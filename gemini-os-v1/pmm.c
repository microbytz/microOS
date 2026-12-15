#include "pmm.h"
#include "util.h"

uint8_t pmm_bitmap[BITMAP_SIZE];

void pmm_init(uint32_t start_addr) {
    memset(pmm_bitmap, 0, BITMAP_SIZE);
    // Mark the conventional reserved low memory region (0..1MB)
    // 1MB = 256 pages
    const uint32_t low_reserved_pages = 256;
    for (uint32_t i = 0; i < low_reserved_pages; i++) {
        pmm_bitmap[i / 8] |= (1 << (i % 8));
    }

    // Reserve physical 0x08000000..0x08800000 (128-136MB): these addresses
    // alias the user virtual region, which process page directories must
    // leave unshared (see paging.c clone fix) — so the kernel can never
    // identity-access pages in this range while running on a process CR3.
    // Simplest correct policy: never hand them out at all.
    // NOTE: clipped to MAX_PAGES — under the 128MB cap this entire range is
    // beyond the bitmap and the writes would corrupt adjacent kernel BSS.
    for (uint32_t i = 0x08000000 / PAGE_SIZE; i < 0x08C00000 / PAGE_SIZE && i < MAX_PAGES; i++) {
        pmm_bitmap[i / 8] |= (1 << (i % 8));
    }

    // Also mark the kernel's occupied pages as used. Kernel is linked
    // at physical 0x200000 (KERNEL_BASE) up to start_addr. Reserve that
    // range so allocations won't overlap the kernel image.
    const uint32_t KERNEL_BASE = 0x200000;
    if (start_addr > KERNEL_BASE) {
        uint32_t start_page = KERNEL_BASE / PAGE_SIZE;
        uint32_t end_page = (start_addr + PAGE_SIZE - 1) / PAGE_SIZE;
        for (uint32_t i = start_page; i < end_page; i++) {
            pmm_bitmap[i / 8] |= (1 << (i % 8));
        }
        // Debug: report reserved kernel region
        serial_write_string("pmm_init: kernel_reserved start=");
        serial_write_hex(KERNEL_BASE);
        serial_write_string(" end=");
        serial_write_hex(start_addr);
        serial_write_string("\r\n");
    } else {
        // If kernel is within the low region, ensure we've still recorded start_addr
        serial_write_string("pmm_init: start_addr <= KERNEL_BASE ");
        serial_write_hex(start_addr);
        serial_write_string("\r\n");
    }
}

uint32_t pmm_free_count(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < MAX_PAGES; i++) {
        if (!(pmm_bitmap[i / 8] & (1 << (i % 8)))) n++;
    }
    return n;
}

void* pmm_alloc_pages(uint32_t count) {
    // Reject requests that can't ever be satisfied; without this the loop
    // bound underflows and the bitmap is read out of bounds.
    if (count == 0 || count > MAX_PAGES) return NULL;
    // Never hand out page 0 — a 0 return is indistinguishable from
    // allocation failure to callers checking for NULL.
    //
    // ROVING CURSOR: the original scan restarted at page 1 on every call,
    // which degenerates quadratically as memory fills — with ~20k pages
    // in use every single-page sbrk cost a ~10k-entry bitmap scan, and
    // under TCG the whole kernel appeared to wedge mid-boot for tens of
    // minutes (caught live: EIP spinning inside this loop at scan index
    // 0x7fff, called from sysimp_sbrk). Restarting from the last
    // allocation point makes the common case O(gap) instead of O(N).
    static uint32_t cursor = 1;
    for (uint32_t tries = 0; tries < MAX_PAGES; tries++) {
        uint32_t i = cursor;
        if (i + count > MAX_PAGES) { cursor = 1; continue; }   // wrap once
        int found = 1;
        for (uint32_t j = 0; j < count; j++) {
            if (pmm_bitmap[(i + j) / 8] & (1 << ((i + j) % 8))) {
                found = 0;
                break;
            }
        }

        if (found) {
            for (uint32_t j = 0; j < count; j++) {
                pmm_bitmap[(i + j) / 8] |= (1 << ((i + j) % 8));
            }
            cursor = i + count;
            return (void*)(i * PAGE_SIZE);
        }
        cursor = i + 1;
    }
    return NULL;
}

void* pmm_alloc_page() {
    return pmm_alloc_pages(1);
}

void* pmm_alloc_low_pages(uint32_t count) {
    if (count == 0 || count > MAX_PAGES) return NULL;
    uint32_t max_low_pages = 0x400000 / PAGE_SIZE;
    if (count > max_low_pages) return pmm_alloc_pages(count);

    for (uint32_t i = 0; i + count <= max_low_pages; i++) {
        int found = 1;
        for (uint32_t j = 0; j < count; j++) {
            uint32_t page = i + j;
            if (pmm_bitmap[page / 8] & (1 << (page % 8))) {
                found = 0;
                break;
            }
        }
        if (!found) continue;

        for (uint32_t j = 0; j < count; j++) {
            uint32_t page = i + j;
            pmm_bitmap[page / 8] |= (1 << (page % 8));
        }
        void* addr = (void*)(i * PAGE_SIZE);
        return addr;
    }

    serial_write_string("pmm_alloc_low_pages: fallback\r\n");
    return pmm_alloc_pages(count);
}

void* pmm_alloc_low_page() {
    // Try to find a free page below 4MB (0x400000)
    uint32_t max_low_pages = 0x400000 / PAGE_SIZE; // 1024 pages
    for (uint32_t i = 0; i < max_low_pages; i++) {
        if (!(pmm_bitmap[i / 8] & (1 << (i % 8)))) {
            // mark used
            pmm_bitmap[i / 8] |= (1 << (i % 8));
            void* addr = (void*)(i * PAGE_SIZE);
            return addr;
        }
    }
    // fallback
    serial_write_string("pmm_alloc_low_page: fallback to normal alloc\r\n");
    return pmm_alloc_page();
}

static void pmm_free_one(uint32_t page_idx) {
    if (page_idx > 0 && page_idx < MAX_PAGES) {
        if (!(pmm_bitmap[page_idx / 8] & (1 << (page_idx % 8)))) {
            // Freeing an already-free page — the caller's pointer is stale
            // or corrupt. Log it: the next alloc will hand this page out
            // twice and silently corrupt whoever owns it now.
            serial_write_string("PMM-DBLFREE p=");
            serial_write_hex(page_idx * PAGE_SIZE);
            serial_write_string("\r\n");
            return;
        }
        pmm_bitmap[page_idx / 8] &= ~(1 << (page_idx % 8));
    }
}

void pmm_free_page(void* addr) {
    pmm_free_one((uint32_t)addr / PAGE_SIZE);
}

void pmm_free_pages(void* addr, uint32_t count) {
    uint32_t start_page = (uint32_t)addr / PAGE_SIZE;
    for (uint32_t i = 0; i < count; i++) {
        pmm_free_one(start_page + i);
    }
}
