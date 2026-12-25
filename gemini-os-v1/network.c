#include "network.h"
#include "dhcp.h"
#include "rtl8139.h"
#include "e1000.h"
#include "ethernet.h"
#include "arp.h"
#include "ip.h"
#include "icmp.h"
#include "udp.h"
#include "tcp.h"
#include "dns.h"
#include "http.h"
#include "util.h"
#include "net_time.h"
extern volatile uint32_t timer_ticks;

static network_config_t net_config = {
    NET_IP_DEFAULT,
    NET_GATEWAY_DEFAULT,
    NET_DNS_DEFAULT,
    IP_ADDR(255, 255, 255, 0)
};

static uint8_t network_ready = 0;
static int nic_e1000;
uint8_t* network_nic_mac(void) {
    return nic_e1000 ? e1000_mac : rtl8139_get_mac_address();
}
void network_nic_send(const uint8_t* data, uint16_t len) {
    if (nic_e1000) e1000_send(data, len); else rtl8139_send_packet(data, len);
}
static volatile uint8_t ping_pending = 0;
static volatile uint8_t ping_received = 0;
static volatile uint8_t ping_status = NET_PING_IDLE;
static uint32_t ping_start_tick, ping_last_send, ping_dest_ip, ping_rtt;
static uint16_t ping_sequence;
static uint8_t ping_diagnostic;
#define PING_TIMEOUT_TICKS (3u * NET_TICKS_PER_SECOND)
#define PING_RETRY_TICKS NET_TICKS_PER_SECOND
#define PING_IDENTIFIER 0x474bu

void network_format_ip(uint32_t ip, char* buf, int buflen) {
    if (!buf || buflen < 16) return;
    int a = (int)((ip >> 24) & 0xFF);
    int b = (int)((ip >> 16) & 0xFF);
    int c = (int)((ip >> 8) & 0xFF);
    int d = (int)(ip & 0xFF);
    char tmp[4];
    int pos = 0;
    util_itoa(a, tmp, 4);
    for (int i = 0; tmp[i] && pos < buflen - 1; i++) buf[pos++] = tmp[i];
    if (pos < buflen - 1) buf[pos++] = '.';
    util_itoa(b, tmp, 4);
    for (int i = 0; tmp[i] && pos < buflen - 1; i++) buf[pos++] = tmp[i];
    if (pos < buflen - 1) buf[pos++] = '.';
    util_itoa(c, tmp, 4);
    for (int i = 0; tmp[i] && pos < buflen - 1; i++) buf[pos++] = tmp[i];
    if (pos < buflen - 1) buf[pos++] = '.';
    util_itoa(d, tmp, 4);
    for (int i = 0; tmp[i] && pos < buflen - 1; i++) buf[pos++] = tmp[i];
    buf[pos] = '\0';
}

int network_parse_ip(const char* s, uint32_t* out) {
    if (!s || !out) return 0;
    int parts[4] = {0, 0, 0, 0};
    int part = 0;
    int val = 0;
    int has_digit = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] >= '0' && s[i] <= '9') {
            val = val * 10 + (s[i] - '0');
            has_digit = 1;
            if (val > 255) return 0;
        } else if (s[i] == '.') {
            if (!has_digit || part >= 3) return 0;
            parts[part++] = val;
            val = 0;
            has_digit = 0;
        } else {
            return 0;
        }
    }
    if (!has_digit || part != 3) return 0;
    parts[3] = val;
    *out = IP_ADDR(parts[0], parts[1], parts[2], parts[3]);
    return 1;
}

void network_get_config(network_config_t* cfg) {
    if (cfg) *cfg = net_config;
}

void network_set_config(const network_config_t* cfg) {
    if (cfg) net_config = *cfg;
}

void network_apply_config(void) {
    ip_set_address(net_config.ip);
    ip_set_netmask(net_config.netmask);
    arp_set_ip(net_config.ip);
}

static void icmp_ping_hook(const uint8_t* data, uint16_t length, uint32_t source_ip) {
    icmp_receive_packet(data, length, source_ip);
    if (length >= sizeof(icmp_header_t)) {
        icmp_header_t* icmp = (icmp_header_t*)data;
        if (icmp->type == ICMP_TYPE_ECHO_REPLY && icmp->code == 0 &&
            ping_status == NET_PING_WAITING && source_ip == ping_dest_ip &&
            util_ntohs(icmp->identifier) == PING_IDENTIFIER &&
            util_ntohs(icmp->sequence) == ping_sequence) {
            ping_rtt = (uint32_t)(timer_ticks - ping_start_tick);
            ping_received = 1;
            ping_pending = 0;
            ping_status = NET_PING_SUCCESS;
        }
    }
}

