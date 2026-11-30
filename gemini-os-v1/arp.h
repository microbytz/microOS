#ifndef ARP_H
#define ARP_H

#include <stdint.h>
#include "ethernet.h"

// ARP hardware types
#define ARP_HTYPE_ETHERNET 0x0001

// ARP protocol types
#define ARP_PTYPE_IPV4 0x0800

// ARP operation codes
#define ARP_OP_REQUEST  1
#define ARP_OP_REPLY    2

// ARP packet (28 bytes)
typedef struct {
    uint16_t htype;      // Hardware type
    uint16_t ptype;      // Protocol type
    uint8_t  hlen;       // Hardware address length
    uint8_t  plen;       // Protocol address length
    uint16_t operation;  // Operation (request/reply)
    mac_addr_t sender_mac;
    uint32_t sender_ip;
    mac_addr_t target_mac;
    uint32_t target_ip;
} __attribute__((packed)) arp_packet_t;

// ARP cache entry
#define ARP_CACHE_SIZE 32
// Entries expire so a changed MAC gets re-resolved instead of blackholing
// traffic to the old one forever (timer_ticks units; ~minutes).
#define ARP_ENTRY_TTL_TICKS 18000u
typedef struct {
    uint32_t ip;
    mac_addr_t mac;
    uint8_t valid;
    uint32_t last_seen;   // timer_ticks when this entry was last refreshed
} arp_cache_entry_t;

// Function prototypes
void arp_init(void);
void arp_request(uint32_t target_ip);
void arp_reply(uint32_t target_ip, const mac_addr_t* target_mac);
void arp_receive_packet(const uint8_t* data, uint16_t length);
const mac_addr_t* arp_lookup(uint32_t ip);
void arp_set_ip(uint32_t ip);

#endif // ARP_H
