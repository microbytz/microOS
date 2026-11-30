#ifndef UDP_H
#define UDP_H

#include <stdint.h>

// UDP header (8 bytes)
typedef struct {
    uint16_t src_port;  // Source port
    uint16_t dst_port;  // Destination port
    uint16_t length;    // Length (including header)
    uint16_t checksum;  // Checksum (optional for IPv4)
} __attribute__((packed)) udp_header_t;

// UDP socket/port handler function type
typedef void (*udp_handler_t)(const uint8_t* data, uint16_t length, uint32_t source_ip, uint16_t source_port, uint16_t dest_port);

// Function prototypes
void udp_init(void);
int udp_send_packet(uint32_t dest_ip, uint16_t dest_port, uint16_t src_port, const uint8_t* data, uint16_t length);
void udp_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip);
void udp_register_handler(uint16_t port, udp_handler_t handler);

#endif // UDP_H
