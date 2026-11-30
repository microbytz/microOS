#include "icmp.h"
#include "ip.h"
#include "tcp.h"
#include "util.h"

void icmp_init(void) {
    serial_write_string("ICMP: Initialized\r\n");
}

void icmp_send_echo_request(uint32_t dest_ip, uint16_t identifier, uint16_t sequence) {
    uint8_t packet[8];
    icmp_header_t* icmp = (icmp_header_t*)packet;

    icmp->type = ICMP_TYPE_ECHO_REQUEST;
    icmp->code = 0;
    icmp->checksum = 0;
    icmp->identifier = util_htons(identifier);
    icmp->sequence = util_htons(sequence);

    icmp->checksum = util_htons(util_checksum(packet, sizeof(icmp_header_t)));

    ip_send_packet(dest_ip, IP_PROTO_ICMP, packet, sizeof(icmp_header_t));

    serial_write_string("ICMP: Sent echo request to ");
    serial_write_hex(dest_ip);
    serial_write_string("\r\n");
}

void icmp_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip) {
    if (length < sizeof(icmp_header_t)) {
        serial_write_string("ICMP: Packet too short\r\n");
        return;
    }

    icmp_header_t* icmp = (icmp_header_t*)data;

    serial_write_string("ICMP: Received type ");
    serial_write_hex(icmp->type);
    serial_write_string(" from ");
    serial_write_hex(source_ip);
    serial_write_string("\r\n");

    if (icmp->type == 3 && length >= 28) {
        const uint8_t* inner = data + 8;
        // Parse the embedded IP header properly — IHL is variable, and the
        // quoted packet must be one we actually sent (src = us).
        uint16_t ihl = (inner[0] & 0x0F) * 4;
        if (ihl < 20 || length < 8 + ihl + 4) return;
        uint8_t inner_proto = inner[9];
        uint32_t inner_src = ((uint32_t)inner[12] << 24) | ((uint32_t)inner[13] << 16) |
                             ((uint32_t)inner[14] << 8) | (uint32_t)inner[15];
        uint32_t inner_dst = ((uint32_t)inner[16] << 24) | ((uint32_t)inner[17] << 16) |
                             ((uint32_t)inner[18] << 8) | (uint32_t)inner[19];
        if (inner_src != ip_get_address()) return;   // not quoting our packet
        uint16_t inner_dport = ((uint16_t)inner[ihl + 2] << 8) | (uint16_t)inner[ihl + 3];
        serial_write_string("ICMP: unreachable code=");
        serial_write_hex(icmp->code);
        serial_write_string(" for proto=");
        serial_write_hex(inner_proto);
        serial_write_string(" dst=");
        serial_write_hex(inner_dst);
        serial_write_string(":");
        serial_write_hex(inner_dport);
        serial_write_string("\r\n");

        if (inner_proto == IP_PROTO_TCP) {
            uint16_t inner_sport = ((uint16_t)inner[ihl] << 8) | (uint16_t)inner[ihl + 1];
            tcp_icmp_unreachable(inner_dst, inner_dport, inner_sport);
        }
    }

    if (icmp->type == ICMP_TYPE_ECHO_REQUEST) {
        uint8_t reply_packet[sizeof(icmp_echo_packet_t)];
        icmp_echo_packet_t* reply = (icmp_echo_packet_t*)reply_packet;

        // Zero first — the checksum covers the whole struct; without this the
        // unused tail of reply->data leaks kernel stack bytes onto the wire.
        memset(reply_packet, 0, sizeof(reply_packet));
        reply->header.type = ICMP_TYPE_ECHO_REPLY;
        reply->header.code = 0;
        reply->header.checksum = 0;
        reply->header.identifier = icmp->identifier;
        reply->header.sequence = icmp->sequence;

        if (length > sizeof(icmp_header_t)) {
            uint16_t data_length = (uint16_t)(length - sizeof(icmp_header_t));
            if (data_length > 64) data_length = 64;
            memcpy(reply->data, data + sizeof(icmp_header_t), data_length);
        }

        reply->header.checksum = util_htons(
            util_checksum(reply_packet, sizeof(icmp_echo_packet_t)));

        ip_send_packet(source_ip, IP_PROTO_ICMP, reply_packet, sizeof(icmp_echo_packet_t));

    } else if (icmp->type == ICMP_TYPE_ECHO_REPLY) {
        serial_write_string("ICMP: Ping reply received\r\n");
    }
}
