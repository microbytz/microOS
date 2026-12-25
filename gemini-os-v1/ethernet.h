#ifndef ETHERNET_H
#define ETHERNET_H

#include <stdint.h>

// Ethernet frame header (14 bytes)
#define ETHERNET_HEADER_SIZE 14
#define ETHERNET_MTU 1500  // Maximum Transmission Unit
#define ETHERNET_MAX_FRAME (ETHERNET_HEADER_SIZE + ETHERNET_MTU)

// Ethernet MAC address (6 bytes)
typedef struct {
    uint8_t bytes[6];
} __attribute__((packed)) mac_addr_t;

// Ethernet frame header
typedef struct {
    mac_addr_t dst_mac;
    mac_addr_t src_mac;
    uint16_t ethertype;
} __attribute__((packed)) ethernet_header_t;

// EtherType values
#define ETHERTYPE_IPV4 0x0800
#define ETHERTYPE_ARP  0x0806
#define ETHERTYPE_IPV6 0x86DD

// Broadcast MAC address
#define MAC_BROADCAST {{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}}

// Function prototypes
void ethernet_init(void);
int ethernet_send_frame(const mac_addr_t* dst, uint16_t ethertype, const uint8_t* data, uint16_t length);
void ethernet_receive_frame(const uint8_t* frame, uint16_t length);
void ethernet_set_mac(const mac_addr_t* mac);
const mac_addr_t* ethernet_get_mac(void);
int ethernet_compare_mac(const mac_addr_t* a, const mac_addr_t* b);
void ethernet_copy_mac(mac_addr_t* dst, const mac_addr_t* src);

// Protocol handler function type
typedef void (*ethernet_protocol_handler)(const uint8_t* data, uint16_t length);

void ethernet_register_handler(uint16_t ethertype, ethernet_protocol_handler handler);

void ethernet_get_counters(uint32_t* rf, uint32_t* tf, uint32_t* rb, uint32_t* tb);

#endif // ETHERNET_H
