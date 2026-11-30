// find — recursive file search: find [path] [-name pat] [-type f|d] [-maxdepth n]
#include "stdio.h"
#include "string.h"
#include "stdlib.h"
#include "dirent.h"
#include "sys/stat.h"
#include "fnmatch.h"

static const char* want_name;
static char want_type;           // 0, 'f', 'd'
static int maxdepth = 1 << 30;
static int found;

static void walk(const char* path, int depth) {
    if (depth > maxdepth) return;
    DIR* d = opendir(path[0] ? path : ".");
    if (!d) return;
    struct dirent* e;
    char buf[512];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        int pl = snprintf(buf, sizeof(buf), "%s%s%s",
                          path, path[0] && path[strlen(path)-1] != '/' ? "/" : "",
                          e->d_name);
        (void)pl;
        struct stat st;
        int isdir = 0;
        if (stat(buf, &st) == 0) isdir = (st.st_mode & 0170000) == 0040000;
        else {
            // stat may fail on fs_node-backed entries; try opendir as fallback
            DIR* t = opendir(buf);
            if (t) { isdir = 1; closedir(t); }
        }
        int ok = 1;
        if (want_name && fnmatch(want_name, e->d_name, 0)) ok = 0;
        if (want_type == 'd' && !isdir) ok = 0;
        if (want_type == 'f' && isdir) ok = 0;
        if (ok) { puts(buf); found++; }
        if (isdir) walk(buf, depth + 1);
    }
    closedir(d);
}

int main(int argc, char** argv, char** envp) {
    (void)envp;
    const char* root = ".";
    int a = 1;
    if (a < argc && argv[a][0] != '-') root = argv[a++];
    for (; a < argc; a++) {
        if (!strcmp(argv[a], "-name") && a + 1 < argc) want_name = argv[++a];
        else if (!strcmp(argv[a], "-type") && a + 1 < argc) want_type = argv[++a][0];
        else if (!strcmp(argv[a], "-maxdepth") && a + 1 < argc) maxdepth = atoi(argv[++a]);
        else { fprintf(stderr, "find: bad option %s\n", argv[a]); return 1; }
    }
    walk(root, 0);
    if (!found && want_name) fprintf(stderr, "find: no matches for %s\n", want_name);
    return 0;
}
