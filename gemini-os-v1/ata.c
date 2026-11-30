#include "ata.h"
#include "util.h"

// Basic ATA PIO (LBA28) single-sector read/write implementation.
// This is a minimal, blocking implementation suitable for a simple OS and QEMU.

static int ata_wait_ready(void) {
    for (uint32_t i = 0; i < 1000000; i++) {
        uint8_t status = inb(0x1F7);
        // Not busy and DRDY set
        if (!(status & 0x80) && (status & 0x40)) return 0;
    }
    return -1;
}

static int ata_wait_drq(void) {
    for (uint32_t i = 0; i < 1000000; i++) {
        uint8_t status = inb(0x1F7);
        if (status & 0x08) return 0; // DRQ
        if (status & 0x01) return -1; // ERR
    }
    return -1;
}

/* Use global inw/outw implementations from util.h/util.c */

static int ata_write_sector_impl(uint8_t drive, uint32_t lba, const void* buf) {
    if (ata_wait_ready() != 0) return -1;

    outb(0x1F2, 1); // sector count
    outb(0x1F3, (uint8_t)(lba & 0xFF));
    outb(0x1F4, (uint8_t)((lba >> 8) & 0xFF));
    outb(0x1F5, (uint8_t)((lba >> 16) & 0xFF));
    outb(0x1F6, (uint8_t)(0xE0 | ((drive & 1) << 4) | ((lba >> 24) & 0x0F)));
    outb(0x1F7, 0x30); // Write Sectors (PIO)

    if (ata_wait_drq() != 0) return -1;

    const uint16_t* words = (const uint16_t*)buf;
    for (int i = 0; i < 256; i++) outw(0x1F0, words[i]);

    // Wait for completion
    for (uint32_t i = 0; i < 1000000; i++) {
        uint8_t status = inb(0x1F7);
        if (!(status & 0x80)) {
            if (status & 0x01) return -1; // error
            return 0;
        }
    }
    return -1;
}

static int ata_read_sector_impl(uint8_t drive, uint32_t lba, void* buf) {
    if (ata_wait_ready() != 0) return -1;

    outb(0x1F2, 1);
    outb(0x1F3, (uint8_t)(lba & 0xFF));
    outb(0x1F4, (uint8_t)((lba >> 8) & 0xFF));
    outb(0x1F5, (uint8_t)((lba >> 16) & 0xFF));
    outb(0x1F6, (uint8_t)(0xE0 | ((drive & 1) << 4) | ((lba >> 24) & 0x0F)));
    outb(0x1F7, 0x20); // Read Sectors (PIO)

    if (ata_wait_drq() != 0) return -1;

    uint16_t* words = (uint16_t*)buf;
    for (int i = 0; i < 256; i++) words[i] = inw(0x1F0);

    return 0;
}

int ata_write_sector_drive(uint8_t drive, uint32_t lba, const void* buf) {
    return ata_write_sector_impl(drive, lba, buf);
}

int ata_read_sector_drive(uint8_t drive, uint32_t lba, void* buf) {
    return ata_read_sector_impl(drive, lba, buf);
}

int ata_write_sector(uint32_t lba, const void* buf) {
    return ata_write_sector_impl(0, lba, buf);
}

int ata_read_sector(uint32_t lba, void* buf) {
    return ata_read_sector_impl(0, lba, buf);
}
