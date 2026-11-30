#ifndef TCP_H
#define TCP_H

#include <stdint.h>

#define TCP_FLAG_FIN 0x01
#define TCP_FLAG_SYN 0x02
#define TCP_FLAG_RST 0x04
#define TCP_FLAG_PSH 0x08
#define TCP_FLAG_ACK 0x10
#define TCP_FLAG_URG 0x20

#define TCP_MAX_CONNECTIONS 8
#define TCP_RX_BUF_SIZE     8192

typedef struct {
    uint16_t src_port;
    uint16_t dst_port;
    uint32_t seq_num;
    uint32_t ack_num;
    uint8_t  data_offset;
    uint8_t  flags;
    uint16_t window;
    uint16_t checksum;
    uint16_t urgent;
} __attribute__((packed)) tcp_header_t;

typedef enum {
    TCP_CLOSED,
    TCP_SYN_SENT,
    TCP_ESTABLISHED,
    TCP_FIN_WAIT,
    TCP_CLOSE_WAIT
} tcp_state_t;

typedef void (*tcp_data_callback_t)(int conn_id, const uint8_t* data, uint16_t length, void* user_data);
typedef void (*tcp_event_callback_t)(int conn_id, int event, void* user_data);

#define TCP_EVENT_CONNECTED 1
#define TCP_EVENT_CLOSED    2
#define TCP_EVENT_ERROR     3
#define TCP_EVENT_REFUSED   4

void tcp_init(void);
void tcp_poll(void);

int tcp_connect(uint32_t dest_ip, uint16_t dest_port, tcp_data_callback_t on_data,
                tcp_event_callback_t on_event, void* user_data);
// Passive side: SYNs to local_port accept a connection (returns listener id).
int  tcp_listen(uint16_t local_port, tcp_data_callback_t on_data,
                tcp_event_callback_t on_event, void* user_data);
void tcp_unlisten(int listener_id);
int tcp_send(int conn_id, const uint8_t* data, uint16_t length);
void tcp_close(int conn_id);
int tcp_is_connected(int conn_id);
// Socket-API path: conn created with NULL callbacks keeps rx_buf buffered.
int tcp_recv(int conn_id, uint8_t* buf, uint16_t len);
int tcp_conn_state(int conn_id);
int tcp_rx_pending(int conn_id);
int tcp_conn_addrs(int conn_id, uint32_t* remote_ip, uint16_t* remote_port,
                   uint16_t* local_port);
// Swap a conn's dispatch callbacks post-connect (e.g. upgrading to TLS).
void tcp_set_callbacks(int conn_id, tcp_data_callback_t on_data,
                       tcp_event_callback_t on_event, void* user_data);
uint32_t tcp_conn_tag(int conn_id);
int tcp_conn_from_tag(uint32_t tag);

void tcp_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip);
void tcp_icmp_unreachable(uint32_t remote_ip, uint16_t remote_port, uint16_t local_port);

#endif
