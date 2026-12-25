#include "udp.h"
#include "ip.h"
#include "util.h"

#define UDP_MAX_HANDLERS 8

typedef struct {
    uint16_t port;
    udp_handler_t handler;
} udp_handler_entry_t;

static udp_handler_entry_t handlers[UDP_MAX_HANDLERS];
static int handler_count;

void udp_init(void) {
    handler_count = 0;
    for (int i = 0; i < UDP_MAX_HANDLERS; i++) {
        handlers[i].port = 0;
        handlers[i].handler = NULL;
    }
    serial_write_string("UDP: Initialized\r\n");
}

void udp_register_handler(uint16_t port, udp_handler_t handler) {
    for (int i = 0; i < handler_count; i++) {
        if (handlers[i].port == port) {
            handlers[i].handler = handler;
            return;
        }
    }
    if (handler_count < UDP_MAX_HANDLERS) {
        handlers[handler_count].port = port;
        handlers[handler_count].handler = handler;
        handler_count++;
    }
}

static udp_handler_t udp_find_handler(uint16_t port) {
    for (int i = 0; i < handler_count; i++) {
        if (handlers[i].port == port) return handlers[i].handler;
    }
    return NULL;
}

static uint16_t udp_checksum(uint16_t udp_len, uint32_t src_ip, uint32_t dst_ip,
                              const uint8_t* udp_packet, uint16_t packet_len) {
    uint32_t sum = 0;

    sum += (uint16_t)(src_ip >> 16);
    sum += (uint16_t)(src_ip & 0xFFFF);
    sum += (uint16_t)(dst_ip >> 16);
    sum += (uint16_t)(dst_ip & 0xFFFF);
    sum += IP_PROTO_UDP;
    sum += udp_len;

    for (uint16_t i = 0; i + 1 < packet_len; i += 2) {
        sum += ((uint16_t)udp_packet[i] << 8) | (uint16_t)udp_packet[i + 1];
    }
    if (packet_len & 1) {
        sum += (uint16_t)udp_packet[packet_len - 1] << 8;
    }

    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

int udp_send_packet(uint32_t dest_ip, uint16_t dest_port, uint16_t src_port,
                    const uint8_t* data, uint16_t length) {
    uint8_t packet[1500];
    if (length > sizeof(packet) - sizeof(udp_header_t)) return -1;
    uint16_t total_length = (uint16_t)(sizeof(udp_header_t) + length);
    udp_header_t* udp = (udp_header_t*)packet;

    udp->src_port = util_htons(src_port);
    udp->dst_port = util_htons(dest_port);
    udp->length = util_htons(total_length);
    udp->checksum = 0;

    if (data && length > 0) {
        memcpy(packet + sizeof(udp_header_t), data, length);
    }

    uint32_t our_ip = ip_get_address();
    udp->checksum = util_htons(udp_checksum(total_length, our_ip, dest_ip, packet, total_length));

    return ip_send_packet(dest_ip, IP_PROTO_UDP, packet, total_length);
}

void udp_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip) {
    if (length < sizeof(udp_header_t)) return;

    udp_header_t* udp = (udp_header_t*)data;
    uint16_t src_port = util_ntohs(udp->src_port);
    uint16_t dst_port = util_ntohs(udp->dst_port);
    uint16_t udp_length = util_ntohs(udp->length);
    if (udp_length < sizeof(udp_header_t) || udp_length > length) return;

    udp_handler_t handler = udp_find_handler(dst_port);
    if (handler) {
        uint16_t payload_length = udp_length - sizeof(udp_header_t);
        if (payload_length > length - sizeof(udp_header_t)) {
            payload_length = (uint16_t)(length - sizeof(udp_header_t));
        }
        handler(data + sizeof(udp_header_t), payload_length, source_ip, src_port, dst_port);
    }
}
