#ifndef RTL8139_H
#define RTL8139_H

#include <stdint.h>

// RTL8139 register offsets
#define RTL8139_IDR0         0x00    // MAC address byte 0
#define RTL8139_IDR1         0x01    // MAC address byte 1
#define RTL8139_IDR2         0x02    // MAC address byte 2
#define RTL8139_IDR3         0x03    // MAC address byte 3
#define RTL8139_IDR4         0x04    // MAC address byte 4
#define RTL8139_IDR5         0x05    // MAC address byte 5
#define RTL8139_MAR0         0x08    // Multicast mask
#define RTL8139_TSD0         0x10    // Transmit status descriptor 0
#define RTL8139_TSAD0        0x20    // Transmit start address descriptor 0
#define RTL8139_RBSTART      0x30    // Receive buffer start
#define RTL8139_RBLEN        0x34    // Receive buffer length
#define RTL8139_CR           0x37    // Command register
#define RTL8139_CAPR         0x38    // Current address of packet read
#define RTL8139_CBR          0x3A    // Current buffer address
#define RTL8139_IMR          0x3C    // Interrupt mask
#define RTL8139_ISR          0x3E    // Interrupt status
#define RTL8139_TCR          0x40    // Transmit configuration
#define RTL8139_RCR          0x44    // Receive configuration
#define RTL8139_CFG9346      0x50    // 93C46 configuration
#define RTL8139_CONFIG0      0x51    // Configuration register 0
#define RTL8139_CONFIG1      0x52    // Configuration register 1
#define RTL8139_CONFIG4      0x54    // Configuration register 4
#define RTL8139_MII_BMCR     0x52    // MII Basic Mode Control
#define RTL8139_MII_BMSR     0x54    // MII Basic Mode Status
#define RTL8139_PHYSTATUS    0x58    // PHY status

// Command register bits
#define RTL8139_CR_RST       0x10    // Reset
#define RTL8139_CR_RE        0x08    // Receiver Enable
#define RTL8139_CR_TE        0x04    // Transmitter Enable
#define RTL8139_CR_BUFE      0x01    // Buffer Empty

// Interrupt bits
#define RTL8139_ISR_TOK      0x04    // Transmit OK
#define RTL8139_ISR_ROK      0x01    // Receive OK
#define RTL8139_ISR_RER      0x02    // Receive Error
#define RTL8139_ISR_TER      0x08    // Transmit Error
#define RTL8139_ISR_RXOVW    0x10    // Receive Buffer Overflow

// Receive configuration bits
#define RTL8139_RCR_AAP      0x0001  // Accept All Packets
#define RTL8139_RCR_APM      0x0002  // Accept Physical Match
#define RTL8139_RCR_AM       0x0004  // Accept Multicast
#define RTL8139_RCR_AB       0x0008  // Accept Broadcast
#define RTL8139_RCR_WRAP     0x0080  // Wrap buffer
#define RTL8139_RCR_RXFTH    0x0E00  // RX FIFO Threshold
#define RTL8139_RCR_RBLEN32K 0x1000  // RX buffer length = 32K+16 (bits 11-12)
#define RTL8139_RCR_RBLEN64K 0x1800  // RX buffer length = 64K+16 (bits 11-12)
#define RTL8139_RCR_MXDMA    0x7000  // Max DMA Burst

// Transmit configuration bits
#define RTL8139_TCR_IFG      0x03000000  // Interframe Gap
#define RTL8139_TCR_MXDMA    0x00700000  // Max DMA Burst

// Buffer sizes
#define RTL8139_RX_BUF_SIZE  65552   // 64KB receive buffer (+16 pad)
#define RTL8139_TX_BUF_SIZE  1536    // 1536 byte transmit buffer
#define RTL8139_NUM_TX_DESC  4       // Number of transmit descriptors

// RTL8139 device structure
typedef struct {
    uint32_t io_base;           // I/O base address
    uint32_t irq;               // IRQ line
    uint8_t mac[6];            // MAC address
    uint8_t* rx_buffer;         // Receive buffer (physical address)
    uint8_t* tx_buffers[RTL8139_NUM_TX_DESC]; // Transmit buffers
    uint32_t rx_buffer_size;    // Receive buffer size
    uint32_t cur_rx;            // Current receive position
    int initialized;            // Initialization flag
} rtl8139_device_t;

// Function prototypes
int rtl8139_init(void);
void rtl8139_send_packet(const uint8_t* data, uint16_t length);
int rtl8139_receive_packet(uint8_t* buffer, uint16_t max_length);
void rtl8139_poll(void);
uint8_t* rtl8139_get_mac_address(void);

#endif // RTL8139_H
