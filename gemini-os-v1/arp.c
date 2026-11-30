#include "arp.h"
#include "ethernet.h"
#include "network.h"
#include "util.h"

static uint32_t our_ip = NET_IP_DEFAULT;

// ARP cache
static arp_cache_entry_t arp_cache[ARP_CACHE_SIZE];

// Initialize ARP layer
void arp_init(void) {
    // Clear ARP cache
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        arp_cache[i].valid = 0;
        arp_cache[i].ip = 0;
    }
    
    serial_write_string("ARP: Initialized\r\n");
}

// Set our IP address
void arp_set_ip(uint32_t ip) {
    our_ip = ip;
}

// Outstanding ARP requests — replies are only cached when they answer one of
// these (or refresh an entry we already have). Unsolicited replies can't
// seed a poisoned mapping for an IP we never asked about.
#define ARP_PENDING_MAX 4
static uint32_t arp_pending_ip[ARP_PENDING_MAX];
static uint8_t  arp_pending_count = 0;

static int arp_pending_take(uint32_t ip) {
    for (int i = 0; i < arp_pending_count; i++) {
        if (arp_pending_ip[i] == ip) {
            arp_pending_ip[i] = arp_pending_ip[--arp_pending_count];
            return 1;
        }
    }
    return 0;
}

static int arp_pending_note(uint32_t ip) {
    for (int i = 0; i < arp_pending_count; i++) {
        if (arp_pending_ip[i] == ip) return 1;
    }
    if (arp_pending_count == ARP_PENDING_MAX) {
        // Full of markers whose replies never came — evict the oldest so a
        // dead entry can't permanently lock out new resolutions.
        memmove(&arp_pending_ip[0], &arp_pending_ip[1],
                (ARP_PENDING_MAX - 1) * sizeof(uint32_t));
        arp_pending_count--;
    }
    arp_pending_ip[arp_pending_count++] = ip;
    return 1;
}

// Min ticks between wire requests for one target (~1.3 s at the ~18.2 Hz
// BIOS-default PIT rate; see linux.c LIN_TICK_HZ).
#define ARP_REQUEST_MIN_TICKS 24u

// Send ARP request
void arp_request(uint32_t target_ip) {
    extern volatile uint32_t timer_ticks;
    static uint32_t last_tick[4];
    static uint32_t last_ip[4];
    static uint8_t slot_count = 0;

    // Record interest before the rate-limit check — the reply gate admits
    // only IPs we asked about, and a suppressed retransmit still counts.
    arp_pending_note(target_ip);

    int slot = -1;
    for (int i = 0; i < slot_count; i++) {
        if (last_ip[i] == target_ip) {
            slot = i;
            break;
        }
    }
    if (slot < 0 && slot_count < 4) {
        slot = slot_count++;
        last_ip[slot] = target_ip;
        last_tick[slot] = 0;
    }
    if (slot >= 0 && last_tick[slot] != 0 &&
        (uint32_t)(timer_ticks - last_tick[slot]) < ARP_REQUEST_MIN_TICKS) {
        return;
    }
    if (slot >= 0) {
        last_tick[slot] = timer_ticks;
    }

    uint8_t packet[28];
    arp_packet_t* arp = (arp_packet_t*)packet;
    
    arp->htype = 0x0100;  // Ethernet (big-endian)
    arp->ptype = 0x0008;  // IPv4 (big-endian)
    arp->hlen = 6;        // MAC address length
    arp->plen = 4;        // IP address length
    arp->operation = 0x0100;  // ARP request (big-endian)
    
    // Sender is us
    const mac_addr_t* our_mac = ethernet_get_mac();
    ethernet_copy_mac(&arp->sender_mac, our_mac);
    arp->sender_ip = util_htonl(our_ip);
    
    mac_addr_t zero_mac = {{0, 0, 0, 0, 0, 0}};
    ethernet_copy_mac(&arp->target_mac, &zero_mac);
    arp->target_ip = util_htonl(target_ip);
    
    // Send as Ethernet broadcast
    mac_addr_t broadcast = MAC_BROADCAST;
    ethernet_send_frame(&broadcast, ETHERTYPE_ARP, packet, 28);
    
    serial_write_string("ARP: Sent request for IP ");
    serial_write_hex(target_ip);
    serial_write_string("\r\n");
}

