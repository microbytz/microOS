#ifndef DNS_H
#define DNS_H

#include <stdint.h>

// DNS header (12 bytes)
typedef struct {
    uint16_t id;          // Query ID
    uint16_t flags;       // Flags (QR, Opcode, AA, TC, RD, RA, Z, RCODE)
    uint16_t qdcount;     // Question count
    uint16_t ancount;     // Answer count
    uint16_t nscount;     // Authority count
    uint16_t arcount;     // Additional count
} __attribute__((packed)) dns_header_t;

// DNS query types
#define DNS_TYPE_A 1       // IPv4 address

// DNS query classes
#define DNS_CLASS_IN 1     // Internet

// Local UDP port for outbound DNS queries (responses arrive on this port)
#define DNS_CLIENT_PORT 49153

// DNS response callback type
typedef void (*dns_callback_t)(uint32_t ip, const char* hostname);

// Function prototypes
void dns_init(void);
int dns_query(const char* hostname, uint32_t dns_server, dns_callback_t callback);
void dns_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip, uint16_t source_port, uint16_t dest_port);

#endif // DNS_H
