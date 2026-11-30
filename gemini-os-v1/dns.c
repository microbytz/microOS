#include "dns.h"
#include "udp.h"
#include "arp.h"
#include "util.h"

// Current DNS query ID
static uint16_t dns_query_id = 0;
static dns_callback_t dns_current_callback = NULL;
// Only accept responses from the server we actually asked, on port 53, whose
// question section matches the name we sent. Without this a forged UDP
// response from anywhere can redirect the browser/app installer.
static uint32_t dns_expected_server = 0;
static uint8_t dns_query_name[256];
static int dns_query_name_len = 0;
static char dns_query_host[128];   // asked name in dot form (for CNAME match)
static uint8_t dns_cname_hops = 0; // bounded CNAME-follow count

// Initialize DNS client
void dns_init(void) {
    dns_query_id = 0;
    dns_current_callback = NULL;
    dns_expected_server = 0;
    dns_query_name_len = 0;
    serial_write_string("DNS: Initialized\r\n");
}

// Encode a domain name in DNS format (labels with length prefixes)
static int dns_encode_name(const char* hostname, uint8_t* buffer, int max_len) {
    int i = 0;
    int label_start = 0;
    int buffer_pos = 0;

    while (hostname[i] != '\0' && buffer_pos < max_len - 1) {
        if (hostname[i] == '.') {
            // Write label length — bail if the label won't fit (or is >63
            // bytes, which is malformed for DNS anyway).
            uint8_t label_length = i - label_start;
            if (label_length > 63 || buffer_pos + 1 + label_length >= max_len - 1)
                return -1;
            buffer[buffer_pos++] = label_length;

            // Copy label
            for (int j = label_start; j < i; j++) {
                buffer[buffer_pos++] = hostname[j];
            }

            label_start = i + 1;
        }
        i++;
    }

    // Write final label
    uint8_t label_length = i - label_start;
    if (label_length > 63 || buffer_pos + 1 + label_length >= max_len - 1)
        return -1;
    buffer[buffer_pos++] = label_length;
    for (int j = label_start; j < i; j++) {
        buffer[buffer_pos++] = hostname[j];
    }
    
    // Write terminating zero
    buffer[buffer_pos++] = 0;
    
    return buffer_pos;
}

