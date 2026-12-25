#include "http.h"
#include "tcp.h"
#include "dns.h"
#include "network.h"
#include "tls.h"
#include "util.h"
#include "net_time.h"
extern volatile uint32_t timer_ticks;

typedef struct {
    http_state_t state;
    http_callback_t callback;
    void* user_data;
    char hostname[128];
    char path[256];
    uint32_t dest_ip;
    uint16_t port;
    uint8_t use_tls;
    int conn_id;
    uint8_t body[HTTP_MAX_BODY];
    uint32_t body_len;
    uint32_t status_code;
    char status_msg[64];
    uint32_t stage_start;
    uint32_t last_dns_retry;
    int32_t content_length;
    int8_t  chunked;         // -1 = unparsed, 0 = identity, 1 = chunked TE
    uint8_t dns_retries;
    uint8_t redirect_hops;   // bounded follow count — redirect loops must end
} http_client_t;

static http_client_t http_client;

static void http_set_status(const char* msg) {
    int i = 0;
    while (msg[i] && i < 63) {
        http_client.status_msg[i] = msg[i];
        i++;
    }
    http_client.status_msg[i] = '\0';
}

void http_init(void) {
    util_memset(&http_client, 0, sizeof(http_client));
    http_client.state = HTTP_IDLE;
    serial_write_string("HTTP: Initialized\r\n");
}

http_state_t http_get_state(void) {
    return http_client.state;
}

const char* http_get_status_message(void) {
    return http_client.status_msg;
}

int http_parse_url(const char* url, char* host, int host_len, char* path, int path_len,
                   uint16_t* port, uint8_t* use_tls) {
    if (!url || !host || !path || !port || !use_tls) return 0;
    *use_tls = 0;
    *port = 80;
    host[0] = '\0';
    util_strcpy(path, "/");

    const char* p = url;
    if (util_strncmp(p, "https://", 8) == 0) {
        *use_tls = 1;
        *port = 443;
        p += 8;
    } else if (util_strncmp(p, "http://", 7) == 0) {
        p += 7;
    }

    int hi = 0;
    while (*p && *p != '/' && *p != ':' && hi < host_len - 1) {
        host[hi++] = *p++;
    }
    host[hi] = '\0';
    if (host[0] == '\0') return 0;

    if (*p == ':') {
        p++;
        int port_val = 0;
        while (*p >= '0' && *p <= '9') {
            port_val = port_val * 10 + (*p - '0');
            p++;
        }
        if (port_val > 0) *port = (uint16_t)port_val;
    }

    if (*p == '/') {
        int pi = 0;
        while (*p && pi < path_len - 1) {
            path[pi++] = *p++;
        }
        path[pi] = '\0';
    }
    return 1;
}

static void http_finish(uint32_t status, const uint8_t* body, uint32_t body_len);
static int http_finish_response(void);
static void http_compact_body(uint32_t header_end, uint32_t body_len);
static void http_fail(const char* msg);
static uint32_t http_known_host_ip(const char* host);
static void http_start_tcp(uint32_t ip);
static int http_send_request(void);
static void http_on_tls_data(const uint8_t* data, uint16_t length, void* user_data);
static void http_on_tls_event(int event, void* user_data);

static int http_find_header_end(void) {
    for (uint32_t j = 0; j + 3 < http_client.body_len; j++) {
        if (http_client.body[j] == '\r' && http_client.body[j + 1] == '\n' &&
            http_client.body[j + 2] == '\r' && http_client.body[j + 3] == '\n') {
            return (int)j + 4;
        }
    }
    return -1;
}

