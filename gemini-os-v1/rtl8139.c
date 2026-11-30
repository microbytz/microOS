#include "rtl8139.h"
#include "pci.h"
#include "pmm.h"
#include "util.h"
#include "idt.h"
#include "pic.h"
#include "isr.h"
#include "ethernet.h"

static rtl8139_device_t rtl8139_dev;
static uint8_t rtl8139_tx_index;

#define RTL8139_RX_RING 65536
/* QEMU's RxBufferSize is exactly the ring size — 65536 with RBLEN64K,
   which makes MOD2() a clean 16-bit mask and gives ~44 full-packet burst
   headroom. CAPR/CBR/cur_rx are ring offsets mod RxBufferSize; CAPR
   carries the hardware quirk of read-pos minus 16. */
#define RTL8139_RX_TOTAL RTL8139_RX_RING
#define RTL8139_TSD_OWN 0x00002000u  // bit 13: 1 = descriptor idle
#define RTL8139_TSD_TOK 0x00008000u  // bit 15: transmit OK

static inline uint16_t rtl8139_port(uint32_t reg) {
    return (uint16_t)(rtl8139_dev.io_base + reg);
}

static inline uint8_t rtl8139_read8(uint32_t reg) {
    return inb(rtl8139_port(reg));
}

static inline uint16_t rtl8139_read16(uint32_t reg) {
    return inw(rtl8139_port(reg));
}

static inline uint32_t rtl8139_read32(uint32_t reg) {
    return inl(rtl8139_port(reg));
}

static inline void rtl8139_write8(uint32_t reg, uint8_t value) {
    outb(rtl8139_port(reg), value);
}

static inline void rtl8139_write16(uint32_t reg, uint16_t value) {
    outw(rtl8139_port(reg), value);
}

static inline void rtl8139_write32(uint32_t reg, uint32_t value) {
    outl(rtl8139_port(reg), value);
}

static void rtl8139_ring_read(uint32_t offset, uint8_t* dst, uint16_t len) {
    if (!dst || len == 0) return;
    /* In the 64K config QEMU wraps packets mid-buffer at RxBufferSize —
       read across the boundary in two pieces. */
    offset %= RTL8139_RX_TOTAL;
    if (offset + len <= RTL8139_RX_TOTAL) {
        memcpy(dst, rtl8139_dev.rx_buffer + offset, len);
        return;
    }
    uint16_t first = (uint16_t)(RTL8139_RX_TOTAL - offset);
    memcpy(dst, rtl8139_dev.rx_buffer + offset, first);
    memcpy(dst + first, rtl8139_dev.rx_buffer, len - first);
}

static void rtl8139_advance_rx(uint16_t packet_length) {
    /* CAPR/cur_rx are ring offsets mod RxBufferSize (ring + 16 pad). */
    rtl8139_dev.cur_rx = (rtl8139_dev.cur_rx + packet_length + 4u + 3u) & ~3u;
    rtl8139_dev.cur_rx %= RTL8139_RX_TOTAL;
    rtl8139_write16(RTL8139_CAPR, (uint16_t)(rtl8139_dev.cur_rx + RTL8139_RX_TOTAL - 16u) % RTL8139_RX_TOTAL);
}

void rtl8139_poll(void) {
    uint16_t status = rtl8139_read16(RTL8139_ISR);
    if (status) {
        rtl8139_write16(RTL8139_ISR, status);
    }
}

void rtl8139_handler(registers_t* regs) {
    (void)regs;
    uint16_t status = rtl8139_read16(RTL8139_ISR);
    rtl8139_write16(RTL8139_ISR, status);
}

