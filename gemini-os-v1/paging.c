#include "paging.h"
#include "pmm.h"
#include "util.h"

uint32_t* page_directory;
static uint32_t* kernel_page_directory;

static int map_page_in_directory(uint32_t* directory, uint32_t virt, uint32_t phys, uint32_t flags) {
    uint32_t pd_index = virt >> 22;
    uint32_t pt_index = (virt >> 12) & 0x03FF;

    // Process address spaces share the kernel's identity PTs for 16-256MB
    // (except the carved user image/stack indices 32-34). Installing a user
    // PTE anywhere else in that span edits the shared kernel tables and
    // destroys the physical identity map; the sendfile scratch page at
    // 0x0FFFF000 caused exactly this class of fork() crash. Refuse loudly.
    if (kernel_page_directory && directory != kernel_page_directory &&
        virt < 0x10000000u && !(pd_index < 4 || (pd_index >= 32 && pd_index <= 34))) {
        serial_write_string("paging: user map into shared identity va=");
        serial_write_hex(virt);
        serial_write_string("\r\n");
        kernel_panic("paging: user mapping would corrupt identity map");
    }

    uint32_t pde = directory[pd_index];
    uint32_t* pt;

    if (!(pde & PAGE_PRESENT)) {
        pt = (uint32_t*)pmm_alloc_page();
        if (!pt) {
            serial_write_string("paging: OOM free_pages=");
            serial_write_hex(pmm_free_count());
            serial_write_string("\r\n");
            return -1;
        }
        memset(pt, 0, PAGE_SIZE);
        // Propagate PAGE_USER to the PDE so user pages under it are reachable
        // from ring 3 (U/S must be set at both levels).
        directory[pd_index] = ((uint32_t)pt) | PAGE_PRESENT | PAGE_RW | (flags & PAGE_USER);
    } else {
        pt = (uint32_t*)(pde & 0xFFFFF000);
    }

    pt[pt_index] = (phys & 0xFFFFF000) | (flags & 0xFFF) | PAGE_PRESENT;
    return 0;
}

void paging_init() {
    serial_write_string("paging: init start\r\n");

    // Page directory must live in low memory so its address stays valid
    // after we enable identity-mapped paging.
    page_directory = (uint32_t*)pmm_alloc_low_page();
    if (!page_directory) {
        serial_write_string("paging: alloc page_directory failed\r\n");
        kernel_panic("paging: unable to allocate kernel page directory");
    }
    memset(page_directory, 0, PAGE_SIZE);

    // Identity-map the whole PMM-managed range (256MB, 64 page tables).
    // pmm_alloc_page returns physical addresses used as direct pointers, so
    // every managed page must be mapped — previously only the first 16MB was
    // and any allocation above it faulted on first touch.
    for (uint32_t i = 0; i < 64; i++) {
        uint32_t* page_table = (uint32_t*)pmm_alloc_low_page();
        if (!page_table) {
            kernel_panic("paging: unable to allocate kernel page table");
        }
        memset(page_table, 0, PAGE_SIZE);
        for (uint32_t j = 0; j < 1024; j++) {
            page_table[j] = ((i * 1024 + j) * PAGE_SIZE) | PAGE_PRESENT | PAGE_RW;
        }
        page_directory[i] = (uint32_t)page_table | PAGE_PRESENT | PAGE_RW;
    }

    serial_write_string("paging: page_directory= ");
    serial_write_hex((uint32_t)page_directory);
    serial_write_string("\r\n");

    uint32_t cr0_val;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0_val));
    cr0_val |= 0x80000000u;

    __asm__ volatile(
        "mov %0, %%cr3\n\t"
        "mov %1, %%cr0\n\t"
        "jmp 1f\n\t"
        "1:\n\t"
        :
        : "r"(page_directory), "r"(cr0_val)
        : "memory");

    kernel_page_directory = page_directory;
    serial_write_string("paging: init done\r\n");
}

int map_page(uint32_t virt, uint32_t phys, uint32_t flags) {
    return map_page_in_directory(page_directory, virt, phys, flags);
}

int map_page_for_directory(uint32_t* directory, uint32_t virt, uint32_t phys, uint32_t flags) {
    if (!directory) {
        kernel_panic("paging: map_page_for_directory called with NULL directory");
    }
    return map_page_in_directory(directory, virt, phys, flags);
}

