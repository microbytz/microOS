#include "tls.h"
#include "tcp.h"
#include "util.h"
#include "bearssl.h"

#include "trust_anchors.generated.c"

#define TLS_IO_BUFFER_SIZE 35000
#define TLS_MAX_RECORD_FRAGMENT 1400

typedef struct {
    br_ssl_client_context client;
    br_x509_minimal_context x509;
    uint8_t io_buffer[TLS_IO_BUFFER_SIZE];
    uint8_t seed[32];
    int conn_id;
    uint32_t dest_ip;
    uint16_t port;
    uint8_t active;
    uint8_t established;
    uint8_t notified;
    int last_error;
    char status[64];
    tls_data_callback_t on_data;
    tls_event_callback_t on_event;
    void* user_data;
} tls_session_t;

static tls_session_t tls_session;

br_prng_seeder br_prng_seeder_system(const char** name) {
    if (name) *name = "Gemini OS RDRAND";
    return 0;
}

static void tls_set_status(const char* message) {
    int i = 0;
    if (!message) message = "TLS error";
    while (message[i] && i < (int)sizeof(tls_session.status) - 1) {
        tls_session.status[i] = message[i];
        i++;
    }
    tls_session.status[i] = '\0';
}

static int tls_cpu_has_rdrand(void) {
    uint32_t eax, ebx, ecx, edx;
    __asm__ volatile("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
    (void)eax;
    (void)ebx;
    (void)edx;
    return (ecx & (1u << 30)) != 0;
}

static int tls_rdrand32(uint32_t* value) {
    uint8_t ok;
    uint32_t out;
    if (!value) return 0;
    __asm__ volatile(".byte 0x0f, 0xc7, 0xf0; setc %1"
                     : "=a"(out), "=qm"(ok) : : "cc");
    if (!ok) return 0;
    *value = out;
    return 1;
}

static uint32_t tls_rdtsc(void) {
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return lo ^ hi;
}

static int tls_seed_rng(void) {
    extern volatile uint32_t timer_ticks;
    int have_rdrand = tls_cpu_has_rdrand();
    for (int i = 0; i < 8; i++) {
        uint32_t value = 0;
        if (have_rdrand) {
            for (int tries = 0; tries < 8 && !tls_rdrand32(&value); tries++) {
            }
        }
        uint32_t acc = tls_rdtsc() ^ timer_ticks;
        for (int s = 0; s < 16; s++) {
            volatile uint32_t spin = 1u + (acc & 0x1F);
            while (spin--) { }
            acc = (acc << 5) ^ (acc >> 7) ^ tls_rdtsc();
        }
        value ^= acc;
        tls_session.seed[i * 4] = (uint8_t)(value >> 24);
        tls_session.seed[i * 4 + 1] = (uint8_t)(value >> 16);
        tls_session.seed[i * 4 + 2] = (uint8_t)(value >> 8);
        tls_session.seed[i * 4 + 3] = (uint8_t)value;
    }
    if (!have_rdrand) {
        serial_write_string("TLS: RDRAND absent, seeding from timing jitter\r\n");
    }
    return 1;
}

static uint32_t tls_days_since_epoch(uint32_t year, uint32_t month, uint32_t day) {
    uint32_t days = 0;
    for (uint32_t y = 1970; y < year; y++) {
        days += ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0)) ? 366 : 365;
    }
    static const uint16_t month_days[] = { 31, 28, 31, 30, 31, 30,
                                           31, 31, 30, 31, 30, 31 };
    for (uint32_t m = 1; m < month && m <= 12; m++) {
        days += month_days[m - 1];
        if (m == 2 && ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0))) days++;
    }
    return days + (day ? day - 1 : 0);
}

static void tls_set_current_time(void) {
    uint8_t day = 0, month = 0, year = 0;
    uint8_t hour = 0, minute = 0, second = 0, is_pm = 0;
    for (int tries = 0; tries < 4; tries++) {
        rtc_get_date(&day, &month, &year);
        rtc_get_time(&hour, &minute, &second, &is_pm);
        if (day >= 1 && day <= 31 && month >= 1 && month <= 12) break;
    }
    (void)is_pm;
    uint32_t full_year = (year < 70) ? (uint32_t)year + 2000u : (uint32_t)year + 1900u;
    serial_write_string("TLS: RTC ");
    serial_write_hex(day);
    serial_write_string("/");
    serial_write_hex(month);
    serial_write_string("/");
    serial_write_hex(full_year);
    serial_write_string("\r\n");
    if (month < 1 || month > 12 || day < 1 || day > 31 || full_year < 1970) {
        serial_write_string("TLS: RTC date invalid, cert time check skipped\r\n");
        return;
    }
    br_x509_minimal_set_time(&tls_session.x509,
        tls_days_since_epoch(full_year, month, day) + 719528u,
        (uint32_t)hour * 3600u + (uint32_t)minute * 60u + second);
}

