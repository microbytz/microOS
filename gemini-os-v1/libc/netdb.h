#ifndef GEMLIBC_NETDB_H
#define GEMLIBC_NETDB_H
#ifdef __cplusplus
extern "C" {
#endif
#define h_addr h_addr_list[0]
struct hostent {
    char*  h_name;
    char** h_aliases;
    short  h_addrtype;
    short  h_length;
    char** h_addr_list;
};
struct hostent* gethostbyname(const char* name);
#define NI_MAXHOST 1025
#define NI_MAXSERV 32
#define NI_NOFQDN 1
#define NI_NUMERICHOST 2
#define NI_NAMEREQD 4
#define NI_NUMERICSERV 8
#define NI_DGRAM 16
#define NI_IDN 32
#define NI_IDN_ALLOW_UNASSIGNED 64
#define NI_IDN_USE_STD3_ASCII_RULES 128

int getnameinfo(const void* sa, unsigned int salen, char* host,
                unsigned int hostlen, char* serv, unsigned int servlen, int flags);
struct hostent* gethostbyaddr(const void* addr, int len, int type);
char* hstrerror(int err);
#ifdef __cplusplus
}
#endif
#endif