int network_init(void) {
    serial_write_string("Network: Initializing...\r\n");

    nic_e1000 = 0;
    if (rtl8139_init() != 0) {
        if (e1000_init() != 0) {
            serial_write_string("Network: no supported NIC\r\n");
            return -1;
        }
        nic_e1000 = 1;
    }

    ethernet_init();
    arp_init();
    ip_init();
    icmp_init();
    udp_init();
    tcp_init();
    dns_init();
    http_init();

    network_apply_config();

    ethernet_register_handler(ETHERTYPE_ARP, arp_receive_packet);
    ethernet_register_handler(ETHERTYPE_IPV4, ip_receive_packet);
    ip_register_handler(IP_PROTO_ICMP, icmp_ping_hook);
    ip_register_handler(IP_PROTO_UDP, udp_receive_packet);
    ip_register_handler(IP_PROTO_TCP, tcp_receive_packet);
    udp_register_handler(DNS_CLIENT_PORT, dns_receive_packet);
    udp_register_handler(68, dhcp_receive);

    arp_request(net_config.gateway);

    network_ready = 1;
    serial_write_string("Network: init OK\r\n");
    return 0;
}

int network_is_ready(void) {
    return network_ready ? 1 : 0;
}

void network_poll(void) {
    if (!network_ready) return;

    if (!nic_e1000) rtl8139_poll();

    uint8_t packet[1600];
    int length;
    int budget = 512;
    while (budget-- > 0 && (length = (nic_e1000 ? e1000_receive(packet, 1600) : rtl8139_receive_packet(packet, 1600))) != 0) {
        if (length > 0) ethernet_receive_frame(packet, (uint16_t)length);
    }
    tcp_poll();
    ip_poll();
    http_poll();
    dhcp_poll();

    if (ping_status == NET_PING_WAITING) {
        if (net_elapsed(timer_ticks, ping_start_tick, PING_TIMEOUT_TICKS)) {
            ping_status = NET_PING_TIMEOUT;
            ping_pending = 0;
            ping_received = 0;
        } else if (net_elapsed(timer_ticks, ping_last_send, PING_RETRY_TICKS)) {
            ping_last_send = timer_ticks;
            icmp_send_echo_request(ping_dest_ip, PING_IDENTIFIER, ping_sequence);
        }
    }
}

int network_ping(uint32_t dest_ip) {
    if (!network_ready || ping_status == NET_PING_WAITING) return -1;
    ping_diagnostic = 0;

    network_config_t cfg;
    network_get_config(&cfg);
    uint32_t next_hop = dest_ip;
    if ((dest_ip & cfg.netmask) != (cfg.ip & cfg.netmask)) {
        next_hop = cfg.gateway;
    }
    if (!arp_lookup(next_hop)) {
        arp_request(next_hop);
    }

    ping_dest_ip = dest_ip;
    ping_pending = 1;
    ping_received = 0;
    ping_start_tick = ping_last_send = timer_ticks;
    ping_rtt = 0;
    if (++ping_sequence == 0) ++ping_sequence;
    ping_status = NET_PING_WAITING;
    icmp_send_echo_request(dest_ip, PING_IDENTIFIER, ping_sequence);
    return 0;
}

int network_ping_diagnostic(uint32_t dest_ip) {
    int result = network_ping(dest_ip);
    if (result == 0) ping_diagnostic = 1;
    return result;
}

int network_ping_is_diagnostic(void) { return ping_diagnostic; }

int network_ping_pending(void) {
    return ping_pending && !ping_received;
}

int network_get_ping_status(void) {
    return (int)ping_status;
}

void network_clear_ping_status(void) {
    if (ping_status == NET_PING_SUCCESS || ping_status == NET_PING_TIMEOUT) {
        ping_status = NET_PING_IDLE;
        ping_pending = 0;
        ping_received = 0;
        ping_rtt = 0;
    }
}

void network_ping_clear(void) {
    ping_pending = 0;
    ping_received = 0;
    ping_status = NET_PING_IDLE;
    ping_diagnostic = 0;
}

uint32_t network_ping_elapsed(void) {
    if (ping_status == NET_PING_SUCCESS) return ping_rtt;
    if (ping_status == NET_PING_IDLE) return 0;
    return (uint32_t)(timer_ticks - ping_start_tick);
}