static void tls_notify(int event) {
    if (tls_session.on_event) tls_session.on_event(event, tls_session.user_data);
}

static void tls_fail(const char* message) {
    if (!tls_session.active) return;
    tls_session.active = 0;
    tls_session.established = 0;
    tls_set_status(message);
    serial_write_string("TLS: ");
    serial_write_string(tls_session.status);
    serial_write_string(" err=0x");
    serial_write_hex((uint32_t)tls_session.last_error);
    serial_write_string("\r\n");
    if (!tls_session.notified) {
        tls_session.notified = 1;
        tls_notify(TLS_EVENT_ERROR);
    }
}

static const char* tls_error_message(int error) {
    switch (error) {
        case BR_ERR_BAD_VERSION: return "TLS protocol version rejected";
        case BR_ERR_BAD_CIPHER_SUITE: return "TLS cipher suite rejected";
        case BR_ERR_BAD_HANDSHAKE: return "TLS handshake malformed";
        case BR_ERR_BAD_MAC: return "TLS record authentication failed";
        case BR_ERR_NO_RANDOM: return "TLS entropy unavailable";
        case BR_ERR_X509_NOT_TRUSTED: return "TLS certificate is not trusted";
        case BR_ERR_X509_EXPIRED: return "TLS certificate expired";
        case BR_ERR_X509_BAD_SERVER_NAME: return "TLS hostname mismatch";
        case BR_ERR_X509_BAD_SIGNATURE: return "TLS certificate signature invalid";
        default: return "TLS handshake failed";
    }
}

static int tls_drive(void) {
    while (tls_session.active) {
        unsigned state = br_ssl_engine_current_state(&tls_session.client.eng);
        if (state & BR_SSL_CLOSED) {
            tls_session.last_error = br_ssl_engine_last_error(&tls_session.client.eng);
            if (tls_session.last_error != BR_ERR_OK) {
                tls_fail(tls_error_message(tls_session.last_error));
            } else {
                tls_session.active = 0;
                tls_session.established = 0;
                tls_set_status("TLS closed");
                if (!tls_session.notified) {
                    tls_session.notified = 1;
                    tls_notify(TLS_EVENT_CLOSED);
                }
            }
            return -1;
        }

        if (state & BR_SSL_SENDREC) {
            size_t length = 0;
            unsigned char* record = br_ssl_engine_sendrec_buf(&tls_session.client.eng, &length);
            if (!record || length == 0) return 0;
            if (length > TLS_MAX_RECORD_FRAGMENT) length = TLS_MAX_RECORD_FRAGMENT;
            if (tcp_send(tls_session.conn_id, record, (uint16_t)length) < 0) {
                tls_fail("TLS transport send failed");
                return -1;
            }
            br_ssl_engine_sendrec_ack(&tls_session.client.eng, length);
            continue;
        }

        if (state & (BR_SSL_SENDAPP | BR_SSL_RECVAPP)) {
            if (!tls_session.established) {
                tls_session.established = 1;
                tls_set_status("TLS established");
                serial_write_string("TLS: established\r\n");
                if (!tls_session.notified) {
                    tls_session.notified = 1;
                    tls_notify(TLS_EVENT_ESTABLISHED);
                }
            }
            if (state & BR_SSL_RECVAPP) {
                size_t length = 0;
                unsigned char* data = br_ssl_engine_recvapp_buf(&tls_session.client.eng, &length);
                if (data && length > 0) {
                    if (length > 0xFFFFu) length = 0xFFFFu;
                    if (tls_session.on_data) {
                        tls_session.on_data(data, (uint16_t)length, tls_session.user_data);
                    }
                    br_ssl_engine_recvapp_ack(&tls_session.client.eng, length);
                    continue;
                }
            }
            return 0;
        }

        if (state & BR_SSL_RECVREC) return 0;
        return 0;
    }
    return -1;
}

