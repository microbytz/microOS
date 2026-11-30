#include "tcp.h"
#include "ip.h"
#include "util.h"

#define TCP_OOO_SEGS      4
#define TCP_OOO_SEG_SIZE  1460
#define TCP_UNACKED_SIZE  2920
#define TCP_RETX_MAX      4
#define TCP_RETX_TICKS    18u   // ~1 s between data retransmits (~18.2 Hz PIT)
#define TCP_SYN_RETX_MAX  8
#define TCP_SYN_RETX_TICKS 36u  // ~2 s between SYN retries

typedef struct {
    uint8_t in_use;
    uint32_t seq;
    uint16_t len;
    uint8_t data[TCP_OOO_SEG_SIZE];
} tcp_seg_t;

typedef struct {
    uint8_t in_use;
    uint16_t generation;     // bumps on slot reuse — socket fds carry it
    tcp_state_t state;
    uint32_t remote_ip;
    uint16_t remote_port;
    uint16_t local_port;
    uint32_t iss;
    uint32_t snd_nxt;
    uint32_t rcv_nxt;
    uint8_t rx_buf[TCP_RX_BUF_SIZE];
    uint16_t rx_len;
    tcp_data_callback_t on_data;
    tcp_event_callback_t on_event;
    void* user_data;
    uint8_t syn_retries;    // bounded SYN retransmits — don't retry forever
    uint32_t syn_tick;      // timer_ticks of last SYN retry check
    // Retransmission: a single contiguous run of sent-but-unacked data.
    // Covers the request/response sends this client actually makes.
    uint32_t unacked_seq;
    uint16_t unacked_len;
    uint8_t  unacked[TCP_UNACKED_SIZE];
    uint32_t retx_tick;     // timer_ticks since unacked run last changed/sent
    uint8_t  retx_count;
    uint32_t last_ack;
    uint8_t  dup_acks;
    // Out-of-order receive queue — segments past rcv_nxt wait here for the gap.
    tcp_seg_t ooo[TCP_OOO_SEGS];
} tcp_conn_t;

static tcp_conn_t connections[TCP_MAX_CONNECTIONS];
static uint16_t next_ephemeral_port = 49152;

// Passive listeners — SYNs to a listened local_port accept a connection.
#define TCP_MAX_LISTENERS 4
typedef struct {
    uint8_t  in_use;
    uint16_t local_port;
    tcp_data_callback_t  on_data;
    tcp_event_callback_t on_event;
    void* user_data;
} tcp_listener_t;
static tcp_listener_t listeners[TCP_MAX_LISTENERS];

int tcp_listen(uint16_t local_port, tcp_data_callback_t on_data,
               tcp_event_callback_t on_event, void* user_data) {
    for (int i = 0; i < TCP_MAX_LISTENERS; i++) {
        if (!listeners[i].in_use) {
            listeners[i].in_use = 1;
            listeners[i].local_port = local_port;
            listeners[i].on_data = on_data;
            listeners[i].on_event = on_event;
            listeners[i].user_data = user_data;
            serial_write_string("TCP: listening on port ");
            serial_write_hex(local_port);
            serial_write_string("\r\n");
            return i;
        }
    }
    return -1;
}

void tcp_unlisten(int listener_id) {
    if (listener_id < 0 || listener_id >= TCP_MAX_LISTENERS) return;
    listeners[listener_id].in_use = 0;
}

static tcp_listener_t* tcp_find_listener(uint16_t local_port) {
    for (int i = 0; i < TCP_MAX_LISTENERS; i++) {
        if (listeners[i].in_use && listeners[i].local_port == local_port)
            return &listeners[i];
    }
    return NULL;
}

static tcp_conn_t* tcp_find_conn(uint32_t remote_ip, uint16_t remote_port, uint16_t local_port) {
    for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
        tcp_conn_t* c = &connections[i];
        if (c->in_use && c->remote_ip == remote_ip &&
            c->remote_port == remote_port && c->local_port == local_port) {
            return c;
        }
    }
    return NULL;
}

