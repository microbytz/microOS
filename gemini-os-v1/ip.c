#include "ip.h"
#include "ethernet.h"
#include "arp.h"
#include "network.h"
#include "util.h"

static uint32_t our_ip = NET_IP_DEFAULT;
static uint32_t our_netmask = IP_ADDR(255, 255, 255, 0);

#define IP_PENDING_MAX 4
// Ticks between ARP re-requests for a pending packet (~1.3 s at the ~18.2 Hz
// PIT rate). Keep in step with ARP_REQUEST_MIN_TICKS in arp.c so the rate
// limiter doesn't eat the retry.
#define IP_ARP_RETRY_TICKS 24u

typedef struct {
    uint8_t valid;
    uint32_t dest_ip;
    uint32_t next_hop_ip;
    uint8_t protocol;
    uint16_t length;
    uint16_t arp_attempts;   // ARP requests sent; packet is dropped past a cap
    uint32_t last_arp_tick;  // timer_ticks of the last request for this entry
    uint8_t data[1500];
} ip_pending_t;

static ip_pending_t pending_packets[IP_PENDING_MAX];

// Protocol handlers (indexed by protocol number)
static ip_protocol_handler protocol_handlers[256];

// --- Fragment reassembly (bounded: 2 concurrent datagrams, 4KB each) ---
// IPv4 requires honoring fragmentation; dropping fragments silently breaks
// path-MTU edges. Fragments keyed by (src,dst,id,proto); the buffer tracks
// 8-byte units so out-of-order arrival works.
#define IP_REASM_SLOTS  2
#define IP_REASM_BYTES  4096
#define IP_REASM_UNITS  (IP_REASM_BYTES / 8)   // 8-byte fragment units
#define IP_REASM_TTL    30000u                 // poll ticks before slot reuse

typedef struct {
    uint8_t  in_use;
    uint32_t src, dst;
    uint16_t id;
    uint8_t  proto;
    uint32_t last_seen;
    uint16_t total_len;                       // 0 until the MF=0 fragment arrives
    uint8_t  hdr[60];                         // first fragment's IP header
    uint8_t  hdr_len;
    uint8_t  data[IP_REASM_BYTES];            // payload (offset 0 = byte after IP hdr)
    uint8_t  unit_map[IP_REASM_UNITS / 8];    // 8-byte units received
} ip_reasm_t;

static ip_reasm_t ip_reasm[IP_REASM_SLOTS];

static void ip_reasm_reset(ip_reasm_t* r) {
    memset(r, 0, sizeof(*r));
}

static int ip_reasm_add(const uint8_t* ip_hdr, uint16_t total_frame,
                        uint16_t frag_off_bytes, int more_frags,
                        const uint8_t* payload, uint16_t payload_len) {
    (void)total_frame;
    extern volatile uint32_t timer_ticks;
    const ip_header_t* ip = (const ip_header_t*)ip_hdr;
    uint16_t id = util_ntohs(ip->identification);
    uint32_t src = util_ntohl(ip->source_ip);
    uint32_t dst = util_ntohl(ip->dest_ip);
    uint8_t proto = ip->protocol;
    uint16_t ihl = (ip->version_ihl & 0x0F) * 4;

    if (frag_off_bytes + payload_len > IP_REASM_BYTES) return -1;

    ip_reasm_t* slot = NULL;
    for (int i = 0; i < IP_REASM_SLOTS; i++) {
        ip_reasm_t* r = &ip_reasm[i];
        if (r->in_use && r->src == src && r->dst == dst &&
            r->id == id && r->proto == proto) { slot = r; break; }
    }
    if (!slot) {
        // free slot, else evict the oldest
        uint32_t oldest_tick = ~0u;
        int oldest_idx = -1;
        for (int i = 0; i < IP_REASM_SLOTS; i++) {
            if (!ip_reasm[i].in_use) { slot = &ip_reasm[i]; break; }
            if (ip_reasm[i].last_seen < oldest_tick) {
                oldest_tick = ip_reasm[i].last_seen;
                oldest_idx = i;
            }
        }
        if (!slot && oldest_idx >= 0) slot = &ip_reasm[oldest_idx];
        if (!slot) return -1;
        ip_reasm_reset(slot);
        slot->in_use = 1;
        slot->src = src; slot->dst = dst;
        slot->id = id; slot->proto = proto;
    }
    slot->last_seen = timer_ticks;

    if (frag_off_bytes == 0) {
        memcpy(slot->hdr, ip_hdr, ihl);
        slot->hdr_len = (uint8_t)ihl;
    }
    memcpy(slot->data + frag_off_bytes, payload, payload_len);

    // Mark covered 8-byte units; the final fragment may end mid-unit.
    uint32_t unit_start = frag_off_bytes / 8;
    uint32_t unit_end = (frag_off_bytes + payload_len + 7) / 8;
    for (uint32_t u = unit_start; u < unit_end && u < IP_REASM_UNITS; u++) {
        slot->unit_map[u >> 3] |= (uint8_t)(1 << (u & 7));
    }
    if (!more_frags) {
        slot->total_len = (uint16_t)(frag_off_bytes + payload_len);
    }

    // Complete when the last fragment is in and every unit below it arrived.
    if (!slot->total_len || !slot->hdr_len) return 0;
    uint32_t need = (slot->total_len + 7) / 8;
    for (uint32_t u = 0; u < need; u++) {
        if (!(slot->unit_map[u >> 3] & (1 << (u & 7)))) return 0;
    }

    // Dispatch the reassembled payload to the transport handler.
    if (slot->proto < 256 && protocol_handlers[slot->proto]) {
        protocol_handlers[slot->proto](slot->data, slot->total_len, slot->src);
    }
    slot->in_use = 0;
    return 1;
}

