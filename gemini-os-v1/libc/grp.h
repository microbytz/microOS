#ifndef GRP_H
#define GRP_H
#ifdef __cplusplus
extern "C" {
#endif
struct group {
    char* gr_name;
    char* gr_passwd;
    int   gr_gid;
    char** gr_mem;
};
struct group* getgrnam(const char* name);
struct group* getgrgid(int gid);
int getgroups(int size, int* list);
#ifdef __cplusplus
}
#endif
#endif