static tcp_conn_t* tcp_alloc_conn(void) {
    for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
        if (!connections[i].in_use) {
            uint16_t gen = (uint16_t)(connections[i].generation + 1);
            util_memset(&connections[i], 0, sizeof(tcp_conn_t));
            connections[i].in_use = 1;
            connections[i].generation = gen ? gen : 1;
            return &connections[i];
        }
    }
    return NULL;
}

static int tcp_conn_index(tcp_conn_t* c) {
    return (int)(c - connections);
}

static uint16_t tcp_checksum(uint16_t src_port, uint16_t dst_port, uint32_t seq_num, uint32_t ack_num,
                              uint8_t data_offset, uint8_t flags, uint16_t window,
                              uint32_t src_ip, uint32_t dst_ip, const uint8_t* data, uint16_t length) {
    uint8_t pseudo_header[12];
    uint32_t sip = util_htonl(src_ip);
    uint32_t dip = util_htonl(dst_ip);
    memcpy(pseudo_header, &sip, 4);
    memcpy(pseudo_header + 4, &dip, 4);
    pseudo_header[8] = 0;
    pseudo_header[9] = IP_PROTO_TCP;
    uint16_t tcp_len = (uint16_t)((data_offset * 4) + length);
    pseudo_header[10] = (tcp_len >> 8) & 0xFF;
    pseudo_header[11] = tcp_len & 0xFF;

    uint32_t sum = 0;
    uint16_t* pseudo = (uint16_t*)pseudo_header;
    for (int i = 0; i < 6; i++) sum += pseudo[i];
    sum += util_htons(src_port);
    sum += util_htons(dst_port);
    {
        uint32_t seq_be = util_htonl(seq_num);
        uint32_t ack_be = util_htonl(ack_num);
        sum += (seq_be >> 16) & 0xFFFF;
        sum += seq_be & 0xFFFF;
        sum += (ack_be >> 16) & 0xFFFF;
        sum += ack_be & 0xFFFF;
    }
    sum += util_htons((uint16_t)((data_offset << 12) | (uint16_t)flags));
    sum += util_htons(window);

    uint16_t data_words = length / 2;
    const uint16_t* data_ptr = (const uint16_t*)data;
    for (int i = 0; i < data_words; i++) sum += data_ptr[i];
    if (length % 2 == 1) sum += ((uint16_t)data[length - 1]) << 8;

    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)(~sum);
}