// Send a DNS query (internal — does not reset the CNAME-follow budget)
static int dns_send_query(const char* hostname, uint32_t dns_server, dns_callback_t callback) {
    uint8_t packet[512];
    dns_header_t* dns = (dns_header_t*)packet;
    
    // Build DNS header — vary the ID (LCG over the tick counter) so forged
    // responses can't trivially guess it.
    extern volatile uint32_t timer_ticks;
    dns_query_id = (uint16_t)(dns_query_id * 1103515245u + timer_ticks * 2654435761u + 12345u);
    dns->id = util_htons(dns_query_id);
    dns->flags = util_htons(0x0100);
    dns->qdcount = util_htons(1);
    dns->ancount = 0;
    dns->nscount = 0;
    dns->arcount = 0;
    
    // Encode domain name (bounded — 4 bytes are reserved for qtype/qclass)
    int name_len = dns_encode_name(hostname, packet + sizeof(dns_header_t),
                                   sizeof(packet) - sizeof(dns_header_t) - 4);
    if (name_len < 0) return -1;

    // Add query type and class
    uint16_t* qtype = (uint16_t*)(packet + sizeof(dns_header_t) + name_len);
    uint16_t* qclass = (uint16_t*)(packet + sizeof(dns_header_t) + name_len + 2);
    
    *qtype = util_htons(DNS_TYPE_A);
    *qclass = util_htons(DNS_CLASS_IN);

    // Store callback + the exact question we asked for response validation
    dns_current_callback = callback;
    dns_expected_server = dns_server;
    if (name_len <= (int)sizeof(dns_query_name)) {
        memcpy(dns_query_name, packet + sizeof(dns_header_t), (uint32_t)name_len);
        dns_query_name_len = name_len;
    } else {
        dns_query_name_len = 0;
    }
    // Keep the asked name in dot form for CNAME owner-name matching.
    {
        uint32_t i = 0;
        while (hostname[i] && i + 1 < sizeof(dns_query_host)) {
            char c = hostname[i];
            dns_query_host[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
            i++;
        }
        dns_query_host[i] = 0;
    }

    if (!arp_lookup(dns_server)) {
        arp_request(dns_server);
    }

    // Send via UDP to DNS server (port 53)
    int total_length = sizeof(dns_header_t) + name_len + 4;
    udp_send_packet(dns_server, 53, DNS_CLIENT_PORT, packet, total_length);
    
    serial_write_string("DNS: Sent query for ");
    serial_write_string(hostname);
    serial_write_string("\r\n");

    return total_length;
}

int dns_query(const char* hostname, uint32_t dns_server, dns_callback_t callback) {
    dns_cname_hops = 0;
    return dns_send_query(hostname, dns_server, callback);
}

// Decode a (possibly compressed) DNS name into "a.b.c" dot form.
static int dns_decode_name(const uint8_t* data, uint16_t length, uint16_t pos,
                           char* out, int out_len) {
    int ol = 0;
    int hops = 0;
    uint16_t p = pos;
    while (p < length && hops++ < 8) {
        uint8_t b = data[p];
        if (b == 0) {
            if (ol < out_len) out[ol] = 0;
            return (ol < out_len) ? 0 : -1;
        }
        if ((b & 0xC0) == 0xC0) {
            if (p + 1 >= length) return -1;
            p = (uint16_t)(((b & 0x3F) << 8) | data[p + 1]);
            continue;
        }
        if ((b & 0xC0) != 0) return -1;
        p++;
        if (p + b > length || ol + b + 1 >= out_len) return -1;
        if (ol) out[ol++] = '.';
        for (int i = 0; i < b; i++) {
            char c = (char)data[p + i];
            out[ol++] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        }
        p = (uint16_t)(p + b);
    }
    return -1;
}

static int dns_skip_name(const uint8_t* data, uint16_t length, uint16_t pos) {
    while (pos < length) {
        if (data[pos] == 0) return (int)pos + 1;
        if ((data[pos] & 0xC0) == 0xC0) {
            if (pos + 1 >= length) return -1;
            return (int)pos + 2;
        }
        uint8_t label_len = data[pos];
        pos += (uint16_t)label_len + 1u;
    }
    return -1;
}

// Receive and process DNS response
void dns_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip, uint16_t source_port, uint16_t dest_port) {
    (void)dest_port;
    if (length < sizeof(dns_header_t)) {
        serial_write_string("DNS: Packet too short\r\n");
        return;
    }
    // Reject anything that isn't from the server we queried on port 53 —
    // without this check a forged packet can poison name resolution.
    if (!dns_expected_server || source_ip != dns_expected_server ||
        source_port != 53) {
        return;
    }

    dns_header_t* dns = (dns_header_t*)data;

    uint16_t id = util_ntohs(dns->id);
    uint16_t flags = util_ntohs(dns->flags);
    uint16_t ancount = util_ntohs(dns->ancount);
    
    serial_write_string("DNS: Received response ID=");
    serial_write_hex(id);
    serial_write_string(" answers=");
    serial_write_hex(ancount);
    serial_write_string("\r\n");
    
    // Check if response flag is set
    if (!(flags & 0x8000)) {
        serial_write_string("DNS: Not a response packet\r\n");
        return;
    }
    
    // Check if this matches our query
    if (id != dns_query_id) {
        serial_write_string("DNS: ID mismatch\r\n");
        return;
    }
    
    uint16_t pos = (uint16_t)sizeof(dns_header_t);
    int qend = dns_skip_name(data, length, pos);
    if (qend < 0 || qend + 4 > (int)length) {
        serial_write_string("DNS: Bad question section\r\n");
        return;
    }
    // The question section must echo the name we asked — a forged response
    // with the right ID but a different question is still a poison attempt.
    if (!dns_query_name_len ||
        qend - pos != dns_query_name_len ||
        memcmp(data + pos, dns_query_name, (uint32_t)dns_query_name_len) != 0) {
        serial_write_string("DNS: question mismatch\r\n");
        return;
    }
    pos = (uint16_t)(qend + 4);

    // Walk ALL answer RRs — resolvers commonly return CNAME first; the old
    // code only looked at the first answer and failed on that layout.
    char cname_target[128];
    cname_target[0] = 0;
    for (uint16_t rr = 0; rr < ancount && pos < length; rr++) {
        uint16_t rr_name_pos = pos;
        int name_end = dns_skip_name(data, length, pos);
        if (name_end < 0) {
            serial_write_string("DNS: Bad answer name\r\n");
            return;
        }
        pos = (uint16_t)name_end;

        // Answer fixed fields (type+class+ttl+rdlength = 10 bytes) must fit.
        if (pos + 10 > length) {
            serial_write_string("DNS: truncated answer\r\n");
            return;
        }
        uint16_t type = util_ntohs(*(uint16_t*)(data + pos));
        pos += 2;
        pos += 2; // class
        pos += 4; // TTL

        uint16_t data_len = util_ntohs(*(uint16_t*)(data + pos));
        pos += 2;
        if (data_len > length - pos) {
            serial_write_string("DNS: truncated rdata\r\n");
            return;
        }

        if (type == DNS_TYPE_A && data_len == 4) {
            uint32_t ip = util_ntohl(*(uint32_t*)(data + pos));

            serial_write_string("DNS: Resolved to IP ");
            serial_write_hex(ip);
            serial_write_string("\r\n");

            if (dns_current_callback) {
                dns_current_callback(ip, "");
                dns_current_callback = NULL;
            }
            return;
        }
        if (type == 5 && !cname_target[0]) {
            // CNAME for the name we asked → remember the target so we can
            // re-query it when no A record arrives in this response.
            char owner[128];
            if (dns_decode_name(data, length, rr_name_pos, owner, sizeof(owner)) == 0 &&
                util_strcmp(owner, dns_query_host) == 0 &&
                dns_decode_name(data, length, pos, cname_target, sizeof(cname_target)) != 0) {
                cname_target[0] = 0;
            }
        }
        pos += data_len;   // skip non-A records (CNAME chains etc.)
    }
    // No A record — if the chain pointed at a CNAME target, re-query it
    // (bounded so CNAME loops can't spin forever).
    if (cname_target[0] && dns_cname_hops < 2) {
        dns_cname_hops++;
        serial_write_string("DNS: following CNAME to ");
        serial_write_string(cname_target);
        serial_write_string("\r\n");
        dns_send_query(cname_target, dns_expected_server, dns_current_callback);
        return;
    }
    serial_write_string("DNS: no A record in answers\r\n");
}
