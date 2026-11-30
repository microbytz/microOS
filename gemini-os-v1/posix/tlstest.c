// tlstest.c — exercises SYS_SOCK_TLS_CONNECT: DNS resolve, TCP connect,
// tls_wrap() upgrade, then an HTTPS GET over the encrypted channel.
// Host is a real internet TLS endpoint (QEMU slirp NAT). Prints TLS:-prefixed lines.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <netdb.h>

extern int socket(int af, int type, int proto);
extern int connect(int fd, const void* sa, int len);
extern int send(int fd, const void* buf, int len, int flags);
extern int recv(int fd, void* buf, int len, int flags);
extern int tls_wrap(int fd, const char* hostname);
extern int close(int fd);
extern int usleep(unsigned int usec);
extern unsigned short htons(unsigned short v);

typedef struct {
    unsigned short fam;
    unsigned short port;      // network byte order
    unsigned int   addr;      // network byte order
    unsigned char  pad[8];
} sa_in;

// connect() polls EINPROGRESS until the SYN-ACK lands.
static int tcp_wait_connect(int fd, const sa_in* sa) {
    int i;
    for (i = 0; i < 30000; i++) {
        errno = 0;
        int r = connect(fd, sa, sizeof(*sa));
        if (r == 0) return 0;
        if (errno != 115) return -errno;   // not EINPROGRESS → real error
        usleep(2000);
    }
    return -1;
}

// tls_wrap() polls EINPROGRESS until the handshake completes.
static int tls_wait(int fd, const char* host) {
    int i;
    for (i = 0; i < 30000; i++) {
        errno = 0;
        int r = tls_wrap(fd, host);
        if (r == 0) return 0;
        if (errno != 115) return -errno;
        usleep(2000);
    }
    return -1;
}

// Parse "a.b.c.d" into a network-order u32; returns 0 if not an IP literal.
static int parse_ip(const char* s, unsigned int* out) {
    unsigned int parts[4] = {0,0,0,0};
    int dots = 0;
    for (const char* p = s; *p; p++) {
        if (*p == '.') { if (++dots > 3) return 0; continue; }
        if (*p < '0' || *p > '9') return 0;
        parts[dots] = parts[dots] * 10 + (unsigned int)(*p - '0');
        if (parts[dots] > 255) return 0;
    }
    if (dots != 3) return 0;
    *out = parts[0] | (parts[1] << 8) | (parts[2] << 16) | (parts[3] << 24);
    return 1;
}

int main(int argc, char** argv) {
    const char* host = (argc > 1) ? argv[1] : "example.com";
    unsigned short port = 443;
    unsigned int ip = 0;
    if (parse_ip(host, &ip)) {
        if (argc > 2) {
            port = 0;
            for (const char* p = argv[2]; *p >= '0' && *p <= '9'; p++)
                port = (unsigned short)(port * 10 + (*p - '0'));
        }
        printf("TLS: target %u.%u.%u.%u:%u\n",
               ip & 255, (ip >> 8) & 255, (ip >> 16) & 255, (ip >> 24) & 255, port);
    } else {
        printf("TLS: resolve %s\n", host);
        struct hostent* he = gethostbyname(host);
        if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
            printf("TLS: dns failed\n");
            return 1;
        }
        memcpy(&ip, he->h_addr_list[0], 4);
        printf("TLS: resolved %u.%u.%u.%u\n",
               ip & 255, (ip >> 8) & 255, (ip >> 16) & 255, (ip >> 24) & 255);
    }

    int fd = socket(2, 1, 0);
    if (fd < 0) { printf("TLS: socket err %d\n", errno); return 1; }

    sa_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.fam = 2;
    sa.port = htons(port);
    sa.addr = ip;
    if (tcp_wait_connect(fd, &sa) != 0) {
        printf("TLS: tcp connect err %d\n", errno);
        close(fd);
        return 1;
    }
    printf("TLS: tcp connected\n");

    int r = tls_wait(fd, host);
    if (r != 0) {
        printf("TLS: handshake failed err %d\n", r ? r : errno);
        close(fd);
        return 1;
    }
    printf("TLS: established\n");

    char req[256];
    int n = snprintf(req, sizeof(req),
                     "GET / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", host);
    if (send(fd, req, n, 0) < 0) {
        printf("TLS: send err %d\n", errno);
        close(fd);
        return 1;
    }
    printf("TLS: request sent\n");

    char buf[512];
    int total = 0, first = 1;
    for (;;) {
        int got = recv(fd, buf, sizeof(buf) - 1, 0);
        if (got < 0) {
            if (errno == 11) { usleep(2000); continue; }   // EAGAIN
            printf("TLS: recv err %d\n", errno);
            break;
        }
        if (got == 0) break;                             // EOF
        buf[got] = 0;
        total += got;
        if (first) {
            char* nl = strchr(buf, '\r');
            if (nl) *nl = 0;
            printf("TLS: status: %s\n", buf);
            first = 0;
        }
    }
    printf("TLS: recv total=%d\n", total);
    close(fd);
    printf("TLS: done\n");
    return 0;
}