static uint16_t tcp_packet_checksum(const uint8_t* tcp_packet, uint16_t tcp_len,
                                    uint32_t src_ip, uint32_t dst_ip) {
    uint32_t sum = 0;

    // IP_ADDR values already have the network-order bytes in their numeric
    // layout. Sum the pseudo-header as 16-bit network-order words; applying
    // htonl here reverses those words and produces an invalid TCP checksum.
    sum += (uint16_t)(src_ip >> 16);
    sum += (uint16_t)(src_ip & 0xFFFF);
    sum += (uint16_t)(dst_ip >> 16);
    sum += (uint16_t)(dst_ip & 0xFFFF);
    sum += IP_PROTO_TCP;
    sum += tcp_len;

    for (uint16_t i = 0; i + 1 < tcp_len; i += 2) {
        sum += ((uint16_t)tcp_packet[i] << 8) | (uint16_t)tcp_packet[i + 1];
    }
    if (tcp_len & 1) {
        sum += (uint16_t)tcp_packet[tcp_len - 1] << 8;
    }

    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

// Transmit at an explicit sequence number — no snd_nxt update, so this is
// also the retransmit path.
static int tcp_xmit_seq(tcp_conn_t* c, uint32_t seq, uint8_t flags,
                        const uint8_t* data, uint16_t length) {
    uint8_t packet[1500];
    tcp_header_t* tcp = (tcp_header_t*)packet;
    uint32_t ack = c->rcv_nxt;

    tcp->src_port = util_htons(c->local_port);
    tcp->dst_port = util_htons(c->remote_port);
    tcp->seq_num = util_htonl(seq);
    tcp->ack_num = util_htonl(ack);
    tcp->data_offset = (5 << 4);
    tcp->flags = flags;
    // Advertise the actual free space in rx_buf — never more.
    tcp->window = util_htons((uint16_t)(TCP_RX_BUF_SIZE - c->rx_len));
    tcp->checksum = 0;
    tcp->urgent = 0;

    if (data && length > 0) {
        if (length > 1400) length = 1400;
        memcpy(packet + sizeof(tcp_header_t), data, length);
    }

    uint32_t our_ip = ip_get_address();
    uint16_t tcp_len = (uint16_t)(sizeof(tcp_header_t) + length);
    tcp->checksum = 0;
    tcp->checksum = util_htons(tcp_packet_checksum(packet, tcp_len, our_ip, c->remote_ip));

    int total = (int)tcp_len;
    ip_send_packet(c->remote_ip, IP_PROTO_TCP, packet, (uint16_t)total);
    return total;
}

static int tcp_xmit(tcp_conn_t* c, uint8_t flags, const uint8_t* data, uint16_t length) {
    uint32_t seq = (flags & TCP_FLAG_SYN) ? c->iss : c->snd_nxt;
    if (data && length > 1400) length = 1400;
    int r = tcp_xmit_seq(c, seq, flags, data, length);
    if (r < 0) return r;

    if (length > 0) {
        c->snd_nxt += length;
        // Track the unacked run for retransmission. Append when contiguous;
        // otherwise (non-contiguous or full) the tail is simply not covered —
        // the common single-request case is fully covered either way.
        if (c->unacked_len == 0) {
            c->unacked_seq = seq;
            c->unacked_len = (uint16_t)((length > sizeof(c->unacked)) ? sizeof(c->unacked) : length);
            memcpy(c->unacked, data, c->unacked_len);
            {
                extern volatile uint32_t timer_ticks;
                c->retx_tick = timer_ticks;
            }
        } else if (seq == c->unacked_seq + c->unacked_len &&
                   c->unacked_len + length <= sizeof(c->unacked)) {
            memcpy(c->unacked + c->unacked_len, data, length);
            c->unacked_len += length;
        }
    }
    return r;
}

void tcp_init(void) {
    util_memset(connections, 0, sizeof(connections));
    serial_write_string("TCP: Initialized\r\n");
}

void tcp_poll(void) {
    extern volatile uint32_t timer_ticks;

    for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
        tcp_conn_t* c = &connections[i];
        if (!c->in_use) continue;
        // Pace retries on real time (~18.2 Hz PIT), not poll-call count —
        // the main loop runs thousands of times a second, so call-count
        // budgets burned out in well under a tick.
        if (c->state == TCP_SYN_SENT &&
            (uint32_t)(timer_ticks - c->syn_tick) >= TCP_SYN_RETX_TICKS) {
            c->syn_tick = timer_ticks;
            if (++c->syn_retries > TCP_SYN_RETX_MAX) {
                c->in_use = 0;
                c->state = TCP_CLOSED;
                if (c->on_event) c->on_event(i, TCP_EVENT_REFUSED, c->user_data);
                continue;
            }
            tcp_xmit(c, TCP_FLAG_SYN, NULL, 0);
        }

        // A CLOSE_WAIT conn whose rx_buf is fully drained is dead — free it
        // so tcp_conn_from_tag fails and recv() reports EOF.
        if (c->state == TCP_CLOSE_WAIT && c->rx_len == 0) {
            c->in_use = 0;
            c->state = TCP_CLOSED;
            continue;
        }

        // Retransmit un-ACKed data after a timeout; give up past the cap.
        if (c->state == TCP_ESTABLISHED && c->unacked_len > 0 &&
            (uint32_t)(timer_ticks - c->retx_tick) >= TCP_RETX_TICKS) {
            c->retx_tick = timer_ticks;
            if (++c->retx_count > TCP_RETX_MAX) {
                c->in_use = 0;
                c->state = TCP_CLOSED;
                if (c->on_event) c->on_event(i, TCP_EVENT_ERROR, c->user_data);
                continue;
            }
            tcp_xmit_seq(c, c->unacked_seq,
                         TCP_FLAG_ACK | TCP_FLAG_PSH,
                         c->unacked, c->unacked_len);
        }
    }
}

