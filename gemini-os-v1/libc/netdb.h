#ifndef GEMLIBC_NETDB_H
#define GEMLIBC_NETDB_H
#ifdef __cplusplus
extern "C" {
#endif
struct hostent {
    char*  h_name;
    char** h_aliases;
    short  h_addrtype;
    short  h_length;
    char** h_addr_list;
};
struct hostent* gethostbyname(const char* name);
#ifdef __cplusplus
}
#endif
#endif
