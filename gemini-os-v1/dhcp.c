#include "dhcp.h"
#include "network.h"
#include "ethernet.h"
#include "ip.h"
#include "util.h"
#include "net_time.h"
#include "fs.h"
extern volatile uint32_t timer_ticks;

// DHCP uses the limited broadcast address and UDP ports 67/68.
// IPv4 permits a zero UDP checksum. The IP header is checksummed normally.
static int state, have_lease;
static uint32_t xid, server, offered, sent_at, lease_at, lease_ticks;
static network_config_t previous, offer;
#define RETRY_TICKS (4u * NET_TICKS_PER_SECOND)

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}
static void put16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }

static void send_message(int request) {
    uint8_t packet[20 + 8 + 300];
    memset(packet, 0, sizeof(packet));
    uint8_t *ip = packet, *udp = packet + 20, *boot = packet + 28;
    const mac_addr_t *mac = ethernet_get_mac();
    ip[0] = 0x45; put16(ip + 2, sizeof(packet)); ip[8] = 64; ip[9] = 17;
    put32(ip + 16, 0xffffffffu);
    put16(ip + 10, util_checksum(ip, 20));
    put16(udp, 68); put16(udp + 2, 67); put16(udp + 4, 308);
    boot[0] = 1; boot[1] = 1; boot[2] = 6;
    put32(boot + 4, xid); boot[10] = 0x80;
    memcpy(boot + 28, mac->bytes, 6);
    put32(boot + 236, 0x63825363u);
    unsigned n = 240;
    boot[n++] = 53; boot[n++] = 1; boot[n++] = request ? 3 : 1;
    boot[n++] = 61; boot[n++] = 7; boot[n++] = 1;
    memcpy(boot + n, mac->bytes, 6); n += 6;
    if (request) {
        boot[n++] = 50; boot[n++] = 4; put32(boot + n, offered); n += 4;
        boot[n++] = 54; boot[n++] = 4; put32(boot + n, server); n += 4;
    }
    boot[n++] = 55; boot[n++] = 4;
    boot[n++] = 1; boot[n++] = 3; boot[n++] = 6; boot[n++] = 51;
    boot[n] = 255;
    mac_addr_t broadcast = MAC_BROADCAST;
    ethernet_send_frame(&broadcast, ETHERTYPE_IPV4, packet, sizeof(packet));
    sent_at = timer_ticks;
}

static void discover(void) {
    const mac_addr_t *mac = ethernet_get_mac();
    xid = timer_ticks ^ ((uint32_t)mac->bytes[2] << 24) ^
          ((uint32_t)mac->bytes[3] << 16) ^ ((uint32_t)mac->bytes[4] << 8) ^
          mac->bytes[5] ^ (xid + 0x9e3779b9u);
    server = offered = 0;
    state = DHCP_SELECTING;
    send_message(0);
}

int dhcp_start(void) {
    if (!network_is_ready()) return -1;
    if (state != DHCP_OFF) return -1;
    network_get_config(&previous);
    have_lease = 0;
    discover();
    return 0;
}
void dhcp_stop(void) {
    if (have_lease) { network_set_config(&previous); network_apply_config(); }
    state = have_lease = 0;
}
int dhcp_state(void) { return state; }

