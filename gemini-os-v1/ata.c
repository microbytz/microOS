#include "ata.h"
#include "util.h"
#include "storage_pci.h"

// Primary-channel ATA PIO. All waits are bounded.
#define ATA_STATUS 0x1F7
#define ATA_ALT_STATUS 0x3F6
#define ATA_BSY 0x80
#define ATA_DRDY 0x40
#define ATA_DF 0x20
#define ATA_DRQ 0x08
#define ATA_ERR 0x01
#define ATA_WAIT_LIMIT 1000000u

static void ata_settle(void) {
    for (int i = 0; i < 4; ++i) (void)inb(ATA_ALT_STATUS);
}
static int ata_wait(int mode) {
    for (uint32_t i = 0; i < ATA_WAIT_LIMIT; ++i) {
        uint8_t status = inb(ATA_STATUS);
        if (status == 0 || status == 0xff) return -1;
        if (status & ATA_BSY) continue;
        // Ignore stale error bits while selecting a drive.
        if (mode && (status & (ATA_ERR | ATA_DF))) return -1;
        if ((mode == 0 && (status & ATA_DRDY)) ||
            (mode == 1 && (status & ATA_DRQ)) ||
            (mode == 2 && !(status & ATA_DRQ))) return 0;
    }
    return -1;
}
static int ata_select(uint8_t drive, uint32_t lba) {
    if (drive > 1) return -1;
    outb(0x1F6, (uint8_t)(0xE0 | (drive << 4) | ((lba >> 24) & 15)));
    ata_settle();
    return ata_wait(0);
}
// Select once during filesystem initialization, before user address spaces exist.
static int storage_backend;
static int storage_select(void) {
    if (storage_backend) return storage_backend;
#ifndef STORAGE_TEST_NVME
    if (ata_select(0, 0) == 0) { storage_backend = 1; return 1; }
    if (ahci_init() == 0) { storage_backend = 2; return 2; }
#endif
    if (nvme_init() == 0) { storage_backend = 3; return 3; }
    storage_backend = 4;
    return 4;
}
static int ata_lba48_supported(uint8_t drive, uint32_t lba) {
    static int known[2], supported[2];
    static uint32_t sectors_low[2];
    static uint16_t sectors_high[2];
    if (drive > 1) return 0;
    if (!known[drive]) {
        known[drive] = 1;
        if (ata_select(drive, 0) != 0) return 0;
        outb(0x1F2, 0); outb(0x1F3, 0); outb(0x1F4, 0); outb(0x1F5, 0);
        outb(ATA_STATUS, 0xEC);
        ata_settle();
        if (ata_wait(1) != 0) return 0;
        uint16_t id[256];
        for (unsigned i = 0; i < 256; ++i) id[i] = inw(0x1F0);
        ata_settle();
        if (ata_wait(2) != 0) return 0;
        // Word 83 must be valid and advertise 48-bit addressing.
        if ((id[83] & 0xC400u) != 0x4400u) return 0;
        sectors_low[drive] = (uint32_t)id[100] | ((uint32_t)id[101] << 16);
        sectors_high[drive] = id[102] | id[103];
        supported[drive] = 1;
    }
    return supported[drive] && (sectors_high[drive] || lba < sectors_low[drive]);
}
static int ata_command(uint8_t drive, uint32_t lba, uint8_t command) {
    if (lba > 0x0fffffffu) {
        if (!ata_lba48_supported(drive, lba) || ata_select(drive, 0) != 0) return -1;
        // The high register bytes must be written before the low bytes.
        outb(0x1F2, 0); outb(0x1F3, (uint8_t)(lba >> 24));
        outb(0x1F4, 0); outb(0x1F5, 0);
        outb(0x1F2, 1); outb(0x1F3, (uint8_t)lba);
        outb(0x1F4, (uint8_t)(lba >> 8)); outb(0x1F5, (uint8_t)(lba >> 16));
        outb(ATA_STATUS, command == 0x30 ? 0x34 : 0x24);
        ata_settle();
        return ata_wait(1);
    }
    if (ata_select(drive, lba) != 0) return -1;
    outb(0x1F2, 1);
    outb(0x1F3, (uint8_t)lba);
    outb(0x1F4, (uint8_t)(lba >> 8));
    outb(0x1F5, (uint8_t)(lba >> 16));
    outb(ATA_STATUS, command);
    ata_settle();
    return ata_wait(1);
}
int ata_write_sector_drive(uint8_t drive, uint32_t lba, const void* buf) {
    if (!drive) {
        int backend = storage_select();
        if (backend == 2) return buf ? ahci_command(0x35, lba, (void *)buf, 1) : -1;
        if (backend == 3) return buf ? nvme_command(1, lba, (void *)buf, 1) : -1;
        if (backend == 4) return -1;
    }
    if (!buf || ata_command(drive, lba, 0x30) != 0) return -1;
    const uint16_t* words = (const uint16_t*)buf;
    for (int i = 0; i < 256; ++i) outw(0x1F0, words[i]);
    ata_settle();
    return ata_wait(2);
}
int ata_read_sector_drive(uint8_t drive, uint32_t lba, void* buf) {
    if (!drive) {
        int backend = storage_select();
        if (backend == 2) return buf ? ahci_command(0x25, lba, buf, 0) : -1;
        if (backend == 3) return buf ? nvme_command(2, lba, buf, 0) : -1;
        if (backend == 4) return -1;
    }
    if (!buf || ata_command(drive, lba, 0x20) != 0) return -1;
    uint16_t* words = (uint16_t*)buf;
    for (int i = 0; i < 256; ++i) words[i] = inw(0x1F0);
    ata_settle();
    return ata_wait(2);
}
int ata_flush_drive(uint8_t drive) {
    if (!drive) {
        int backend = storage_select();
        if (backend == 2) return ahci_command(0xea, 0, 0, 0);
        if (backend == 3) return nvme_command(0, 0, 0, 0);
        if (backend == 4) return -1;
    }
    if (ata_select(drive, 0) != 0) return -1;
    outb(ATA_STATUS, 0xE7);
    ata_settle();
    return ata_wait(2);
}
int ata_write_sector(uint32_t lba, const void* buf) {
    return ata_write_sector_drive(0, lba, buf);
}
int ata_read_sector(uint32_t lba, void* buf) {
    return ata_read_sector_drive(0, lba, buf);
}
