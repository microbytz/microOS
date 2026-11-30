// pkg — user-space front-end to the kernel package manager (SYS_APPGET).
//   pkg install <name>      resolve <name> via the repo INDEX and install it
//   pkg install <url>       install a .GEXE/.GPK directly from a URL
//   pkg list                print the repo catalog (name - description)
//   pkg repo [url]          show or set the repo base URL
// Works from gsh (`pkg ...`), the kernel terminal (`run PKG.ELF ...`), or
// scripts. Install output is printed by the kernel to the caller's console
// window (and serial); this process just waits for completion.
#include "stdio.h"
#include "string.h"
#include "unistd.h"

enum { OP_INSTALL_PKG = 1, OP_LIST = 2, OP_SET_REPO = 3,
       OP_GET_REPO = 4, OP_BUSY = 5, OP_INSTALL_URL = 6 };

static int is_url(const char* s) {
    return strncmp(s, "http://", 7) == 0 || strncmp(s, "https://", 8) == 0;
}

static int wait_done(void) {
    int spins = 0;
    while (appget(OP_BUSY, 0, 0) > 0) {
        usleep(50000);
        if (++spins > 3600) {           // ~3 min ceiling
            printf("pkg: timed out waiting for install\n");
            return 1;
        }
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("usage: pkg install <name|url> [dest]\n"
               "       pkg list\n"
               "       pkg repo [url]\n");
        return 2;
    }
    const char* cmd = argv[1];

    if (!strcmp(cmd, "install") || !strcmp(cmd, "i")) {
        if (argc < 3) { printf("pkg: install needs a name or url\n"); return 2; }
        int r = is_url(argv[2])
              ? appget(OP_INSTALL_URL, argv[2], argc > 3 ? argv[3] : 0)
              : appget(OP_INSTALL_PKG, argv[2], 0);
        if (r == -2) { printf("pkg: another install is in progress\n"); return 1; }
        if (r == -3) { printf("pkg: network not ready\n"); return 1; }
        if (r < 0)   { printf("pkg: failed to start (%d)\n", r); return 1; }
        printf("pkg: fetching %s ...\n", argv[2]);
        return wait_done();
    }
    if (!strcmp(cmd, "list") || !strcmp(cmd, "ls")) {
        int r = appget(OP_LIST, 0, 0);
        if (r == -3) { printf("pkg: network not ready\n"); return 1; }
        if (r < 0)   { printf("pkg: failed to start (%d)\n", r); return 1; }
        return wait_done();
    }
    if (!strcmp(cmd, "repo")) {
        if (argc > 2) {
            int r = appget(OP_SET_REPO, argv[2], 0);
            printf(r ? "pkg: bad repo url (https, or http to private host)\n"
                     : "pkg: repo set\n");
            return r ? 1 : 0;
        }
        char buf[96];
        int r = appget(OP_GET_REPO, buf, (const void*)sizeof(buf));
        if (r) { printf("pkg: repo query failed\n"); return 1; }
        printf("repo = %s\n", buf);
        return 0;
    }
    printf("pkg: unknown command '%s'\n", cmd);
    return 2;
}