static int http_parse_content_length(int header_end) {
    const char* marker = "content-length:";
    for (int j = 0; j + 15 < header_end; j++) {
        int match = 1;
        for (int k = 0; marker[k]; k++) {
            char c = http_client.body[j + k];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != marker[k]) { match = 0; break; }
        }
        if (!match) continue;

        int pos = j + 15;
        while (pos < header_end &&
               (http_client.body[pos] == ' ' || http_client.body[pos] == '\t')) {
            pos++;
        }
        int val = 0;
        int has_digit = 0;
        while (pos < header_end && http_client.body[pos] >= '0' && http_client.body[pos] <= '9') {
            // Clamp instead of wrapping int32 — a huge Content-Length would
            // otherwise wrap negative and finish the transfer early.
            if (val <= (2147483647 - 9) / 10)
                val = val * 10 + (http_client.body[pos] - '0');
            else
                val = 2147483647;
            has_digit = 1;
            pos++;
        }
        return has_digit ? val : -1;
    }
    return -1;
}

// Detect "Transfer-Encoding: chunked" (case-insensitive, header name +
// token match within the value, before the line's CRLF).
static int http_is_chunked(int header_end) {
    const char* name = "transfer-encoding:";
    for (int j = 0; j + 18 < header_end; j++) {
        int match = 1;
        for (int k = 0; name[k]; k++) {
            char c = http_client.body[j + k];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != name[k]) { match = 0; break; }
        }
        if (!match) continue;
        int pos = j + 18;
        while (pos < header_end &&
               http_client.body[pos] != '\r' && http_client.body[pos] != '\n') {
            // look for the "chunked" token in the value
            if (pos + 7 <= header_end) {
                int cm = 1;
                const char* tok = "chunked";
                for (int k = 0; tok[k]; k++) {
                    char c = http_client.body[pos + k];
                    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                    if (c != tok[k]) { cm = 0; break; }
                }
                if (cm) return 1;
            }
            pos++;
        }
        return 0;
    }
    return 0;
}

// Decode the chunked body in place (decoded is always <= raw since framing
// is removed). Returns decoded length when the terminal 0-chunk is seen,
// -1 when more data is needed, -2 on malformed framing.
static int http_decode_chunked(uint32_t header_end) {
    uint8_t* raw = http_client.body + header_end;
    uint32_t raw_len = http_client.body_len - header_end;
    uint32_t rp = 0, wp = 0;

    for (;;) {
        // size line: hex digits, optional ;extensions, then CRLF
        uint32_t size = 0;
        int has_digit = 0;
        while (rp < raw_len && raw[rp] != '\r') {
            char ch = raw[rp++];
            int d;
            if (ch >= '0' && ch <= '9') d = ch - '0';
            else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
            else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
            else continue;                        // extensions/whitespace
            if (size <= 0x0FFFFFFu) size = size * 16 + (uint32_t)d;
            has_digit = 1;
        }
        if (rp >= raw_len) return -1;             // line incomplete
        if (!has_digit || rp + 1 >= raw_len) return (rp + 1 >= raw_len) ? -1 : -2;
        if (raw[rp] != '\r' || raw[rp + 1] != '\n') return -2;
        rp += 2;
        if (size == 0) return (int)wp;            // terminal chunk
        if (size > raw_len - rp) return -1;       // chunk data incomplete
        memmove(raw + wp, raw + rp, size);
        wp += size;
        rp += size;
        if (rp + 1 >= raw_len) return -1;
        if (raw[rp] != '\r' || raw[rp + 1] != '\n') return -2;
        rp += 2;
    }
}

static void http_try_finish_if_ready(void) {
    int header_end = http_find_header_end();
    if (header_end < 0) return;

    if (http_client.chunked < 0) {
        http_client.chunked = (int8_t)http_is_chunked(header_end);
    }

    if (http_client.chunked > 0) {
        int dec = http_decode_chunked((uint32_t)header_end);
        if (dec >= 0) {
            http_client.body_len = (uint32_t)header_end + (uint32_t)dec;
            http_client.chunked = 0;
            http_finish_response();
        } else if (dec == -2) {
            http_fail("Bad chunked body");
        }
        return;   // -1: wait for more data
    }

    if (http_client.content_length < 0) {
        http_client.content_length = http_parse_content_length(header_end);
    }

    uint32_t body_received = http_client.body_len - (uint32_t)header_end;
    if (http_client.content_length >= 0) {
        if (body_received >= (uint32_t)http_client.content_length) {
            http_finish_response();
        }
    }
}

