#include "ethernet.h"
#include "network.h"
#include "util.h"

#define ETH_MAX_HANDLERS 8

typedef struct {
    uint16_t ethertype;
    ethernet_protocol_handler handler;
} eth_handler_entry_t;

static mac_addr_t our_mac;
static eth_handler_entry_t handlers[ETH_MAX_HANDLERS];
static int handler_count;
static uint32_t rx_frames, tx_frames, rx_bytes, tx_bytes;
void ethernet_get_counters(uint32_t* rf, uint32_t* tf, uint32_t* rb, uint32_t* tb) {
    *rf = rx_frames; *tf = tx_frames; *rb = rx_bytes; *tb = tx_bytes;
}

void ethernet_init(void) {
    handler_count = 0;
    rx_frames = tx_frames = rx_bytes = tx_bytes = 0;
    for (int i = 0; i < ETH_MAX_HANDLERS; i++) {
        handlers[i].ethertype = 0;
        handlers[i].handler = NULL;
    }

    uint8_t* rtl_mac = network_nic_mac();
    if (rtl_mac) {
        for (int i = 0; i < 6; i++) {
            our_mac.bytes[i] = rtl_mac[i];
        }
    }

    serial_write_string("Ethernet: Initialized with MAC ");
    for (int i = 0; i < 6; i++) {
        serial_write_hex(our_mac.bytes[i]);
        if (i < 5) serial_write_string(":");
    }
    serial_write_string("\r\n");
}

void ethernet_set_mac(const mac_addr_t* mac) {
    if (mac) {
        for (int i = 0; i < 6; i++) {
            our_mac.bytes[i] = mac->bytes[i];
        }
    }
}

const mac_addr_t* ethernet_get_mac(void) {
    return &our_mac;
}

int ethernet_compare_mac(const mac_addr_t* a, const mac_addr_t* b) {
    if (!a || !b) return 0;
    for (int i = 0; i < 6; i++) {
        if (a->bytes[i] != b->bytes[i]) return 0;
    }
    return 1;
}

void ethernet_copy_mac(mac_addr_t* dst, const mac_addr_t* src) {
    if (dst && src) {
        for (int i = 0; i < 6; i++) {
            dst->bytes[i] = src->bytes[i];
        }
    }
}

void ethernet_register_handler(uint16_t ethertype, ethernet_protocol_handler handler) {
    for (int i = 0; i < handler_count; i++) {
        if (handlers[i].ethertype == ethertype) {
            handlers[i].handler = handler;
            return;
        }
    }
    if (handler_count < ETH_MAX_HANDLERS) {
        handlers[handler_count].ethertype = ethertype;
        handlers[handler_count].handler = handler;
        handler_count++;
    }
}

static ethernet_protocol_handler ethernet_find_handler(uint16_t ethertype) {
    for (int i = 0; i < handler_count; i++) {
        if (handlers[i].ethertype == ethertype) return handlers[i].handler;
    }
    return NULL;
}

int ethernet_send_frame(const mac_addr_t* dst, uint16_t ethertype, const uint8_t* data, uint16_t length) {
    if (length > ETHERNET_MTU) {
        serial_write_string("Ethernet: Frame too large\r\n");
        return -1;
    }

    uint8_t frame[ETHERNET_MAX_FRAME];
    ethernet_header_t* header = (ethernet_header_t*)frame;

    if (dst) {
        ethernet_copy_mac(&header->dst_mac, dst);
    } else {
        mac_addr_t broadcast = MAC_BROADCAST;
        ethernet_copy_mac(&header->dst_mac, &broadcast);
    }

    ethernet_copy_mac(&header->src_mac, &our_mac);
    header->ethertype = util_htons(ethertype);

    if (data && length > 0) {
        memcpy(frame + ETHERNET_HEADER_SIZE, data, length);
    }

    uint16_t total_length = ETHERNET_HEADER_SIZE + length;
    // Ethernet requires minimum 60-byte frame (without CRC)
    if (total_length < 60) {
        util_memset(frame + total_length, 0, 60 - total_length);
        total_length = 60;
    }

    network_nic_send(frame, total_length);
    tx_frames++;
    tx_bytes += total_length;
    return total_length;
}

void ethernet_receive_frame(const uint8_t* frame, uint16_t length) {
    if (length < ETHERNET_HEADER_SIZE) return;

    ethernet_header_t* header = (ethernet_header_t*)frame;
    mac_addr_t broadcast = MAC_BROADCAST;
    if (!ethernet_compare_mac(&header->dst_mac, &our_mac) &&
        !ethernet_compare_mac(&header->dst_mac, &broadcast)) {
        return;
    }

    rx_frames++;
    rx_bytes += length;
    uint16_t ethertype = util_ntohs(header->ethertype);
    ethernet_protocol_handler handler = ethernet_find_handler(ethertype);
    if (handler) {
        uint8_t* payload = (uint8_t*)(frame + ETHERNET_HEADER_SIZE);
        uint16_t payload_length = length - ETHERNET_HEADER_SIZE;
        handler(payload, payload_length);
    }
}