int tcp_connect(uint32_t dest_ip, uint16_t dest_port, tcp_data_callback_t on_data,
                tcp_event_callback_t on_event, void* user_data) {
    tcp_conn_t* c = tcp_alloc_conn();
    if (!c) return -1;

    c->remote_ip = dest_ip;
    c->remote_port = dest_port;
    c->local_port = next_ephemeral_port++;
    if (next_ephemeral_port < 49152) next_ephemeral_port = 49152;
    c->iss = 1000 + (uint32_t)(c->local_port & 0x0FFFu);
    c->snd_nxt = c->iss + 1;
    c->rcv_nxt = 0;
    {
        extern volatile uint32_t timer_ticks;
        c->syn_tick = timer_ticks;
    }
    c->state = TCP_SYN_SENT;
    c->on_data = on_data;
    c->on_event = on_event;
    c->user_data = user_data;

    serial_write_string("TCP: SYN to ");
    serial_write_hex(dest_ip);
    serial_write_string(":");
    serial_write_hex(dest_port);
    serial_write_string("\r\n");

    tcp_xmit(c, TCP_FLAG_SYN, NULL, 0);
    return tcp_conn_index(c);
}

int tcp_send(int conn_id, const uint8_t* data, uint16_t length) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return -1;
    tcp_conn_t* c = &connections[conn_id];
    if (!c->in_use || c->state != TCP_ESTABLISHED) return -1;
    return tcp_xmit(c, TCP_FLAG_ACK | TCP_FLAG_PSH, data, length);
}

void tcp_close(int conn_id) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return;
    tcp_conn_t* c = &connections[conn_id];
    if (!c->in_use) return;
    if (c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT) {
        tcp_xmit(c, TCP_FLAG_FIN | TCP_FLAG_ACK, NULL, 0);
        c->state = TCP_FIN_WAIT;
    }
    c->in_use = 0;
    if (c->on_event) c->on_event(conn_id, TCP_EVENT_CLOSED, c->user_data);
}

int tcp_is_connected(int conn_id) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return 0;
    return connections[conn_id].in_use && connections[conn_id].state == TCP_ESTABLISHED;
}

// Socket-API support: drain the buffered receive stream directly (no
// callback registered — rx_buf accumulates until recv() consumes it, and
// the advertised window shrinks accordingly via c->rx_len).
int tcp_recv(int conn_id, uint8_t* buf, uint16_t len) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return -1;
    tcp_conn_t* c = &connections[conn_id];
    if (!c->in_use) return -1;
    uint16_t n = (c->rx_len < len) ? c->rx_len : len;
    if (n) {
        memcpy(buf, c->rx_buf, n);
        memmove(c->rx_buf, c->rx_buf + n, c->rx_len - n);
        c->rx_len -= n;
    }
    return n;
}

int tcp_conn_state(int conn_id) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return -1;
    tcp_conn_t* c = &connections[conn_id];
    return c->in_use ? (int)c->state : -1;
}

int tcp_rx_pending(int conn_id) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return 0;
    tcp_conn_t* c = &connections[conn_id];
    return c->in_use ? (int)c->rx_len : 0;
}

int tcp_conn_addrs(int conn_id, uint32_t* remote_ip, uint16_t* remote_port,
                   uint16_t* local_port) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return -1;
    tcp_conn_t* c = &connections[conn_id];
    if (!c->in_use) return -1;
    if (remote_ip) *remote_ip = c->remote_ip;
    if (remote_port) *remote_port = c->remote_port;
    if (local_port) *local_port = c->local_port;
    return 0;
}

