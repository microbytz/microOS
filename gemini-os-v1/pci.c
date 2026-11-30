#include "pci.h"
#include "util.h"

static uint32_t pci_config_address(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    return (uint32_t)(0x80000000u |
                      ((uint32_t)bus << 16) |
                      ((uint32_t)slot << 11) |
                      ((uint32_t)func << 8) |
                      (offset & 0xFCu));
}

uint32_t pci_read_config32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    outl(PCI_CONFIG_ADDRESS, pci_config_address(bus, slot, func, offset));
    return inl(PCI_CONFIG_DATA);
}

uint16_t pci_read_config16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t value = pci_read_config32(bus, slot, func, offset);
    return (uint16_t)((value >> ((offset & 2) * 8)) & 0xFFFF);
}

uint8_t pci_read_config8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t value = pci_read_config32(bus, slot, func, offset);
    return (uint8_t)((value >> ((offset & 3) * 8)) & 0xFF);
}

void pci_write_config16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t value) {
    uint32_t addr = pci_config_address(bus, slot, func, offset);
  outl(PCI_CONFIG_ADDRESS, addr);
    uint32_t current = inl(PCI_CONFIG_DATA);
    int shift = (offset & 2) * 8;
    current &= ~(0xFFFFu << shift);
    current |= ((uint32_t)value << shift);
    outl(PCI_CONFIG_DATA, current);
}

int pci_find_device(uint16_t vendor, uint16_t device, uint8_t* bus, uint8_t* slot, uint8_t* func) {
    for (uint8_t b = 0; b < 1; b++) {
        for (uint8_t s = 0; s < 32; s++) {
            uint16_t header = pci_read_config16(b, s, 0, 0x00);
            if (header == 0xFFFF) continue;

            uint8_t max_func = 1;
            if ((header >> 8) & 0x80) max_func = 8;

            for (uint8_t f = 0; f < max_func; f++) {
                uint16_t vid = pci_read_config16(b, s, f, 0x00);
                uint16_t did = pci_read_config16(b, s, f, 0x02);
                if (vid == vendor && did == device) {
                    if (bus) *bus = b;
                    if (slot) *slot = s;
                    if (func) *func = f;
                    return 0;
                }
            }
        }
    }
    return -1;
}
