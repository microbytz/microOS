#ifndef GEMLIBC_ARPA_INET_H
#define GEMLIBC_ARPA_INET_H
#ifdef __cplusplus
extern "C" {
#endif
#include <sys/socket.h>

in_addr_t inet_addr(const char* cp);
char* inet_ntoa(struct in_addr in);
const char* inet_ntop(int af, const void* src, char* dst, unsigned int size);
int inet_pton(int af, const char* src, void* dst);
int inet_aton(const char* cp, struct in_addr* addr);
in_addr_t inet_netof(in_addr_t in);
in_addr_t inet_lnaof(in_addr_t in);
struct in_addr inet_makeaddr(in_addr_t net, in_addr_t lna);
unsigned int inet_network(const char* cp);
char* inet_neta(in_addr_t net, char* buf, unsigned int len);

#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46

#ifdef __cplusplus
}
#endif
#endif
