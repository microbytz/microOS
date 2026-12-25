#ifndef NETWORK_H
#define NETWORK_H

#include <stdint.h>

#define IP_ADDR(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | ((uint32_t)(d)))

#define NET_IP_DEFAULT      IP_ADDR(10, 0, 2, 15)
#define NET_GATEWAY_DEFAULT IP_ADDR(10, 0, 2, 2)
#define NET_DNS_DEFAULT     IP_ADDR(10, 0, 2, 3)

typedef struct {
    uint32_t ip;
    uint32_t gateway;
    uint32_t dns;
    uint32_t netmask;
} network_config_t;

uint8_t* network_nic_mac(void);
void network_nic_send(const uint8_t* data, uint16_t len);
int  network_init(void);
void network_poll(void);
int  network_is_ready(void);

void network_get_config(network_config_t* cfg);
void network_set_config(const network_config_t* cfg);
void network_apply_config(void);

void network_format_ip(uint32_t ip, char* buf, int buflen);
int  network_parse_ip(const char* s, uint32_t* out);

int  network_ping(uint32_t dest_ip);
int  network_ping_pending(void);
void network_ping_clear(void);
int  network_get_ping_status(void);
void network_clear_ping_status(void);

#define NET_PING_IDLE     0
#define NET_PING_WAITING  1
#define NET_PING_SUCCESS  2
#define NET_PING_TIMEOUT  3

uint32_t network_ping_elapsed(void);
int network_ping_diagnostic(uint32_t dest_ip);
int network_ping_is_diagnostic(void);

#endif