// Initialize IP layer
void ip_init(void) {
    // Initialize all protocol handlers to NULL
    for (int i = 0; i < 256; i++) {
        protocol_handlers[i] = NULL;
    }
    
    serial_write_string("IP: Initialized with IP ");
    serial_write_hex(our_ip);
    serial_write_string("\r\n");
}

// Set our IP address
void ip_set_address(uint32_t ip) {
    our_ip = ip;
}

// Get our IP address
uint32_t ip_get_address(void) {
    return our_ip;
}

void ip_set_netmask(uint32_t netmask) {
    our_netmask = netmask;
}

static uint32_t ip_next_hop(uint32_t dest_ip) {
    if ((dest_ip & our_netmask) == (our_ip & our_netmask)) {
        return dest_ip;
    }
    network_config_t cfg;
    network_get_config(&cfg);
    return cfg.gateway;
}

static int ip_queue_pending(uint32_t dest_ip, uint32_t next_hop_ip, uint8_t protocol,
                            const uint8_t* data, uint16_t length) {
    for (int i = 0; i < IP_PENDING_MAX; i++) {
        if (!pending_packets[i].valid) {
            pending_packets[i].valid = 1;
            pending_packets[i].dest_ip = dest_ip;
            pending_packets[i].next_hop_ip = next_hop_ip;
            pending_packets[i].protocol = protocol;
            pending_packets[i].length = length;
            pending_packets[i].arp_attempts = 0;
            {
                extern volatile uint32_t timer_ticks;
                // The send path already fired one ARP request; give the reply
                // a full retry interval before asking again.
                pending_packets[i].last_arp_tick = timer_ticks;
            }
            memcpy(pending_packets[i].data, data, length);
            return 0;
        }
    }
    return -1;
}

static int ip_transmit_frame(uint32_t dest_ip, uint32_t next_hop_ip, uint8_t protocol,
                             const uint8_t* data, uint16_t length) {
    uint8_t packet[1500];
    ip_header_t* ip = (ip_header_t*)packet;

    ip->version_ihl = (IP_VERSION_4 << 4) | IP_HEADER_LENGTH;
    ip->tos = 0;
    ip->total_length = util_htons((IP_HEADER_LENGTH * 4) + length);
    ip->identification = util_htons(0);
    ip->flags_fragment = util_htons(0);
    ip->ttl = 64;
    ip->protocol = protocol;
    ip->header_checksum = 0;
    ip->source_ip = util_htonl(our_ip);
    ip->dest_ip = util_htonl(dest_ip);

    {
        uint16_t header_len = IP_HEADER_LENGTH * 4;
        uint16_t checksum = util_checksum(packet, header_len);
        ip->header_checksum = util_htons(checksum);
    }

    if (data && length > 0) {
        memcpy(packet + (IP_HEADER_LENGTH * 4), data, length);
    }

    const mac_addr_t* dest_mac = arp_lookup(next_hop_ip);
    if (!dest_mac) {
        arp_request(next_hop_ip);
        return -2;
    }

    int total_length = (IP_HEADER_LENGTH * 4) + length;
    ethernet_send_frame(dest_mac, ETHERTYPE_IPV4, packet, (uint16_t)total_length);
    if (protocol == IP_PROTO_ICMP) {
        serial_write_string("IP: TX ICMP to ");
        serial_write_hex(dest_ip);
        serial_write_string("\r\n");
    }
    return total_length;
}

void ip_poll(void) {
    extern volatile uint32_t timer_ticks;

    for (int i = 0; i < IP_PENDING_MAX; i++) {
        ip_pending_t* p = &pending_packets[i];
        if (!p->valid) continue;

        if (!arp_lookup(p->next_hop_ip)) {
            // Pace retries on real time (~1.1 s), not poll-call count —
            // the main loop runs thousands of times per second, so a
            // call-count budget spent 8 attempts in far less than one tick.
            if ((uint32_t)(timer_ticks - p->last_arp_tick) >= IP_ARP_RETRY_TICKS) {
                p->last_arp_tick = timer_ticks;
                p->arp_attempts++;
                if (p->arp_attempts == 1) {
                    serial_write_string("IP: pending dst=");
                    serial_write_hex(p->dest_ip);
                    serial_write_string(" nh=");
                    serial_write_hex(p->next_hop_ip);
                    serial_write_string("\r\n");
                }
                if (p->arp_attempts > 8) {
                    // Next hop unreachable — drop the packet instead of
                    // retrying ARP forever.
                    serial_write_string("IP: drop dst=");
                    serial_write_hex(p->dest_ip);
                    serial_write_string(" (ARP unresolved)\r\n");
                    p->valid = 0;
                    continue;
                }
                arp_request(p->next_hop_ip);
            }
            continue;
        }

        if (ip_transmit_frame(p->dest_ip, p->next_hop_ip, p->protocol, p->data, p->length) >= 0) {
            p->valid = 0;
        }
    }
}

