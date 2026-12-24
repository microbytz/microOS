#ifndef GEMINI_APPSTORE_H
#define GEMINI_APPSTORE_H

// Userland package-management operations exposed by SYS_APPGET. These calls
// report progress through the caller's console window when one exists.

#include <stdint.h>
#include "gemkit.h"

#define GK_APP_INSTALL_PKG 1u
#define GK_APP_PKG_LIST    2u
#define GK_APP_SET_REPO    3u
#define GK_APP_GET_REPO    4u
#define GK_APP_BUSY        5u
#define GK_APP_INSTALL_URL 6u

static inline int32_t gk_app_install_pkg(const char* name) {
    return (int32_t)gk_syscall5(GK_SYS_APPGET, GK_APP_INSTALL_PKG,
        GK_PTR32(name), 0, 0, 0);
}

static inline int32_t gk_app_pkg_list(void) {
    return (int32_t)gk_syscall5(GK_SYS_APPGET, GK_APP_PKG_LIST, 0, 0, 0, 0);
}

static inline int32_t gk_app_set_repo(const char* url) {
    return (int32_t)gk_syscall5(GK_SYS_APPGET, GK_APP_SET_REPO,
        GK_PTR32(url), 0, 0, 0);
}

static inline int32_t gk_app_get_repo(char* buf, uint32_t len) {
    return (int32_t)gk_syscall5(GK_SYS_APPGET, GK_APP_GET_REPO,
        GK_PTR32(buf), len, 0, 0);
}

static inline int32_t gk_app_install_busy(void) {
    return (int32_t)gk_syscall5(GK_SYS_APPGET, GK_APP_BUSY, 0, 0, 0, 0);
}

static inline int32_t gk_app_install_url(const char* url, const char* name) {
    return (int32_t)gk_syscall5(GK_SYS_APPGET, GK_APP_INSTALL_URL,
        GK_PTR32(url), GK_PTR32(name), 0, 0);
}

#endif