void tcp_set_callbacks(int conn_id, tcp_data_callback_t on_data,
                       tcp_event_callback_t on_event, void* user_data) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return;
    tcp_conn_t* c = &connections[conn_id];
    if (!c->in_use) return;
    c->on_data = on_data;
    c->on_event = on_event;
    c->user_data = user_data;
}

// Generation-tagged handle for socket fds: (generation << 16) | (conn_id + 1).
// The high bits reject fds whose conn slot was closed and reallocated.
uint32_t tcp_conn_tag(int conn_id) {
    if (conn_id < 0 || conn_id >= TCP_MAX_CONNECTIONS) return 0;
    tcp_conn_t* c = &connections[conn_id];
    if (!c->in_use) return 0;
    return ((uint32_t)c->generation << 16) | (uint32_t)(conn_id + 1);
}

int tcp_conn_from_tag(uint32_t tag) {
    int id = (int)(tag & 0xFFFF) - 1;
    if (id < 0 || id >= TCP_MAX_CONNECTIONS) return -1;
    tcp_conn_t* c = &connections[id];
    if (!c->in_use || c->generation != (uint16_t)(tag >> 16)) return -1;
    return id;
}

void tcp_icmp_unreachable(uint32_t remote_ip, uint16_t remote_port, uint16_t local_port) {
    tcp_conn_t* c = tcp_find_conn(remote_ip, remote_port, local_port);
    if (!c) {
        for (int i = 0; i < TCP_MAX_CONNECTIONS; i++) {
            tcp_conn_t* p = &connections[i];
            if (p->in_use && p->state == TCP_SYN_SENT && p->remote_ip == remote_ip) {
                c = p;
                break;
            }
        }
    }
    if (!c) return;
    serial_write_string("TCP: unreachable for conn port ");
    serial_write_hex(local_port);
    serial_write_string("\r\n");
    tcp_state_t prev_state = c->state;
    c->in_use = 0;
    c->state = TCP_CLOSED;
    if (c->on_event) {
        int evt = (prev_state == TCP_SYN_SENT) ? TCP_EVENT_REFUSED : TCP_EVENT_ERROR;
        c->on_event(tcp_conn_index(c), evt, c->user_data);
    }
}

