#ifndef ATA_H
#define ATA_H

#include <stdint.h>

// Flush the selected drive write cache. Returns 0 on success.
int ata_flush_drive(uint8_t drive);

// Write a single 512-byte sector (LBA28).
// Returns 0 on success, -1 on failure.
int ata_write_sector(uint32_t lba, const void* buf);

// Write a single 512-byte sector to a selected drive (0=master, 1=slave).
int ata_write_sector_drive(uint8_t drive, uint32_t lba, const void* buf);

// Read a single 512-byte sector (LBA28).
// Returns 0 on success, -1 on failure.
int ata_read_sector(uint32_t lba, void* buf);

// Read a single 512-byte sector from a selected drive (0=master, 1=slave).
int ata_read_sector_drive(uint8_t drive, uint32_t lba, void* buf);

#endif
