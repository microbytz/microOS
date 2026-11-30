#ifndef PWD_H
#define PWD_H
#ifdef __cplusplus
extern "C" {
#endif
struct passwd {
    char* pw_name;
    char* pw_dir;
    int   pw_uid;
    int   pw_gid;
};
struct passwd* getpwuid(int uid);
struct passwd* getpwnam(const char* name);
#ifdef __cplusplus
}
#endif
#endif