static int http_finish_response(void) {
    if (http_client.body_len < 12) return 0;
    if (http_client.body[0] != 'H' || http_client.body[1] != 'T' ||
        http_client.body[2] != 'T' || http_client.body[3] != 'P') {
        return 0;
    }

    uint32_t status_code = 0;
    int i = 9;
    while (i < (int)http_client.body_len && http_client.body[i] >= '0' && http_client.body[i] <= '9') {
        status_code = status_code * 10 + (http_client.body[i] - '0');
        i++;
    }

    int header_end = http_find_header_end();
    if (header_end < 0) return 0;

    if ((status_code == 301 || status_code == 302 || status_code == 307) && header_end > 0) {
        const char* marker = "Location:";
        int loc_start = -1;
        for (uint32_t j = 0; j + 9 < (uint32_t)header_end; j++) {
            int match = 1;
            for (int k = 0; marker[k]; k++) {
                char c = http_client.body[j + k];
                if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                if (c != marker[k]) { match = 0; break; }
            }
            if (match) {
                loc_start = (int)j + 9;
                while (loc_start < header_end &&
                       (http_client.body[loc_start] == ' ' || http_client.body[loc_start] == '\t')) {
                    loc_start++;
                }
                break;
            }
        }
        if (loc_start >= 0) {
            char redirect_url[256];
            int ri = 0;
            while (loc_start < header_end && http_client.body[loc_start] != '\r' &&
                   http_client.body[loc_start] != '\n' && ri < 255) {
                redirect_url[ri++] = http_client.body[loc_start++];
            }
            redirect_url[ri] = '\0';
            if (http_client.redirect_hops >= 5) {
                http_fail("Too many redirects");
                return 1;
            }
            uint8_t was_tls = http_client.use_tls;
            // Resolve relative Locations against the current request —
            // servers send "Location: /login" constantly.
            char full_url[384];
            if (redirect_url[0] == '/' ||
                (util_strncmp(redirect_url, "http://", 7) != 0 &&
                 util_strncmp(redirect_url, "https://", 8) != 0)) {
                int n = 0;
                const char* scheme = was_tls ? "https://" : "http://";
                for (const char* s = scheme; *s && n < (int)sizeof(full_url) - 1; s++)
                    full_url[n++] = *s;
                for (const char* s = http_client.hostname; *s && n < (int)sizeof(full_url) - 1; s++)
                    full_url[n++] = *s;
                uint16_t defport = was_tls ? 443 : 80;
                if (http_client.port != defport) {
                    char pbuf[8];
                    util_itoa((int)http_client.port, pbuf, sizeof(pbuf));
                    if (n < (int)sizeof(full_url) - 1) full_url[n++] = ':';
                    for (const char* s = pbuf; *s && n < (int)sizeof(full_url) - 1; s++)
                        full_url[n++] = *s;
                }
                if (redirect_url[0] != '/') {
                    // Page-relative: resolve against the request path's dir.
                    const char* base = http_client.path;
                    int last = -1;
                    for (int bi = 0; base[bi]; bi++) if (base[bi] == '/') last = bi;
                    for (int bi = 0; bi <= last && n < (int)sizeof(full_url) - 1; bi++)
                        full_url[n++] = base[bi];
                    if (last < 0 && n < (int)sizeof(full_url) - 1) full_url[n++] = '/';
                }
                for (int si = 0; redirect_url[si] && n < (int)sizeof(full_url) - 1; si++)
                    full_url[n++] = redirect_url[si];
                full_url[n] = '\0';
                util_strlcpy(redirect_url, full_url, sizeof(redirect_url));
            }
            if (util_strncmp(redirect_url, "http://", 7) == 0 ||
                util_strncmp(redirect_url, "https://", 8) == 0) {
                // Refuse HTTPS->HTTP downgrade — the redirect target must stay
                // on TLS if the original request did.
                if (was_tls && util_strncmp(redirect_url, "https://", 8) != 0) {
                    http_fail("HTTPS downgrade blocked");
                    return 1;
                }
                http_callback_t cb = http_client.callback;
                void* ud = http_client.user_data;
                uint8_t hops = http_client.redirect_hops + 1;
                if (http_client.conn_id >= 0) {
                    tcp_close(http_client.conn_id);
                    http_client.conn_id = -1;
                }
                http_client.state = HTTP_IDLE;
                http_client.body_len = 0;
                if (http_fetch(redirect_url, cb, ud) != 0) {
                    http_fail("Redirect failed");
                } else {
                    http_client.redirect_hops = hops;
                }
                return 1;
            }
            http_fail("Unsupported redirect URL");
            return 1;
        }
    }

    uint32_t blen = http_client.body_len - (uint32_t)header_end;
    if (status_code == 0) status_code = 200;
    http_compact_body((uint32_t)header_end, blen);
    http_finish(status_code, http_client.body, blen);
    return 1;
}

