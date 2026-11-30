#ifndef ICMP_H
#define ICMP_H

#include <stdint.h>

// ICMP types
#define ICMP_TYPE_ECHO_REQUEST  8
#define ICMP_TYPE_ECHO_REPLY    0

// ICMP header (8 bytes)
typedef struct {
    uint8_t  type;        // Message type
    uint8_t  code;        // Message code
    uint16_t checksum;    // Checksum
    uint16_t identifier; // Identifier (for echo requests)
    uint16_t sequence;    // Sequence number
} __attribute__((packed)) icmp_header_t;

// ICMP Echo Request/Reply payload
typedef struct {
    icmp_header_t header;
    uint8_t data[64]; // Optional data payload
} __attribute__((packed)) icmp_echo_packet_t;

// Function prototypes
void icmp_init(void);
void icmp_send_echo_request(uint32_t dest_ip, uint16_t identifier, uint16_t sequence);
void icmp_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip);

#endif // ICMP_H