void tls_init(void) {
    util_memset(&tls_session, 0, sizeof(tls_session));
    tls_session.conn_id = -1;
    tls_set_status("TLS ready");
    serial_write_string("TLS: BearSSL client ready\r\n");
}

int tls_connect(const char* hostname, uint32_t ip, uint16_t port, int tcp_conn_id,
                tls_data_callback_t on_data, tls_event_callback_t on_event, void* user_data) {
    if (!hostname || !hostname[0] || tcp_conn_id < 0) return -1;
    if (tls_session.active) return -1;

    util_memset(&tls_session, 0, sizeof(tls_session));
    tls_session.conn_id = tcp_conn_id;
    tls_session.dest_ip = ip;
    tls_session.port = port;
    tls_session.on_data = on_data;
    tls_session.on_event = on_event;
    tls_session.user_data = user_data;
    tls_set_status("Starting TLS...");

    if (!tls_seed_rng()) {
        tls_set_status("TLS entropy unavailable");
        return -1;
    }

    br_ssl_client_init_full(&tls_session.client, &tls_session.x509, TAs, TAs_NUM);
    br_ssl_engine_set_versions(&tls_session.client.eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_inject_entropy(&tls_session.client.eng,
                                 tls_session.seed, sizeof(tls_session.seed));
    tls_set_current_time();
    br_ssl_engine_set_buffer(&tls_session.client.eng, tls_session.io_buffer,
                             sizeof(tls_session.io_buffer), 1);
    if (!br_ssl_client_reset(&tls_session.client, hostname, 0)) {
        tls_session.last_error = br_ssl_engine_last_error(&tls_session.client.eng);
        tls_set_status(tls_error_message(tls_session.last_error));
        serial_write_string("TLS: reset failed err=0x");
        serial_write_hex((uint32_t)tls_session.last_error);
        serial_write_string("\r\n");
        return -1;
    }
    serial_write_string("TLS: handshake started for ");
    serial_write_string(hostname);
    serial_write_string("\r\n");

    tls_session.active = 1;
    tls_session.established = 0;
    tls_session.notified = 0;
    return tls_drive();
}

int tls_send(const uint8_t* data, uint16_t length) {
    if (!tls_session.active || !tls_session.established || !data || length == 0) return -1;
    size_t available = 0;
    unsigned char* buffer = br_ssl_engine_sendapp_buf(&tls_session.client.eng, &available);
    if (!buffer || available < length) return -1;
    memcpy(buffer, data, length);
    br_ssl_engine_sendapp_ack(&tls_session.client.eng, length);
    /* sendapp_ack only stages payload; without an explicit flush the
       record stays queued until the staging buffer fills or an inbound
       record arrives (sslio does the same in br_sslio_flush). */
    br_ssl_engine_flush(&tls_session.client.eng, 0);
    return tls_drive();
}

void tls_receive(const uint8_t* data, uint16_t length) {
    if (!tls_session.active || !data || length == 0) return;
    while (length > 0 && tls_session.active) {
        size_t available = 0;
        unsigned char* buffer = br_ssl_engine_recvrec_buf(&tls_session.client.eng, &available);
        if (!buffer || available == 0) {
            tls_drive();
            buffer = br_ssl_engine_recvrec_buf(&tls_session.client.eng, &available);
            if (!buffer || available == 0) break;
        }
        size_t count = length;
        if (count > available) count = available;
        memcpy(buffer, data, count);
        br_ssl_engine_recvrec_ack(&tls_session.client.eng, count);
        data += count;
        length = (uint16_t)(length - count);
        tls_drive();
    }
}

void tls_poll(void) {
    if (tls_session.active) tls_drive();
}

void tls_disconnect(void) {
    if (!tls_session.active) return;
    br_ssl_engine_close(&tls_session.client.eng);
    tls_drive();
    tls_session.active = 0;
    tls_session.established = 0;
}

int tls_is_active(void) {
    return tls_session.active ? 1 : 0;
}

int tls_is_established(void) {
    return tls_session.established ? 1 : 0;
}

const char* tls_get_status_message(void) {
    return tls_session.status;
}

int tls_last_error(void) {
    return tls_session.last_error;
}