static void http_compact_body(uint32_t header_end, uint32_t body_len) {
    if (header_end == 0 || body_len == 0) return;
    uint8_t* src = http_client.body + header_end;
    uint8_t* dst = http_client.body;
    for (uint32_t i = 0; i < body_len; i++) {
        dst[i] = src[i];
    }
    http_client.body_len = body_len;
}

static void http_finish(uint32_t status, const uint8_t* body, uint32_t body_len) {
    http_client.status_code = status;
    if (body_len > HTTP_MAX_BODY) body_len = HTTP_MAX_BODY;

    if (body && body_len > 0) {
        if (body != http_client.body) {
            for (uint32_t i = 0; i < body_len; i++) {
                http_client.body[i] = body[i];
            }
        }
        http_client.body_len = body_len;
    } else {
        http_client.body_len = 0;
    }

    http_client.state = HTTP_DONE;
    http_set_status("Done");
    int cid = http_client.conn_id;
    http_client.conn_id = -1;
    if (tls_is_active()) tls_disconnect();
    if (cid >= 0) tcp_close(cid);
    if (http_client.callback) {
        http_client.callback(http_client.body, http_client.body_len, status, http_client.user_data);
    }
}

static void http_fail(const char* msg) {
    http_set_status(msg);
    serial_write_string("HTTP: ");
    serial_write_string(msg);
    serial_write_string("\r\n");
    http_client.state = HTTP_ERROR;
    int cid = http_client.conn_id;
    http_client.conn_id = -1;
    if (tls_is_active()) tls_disconnect();
    if (cid >= 0) tcp_close(cid);
    if (http_client.callback) {
        http_client.callback(NULL, 0, 0, http_client.user_data);
    }
}

static void http_on_plain_data(const uint8_t* data, uint16_t length) {
    if (http_client.state != HTTP_RECEIVING) return;
    if (!data || length == 0) return;

    if (http_client.body_len + length >= HTTP_MAX_BODY) {
        http_fail("Response exceeds browser limit");
        return;
    }
    memcpy(http_client.body + http_client.body_len, data, length);
    http_client.body_len += length;
    if (length) http_client.stage_start = timer_ticks;
    http_try_finish_if_ready();
}

static void http_on_tls_data(const uint8_t* data, uint16_t length, void* user_data) {
    (void)user_data;
    http_on_plain_data(data, length);
}

static void http_on_data(int conn_id, const uint8_t* data, uint16_t length, void* user_data) {
    (void)conn_id;
    (void)user_data;
    if (http_client.use_tls) {
        if (http_client.state == HTTP_TLS || http_client.state == HTTP_RECEIVING) {
            tls_receive(data, length);
        }
        return;
    }
    http_on_plain_data(data, length);
}