void tcp_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip) {
    if (length < sizeof(tcp_header_t)) return;

    tcp_header_t* tcp = (tcp_header_t*)data;
    uint16_t src_port = util_ntohs(tcp->src_port);
    uint16_t dst_port = util_ntohs(tcp->dst_port);
    uint32_t seq_num = util_ntohl(tcp->seq_num);
    uint32_t ack_num = util_ntohl(tcp->ack_num);
    uint8_t flags = tcp->flags;
    uint8_t data_offset = (tcp->data_offset >> 4);
    uint16_t header_length = data_offset * 4;
    // Reject malformed data offsets — below the fixed header or past the packet.
    if (header_length < sizeof(tcp_header_t) || header_length > length) return;

    // Verify the TCP checksum (segment + pseudo-header); a corrupted segment
    // must never reach the receive stream.
    if (tcp_packet_checksum(data, length, source_ip, ip_get_address()) != 0) {
        serial_write_string("TCP: RX checksum fail\r\n");
        return;
    }

    tcp_conn_t* c = tcp_find_conn(source_ip, src_port, dst_port);
    if (!c) {
        // No existing connection — a SYN to a listened port accepts.
        if ((flags & TCP_FLAG_SYN) && !(flags & TCP_FLAG_RST)) {
            tcp_listener_t* l = tcp_find_listener(dst_port);
            if (!l) return;
            c = tcp_alloc_conn();
            if (!c) return;
            c->remote_ip = source_ip;
            c->remote_port = src_port;
            c->local_port = dst_port;
            c->iss = 2000 + (uint32_t)(dst_port & 0x0FFFu);
            c->snd_nxt = c->iss + 1;
            c->rcv_nxt = seq_num + 1;
            c->state = TCP_ESTABLISHED;
            c->on_data = l->on_data;
            c->on_event = l->on_event;
            c->user_data = l->user_data;
            serial_write_string("TCP: accepted connection from ");
            serial_write_hex(source_ip);
            serial_write_string("\r\n");
            tcp_xmit_seq(c, c->iss, TCP_FLAG_SYN | TCP_FLAG_ACK, NULL, 0);
            if (c->on_event) c->on_event(tcp_conn_index(c), TCP_EVENT_CONNECTED, c->user_data);
        }
        return;
    }

    if (flags & TCP_FLAG_RST) {
        tcp_state_t prev_state = c->state;
        c->in_use = 0;
        c->state = TCP_CLOSED;
        if (c->on_event) {
            int evt = (prev_state == TCP_SYN_SENT) ? TCP_EVENT_REFUSED : TCP_EVENT_ERROR;
            c->on_event(tcp_conn_index(c), evt, c->user_data);
        }
        return;
    }

    if (c->state == TCP_SYN_SENT && (flags & TCP_FLAG_SYN) && (flags & TCP_FLAG_ACK)) {
        // The ACK must cover our SYN — anything else isn't answering us.
        if (ack_num != c->iss + 1) return;
        c->rcv_nxt = seq_num + 1;
        c->snd_nxt = ack_num;
        c->state = TCP_ESTABLISHED;
        serial_write_string("TCP: Connected\r\n");
        tcp_xmit(c, TCP_FLAG_ACK, NULL, 0);
        if (c->on_event) c->on_event(tcp_conn_index(c), TCP_EVENT_CONNECTED, c->user_data);
    } else if (c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT) {
        if (flags & TCP_FLAG_ACK) {
            // Advance the unacked run: bytes the peer has cumulatively
            // acknowledged leave the retransmit buffer.
            if ((int32_t)(ack_num - c->unacked_seq) > 0 && c->unacked_len > 0) {
                uint32_t covered = ack_num - c->unacked_seq;
                if (covered >= c->unacked_len) {
                    c->unacked_len = 0;
                } else {
                    memmove(c->unacked, c->unacked + covered,
                            (uint32_t)c->unacked_len - covered);
                    c->unacked_len -= (uint16_t)covered;
                    c->unacked_seq = ack_num;
                }
                c->retx_count = 0;
                {
                    extern volatile uint32_t timer_ticks;
                    c->retx_tick = timer_ticks;
                }
                c->dup_acks = 0;
            }
            // Fast retransmit on 3+ duplicate ACKs of the same edge.
            if (c->unacked_len > 0 && ack_num == c->last_ack) {
                if (++c->dup_acks >= 3) {
                    c->dup_acks = 0;
                    tcp_xmit_seq(c, c->unacked_seq,
                                 TCP_FLAG_ACK | TCP_FLAG_PSH,
                                 c->unacked, c->unacked_len);
                }
            }
            c->last_ack = ack_num;
        }
        if (length > header_length) {
            uint16_t payload_length = (uint16_t)(length - header_length);
            const uint8_t* payload = data + header_length;
            // Partially-overlapping segment (retransmit straddling our ACK
            // point): keep the new tail instead of dropping the whole frame.
            if (seq_num < c->rcv_nxt &&
                (uint32_t)seq_num + payload_length > c->rcv_nxt) {
                uint32_t skip = c->rcv_nxt - seq_num;
                payload += skip;
                payload_length -= (uint16_t)skip;
                seq_num = c->rcv_nxt;
            }
            if (seq_num == c->rcv_nxt) {
                // Acknowledge only what we can actually buffer — advancing
                // rcv_nxt past unbuffered bytes ACKs data we dropped, and
                // the peer never resends it.
                uint16_t space = (uint16_t)(TCP_RX_BUF_SIZE - c->rx_len);
                uint16_t accepted = (payload_length < space) ? payload_length : space;
                if (accepted > 0) {
                    memcpy(c->rx_buf + c->rx_len, payload, accepted);
                    c->rx_len += accepted;
                }
                c->rcv_nxt = seq_num + accepted;
                if (c->on_data && c->rx_len > 0) {
                    c->on_data(tcp_conn_index(c), c->rx_buf, c->rx_len, c->user_data);
                    c->rx_len = 0;
                }
            } else if ((uint32_t)seq_num + payload_length <= c->rcv_nxt) {
                /* duplicate segment */
            } else if ((uint32_t)(seq_num - c->rcv_nxt) > 65535u) {
                /* absurd gap — drop rather than burn an OOO slot */
            } else {
                // Out-of-order: buffer the segment; it merges once the gap
                // ahead of it arrives.
                int slot = -1;
                for (int s = 0; s < TCP_OOO_SEGS; s++) {
                    if (!c->ooo[s].in_use && slot < 0) slot = s;
                    if (c->ooo[s].in_use && c->ooo[s].seq == seq_num) { slot = -1; break; }
                }
                if (slot >= 0) {
                    c->ooo[slot].in_use = 1;
                    c->ooo[slot].seq = seq_num;
                    c->ooo[slot].len = (payload_length > TCP_OOO_SEG_SIZE)
                                       ? TCP_OOO_SEG_SIZE : payload_length;
                    memcpy(c->ooo[slot].data, payload, c->ooo[slot].len);
                }
            }
            // Merge any buffered segments now contiguous with rcv_nxt.
            for (int again = 1; again;) {
                again = 0;
                for (int s = 0; s < TCP_OOO_SEGS; s++) {
                    tcp_seg_t* sg = &c->ooo[s];
                    if (!sg->in_use) continue;
                    if (sg->seq < c->rcv_nxt &&
                        (uint32_t)sg->seq + sg->len > c->rcv_nxt) {
                        uint32_t skip = c->rcv_nxt - sg->seq;
                        memmove(sg->data, sg->data + skip, (uint32_t)sg->len - skip);
                        sg->len -= (uint16_t)skip;
                        sg->seq = c->rcv_nxt;
                    }
                    if (sg->seq == c->rcv_nxt) {
                        uint16_t space = (uint16_t)(TCP_RX_BUF_SIZE - c->rx_len);
                        uint16_t dl = (sg->len < space) ? sg->len : space;
                        if (dl == 0) break;   // rx_buf full — stop merging
                        memcpy(c->rx_buf + c->rx_len, sg->data, dl);
                        c->rx_len += dl;
                        c->rcv_nxt += dl;
                        if (dl == sg->len) {
                            sg->in_use = 0;
                        } else {
                            // Partial merge — shrink the slot, retry later.
                            memmove(sg->data, sg->data + dl, (uint32_t)sg->len - dl);
                            sg->len -= dl;
                            sg->seq += dl;
                        }
                        if (c->on_data && c->rx_len > 0) {
                            c->on_data(tcp_conn_index(c), c->rx_buf, c->rx_len, c->user_data);
                            c->rx_len = 0;
                        }
                        again = 1;
                    }
                }
            }
            tcp_xmit(c, TCP_FLAG_ACK, NULL, 0);
        } else if (flags & (TCP_FLAG_FIN | TCP_FLAG_SYN | TCP_FLAG_RST)) {
            tcp_xmit(c, TCP_FLAG_ACK, NULL, 0);
        }
        if (flags & TCP_FLAG_FIN) {
            // Only accept an in-order FIN — it consumes exactly one sequence
            // number at the current edge.
            uint32_t fin_seq = seq_num +
                ((length > header_length) ? (uint32_t)(length - header_length) : 0);
            if (fin_seq == c->rcv_nxt) {
                c->rcv_nxt += 1;
                tcp_xmit(c, TCP_FLAG_ACK, NULL, 0);
                c->state = TCP_CLOSE_WAIT;
                // Keep in_use: rx_buf may still hold unread body data. The
                // reader drains it; tcp_poll reaps the slot once empty so
                // recv() reports EOF instead of losing the tail bytes.
                if (c->on_event) c->on_event(tcp_conn_index(c), TCP_EVENT_CLOSED, c->user_data);
            }
        }
    }
}
