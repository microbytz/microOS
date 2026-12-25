#include <gemini/netdiag.h>
#include <stdio.h>
#include <string.h>

static int parse_ip(const char* s, uint32_t* out) {
    uint32_t ip = 0;
    for (int part = 0; part < 4; part++) {
        unsigned v = 0, digits = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10 + (unsigned)(*s++ - '0');
            if (++digits > 3 || v > 255) return 0;
        }
        if (!digits || (part < 3 ? *s++ != '.' : *s != 0)) return 0;
        ip = (ip << 8) | v;
    }
    *out = ip;
    return 1;
}

static void print_ip(uint32_t ip) {
    printf("%u.%u.%u.%u", (ip >> 24) & 255u, (ip >> 16) & 255u,
           (ip >> 8) & 255u, ip & 255u);
}

static int status(void) {
    gk_net_status_t s;
    if (gk_net_status(&s) < 0) { puts("Network diagnostics unavailable"); return 1; }
    printf("Network: %s\nIP: ", s.ready ? "ready" : "offline"); print_ip(s.ip);
    printf("\nMask: "); print_ip(s.netmask);
    printf("\nGateway: "); print_ip(s.gateway);
    printf("\nDNS: "); print_ip(s.dns);
    printf("\nRX: %u frames, %u bytes\nTX: %u frames, %u bytes\n",
           s.rx_frames, s.rx_bytes, s.tx_frames, s.tx_bytes);
    return s.ready ? 0 : 1;
}

static int ping(uint32_t ip, int test) {
    int32_t r = gk_ping_start(ip);
    uint32_t wait_start = gk_ticks();
    while (r == -16 && (uint32_t)(gk_ticks() - wait_start) < 40u) {
        gk_sleep_ms(100);
        r = gk_ping_start(ip);
    }
    if (r < 0) { printf("Ping could not start (%d)\n", r); return 1; }
    uint32_t start = gk_ticks();
    gk_ping_status_t p = {0, 0};
    while ((uint32_t)(gk_ticks() - start) < 100u) {
        int32_t sr = gk_ping_status(&p);
        if (sr < 0) { printf("Ping status error %d\n", sr); break; }
        if (p.state == GK_NET_SUCCESS || p.state == GK_NET_TIMEOUT) {
            gk_ping_cancel();
            if (test == 2) return p.state == GK_NET_SUCCESS ? 0 : 1;
            if (test) {
                if (p.state == GK_NET_TIMEOUT && p.elapsed_ticks >= 54u) {
                    puts("NETTEST:passed"); return 0;
                }
                puts("NETTEST:FAIL unexpected ping result"); return 1;
            }
            if (p.state == GK_NET_TIMEOUT) { puts("Request timed out"); return 1; }
            printf("Reply from "); print_ip(ip);
            printf(" in approximately %u ms\n", (p.elapsed_ticks * 1000u) / 18u);
            return 0;
        }
        gk_sleep_ms(100);
    }
    gk_ping_cancel();
    printf("Ping failed state=%u elapsed=%u total=%u\n", p.state, p.elapsed_ticks, (uint32_t)(gk_ticks()-start));
    return 1;
}

int main(int argc, char** argv) {
    if (argc >= 2 && !strcmp(argv[1], "dhcp")) {
        if (argc == 3 && (!strcmp(argv[2], "on") || !strcmp(argv[2], "off"))) {
            int enabled = !strcmp(argv[2], "on");
            int r = gk_dhcp_set_persistent(enabled);
            puts(r < 0 ? "Could not save DHCP policy" :
                 enabled ? "DHCP enabled at boot" : "Static configuration enabled at boot");
            return r < 0;
        }
        if (argc == 3 && !strcmp(argv[2], "policy")) {
            int p = gk_dhcp_policy();
            puts(p < 0 ? "Policy unavailable" : p ? "DHCP at boot" : "Static at boot");
            return p < 0;
        }
        if (argc == 3 && !strcmp(argv[2], "start")) {
            int r = gk_dhcp_start();
            puts(r < 0 ? "Could not start DHCP (offline or already active)" : "DHCP started");
            return r < 0;
        }
        if (argc == 3 && !strcmp(argv[2], "stop")) {
            int r = gk_dhcp_stop();
            puts("DHCP stopped; previous configuration restored");
            return r < 0;
        }
        if (argc == 2 || (argc == 3 && !strcmp(argv[2], "status"))) {
            int s = gk_dhcp_status();
            const char *names[] = {"off", "discovering", "requesting", "bound"};
            puts(s >= 0 && s < 4 ? names[s] : "unavailable");
            return s < 0;
        }
        puts("Usage: NETDIAG dhcp [start | stop | status | on | off | policy]");
        return 1;
    }
    if (argc == 1 || (argc == 2 && argv[1][0] == 's' && argv[1][1] == 't'))
        return status();
    if (argc == 2 && argv[1][0] == 's' && argv[1][1] == 'e') {
        if (status()) { puts("NETTEST:FAIL offline"); return 1; }
        gk_net_status_t net;
        if (gk_net_status(&net) < 0 || ping(net.gateway, 2)) {
            puts("NETTEST:FAIL gateway"); return 1;
        }
        int result = ping(0x0a0002feu, 1);
        if (result) puts("NETTEST:FAIL ping");
        return result;
    }
    if (argc == 3 && argv[1][0] == 'p') {
        uint32_t ip;
        if (!parse_ip(argv[2], &ip)) { puts("Invalid IPv4 address"); return 1; }
        return ping(ip, 0);
    }
    if (argc == 3 && argv[1][0] == 'l') {
        uint32_t ip, start = gk_ticks();
        while ((uint32_t)(gk_ticks() - start) < 110u) {
            int32_t r = gk_resolve(argv[2], &ip);
            if (r == 0) { print_ip(ip); puts(""); return 0; }
            if (r != -GK_EAGAIN) { printf("Lookup failed (%d)\n", r); return 1; }
            gk_sleep_ms(100);
        }
        puts("Lookup timed out"); return 1;
    }
    puts("Usage: NETDIAG [status | ping IPv4 | lookup hostname | dhcp]");
    return 1;
}