static int http_send_request(void) {
    char request[512];
    int pos = 0;
    const char* get = "GET ";
    for (int i = 0; get[i] && pos < (int)sizeof(request) - 1; i++) request[pos++] = get[i];
    for (int i = 0; http_client.path[i] && pos < (int)sizeof(request) - 1; i++) request[pos++] = http_client.path[i];
    const char* ver = " HTTP/1.0\r\nHost: ";
    for (int i = 0; ver[i] && pos < (int)sizeof(request) - 1; i++) request[pos++] = ver[i];
    for (int i = 0; http_client.hostname[i] && pos < (int)sizeof(request) - 1; i++) request[pos++] = http_client.hostname[i];
    const char* tail = "\r\nUser-Agent: GeminiBrowser/1.0\r\nConnection: close\r\n\r\n";
    for (int i = 0; tail[i] && pos < (int)sizeof(request) - 1; i++) request[pos++] = tail[i];

    int sent = http_client.use_tls ? tls_send((const uint8_t*)request, (uint16_t)pos)
                                   : tcp_send(http_client.conn_id, (const uint8_t*)request, (uint16_t)pos);
    if (sent < 0) return -1;
    http_client.state = HTTP_RECEIVING;
    http_client.stage_start = timer_ticks;
    http_set_status("Receiving...");
    return 0;
}

static void http_on_tls_event(int event, void* user_data) {
    (void)user_data;
    if (event == TLS_EVENT_ESTABLISHED && http_client.state == HTTP_TLS) {
        if (http_send_request() != 0) http_fail("TLS request send failed");
    } else if (event == TLS_EVENT_ERROR) {
        const char* status = tls_get_status_message();
        http_fail(status && status[0] ? status : "TLS handshake failed");
    }
}

static void http_on_event(int conn_id, int event, void* user_data) {
    (void)user_data;
    if (conn_id != http_client.conn_id) return;

    if (event == TCP_EVENT_CONNECTED && http_client.state == HTTP_CONNECTING) {
        if (http_client.use_tls) {
            http_client.state = HTTP_TLS;
            if (tls_connect(http_client.hostname, http_client.dest_ip, http_client.port,
                            http_client.conn_id, http_on_tls_data, http_on_tls_event, NULL) != 0) {
                const char* status = tls_get_status_message();
                http_fail(status && status[0] ? status : "TLS handshake failed");
            }
        } else if (http_send_request() != 0) {
            http_fail("HTTP request send failed");
        }
    } else if (event == TCP_EVENT_REFUSED) {
        http_fail("Connection refused (server not running?)");
    } else if (event == TCP_EVENT_ERROR || event == TCP_EVENT_CLOSED) {
        if (http_client.state == HTTP_RECEIVING) {
            if (!http_finish_response()) {
                if (http_client.body_len > 0) {
                    http_fail("Incomplete response");
                } else {
                    http_fail("Connection closed");
                }
            }
        } else if (http_client.state == HTTP_CONNECTING) {
            http_fail("Connection failed");
        } else if (http_client.state == HTTP_TLS) {
            http_fail("TLS connection closed");
        } else if (http_client.state != HTTP_DONE && http_client.state != HTTP_DNS) {
            http_fail("Connection closed");
        }
    }
}

static void http_dns_callback(uint32_t ip, const char* hostname) {
    (void)hostname;
    if (http_client.state != HTTP_DNS) return;
    if (ip == 0) {
        uint32_t fallback = http_known_host_ip(http_client.hostname);
        if (fallback) {
            http_start_tcp(fallback);
            return;
        }
        http_fail("DNS failed");
        return;
    }
    http_start_tcp(ip);
}

/* Last-resort DNS fallbacks only — real lookups should come from DNS. */
static uint32_t http_known_host_ip(const char* host) {
    if (!host) return 0;
    if (util_strcmp(host, "neverssl.com") == 0) return IP_ADDR(34, 223, 124, 45);
    if (util_strcmp(host, "www.neverssl.com") == 0) return IP_ADDR(34, 223, 124, 45);
    if (util_strcmp(host, "example.com") == 0) return IP_ADDR(93, 184, 216, 34);
    if (util_strcmp(host, "info.cern.ch") == 0) return IP_ADDR(192, 0, 45, 82);
    return 0;
}

