#ifndef GEMINI_DEBUG_H
#define GEMINI_DEBUG_H
#include "gemkit.h"
typedef struct {
    uint32_t stopped, line;
    int32_t value;
    char name[32];
} gk_debug_info_t;
static inline int32_t gk_debug_point(const char *name, int32_t value, uint32_t line, int stop) {
    return (int32_t)gk_syscall5(GK_SYS_DEBUG, 0, GK_PTR32(name),
                               (uint32_t)value, line, stop);
}
#define GK_DEBUG_POINT(name, value) gk_debug_point((name), (value), __LINE__, 0)
#define GK_BREAK(name, value) gk_debug_point((name), (value), __LINE__, 1)
static inline int32_t gk_debug_spawn(const char *path, const char *args, int in, int out, int err) {
    return (int32_t)gk_syscall5(GK_SYS_SPAWN_DEBUG, GK_PTR32(path),
        GK_PTR32(args), in, out, err);
}
static inline int32_t gk_debug_status(int pid, gk_debug_info_t *info) {
    return (int32_t)gk_syscall5(GK_SYS_DEBUG, 1, pid, GK_PTR32(info), 0, 0);
}
static inline int32_t gk_debug_resume(int pid, int step) {
    return (int32_t)gk_syscall5(GK_SYS_DEBUG, 2, pid, step, 0, 0);
}
#endif