// Stored outside APPDATA so unprivileged applications cannot change boot policy.
typedef struct { uint32_t magic, enabled; } dhcp_policy_t;
static int persistent_enabled;
int dhcp_persistent_enabled(void) { return persistent_enabled; }
void dhcp_load_persistent(void) {
    fs_node_t* f = fs_find_child(fs_get_root(), "DHCP.CFG");
    dhcp_policy_t p;
    if (!f || !f->data || f->size != sizeof(p)) return;
    memcpy(&p, f->data, sizeof(p));
    if (p.magic != 0x44484331u || p.enabled > 1) return;
    persistent_enabled = (int)p.enabled;
    if (persistent_enabled) dhcp_start();
}
int dhcp_set_persistent(int enabled) {
    fs_node_t* root = fs_get_root();
    if (!root) return -1;
    fs_node_t* f = fs_find_child(root, "DHCP.CFG");
    if (!f) f = fs_create_file(root, "DHCP.CFG", sizeof(dhcp_policy_t));
    if (!f || !f->data || f->allocated_size < sizeof(dhcp_policy_t)) return -1;
    dhcp_policy_t p = {0x44484331u, enabled ? 1u : 0u};
    memcpy(f->data, &p, sizeof(p));
    f->size = sizeof(p);
    fs_mark_dirty(f);
    if (fs_sync() != 0) return -1;
    persistent_enabled = enabled != 0;
    if (enabled && state == DHCP_OFF) return dhcp_start();
    if (!enabled) dhcp_stop();
    return 0;
}

void dhcp_poll(void) {
    if (state == DHCP_OFF) return;
    uint32_t now = timer_ticks;
    if (have_lease && (uint32_t)(now - lease_at) >= lease_ticks) {
        network_set_config(&previous); network_apply_config(); have_lease = 0;
        discover(); return;
    }
    if (state == DHCP_BOUND) {
        if ((uint32_t)(now - lease_at) >= lease_ticks / 2) discover();
    } else if (net_elapsed(now, sent_at, RETRY_TICKS)) {
        // Restart discovery after a missed offer or request.
        discover();
    }
}

void dhcp_receive(const uint8_t *p, uint16_t length, uint32_t source,
                  uint16_t source_port, uint16_t dest_port) {
    (void)source;
    const mac_addr_t *mac = ethernet_get_mac();
    if ((state != DHCP_SELECTING && state != DHCP_REQUESTING) ||
        source_port != 67 || dest_port != 68 || length < 240 ||
        p[0] != 2 || p[1] != 1 || p[2] != 6 || be32(p + 4) != xid ||
        memcmp(p + 28, mac->bytes, 6) || be32(p + 236) != 0x63825363u) return;
    network_config_t cfg = {0};
    cfg.ip = be32(p + 16);
    uint32_t sid = 0, seconds = 0;
    unsigned type = 0, i = 240;
    while (i < length) {
        unsigned code = p[i++];
        if (code == 255) break;
        if (!code) continue;
        if (i >= length) return;
        unsigned size = p[i++];
        if (size > length - i) return;
        if (code == 53 && size == 1) type = p[i];
        if (code == 54 && size == 4) sid = be32(p + i);
        if (code == 1 && size == 4) cfg.netmask = be32(p + i);
        if (code == 3 && size >= 4 && !(size % 4)) cfg.gateway = be32(p + i);
        if (code == 6 && size >= 4 && !(size % 4)) cfg.dns = be32(p + i);
        if (code == 51 && size == 4) seconds = be32(p + i);
        i += size;
    }
    if (!sid) return;
    if (state == DHCP_SELECTING && type == 2 && cfg.ip && cfg.ip != 0xffffffffu) {
        offered = cfg.ip; server = sid; offer = cfg;
        state = DHCP_REQUESTING; send_message(1);
    } else if (state == DHCP_REQUESTING && sid == server && type == 6) {
        discover();
    } else if (state == DHCP_REQUESTING && sid == server && type == 5 &&
               cfg.ip == offered && seconds >= 8 && seconds <= 0x0fffffffu / NET_TICKS_PER_SECOND) {
        if (!cfg.netmask) cfg.netmask = offer.netmask;
        if (!cfg.gateway) cfg.gateway = offer.gateway;
        if (!cfg.dns) cfg.dns = offer.dns;
        if (!cfg.netmask) return;
        network_set_config(&cfg); network_apply_config();
        have_lease = 1; lease_at = timer_ticks; lease_ticks = seconds * NET_TICKS_PER_SECOND;
        state = DHCP_BOUND;
        serial_write_string("DHCP: lease acquired\r\n");
    }
}