void paging_unmap_user_range(uint32_t* directory, uint32_t start, uint32_t end) {
    if (!directory || directory == kernel_page_directory || start >= end ||
        ((start | end) & (PAGE_SIZE - 1))) return;
    for (uint32_t va = start; va < end; va += PAGE_SIZE) {
        uint32_t di = va >> 22;
        uint32_t pde = directory[di];
        if (!(pde & PAGE_PRESENT) ||
            (pde & 0xFFFFF000u) == (kernel_page_directory[di] & 0xFFFFF000u))
            continue;
        uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000u);
        uint32_t ti = (va >> 12) & 0x3FF;
        uint32_t pte = pt[ti];
        if ((pte & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER)) continue;
        pt[ti] = 0;
        if (directory == page_directory)
            __asm__ volatile("invlpg (%0)" :: "r"(va) : "memory");
        pmm_free_page((void*)(pte & 0xFFFFF000u));
    }
    // Reclaim private empty tables. Low tables are cloned identity maps.
    for (uint32_t di = (start >> 22); di <= ((end - 1) >> 22); di++) {
        uint32_t pde = directory[di];
        if (di < 4 || !(pde & PAGE_PRESENT) ||
            (pde & 0xFFFFF000u) == (kernel_page_directory[di] & 0xFFFFF000u))
            continue;
        uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000u);
        uint32_t i = 0;
        while (i < 1024 && !(pt[i] & PAGE_PRESENT)) i++;
        if (i != 1024) continue;
        directory[di] = 0;
        if (directory == page_directory) paging_load_directory(directory);
        pmm_free_page(pt);
    }
}

uint32_t* paging_get_kernel_directory(void) {
    return kernel_page_directory;
}

uint32_t* paging_create_address_space(void) {
    uint32_t* directory = (uint32_t*)pmm_alloc_page();
    if (!directory) {
        return 0;
    }

    memset(directory, 0, PAGE_SIZE);

    if (!kernel_page_directory) {
        pmm_free_page(directory);
        return 0;
    }

    // Clone the kernel address space into a separate page directory and
    // separate page tables for the low memory identity map. This gives each
    // process a distinct CR3 and its own mutable paging structures.
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t pde = kernel_page_directory[i];
        if (pde & PAGE_PRESENT) {
            uint32_t* src_pt = (uint32_t*)(pde & 0xFFFFF000);
            uint32_t* dst_pt = (uint32_t*)pmm_alloc_page();
            if (!dst_pt) {
                paging_destroy_address_space(directory);
                return 0;
            }
            memcpy(dst_pt, src_pt, PAGE_SIZE);
            directory[i] = ((uint32_t)dst_pt) | (pde & 0xFFF);
        }
    }

    for (uint32_t i = 4; i < 1024; i++) {
        // Never share the user image region (0x08000000..0x08800000 = pgdir
        // indices 32..34, see USER_BASE_ADDR/USER_STACK_ADDR in elf.c): with
        // the identity map extended past 128MB the kernel now has real page
        // tables there, and copying them aliases user vaddrs onto the
        // kernel's physical-memory identity map — user segments never get
        // mapped and the first jump to text faults (EIP=CR2=0x08040000).
        if (i >= 32 && i <= 34) { directory[i] = 0; continue; }
        directory[i] = kernel_page_directory[i];
    }
    return directory;
}

void paging_load_directory(uint32_t* directory) {
    if (!directory) {
        return;
    }

    page_directory = directory;
    __asm__ volatile("mov %0, %%cr3" : : "r"(page_directory));
}

void paging_destroy_address_space(uint32_t* directory) {
    if (!directory || directory == kernel_page_directory) {
        return;
    }


    // Free the cloned kernel-space page tables (indices 0-3).
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t pde = directory[i];
        if (pde & PAGE_PRESENT) {
            pmm_free_page((void*)(pde & 0xFFFFF000));
        }
    }

    // Free user-space page tables (indices 4+) together with every page they
    // map. Entries identical to the kernel directory's are SHARED page tables
    // (e.g. the framebuffer mapping) — freeing them would return live kernel
    // pages and the kernel's own PT pages to the PMM.
    for (uint32_t i = 4; i < 1024; i++) {
        uint32_t pde = directory[i];
        if (!(pde & PAGE_PRESENT)) {
            continue;
        }
        // Shared kernel mapping check must compare the PT PHYSICAL address,
        // not the full PDE value — the CPU sets the accessed bit (0x20) on
        // the kernel's copy after a process clones it, so a value compare
        // drifts apart and we'd walk the kernel's own page table, freeing
        // every page it maps.
        if (kernel_page_directory &&
            (directory[i] & 0xFFFFF000) == (kernel_page_directory[i] & 0xFFFFF000)) {
            continue; // shared kernel mapping — owned by the kernel directory
        }
        uint32_t* pt = (uint32_t*)(pde & 0xFFFFF000);
        for (uint32_t j = 0; j < 1024; j++) {
            if (pt[j] & PAGE_PRESENT) {
                pmm_free_page((void*)(pt[j] & 0xFFFFF000));
            }
        }
        pmm_free_page(pt);
    }

    pmm_free_page(directory);
}