int rtl8139_init() {
    serial_write_string("RTL8139: Initializing...\r\n");

    util_memset(&rtl8139_dev, 0, sizeof(rtl8139_device_t));

    uint8_t bus = 0, slot = 0, func = 0;
    if (pci_find_device(PCI_VENDOR_REALTEK, PCI_DEVICE_RTL8139, &bus, &slot, &func) != 0) {
        serial_write_string("RTL8139: PCI device not found\r\n");
        return -1;
    }

    uint16_t cmd = pci_read_config16(bus, slot, func, 0x04);
    pci_write_config16(bus, slot, func, 0x04, (uint16_t)(cmd | 0x0005));

    uint32_t bar0 = pci_read_config32(bus, slot, func, 0x10);
    if (bar0 & 1) {
        rtl8139_dev.io_base = bar0 & 0xFFFFFFFC;
    } else {
        serial_write_string("RTL8139: Expected I/O BAR\r\n");
        return -1;
    }

    rtl8139_dev.irq = pci_read_config8(bus, slot, func, 0x3C);
    if (rtl8139_dev.irq == 0 || rtl8139_dev.irq == 0xFF) {
        rtl8139_dev.irq = 11;
    }

    serial_write_string("RTL8139: PCI I/O base at ");
    serial_write_hex(rtl8139_dev.io_base);
    serial_write_string("\r\n");

    rtl8139_write8(RTL8139_CONFIG1, 0x00);
    for (volatile int d = 0; d < 20000; d++) { }

    rtl8139_write8(RTL8139_CR, RTL8139_CR_RST);

    int timeout = 100000;
    while ((rtl8139_read8(RTL8139_CR) & RTL8139_CR_RST) && timeout > 0) {
        timeout--;
    }

    if (timeout == 0) {
        serial_write_string("RTL8139: Reset timeout\r\n");
        return -1;
    }

    serial_write_string("RTL8139: Reset complete\r\n");

    rtl8139_dev.rx_buffer = (uint8_t*)pmm_alloc_low_pages(17);
    if (!rtl8139_dev.rx_buffer) {
        rtl8139_dev.rx_buffer = (uint8_t*)pmm_alloc_pages(17);
    }
    if (!rtl8139_dev.rx_buffer) {
        serial_write_string("RTL8139: Failed to allocate RX buffer\r\n");
        return -1;
    }

    util_memset(rtl8139_dev.rx_buffer, 0, 17 * PAGE_SIZE);
    rtl8139_dev.rx_buffer_size = RTL8139_RX_BUF_SIZE;
    rtl8139_dev.cur_rx = 0;

    serial_write_string("RTL8139: RX buffer at ");
    serial_write_hex((uint32_t)rtl8139_dev.rx_buffer);
    serial_write_string("\r\n");

    for (int i = 0; i < RTL8139_NUM_TX_DESC; i++) {
        rtl8139_dev.tx_buffers[i] = (uint8_t*)pmm_alloc_low_page();
        if (!rtl8139_dev.tx_buffers[i]) {
            rtl8139_dev.tx_buffers[i] = (uint8_t*)pmm_alloc_page();
        }
        if (!rtl8139_dev.tx_buffers[i]) {
            serial_write_string("RTL8139: Failed to allocate TX buffer\r\n");
            return -1;
        }
        util_memset(rtl8139_dev.tx_buffers[i], 0, 4096);
    }

    rtl8139_write32(RTL8139_RBSTART, (uint32_t)rtl8139_dev.rx_buffer);
    rtl8139_dev.cur_rx = 0;
    rtl8139_write16(RTL8139_CAPR, 0xFFF0);
    rtl8139_write16(RTL8139_CBR, 0);
    rtl8139_write32(RTL8139_RCR,
        RTL8139_RCR_AAP | RTL8139_RCR_AB | RTL8139_RCR_APM | RTL8139_RCR_WRAP |
        RTL8139_RCR_RXFTH | RTL8139_RCR_RBLEN64K);

    for (int i = 0; i < RTL8139_NUM_TX_DESC; i++) {
        rtl8139_write32(RTL8139_TSAD0 + i * 4, (uint32_t)rtl8139_dev.tx_buffers[i]);
    }

    for (int i = 0; i < 6; i++) {
        rtl8139_dev.mac[i] = rtl8139_read8(RTL8139_IDR0 + i);
    }

    serial_write_string("RTL8139: MAC address: ");
    for (int i = 0; i < 6; i++) {
        serial_write_hex(rtl8139_dev.mac[i]);
        if (i < 5) serial_write_string(":");
    }
    serial_write_string("\r\n");

    rtl8139_write32(RTL8139_TCR, 0x03000700u);
    rtl8139_write16(RTL8139_ISR, 0xFFFF);
    // All RX/TX is polled — keep IMR at 0 and leave the IRQ masked.
    // An unmasked rtl8139 line can flood the CPU with spurious
    // interrupts and stall the whole main loop under QEMU.
    rtl8139_write16(RTL8139_IMR, 0x0000);
    rtl8139_write8(RTL8139_CR, RTL8139_CR_RE | RTL8139_CR_TE);

    rtl8139_dev.initialized = 1;
    serial_write_string("RTL8139: Initialization complete\r\n");
    return 0;
}

