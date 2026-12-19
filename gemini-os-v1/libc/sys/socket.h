#ifndef GEMLIBC_SYS_SOCKET_H
#define GEMLIBC_SYS_SOCKET_H
#ifdef __cplusplus
extern "C" {
#endif
#define AF_UNSPEC 0
#define AF_UNIX 1
#define AF_INET 2
#define AF_AX25 3
#define AF_IPX 4
#define AF_APPLETALK 5
#define AF_NETROM 6
#define AF_BRIDGE 7
#define AF_ATMPVC 8
#define AF_X25 9
#define AF_INET6 10
#define PF_UNSPEC AF_UNSPEC
#define PF_UNIX AF_UNIX
#define PF_INET AF_INET
#define PF_INET6 AF_INET6
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define SOCK_RDM 4
#define SOCK_SEQPACKET 5
#define SOCK_CLOEXEC 02000000
#define SOCK_NONBLOCK 04000
struct sockaddr { unsigned short sa_family; char sa_data[14]; };
typedef unsigned int in_addr_t;
typedef unsigned short in_port_t;
typedef unsigned short sa_family_t;
struct in_addr { in_addr_t s_addr; };
struct sockaddr_in {
    sa_family_t sin_family;
    in_port_t sin_port;
    struct in_addr sin_addr;
    char sin_zero[8];
};
struct sockaddr_in6 {
    sa_family_t sin6_family;
    in_port_t sin6_port;
    unsigned int sin6_flowinfo;
    unsigned char sin6_addr[16];
    unsigned int sin6_scope_id;
};
struct sockaddr_storage {
    sa_family_t ss_family;
    char ss_data[126];
};
struct sockaddr_un {
    sa_family_t sun_family;
    char sun_path[108];
};
struct linger { int l_onoff; int l_linger; };
typedef unsigned int socklen_t;
int socket(int af, int type, int proto);
int socketpair(int af, int type, int proto, int sv[2]);
int connect(int fd, const void* sa, int len);
int bind(int fd, const void* sa, int len);
int listen(int fd, int backlog);
int accept(int fd, void* sa, void* len);
int accept4(int fd, void* sa, void* len, int flags);
int send(int fd, const void* buf, int len, int flags);
int recv(int fd, void* buf, int len, int flags);
int sendto(int fd, const void* buf, int len, int flags, const void* sa, int salen);
int recvfrom(int fd, void* buf, int len, int flags, void* sa, void* salen);
int sendmsg(int fd, const void* msg, int flags);
int recvmsg(int fd, void* msg, int flags);
int getsockname(int fd, void* sa, void* len);
int getpeername(int fd, void* sa, void* len);
int getsockopt(int fd, int lvl, int opt, void* v, void* l);
int shutdown(int fd, int how);
int setsockopt(int fd, int lvl, int opt, const void* v, int l);
unsigned short htons(unsigned short v);
unsigned short ntohs(unsigned short v);
unsigned int htonl(unsigned int v);
unsigned int ntohl(unsigned int v);
#define INADDR_ANY 0
#define INADDR_NONE 0xffffffffU
#define INADDR_LOOPBACK 0x7f000001U
#define INADDR_BROADCAST 0xffffffffU
#define SOL_SOCKET 1
#define SO_DEBUG 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_DONTROUTE 5
#define SO_BROADCAST 6
#define SO_SNDBUF 7
#define SO_RCVBUF 8
#define SO_KEEPALIVE 9
#define SO_OOBINLINE 10
#define SO_NO_CHECK 11
#define SO_PRIORITY 12
#define SO_LINGER 13
#define SO_BSDCOMPAT 14
#define SO_REUSEPORT 15
#define SO_RCVLOWAT 16
#define SO_SNDLOWAT 17
#define SO_RCVTIMEO 18
#define SO_SNDTIMEO 19
#define MSG_OOB 1
#define MSG_PEEK 2
#define MSG_DONTROUTE 4
#define MSG_CTRUNC 8
#define MSG_PROBE 0x10
#define MSG_TRUNC 0x20
#define MSG_DONTWAIT 0x40
#define MSG_EOR 0x80
#define MSG_WAITALL 0x100
#define MSG_FIN 0x200
#define MSG_SYN 0x400
#define MSG_CONFIRM 0x800
#define MSG_RST 0x1000
#define MSG_ERRQUEUE 0x2000
#define MSG_NOSIGNAL 0x4000
#define MSG_MORE 0x8000
#define MSG_WAITFORONE 0x10000
#define MSG_BATCH 0x40000
#define MSG_ZEROCOPY 0x4000000
#define MSG_FASTOPEN 0x20000000
#define MSG_CMSG_CLOEXEC 0x40000000
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#ifdef __cplusplus
}
#endif
#endif