// Send ARP reply
void arp_reply(uint32_t target_ip, const mac_addr_t* target_mac) {
    uint8_t packet[28];
    arp_packet_t* arp = (arp_packet_t*)packet;
    
    arp->htype = 0x0100;  // Ethernet (big-endian)
    arp->ptype = 0x0008;  // IPv4 (big-endian)
    arp->hlen = 6;        // MAC address length
    arp->plen = 4;        // IP address length
    arp->operation = 0x0200;  // ARP reply (big-endian)
    
    // Sender is us
    const mac_addr_t* our_mac = ethernet_get_mac();
    ethernet_copy_mac(&arp->sender_mac, our_mac);
    arp->sender_ip = util_htonl(our_ip);
    
    ethernet_copy_mac(&arp->target_mac, target_mac);
    arp->target_ip = util_htonl(target_ip);
    
    // Send directly to the requester
    ethernet_send_frame(target_mac, ETHERTYPE_ARP, packet, 28);
    
    serial_write_string("ARP: Sent reply to IP ");
    serial_write_hex(target_ip);
    serial_write_string("\r\n");
}

// Add entry to ARP cache
static void arp_cache_add(uint32_t ip, const mac_addr_t* mac) {
    extern volatile uint32_t timer_ticks;
    // Find existing entry or empty slot
    int empty_slot = -1;
    int oldest_slot = 0;
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (arp_cache[i].valid && arp_cache[i].ip == ip) {
            // Update existing entry + refresh timestamp
            ethernet_copy_mac(&arp_cache[i].mac, mac);
            arp_cache[i].last_seen = timer_ticks;
            return;
        }
        if (!arp_cache[i].valid && empty_slot == -1) {
            empty_slot = i;
        }
        if (arp_cache[i].last_seen < arp_cache[oldest_slot].last_seen ||
            !arp_cache[oldest_slot].valid) {
            oldest_slot = i;
        }
    }

    // Add to empty slot — or evict the oldest when the table is full,
    // otherwise one busy LAN fills the cache and lookups silently fail.
    if (empty_slot == -1) empty_slot = oldest_slot;
    {
        arp_cache[empty_slot].ip = ip;
        ethernet_copy_mac(&arp_cache[empty_slot].mac, mac);
        arp_cache[empty_slot].valid = 1;
        arp_cache[empty_slot].last_seen = timer_ticks;

        serial_write_string("ARP: Cached IP ");
        serial_write_hex(ip);
        serial_write_string(" MAC ");
        for (int b = 0; b < 6; b++) {
            serial_write_byte_hex(mac->bytes[b]);
            if (b < 5) serial_write_string(":");
        }
        serial_write_string("\r\n");
    }
}

// Lookup MAC address for IP in cache
const mac_addr_t* arp_lookup(uint32_t ip) {
    extern volatile uint32_t timer_ticks;
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (arp_cache[i].valid && arp_cache[i].ip == ip) {
            // Expire stale entries — a re-ARP picks up a changed MAC instead
            // of blackholing traffic to the old one forever.
            if ((uint32_t)(timer_ticks - arp_cache[i].last_seen) >
                ARP_ENTRY_TTL_TICKS) {
                arp_cache[i].valid = 0;
                return NULL;
            }
            return &arp_cache[i].mac;
        }
    }
    return NULL;
}

// Receive and process ARP packet
void arp_receive_packet(const uint8_t* data, uint16_t length) {
    if (length < sizeof(arp_packet_t)) {
        serial_write_string("ARP: Packet too short\r\n");
        return;
    }
    
    arp_packet_t* arp = (arp_packet_t*)data;
    
    // Convert from big-endian
    uint16_t htype = (arp->htype >> 8) | (arp->htype << 8);
    uint16_t ptype = (arp->ptype >> 8) | (arp->ptype << 8);
    uint16_t operation = (arp->operation >> 8) | (arp->operation << 8);
    
    // Verify it's Ethernet and IPv4
    if (htype != ARP_HTYPE_ETHERNET || ptype != ARP_PTYPE_IPV4) {
        serial_write_string("ARP: Unsupported hardware/protocol type\r\n");
        return;
    }
    
    uint32_t sender_ip = util_ntohl(arp->sender_ip);

    if (operation == ARP_OP_REQUEST) {
        if (util_ntohl(arp->target_ip) == our_ip) {
            arp_reply(sender_ip, &arp->sender_mac);
        }
    } else if (operation == ARP_OP_REPLY) {
        // Poison gate: cache a reply only if it answers a pending request or
        // refreshes an entry we already hold. A forged reply for a random IP
        // we never resolved gets dropped.
        if (arp_pending_take(sender_ip) || arp_lookup(sender_ip)) {
            arp_cache_add(sender_ip, &arp->sender_mac);
        }
    }
}
