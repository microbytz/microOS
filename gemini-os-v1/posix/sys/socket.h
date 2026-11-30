#ifndef GEMLIBC_SYS_SOCKET_H
#define GEMLIBC_SYS_SOCKET_H
#ifdef __cplusplus
extern "C" {
#endif
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
struct sockaddr { unsigned short sa_family; char sa_data[14]; };
typedef unsigned int in_addr_t;
struct in_addr { in_addr_t s_addr; };
struct sockaddr_in {
    unsigned short sin_family;
    unsigned short sin_port;
    struct in_addr sin_addr;
    char sin_zero[8];
};
typedef unsigned int socklen_t;
int socket(int af, int type, int proto);
int connect(int fd, const void* sa, int len);
int bind(int fd, const void* sa, int len);
int listen(int fd, int backlog);
int accept(int fd, void* sa, void* len);
int send(int fd, const void* buf, int len, int flags);
int recv(int fd, void* buf, int len, int flags);
int sendto(int fd, const void* buf, int len, int flags, const void* sa, int salen);
int recvfrom(int fd, void* buf, int len, int flags, void* sa, void* salen);
int getsockname(int fd, void* sa, void* len);
int getpeername(int fd, void* sa, void* len);
int shutdown(int fd, int how);
int setsockopt(int fd, int lvl, int opt, const void* v, int l);
unsigned short htons(unsigned short v);
unsigned short ntohs(unsigned short v);
unsigned int htonl(unsigned int v);
unsigned int ntohl(unsigned int v);
#define INADDR_ANY 0
#ifdef __cplusplus
}
#endif
#endif