static void http_start_tcp(uint32_t ip) {
    http_client.dest_ip = ip;
    http_client.conn_id = tcp_connect(ip, http_client.port, http_on_data, http_on_event, NULL);
    if (http_client.conn_id < 0) {
        http_fail("TCP connect failed");
        return;
    }
    http_client.state = HTTP_CONNECTING;
    http_client.stage_start = timer_ticks;
    http_set_status("Connecting...");
}

int http_fetch(const char* url, http_callback_t callback, void* user_data) {
    if (http_client.state != HTTP_IDLE && http_client.state != HTTP_DONE &&
        http_client.state != HTTP_ERROR) {
        return -1;
    }

    util_memset(&http_client, 0, sizeof(http_client));
    http_client.conn_id = -1;
    http_client.content_length = -1;
    http_client.chunked = -1;
    http_client.callback = callback;
    http_client.user_data = user_data;
    serial_write_string("HTTP: Fetch ");
    serial_write_string(url);
    serial_write_string("\r\n");

    uint8_t use_tls = 0;
    if (!http_parse_url(url, http_client.hostname, 128, http_client.path, 256,
                        &http_client.port, &use_tls)) {
        http_fail("Bad URL");
        return -1;
    }
    http_client.use_tls = use_tls;

    network_config_t cfg;
    network_get_config(&cfg);

    uint32_t ip = 0;
    if (network_parse_ip(http_client.hostname, &ip)) {
        http_start_tcp(ip);
        return 0;
    }

    http_client.state = HTTP_DNS;
    http_client.stage_start = timer_ticks;
    http_client.dns_retries = 0;
    http_client.last_dns_retry = timer_ticks;
    http_set_status("Resolving DNS...");
    dns_query(http_client.hostname, cfg.dns, http_dns_callback);
    return 0;
}

#define HTTP_TIMEOUT_TICKS (30u * NET_TICKS_PER_SECOND)
#define HTTP_DNS_RETRY_TICKS (2u * NET_TICKS_PER_SECOND)
#define HTTP_DNS_MAX_RETRIES 3u

void http_poll(void) {
    if (http_client.state == HTTP_IDLE || http_client.state == HTTP_DONE ||
        http_client.state == HTTP_ERROR) {
        return;
    }

    if (http_client.state == HTTP_DNS) {
        if (net_elapsed(timer_ticks, http_client.last_dns_retry, HTTP_DNS_RETRY_TICKS) &&
            http_client.dns_retries < HTTP_DNS_MAX_RETRIES) {
            network_config_t cfg;
            network_get_config(&cfg);
            http_client.dns_retries++;
            http_client.last_dns_retry = timer_ticks;
            dns_query(http_client.hostname, cfg.dns, http_dns_callback);
        } else if (http_client.dns_retries >= HTTP_DNS_MAX_RETRIES &&
                   net_elapsed(timer_ticks, http_client.last_dns_retry, HTTP_DNS_RETRY_TICKS)) {
            uint32_t fallback = http_known_host_ip(http_client.hostname);
            if (fallback) {
                http_start_tcp(fallback);
            } else {
                http_fail("DNS failed");
            }
            return;
        }
    }

    if (http_client.use_tls && (http_client.state == HTTP_TLS ||
                                http_client.state == HTTP_RECEIVING)) {
        tls_poll();
        if (http_client.state == HTTP_ERROR || http_client.state == HTTP_DONE) return;
    }

    if (http_client.state == HTTP_RECEIVING && http_find_header_end() >= 0 &&
        http_client.body_len > 0) {
        http_try_finish_if_ready();
        if (http_client.state == HTTP_DONE || http_client.state == HTTP_ERROR) {
            return;
        }
    }

    if (net_elapsed(timer_ticks, http_client.stage_start, HTTP_TIMEOUT_TICKS))
        http_fail("Timed out");
}

void http_receive_packet(const uint8_t* data, uint16_t length, uint32_t source_ip, uint16_t source_port) {
    (void)data;
    (void)length;
    (void)source_ip;
    (void)source_port;
}
