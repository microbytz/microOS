#ifndef IP_H
#define IP_H

#include <stdint.h>

// IP version
#define IP_VERSION_4 4

// IP header length (in 32-bit words)
#define IP_HEADER_LENGTH 5

// IP protocol numbers
#define IP_PROTO_ICMP  1
#define IP_PROTO_TCP   6
#define IP_PROTO_UDP   17

// IP header (20 bytes minimum)
typedef struct {
    uint8_t  version_ihl;     // Version (4 bits) + IHL (4 bits)
    uint8_t  tos;            // Type of Service
    uint16_t total_length;   // Total length (including header)
    uint16_t identification; // Identification
    uint16_t flags_fragment; // Flags (3 bits) + Fragment offset (13 bits)
    uint8_t  ttl;            // Time to Live
    uint8_t  protocol;       // Protocol (ICMP, TCP, UDP, etc.)
    uint16_t header_checksum;// Header checksum
    uint32_t source_ip;      // Source IP address
    uint32_t dest_ip;        // Destination IP address
} __attribute__((packed)) ip_header_t;

// IP pseudo-header for checksum calculation
typedef struct {
    uint32_t source_ip;
    uint32_t dest_ip;
    uint8_t  zero;
    uint8_t  protocol;
    uint16_t tcpudp_length;
} __attribute__((packed)) ip_pseudo_header_t;

// Function prototypes
void ip_init(void);
void ip_set_address(uint32_t ip);
uint32_t ip_get_address(void);
void ip_set_netmask(uint32_t netmask);
void ip_poll(void);
int ip_send_packet(uint32_t dest_ip, uint8_t protocol, const uint8_t* data, uint16_t length);
void ip_receive_packet(const uint8_t* data, uint16_t length);

// Protocol handler function type
typedef void (*ip_protocol_handler)(const uint8_t* data, uint16_t length, uint32_t source_ip);

void ip_register_handler(uint8_t protocol, ip_protocol_handler handler);

// Checksum calculation
uint16_t ip_checksum(const uint16_t* data, uint16_t length);

#endif // IP_H