void rtl8139_send_packet(const uint8_t* data, uint16_t length) {
    if (!rtl8139_dev.initialized || !data || length == 0) {
        return;
    }

    int tx_desc = rtl8139_tx_index;
    uint32_t tsd_reg = RTL8139_TSD0 + (uint32_t)tx_desc * 4;
    uint32_t tsad_reg = RTL8139_TSAD0 + (uint32_t)tx_desc * 4;

    // If the descriptor never goes idle the NIC may still be transmitting it —
    // clobbering its buffer would corrupt the in-flight frame. Drop instead.
    int desc_free = 0;
    for (volatile int i = 0; i < 100000; i++) {
        if (rtl8139_read32(tsd_reg) & RTL8139_TSD_OWN) {
            desc_free = 1;
            break;
        }
    }
    if (!desc_free) {
        serial_write_string("RTL8139: TX desc busy, frame dropped\r\n");
        return;
    }

    if (length > 1792) length = 1792;

    memcpy(rtl8139_dev.tx_buffers[tx_desc], data, length);
    util_dma_flush(rtl8139_dev.tx_buffers[tx_desc], length);
    rtl8139_write32(tsad_reg, (uint32_t)rtl8139_dev.tx_buffers[tx_desc]);
    rtl8139_write32(tsd_reg, (uint32_t)(length & 0x1FFF));

    for (volatile int i = 0; i < 100000; i++) {
        if (rtl8139_read32(tsd_reg) & RTL8139_TSD_TOK) {
            break;
        }
    }

    rtl8139_tx_index = (rtl8139_tx_index + 1) % RTL8139_NUM_TX_DESC;
}

int rtl8139_receive_packet(uint8_t* buffer, uint16_t max_length) {
    if (!rtl8139_dev.initialized || !buffer) {
        return -1;
    }

    uint32_t offset = rtl8139_dev.cur_rx % RTL8139_RX_TOTAL;

    uint8_t header[4];
    util_dma_invalidate(rtl8139_dev.rx_buffer + offset, 8);
    rtl8139_ring_read(offset, header, 4);

    uint16_t status = (uint16_t)header[0] | ((uint16_t)header[1] << 8);
    uint16_t packet_length = (uint16_t)header[2] | ((uint16_t)header[3] << 8);

    /* QEMU always writes the header's length field as (packet+4) — never
       zero — so an all-zero header means nothing has been written at this
       offset yet. This is a reliable emptiness test; the BUFE bit and CBR
       arithmetic both read unreliably under QEMU (CBR can transiently
       exceed the ring size between packet writes). */
    if (header[0] == 0 && header[1] == 0 && header[2] == 0 && header[3] == 0) {
        return 0;
    }

    if (packet_length < 4 || packet_length > 1600) {
        /* The read pointer is desynced (e.g. after an RX overrun clobbered
           a header). Crawling forward is a live-lock: every new packet gets
           consumed 4 bytes at a time before its header can be recognized.
           Jump straight to the NIC's write pointer — everything skipped is
           unrecoverable anyway, and TCP retransmission covers the gap.
           No serial print here: under load this path fires per-packet and
           the print cost itself stalls the entire OS. */
        uint16_t cbr = rtl8139_read16(RTL8139_CBR);
        cbr %= RTL8139_RX_TOTAL;
        if (cbr != (uint16_t)rtl8139_dev.cur_rx) {
            rtl8139_dev.cur_rx = cbr;
            rtl8139_write16(RTL8139_CAPR,
                            (uint16_t)((cbr + RTL8139_RX_TOTAL - 16u) % RTL8139_RX_TOTAL));
            return -1;
        }
        return 0;
    }

    if (!(status & 0x0001)) {
        rtl8139_advance_rx(packet_length);
        return -1;
    }

    uint16_t pkt_len = (uint16_t)(packet_length - 4);
    if (pkt_len > max_length) pkt_len = max_length;

    util_dma_invalidate(rtl8139_dev.rx_buffer + offset, packet_length);
    rtl8139_ring_read(offset + 4, buffer, pkt_len);
    rtl8139_advance_rx(packet_length);

    return (int)pkt_len;
}

uint8_t* rtl8139_get_mac_address() {
    return rtl8139_dev.mac;
}