static int ip_header_valid(const uint8_t* data, uint16_t header_length) {
    return util_checksum(data, header_length) == 0;
}

// Calculate IP checksum
uint16_t ip_checksum(const uint16_t* data, uint16_t length) {
    uint32_t sum = 0;
    
    while (length > 1) {
        sum += *data++;
        length -= 2;
    }
    
    // Add remaining byte if odd length
    if (length > 0) {
        sum += *(uint8_t*)data;
    }
    
    // Fold 32-bit sum to 16 bits
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    
    return ~sum;
}

// Register a protocol handler
void ip_register_handler(uint8_t protocol, ip_protocol_handler handler) {
    protocol_handlers[protocol] = handler;
}

// Send an IP packet
int ip_send_packet(uint32_t dest_ip, uint8_t protocol, const uint8_t* data, uint16_t length) {
    if (dest_ip == our_ip) {
        serial_write_string("IP: Cannot send to ourselves\r\n");
        return -1;
    }

    if (length > 1480) length = 1480;

    uint32_t next_hop = ip_next_hop(dest_ip);
    int result = ip_transmit_frame(dest_ip, next_hop, protocol, data, length);
    if (result == -2) {
        if (ip_queue_pending(dest_ip, next_hop, protocol, data, length) == 0) {
            return -2;
        }
        return -1;
    }
    return result;
}

// Receive and process IP packet
void ip_receive_packet(const uint8_t* data, uint16_t length) {
    if (length < sizeof(ip_header_t)) {
        serial_write_string("IP: Packet too short\r\n");
        return;
    }
    
    ip_header_t* ip = (ip_header_t*)data;
    
    // Verify version
    uint8_t version = ip->version_ihl >> 4;
    if (version != IP_VERSION_4) {
        serial_write_string("IP: Not IPv4\r\n");
        return;
    }
    
    // Get header length in bytes
    uint8_t ihl = ip->version_ihl & 0x0F;
    uint16_t header_length = ihl * 4;
    
    if (header_length < sizeof(ip_header_t) || header_length > length) {
        return;
    }

    uint16_t ip_total = util_ntohs(ip->total_length);
    if (ip_total < header_length) {
        return;
    }
    /* Trim Ethernet padding; never drop when the frame is longer than ip_total. */
    if (length > ip_total) {
        length = ip_total;
    }

    if (!ip_header_valid(data, header_length)) {
        serial_write_string("IP: RX checksum fail\r\n");
        return;
    }

    // Fragments go through the bounded reassembler instead of being dropped.
    uint16_t frag = util_ntohs(ip->flags_fragment);
    if (frag & 0x3FFF) {   // MF (0x2000) or fragment offset (0x1FFF)
        if (util_ntohl(ip->dest_ip) != our_ip) return;
        uint16_t off_bytes = (uint16_t)((frag & 0x1FFF) * 8);
        ip_reasm_add(data, length, off_bytes, (frag & 0x2000) != 0,
                     data + header_length, (uint16_t)(length - header_length));
        return;
    }

    // Permit limited broadcasts only for DHCP replies.
    int dhcp_broadcast = util_ntohl(ip->dest_ip) == 0xffffffffu &&
        ip->protocol == IP_PROTO_UDP && length >= header_length + 8 &&
        data[header_length + 2] == 0 && data[header_length + 3] == 68;
    if (util_ntohl(ip->dest_ip) != our_ip && !dhcp_broadcast) {
        static uint8_t dest_log = 0;
        if (dest_log < 3) {
            dest_log++;
            serial_write_string("IP: RX wrong dest ");
            serial_write_hex(util_ntohl(ip->dest_ip));
            serial_write_string(" expected ");
            serial_write_hex(our_ip);
            serial_write_string("\r\n");
        }
        return;
    }

    if (ip->protocol == IP_PROTO_ICMP) {
        serial_write_string("IP: RX ICMP\r\n");
    }

    if (ip->protocol < 256 && protocol_handlers[ip->protocol]) {
        uint16_t payload_length = (uint16_t)(length - header_length);
        uint8_t* payload = (uint8_t*)(data + header_length);
        protocol_handlers[ip->protocol](payload, payload_length, util_ntohl(ip->source_ip));
    }
}
