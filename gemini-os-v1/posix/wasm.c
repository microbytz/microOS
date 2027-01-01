// wasm.c - Gemini OS WebAssembly driver, built on wasm3.
//   wasm                     -> run embedded test module (fib)
//   wasm file.wasm [args..]  -> run a WASI program (calls _start/main)
//   wasm file.wasm fn a...   -> call exported function (non-WASI modules only)
//
// WASI preview1 host: capability fd table + single "/" preopen. The kernel
// enforces that write-opens land under /APPDATA; reads work FS-wide.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>

#include "wasm3.h"
#include "m3_env.h"
#include "gemkit.h"
#include "gemini/system.h"

#define GEMINI_CANVAS_NO_PRESENT_SYSCALL
#include "../sdk/canvas_bridge.c"
#undef GEMINI_CANVAS_NO_PRESENT_SYSCALL

// ---- WASI preview1 errno -------------------------------------------------
enum {
    WASI_OK = 0,        WASI_ACCES = 2,      WASI_AGAIN = 6,      WASI_BADF = 8,
    WASI_EXIST = 20,    WASI_FBIG = 22,      WASI_INVAL = 28,     WASI_IO = 29,
    WASI_ISDIR = 31,    WASI_MFILE = 33,     WASI_NAMETOOLONG = 37,
    WASI_NFILE = 41,    WASI_NOENT = 44,     WASI_NOMEM = 48,     WASI_NOSPC = 51,
    WASI_NOSYS = 52,    WASI_NOTDIR = 54,    WASI_NOTEMPTY = 55,  WASI_NOTSUP = 58,
    WASI_NOTTY = 59,    WASI_PERM = 63,      WASI_PIPE = 64,      WASI_ROFS = 69,
    WASI_SPIPE = 70,    WASI_XDEV = 75,      WASI_NOTCAPABLE = 76
};

// host errno -> WASI errno (kernel returns -E* which libc stores as positive).
static uint32_t we(int e) {
    switch (e) {
        case ENOENT:  return WASI_NOENT;
        case EBADF:   return WASI_BADF;
        case EINVAL:  return WASI_INVAL;
        case EACCES:
        case EPERM:   return WASI_PERM;
        case EEXIST:  return WASI_EXIST;
        case ENOTDIR: return WASI_NOTDIR;
        case EISDIR:  return WASI_ISDIR;
        case ENOSPC:  return WASI_NOSPC;
        case ENOMEM:  return WASI_NOMEM;
        case EMFILE:
        case ENFILE:  return WASI_MFILE;
        case EFBIG:   return WASI_FBIG;
        case EAGAIN:  return WASI_AGAIN;
        case EPIPE:   return WASI_PIPE;
        case ENOTTY:  return WASI_NOTTY;
        case ESPIPE:  return WASI_SPIPE;
        case EROFS:   return WASI_ROFS;
        case EXDEV:   return WASI_XDEV;
        case ENOTEMPTY: return WASI_NOTEMPTY;
        case ENOSYS:  return WASI_NOSYS;
        default:      return WASI_IO;
    }
}

// ---- WASI preview1 constants ---------------------------------------------
// rights bits (u64) we consult - the rest are recorded but not enforced.
#define WR_FD_READ   (1ull << 1)
#define WR_FD_WRITE  (1ull << 6)
// path_open oflags
#define WO_CREAT 1
#define WO_DIR   2
#define WO_EXCL  4
#define WO_TRUNC 8
// fdflags
#define WF_APPEND 1
// filetypes
#define WFT_UNKNOWN 0
#define WFT_CHAR    2
#define WFT_DIR     3
#define WFT_FILE    4

typedef struct { uint32_t buf; uint32_t len; } wasi_iovec_t;

// ---- guest fd table -------------------------------------------------------
#define WASI_MAX_FDS 32
enum { K_NONE = 0, K_STDIO, K_FILE, K_DIR, K_PREOPEN };

typedef struct {
    char     name[64];      // FS_MAX_NAME
    uint32_t ino;
    uint8_t  type;          // WASI filetype
} wasi_dirent_t;

typedef struct {
    uint8_t        used;
    uint8_t        kind;
    uint8_t        append;
    int            host_fd;
    uint64_t       rights_base;
    uint64_t       rights_inh;
    char           path[128];       // dirs/preopens: host absolute path
    wasi_dirent_t* dir_ents;        // fd_readdir cache
    uint32_t       dir_count;
} wasi_fd_t;

static wasi_fd_t g_fds[WASI_MAX_FDS];

static wasi_fd_t* wasi_get_fd(uint32_t fd) {
    if (fd >= WASI_MAX_FDS || !g_fds[fd].used) return 0;
    return &g_fds[fd];
}

static int wasi_alloc_fd(uint8_t kind, int host_fd, uint64_t rb, uint64_t ri) {
    for (int i = 4; i < WASI_MAX_FDS; i++) {
        if (!g_fds[i].used) {
            wasi_fd_t* e = &g_fds[i];
            memset(e, 0, sizeof(*e));
            e->used = 1; e->kind = kind; e->host_fd = host_fd;
            e->rights_base = rb; e->rights_inh = ri;
            return i;
        }
    }
    return -1;
}

static void wasi_fd_init(void) {
    memset(g_fds, 0, sizeof(g_fds));
    for (int i = 0; i < 3; i++) {
        g_fds[i].used = 1;
        g_fds[i].kind = K_STDIO;
        g_fds[i].host_fd = i;
        g_fds[i].rights_base = ~0ull;
    }
    // Preopen "/" -> host "/". Open the dir fd so getdents works; if the
    // open fails keep the slot - path_open still resolves through path.
    wasi_fd_t* e = &g_fds[3];
    e->used = 1;
    e->kind = K_PREOPEN;
    e->host_fd = open("/", O_RDONLY);
    strcpy(e->path, "/");
    e->rights_base = ~0ull;
    e->rights_inh = ~0ull;
}

// Join guest path `rel` (len bytes, '/'-separated) onto dirfd's host path,
// normalizing "." and "..". ".." may not climb above the dirfd's base.
// Writes a NUL-terminated absolute path to `out`. Returns a WASI errno.
static uint32_t resolve_path(uint32_t dirfd, const uint8_t* rel, uint32_t rel_len,
                             char* out, uint32_t outsz) {
    wasi_fd_t* e = wasi_get_fd(dirfd);
    if (!e) return WASI_BADF;
    if (e->kind != K_DIR && e->kind != K_PREOPEN) return WASI_NOTDIR;
    if (rel_len > 1024) return WASI_NAMETOOLONG;

    char buf[1028];
    memcpy(buf, rel, rel_len);
    buf[rel_len] = 0;

    char comps[24][64];   // FS_MAX_NAME is 63
    int ncomp = 0;
    char* p = buf;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        char* s = p;
        while (*p && *p != '/') p++;
        uint32_t len = (uint32_t)(p - s);
        if (len == 1 && s[0] == '.') continue;
        if (len == 2 && s[0] == '.' && s[1] == '.') {
            if (ncomp == 0) return WASI_NOTCAPABLE;
            ncomp--;
            continue;
        }
        if (len == 0 || len >= 64 || ncomp >= 24) return WASI_NAMETOOLONG;
        memcpy(comps[ncomp], s, len);
        comps[ncomp][len] = 0;
        ncomp++;
    }

    uint32_t o = 0;
    uint32_t bl = (uint32_t)strlen(e->path);
    if (bl >= outsz) return WASI_NAMETOOLONG;
    memcpy(out, e->path, bl);
    o = bl;
    for (int i = 0; i < ncomp; i++) {
        uint32_t cl = (uint32_t)strlen(comps[i]);
        int need_sep = (o > 0 && out[o - 1] != '/');
        if (o + cl + (uint32_t)need_sep >= outsz) return WASI_NAMETOOLONG;
        if (need_sep) out[o++] = '/';
        memcpy(out + o, comps[i], cl);
        o += cl;
    }
    if (o == 0) { out[0] = '/'; o = 1; }
    out[o] = 0;
    return WASI_OK;
}

// Write a WASI filestat (64 bytes): dev@0 ino@8 filetype@16 nlink@24
// size@32 atim@40 mtim@48 ctim@56.
static void write_filestat(uint8_t* buf, uint32_t ino, uint8_t ft, uint64_t size) {
    memset(buf, 0, 64);
    uint64_t v;
    v = 0;                    memcpy(buf,     &v, 8);   // dev
    v = ino;                  memcpy(buf + 8, &v, 8);
    buf[16] = ft;
    v = 1;                    memcpy(buf + 24, &v, 8);  // nlink
    v = size;                 memcpy(buf + 32, &v, 8);
    // timestamps stay 0 - FS has no mtime
}

static uint8_t kind_filetype(uint8_t kind) {
    if (kind == K_STDIO) return WFT_CHAR;
    if (kind == K_DIR || kind == K_PREOPEN) return WFT_DIR;
    return WFT_FILE;
}

// ---- WASI-lite shim -------------------------------------------------------
// Both wasi_unstable and wasi_snapshot_preview1 names are linked.

m3ApiRawFunction(wasi_fd_write) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(wasi_iovec_t*, iovs);
    m3ApiGetArg(uint32_t, iovs_len);
    m3ApiGetArgMem(uint32_t*, nwritten);
    if (iovs_len > 1024) m3ApiReturn(WASI_INVAL);
    m3ApiCheckMem(iovs, iovs_len * sizeof(wasi_iovec_t));
    m3ApiCheckMem(nwritten, sizeof(uint32_t));
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind == K_DIR || e->kind == K_PREOPEN) m3ApiReturn(WASI_ISDIR);
    if (e->append && e->kind == K_FILE) lseek(e->host_fd, 0, SEEK_END);
    uint32_t res = 0;
    for (uint32_t i = 0; i < iovs_len; i++) {
        void* addr = m3ApiOffsetToPtr(m3ApiReadMem32(&iovs[i].buf));
        uint32_t len = m3ApiReadMem32(&iovs[i].len);
        if (!len) continue;
        m3ApiCheckMem(addr, len);
        int r = write(e->host_fd, addr, len);
        if (r < 0) m3ApiReturn(we(errno));
        res += (uint32_t)r;
        if ((uint32_t)r < len) break;
    }
    m3ApiWriteMem32(nwritten, res);
    m3ApiReturn(WASI_OK);
}

static uint32_t g_exit_code;
m3ApiRawFunction(wasi_proc_exit) {
    m3ApiGetArg(uint32_t, code);
    g_exit_code = code;
    m3ApiTrap("proc_exit");          // unwind out of the wasm call
}

m3ApiRawFunction(wasi_fd_read) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(wasi_iovec_t*, iovs);
    m3ApiGetArg(uint32_t, iovs_len);
    m3ApiGetArgMem(uint32_t*, nread);
    if (iovs_len > 1024) m3ApiReturn(WASI_INVAL);
    m3ApiCheckMem(iovs, iovs_len * sizeof(wasi_iovec_t));
    m3ApiCheckMem(nread, sizeof(uint32_t));
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind == K_DIR || e->kind == K_PREOPEN) m3ApiReturn(WASI_ISDIR);
    uint32_t res = 0;
    for (uint32_t i = 0; i < iovs_len; i++) {
        void* addr = m3ApiOffsetToPtr(m3ApiReadMem32(&iovs[i].buf));
        uint32_t len = m3ApiReadMem32(&iovs[i].len);
        if (!len) continue;
        m3ApiCheckMem(addr, len);
        int r = read(e->host_fd, addr, len);
        if (r < 0) m3ApiReturn(we(errno));
        res += (uint32_t)r;
        if ((uint32_t)r < len) break;
    }
    m3ApiWriteMem32(nread, res);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_close) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->host_fd >= 0) close(e->host_fd);
    free(e->dir_ents);
    memset(e, 0, sizeof(*e));
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_seek) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArg(int64_t, offset);
    m3ApiGetArg(uint32_t, whence);
    m3ApiGetArgMem(uint64_t*, newoffset);
    m3ApiCheckMem(newoffset, sizeof(uint64_t));
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind != K_FILE) m3ApiReturn(WASI_SPIPE);
    int r = lseek(e->host_fd, (int)offset, (int)whence);
    if (r < 0) m3ApiReturn(we(errno));
    uint64_t v = (uint64_t)r;
    memcpy(newoffset, &v, 8);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_tell) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint64_t*, offset);
    m3ApiCheckMem(offset, sizeof(uint64_t));
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind != K_FILE) m3ApiReturn(WASI_SPIPE);
    int r = lseek(e->host_fd, 0, SEEK_CUR);
    if (r < 0) m3ApiReturn(we(errno));
    uint64_t v = (uint64_t)r;
    memcpy(offset, &v, 8);
    m3ApiReturn(WASI_OK);
}

// pread/pwrite: position-save/seek/io/restore.
m3ApiRawFunction(wasi_fd_pread) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(wasi_iovec_t*, iovs);
    m3ApiGetArg(uint32_t, iovs_len);
    m3ApiGetArg(uint64_t, off);
    m3ApiGetArgMem(uint32_t*, nread);
    if (iovs_len > 1024) m3ApiReturn(WASI_INVAL);
    m3ApiCheckMem(iovs, iovs_len * sizeof(wasi_iovec_t));
    m3ApiCheckMem(nread, sizeof(uint32_t));
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind != K_FILE) m3ApiReturn(WASI_SPIPE);
    int saved = lseek(e->host_fd, 0, SEEK_CUR);
    if (saved < 0) m3ApiReturn(we(errno));
    if (lseek(e->host_fd, (int)off, SEEK_SET) < 0) m3ApiReturn(we(errno));
    uint32_t res = 0;
    for (uint32_t i = 0; i < iovs_len; i++) {
        void* a = m3ApiOffsetToPtr(m3ApiReadMem32(&iovs[i].buf));
        uint32_t len = m3ApiReadMem32(&iovs[i].len);
        if (!len) continue;
        m3ApiCheckMem(a, len);
        int r = read(e->host_fd, a, len);
        if (r < 0) { lseek(e->host_fd, saved, SEEK_SET); m3ApiReturn(we(errno)); }
        res += (uint32_t)r;
        if ((uint32_t)r < len) break;
    }
    lseek(e->host_fd, saved, SEEK_SET);
    m3ApiWriteMem32(nread, res);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_pwrite) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(wasi_iovec_t*, iovs);
    m3ApiGetArg(uint32_t, iovs_len);
    m3ApiGetArg(uint64_t, off);
    m3ApiGetArgMem(uint32_t*, nwritten);
    if (iovs_len > 1024) m3ApiReturn(WASI_INVAL);
    m3ApiCheckMem(iovs, iovs_len * sizeof(wasi_iovec_t));
    m3ApiCheckMem(nwritten, sizeof(uint32_t));
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind != K_FILE) m3ApiReturn(WASI_SPIPE);
    int saved = lseek(e->host_fd, 0, SEEK_CUR);
    if (saved < 0) m3ApiReturn(we(errno));
    if (lseek(e->host_fd, (int)off, SEEK_SET) < 0) m3ApiReturn(we(errno));
    uint32_t res = 0;
    for (uint32_t i = 0; i < iovs_len; i++) {
        void* a = m3ApiOffsetToPtr(m3ApiReadMem32(&iovs[i].buf));
        uint32_t len = m3ApiReadMem32(&iovs[i].len);
        if (!len) continue;
        m3ApiCheckMem(a, len);
        int r = write(e->host_fd, a, len);
        if (r < 0) { lseek(e->host_fd, saved, SEEK_SET); m3ApiReturn(we(errno)); }
        res += (uint32_t)r;
        if ((uint32_t)r < len) break;
    }
    lseek(e->host_fd, saved, SEEK_SET);
    m3ApiWriteMem32(nwritten, res);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_readdir) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint8_t*, buf);
    m3ApiGetArg(uint32_t, buf_len);
    m3ApiGetArg(uint64_t, cookie);
    m3ApiGetArgMem(uint32_t*, buf_used);
    m3ApiCheckMem(buf, buf_len);
    m3ApiCheckMem(buf_used, sizeof(uint32_t));
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind != K_DIR && e->kind != K_PREOPEN) m3ApiReturn(WASI_NOTDIR);

    // Slurp the whole directory on first use; cookies index the cache.
    if (!e->dir_ents) {
        uint32_t cap = 258;   // FS_MAX_CHILDREN(256) + "." + ".."
        wasi_dirent_t* ents = (wasi_dirent_t*)malloc(cap * sizeof(*ents));
        if (!ents) m3ApiReturn(WASI_NOMEM);
        uint32_t n = 0;
        strcpy(ents[n].name, ".");  ents[n].type = WFT_DIR; ents[n].ino = 0; n++;
        strcpy(ents[n].name, ".."); ents[n].type = WFT_DIR; ents[n].ino = 0; n++;
        DIR* d = opendir(e->path);
        if (d) {
            struct dirent* de;
            while ((de = readdir(d)) && n < cap) {
                strncpy(ents[n].name, de->d_name, 63);
                ents[n].name[63] = 0;
                ents[n].ino = de->d_ino;
                ents[n].type = (de->d_type == 4) ? WFT_DIR : WFT_FILE;
                n++;
            }
            closedir(d);
        }
        e->dir_ents = ents;
        e->dir_count = n;
    }

    uint64_t idx = cookie;
    uint32_t used = 0;
    while (idx < e->dir_count) {
        wasi_dirent_t* en = &e->dir_ents[idx];
        uint32_t nl = (uint32_t)strlen(en->name);
        uint32_t rec = 24 + nl;
        if (used + rec > buf_len) break;
        uint8_t* w = buf + used;
        memset(w, 0, 24);
        uint64_t next = idx + 1;
        uint64_t ino = en->ino;
        memcpy(w,     &next, 8);          // d_next
        memcpy(w + 8, &ino,  8);          // d_ino
        memcpy(w + 16, &nl,  4);          // d_namlen
        w[20] = en->type;                 // d_type
        memcpy(w + 24, en->name, nl);
        used += rec;
        idx++;
    }
    m3ApiWriteMem32(buf_used, used);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_sync) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    m3ApiReturn(fsync(e->host_fd) < 0 ? we(errno) : WASI_OK);
}

m3ApiRawFunction(wasi_fd_datasync) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    m3ApiReturn(fdatasync(e->host_fd) < 0 ? we(errno) : WASI_OK);
}

m3ApiRawFunction(wasi_fd_advise) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArg(uint64_t, off);
    m3ApiGetArg(uint64_t, len);
    m3ApiGetArg(uint32_t, advice);
    (void)off; (void)len; (void)advice;
    m3ApiReturn(wasi_get_fd(fd) ? WASI_OK : WASI_BADF);
}

m3ApiRawFunction(wasi_fd_allocate) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArg(uint64_t, off);
    m3ApiGetArg(uint64_t, len);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind == K_DIR || e->kind == K_PREOPEN) m3ApiReturn(WASI_ISDIR);
    if (e->kind != K_FILE) m3ApiReturn(WASI_BADF);
    struct stat st;
    if (fstat(e->host_fd, &st) < 0) m3ApiReturn(we(errno));
    uint64_t need = off + len;
    if (need > st.st_size) {
        if (need > 0x7FFFFFFFu) m3ApiReturn(WASI_FBIG);
        if (ftruncate(e->host_fd, (long)need) < 0) m3ApiReturn(we(errno));
    }
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_renumber) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, from);
    m3ApiGetArg(uint32_t, to);
    if (from >= WASI_MAX_FDS || to >= WASI_MAX_FDS || !g_fds[from].used)
        m3ApiReturn(WASI_BADF);
    if (from == to) m3ApiReturn(WASI_OK);
    if (g_fds[to].used) {
        if (g_fds[to].host_fd >= 0) close(g_fds[to].host_fd);
        free(g_fds[to].dir_ents);
    }
    g_fds[to] = g_fds[from];
    memset(&g_fds[from], 0, sizeof(g_fds[from]));
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_fdstat_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint8_t*, stat);
    m3ApiCheckMem(stat, 24);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    memset(stat, 0, 24);
    stat[0] = kind_filetype(e->kind);
    uint16_t fl = e->append ? WF_APPEND : 0;
    memcpy(stat + 2, &fl, 2);
    memcpy(stat + 8,  &e->rights_base, 8);
    memcpy(stat + 16, &e->rights_inh, 8);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_fdstat_set_flags) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArg(uint32_t, flags);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    e->append = (flags & WF_APPEND) ? 1 : 0;   // NONBLOCK etc. ignored
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_filestat_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint8_t*, buf);
    m3ApiCheckMem(buf, 64);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    uint32_t ino = 0;
    uint64_t size = 0;
    uint8_t ft = kind_filetype(e->kind);
    struct stat st;
    if (e->kind != K_STDIO && e->host_fd >= 0 && fstat(e->host_fd, &st) == 0) {
        ino = st.st_ino;
        size = st.st_size;
        ft = S_ISDIR(st.st_mode) ? WFT_DIR : WFT_FILE;
    }
    write_filestat(buf, ino, ft, size);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_filestat_set_size) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArg(uint64_t, size);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e) m3ApiReturn(WASI_BADF);
    if (e->kind != K_FILE) m3ApiReturn(WASI_BADF);
    if (size > 0x7FFFFFFFu) m3ApiReturn(WASI_FBIG);
    m3ApiReturn(ftruncate(e->host_fd, (long)size) < 0 ? we(errno) : WASI_OK);
}

m3ApiRawFunction(wasi_fd_filestat_set_times) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArg(uint64_t, atim);
    m3ApiGetArg(uint64_t, mtim);
    m3ApiGetArg(uint32_t, fst_flags);
    (void)atim; (void)mtim; (void)fst_flags;
    m3ApiReturn(wasi_get_fd(fd) ? WASI_OK : WASI_BADF);   // no timestamps in FS
}

m3ApiRawFunction(wasi_fd_prestat_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint8_t*, buf);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e || e->kind != K_PREOPEN) m3ApiReturn(WASI_BADF);
    m3ApiCheckMem(buf, 8);
    memset(buf, 0, 8);
    buf[0] = 0;                                  // prestat dir
    uint32_t nl = (uint32_t)strlen(e->path);
    memcpy(buf + 4, &nl, 4);                     // pr_name_len
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_fd_prestat_dir_name) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint8_t*, buf);
    m3ApiGetArg(uint32_t, len);
    wasi_fd_t* e = wasi_get_fd(fd);
    if (!e || e->kind != K_PREOPEN) m3ApiReturn(WASI_BADF);
    uint32_t nl = (uint32_t)strlen(e->path);
    if (len < nl) m3ApiReturn(WASI_NAMETOOLONG);
    m3ApiCheckMem(buf, nl);
    memcpy(buf, e->path, nl);
    m3ApiReturn(WASI_OK);
}

// ---- path_* -------------------------------------------------------------

m3ApiRawFunction(wasi_path_open) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, dirfd);
    m3ApiGetArg(uint32_t, dirflags);        // LOOKUP_SYMLINK_FOLLOW - no links
    m3ApiGetArgMem(uint8_t*, path);
    m3ApiGetArg(uint32_t, path_len);
    m3ApiGetArg(uint32_t, oflags);
    m3ApiGetArg(uint64_t, rights_base);
    m3ApiGetArg(uint64_t, rights_inh);
    m3ApiGetArg(uint32_t, fdflags);
    m3ApiGetArgMem(uint32_t*, opened_fd);
    m3ApiCheckMem(path, path_len);
    m3ApiCheckMem(opened_fd, sizeof(uint32_t));
    (void)dirflags;

    char hpath[128];
    uint32_t err = resolve_path(dirfd, path, path_len, hpath, sizeof(hpath));
    if (err) m3ApiReturn(err);

    struct stat st;
    if (stat(hpath, &st) == 0 && S_ISDIR(st.st_mode)) {
        // Opening a dir read-only is allowed even without OFLAG_DIRECTORY
        // (posix open(2) semantics; Go's os.Open relies on it). A write
        // open of a directory is EISDIR.
        if (rights_base & WR_FD_WRITE) m3ApiReturn(WASI_ISDIR);
        int hfd = open(hpath, O_RDONLY);
        if (hfd < 0) m3ApiReturn(we(errno));
        int g = wasi_alloc_fd(K_DIR, hfd, rights_base, rights_inh);
        if (g < 0) { close(hfd); m3ApiReturn(WASI_MFILE); }
        strncpy(g_fds[g].path, hpath, sizeof(g_fds[g].path) - 1);
        m3ApiWriteMem32(opened_fd, (uint32_t)g);
        m3ApiReturn(WASI_OK);
    }
    if (oflags & WO_DIR) {
        if (stat(hpath, &st) == 0) m3ApiReturn(WASI_NOTDIR);
        m3ApiReturn(we(errno));
    }

    uint32_t want_w = (rights_base & WR_FD_WRITE) != 0;
    uint32_t want_r = (rights_base & WR_FD_READ) != 0;
    int flags = want_w ? (want_r ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (oflags & WO_CREAT) flags |= O_CREAT;
    if (oflags & WO_EXCL)  flags |= O_EXCL;
    if (oflags & WO_TRUNC) flags |= O_TRUNC;
    if (fdflags & WF_APPEND) flags |= O_APPEND;
    int hfd = open(hpath, flags);
    if (hfd < 0) m3ApiReturn(we(errno));
    int g = wasi_alloc_fd(K_FILE, hfd, rights_base, rights_inh);
    if (g < 0) { close(hfd); m3ApiReturn(WASI_MFILE); }
    g_fds[g].append = (fdflags & WF_APPEND) ? 1 : 0;
    strncpy(g_fds[g].path, hpath, sizeof(g_fds[g].path) - 1);
    m3ApiWriteMem32(opened_fd, (uint32_t)g);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_path_filestat_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArg(uint32_t, flags);           // lookupflags - no links
    m3ApiGetArgMem(uint8_t*, path);
    m3ApiGetArg(uint32_t, path_len);
    m3ApiGetArgMem(uint8_t*, buf);
    m3ApiCheckMem(path, path_len);
    m3ApiCheckMem(buf, 64);
    (void)flags;
    char hpath[128];
    uint32_t err = resolve_path(fd, path, path_len, hpath, sizeof(hpath));
    if (err) m3ApiReturn(err);
    struct stat st;
    if (stat(hpath, &st) < 0) m3ApiReturn(we(errno));
    write_filestat(buf, st.st_ino,
                   S_ISDIR(st.st_mode) ? WFT_DIR : WFT_FILE, st.st_size);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_path_filestat_set_times) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArg(uint32_t, flags);
    m3ApiGetArgMem(uint8_t*, path);
    m3ApiGetArg(uint32_t, path_len);
    m3ApiGetArg(uint64_t, atim);
    m3ApiGetArg(uint64_t, mtim);
    m3ApiGetArg(uint32_t, fst_flags);
    (void)flags; (void)atim; (void)mtim; (void)fst_flags;
    m3ApiCheckMem(path, path_len);
    char hpath[128];
    m3ApiReturn(resolve_path(fd, path, path_len, hpath, sizeof(hpath)));
}

m3ApiRawFunction(wasi_path_create_directory) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint8_t*, path);
    m3ApiGetArg(uint32_t, path_len);
    m3ApiCheckMem(path, path_len);
    char hpath[128];
    uint32_t err = resolve_path(fd, path, path_len, hpath, sizeof(hpath));
    if (err) m3ApiReturn(err);
    m3ApiReturn(mkdir(hpath, 0755) < 0 ? we(errno) : WASI_OK);
}

m3ApiRawFunction(wasi_path_remove_directory) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint8_t*, path);
    m3ApiGetArg(uint32_t, path_len);
    m3ApiCheckMem(path, path_len);
    char hpath[128];
    uint32_t err = resolve_path(fd, path, path_len, hpath, sizeof(hpath));
    if (err) m3ApiReturn(err);
    m3ApiReturn(rmdir(hpath) < 0 ? we(errno) : WASI_OK);
}

m3ApiRawFunction(wasi_path_unlink_file) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd);
    m3ApiGetArgMem(uint8_t*, path);
    m3ApiGetArg(uint32_t, path_len);
    m3ApiCheckMem(path, path_len);
    char hpath[128];
    uint32_t err = resolve_path(fd, path, path_len, hpath, sizeof(hpath));
    if (err) m3ApiReturn(err);
    m3ApiReturn(unlink(hpath) < 0 ? we(errno) : WASI_OK);
}

m3ApiRawFunction(wasi_path_rename) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, fd_old);
    m3ApiGetArgMem(uint8_t*, old_path);
    m3ApiGetArg(uint32_t, old_len);
    m3ApiGetArg(uint32_t, fd_new);
    m3ApiGetArgMem(uint8_t*, new_path);
    m3ApiGetArg(uint32_t, new_len);
    m3ApiCheckMem(old_path, old_len);
    m3ApiCheckMem(new_path, new_len);
    char ho[128], hn[128];
    uint32_t err = resolve_path(fd_old, old_path, old_len, ho, sizeof(ho));
    if (err) m3ApiReturn(err);
    err = resolve_path(fd_new, new_path, new_len, hn, sizeof(hn));
    if (err) m3ApiReturn(err);
    m3ApiReturn(rename(ho, hn) < 0 ? we(errno) : WASI_OK);
}

m3ApiRawFunction(wasi_path_link) {
    m3ApiReturnType(uint32_t);
    m3ApiReturn(WASI_NOSYS);                    // FS has no links
}
m3ApiRawFunction(wasi_path_symlink) {
    m3ApiReturnType(uint32_t);
    m3ApiReturn(WASI_NOSYS);
}
m3ApiRawFunction(wasi_path_readlink) {
    m3ApiReturnType(uint32_t);
    m3ApiReturn(WASI_NOSYS);
}

// ---- args / env / time / misc --------------------------------------------
static int g_wasi_argc;
static char** g_wasi_argv;
m3ApiRawFunction(wasi_args_sizes_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArgMem(uint32_t*, argc_p);
    m3ApiGetArgMem(uint32_t*, argv_buf_size);
    m3ApiCheckMem(argc_p, 4); m3ApiCheckMem(argv_buf_size, 4);
    uint32_t sz = 0;
    for (int i = 0; i < g_wasi_argc; i++) sz += strlen(g_wasi_argv[i]) + 1;
    m3ApiWriteMem32(argc_p, (uint32_t)g_wasi_argc);
    m3ApiWriteMem32(argv_buf_size, sz);
    m3ApiReturn(WASI_OK);
}
m3ApiRawFunction(wasi_args_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArgMem(uint32_t*, argv_ptrs);
    m3ApiGetArgMem(uint8_t*, argv_buf);
    uint32_t need = 0;
    for (int i = 0; i < g_wasi_argc; i++) need += strlen(g_wasi_argv[i]) + 1;
    m3ApiCheckMem(argv_ptrs, (uint32_t)g_wasi_argc * 4);
    m3ApiCheckMem(argv_buf, need);
    uint32_t off = 0;
    for (int i = 0; i < g_wasi_argc; i++) {
        size_t l = strlen(g_wasi_argv[i]) + 1;
        m3ApiWriteMem32(&argv_ptrs[i], m3ApiPtrToOffset(argv_buf) + off);
        memcpy(argv_buf + off, g_wasi_argv[i], l);
        off += (uint32_t)l;
    }
    m3ApiReturn(WASI_OK);
}

static const char g_wasi_env0[] = "HOME=/APPDATA";
static const char g_wasi_env1[] = "PATH=/APPS";
static const char g_wasi_env2[] = "TERM=xterm";
m3ApiRawFunction(wasi_environ_sizes_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArgMem(uint32_t*, count_p);
    m3ApiGetArgMem(uint32_t*, size_p);
    m3ApiCheckMem(count_p, 4); m3ApiCheckMem(size_p, 4);
    m3ApiWriteMem32(count_p, 3);
    m3ApiWriteMem32(size_p, (uint32_t)(sizeof(g_wasi_env0) + sizeof(g_wasi_env1)
                                       + sizeof(g_wasi_env2)));
    m3ApiReturn(WASI_OK);
}
m3ApiRawFunction(wasi_environ_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArgMem(uint32_t*, env_ptrs);
    m3ApiGetArgMem(uint8_t*, env_buf);
    uint32_t total = sizeof(g_wasi_env0) + sizeof(g_wasi_env1) + sizeof(g_wasi_env2);
    m3ApiCheckMem(env_ptrs, 3 * 4);
    m3ApiCheckMem(env_buf, total);
    uint32_t base = m3ApiPtrToOffset(env_buf);
    memcpy(env_buf, g_wasi_env0, sizeof(g_wasi_env0));
    memcpy(env_buf + sizeof(g_wasi_env0), g_wasi_env1, sizeof(g_wasi_env1));
    memcpy(env_buf + sizeof(g_wasi_env0) + sizeof(g_wasi_env1),
           g_wasi_env2, sizeof(g_wasi_env2));
    m3ApiWriteMem32(&env_ptrs[0], base);
    m3ApiWriteMem32(&env_ptrs[1], base + (uint32_t)sizeof(g_wasi_env0));
    m3ApiWriteMem32(&env_ptrs[2], base + (uint32_t)(sizeof(g_wasi_env0)
                                                  + sizeof(g_wasi_env1)));
    m3ApiReturn(WASI_OK);
}

// random_get - seeds Go's map hashing; timer+PID+LCG is plenty for a guest.
m3ApiRawFunction(wasi_random_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArgMem(uint8_t*, buf);
    m3ApiGetArg(uint32_t, len);
    m3ApiCheckMem(buf, len);
    static uint32_t rng_state = 0x9E3779B9u;
    uint32_t mix = (uint32_t)getpid() ^ (uint32_t)(intptr_t)buf;
    for (uint32_t i = 0; i < len; i++) {
        rng_state = rng_state * 1664525u + 1013904223u + mix;
        buf[i] = (uint8_t)(rng_state >> 24);
    }
    m3ApiReturn(WASI_OK);
}

// clock_time_get - nanoseconds; our tick granularity is ~ms, fine for Go.
m3ApiRawFunction(wasi_clock_time_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, clockid);
    m3ApiGetArg(uint64_t, precision);
    m3ApiGetArgMem(uint64_t*, out);
    m3ApiCheckMem(out, sizeof(uint64_t));
    (void)precision;
    static uint64_t mono_ns = 0;
    int s = (int)time(0);
    mono_ns += 1000000u;
    *out = (clockid == 1) ? mono_ns : (uint64_t)s * 1000000000ull;
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_clock_res_get) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, clockid);
    m3ApiGetArgMem(uint64_t*, out);
    m3ApiCheckMem(out, sizeof(uint64_t));
    (void)clockid;
    *out = 1000000ull;                       // ~1ms tick
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_sched_yield) {
    m3ApiReturnType(uint32_t);
    usleep(0);                               // give the scheduler a tick
    m3ApiReturn(WASI_OK);
}

// poll_oneoff - clock subscriptions sleep; fd subscriptions report ready
// immediately (spurious readiness is spec-legal; host read() blocks as usual).
m3ApiRawFunction(wasi_poll_oneoff) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArgMem(const uint8_t*, in);
    m3ApiGetArgMem(uint8_t*, out);
    m3ApiGetArg(uint32_t, nsubscriptions);
    m3ApiGetArgMem(uint32_t*, nevents);
    if (nsubscriptions > 1024) m3ApiReturn(WASI_INVAL);
    m3ApiCheckMem(in, nsubscriptions * 48);
    m3ApiCheckMem(out, nsubscriptions * 32);
    m3ApiCheckMem(nevents, 4);
    uint64_t earliest = ~0ull, clk_user = 0;
    uint32_t nev = 0;
    for (uint32_t i = 0; i < nsubscriptions; i++) {
        const uint8_t* sub = in + i * 48;
        uint8_t tag = sub[8];               // 0=clock 1=fd_read 2=fd_write
        if (tag == 1 || tag == 2) {
            uint32_t gfd;
            memcpy(&gfd, sub + 16, 4);
            uint8_t* ev = out + nev * 32;
            memset(ev, 0, 32);
            memcpy(ev, sub, 8);             // userdata
            if (!wasi_get_fd(gfd)) {
                uint16_t e = WASI_BADF;
                memcpy(ev + 8, &e, 2);
            }
            ev[10] = tag;
            nev++;
        } else if (tag == 0) {
            uint64_t timeout;
            memcpy(&timeout, sub + 24, 8);
            if (timeout < earliest) {
                earliest = timeout;
                memcpy(&clk_user, sub, 8);
            }
        }
    }
    if (!nev && earliest != ~0ull) {
        if (earliest) usleep((unsigned)(earliest / 1000u));
        memset(out, 0, 32);
        memcpy(out, &clk_user, 8);
        nev = 1;
    }
    m3ApiWriteMem32(nevents, nev);
    m3ApiReturn(WASI_OK);
}

m3ApiRawFunction(wasi_proc_raise) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, sig);
    m3ApiReturn(kill(getpid(), (int)sig) < 0 ? we(errno) : WASI_OK);
}


// ---- Gemini host imports ---------------------------------------------------
// These imports are deliberately small and language-neutral: pointers are
// guest linear-memory offsets and strings carry explicit lengths. TinyGo,
// Rust/AssemblyScript/C-to-WASM, and handwritten WASM can all bind the same
// namespace without depending on libc or WASI.

static void gemini_copy_string(void* ptr, uint32_t len, char* out, uint32_t cap) {
    if (len >= cap) len = cap - 1;
    memcpy(out, ptr, len);
    out[len] = 0;
}

m3ApiRawFunction(gemini_window_create) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, x);
    m3ApiGetArg(uint32_t, y);
    m3ApiGetArg(uint32_t, width);
    m3ApiGetArg(uint32_t, height);
    m3ApiGetArgMem(void*, title_ptr);
    m3ApiGetArg(uint32_t, title_len);
    if (title_len) m3ApiCheckMem(title_ptr, title_len);
    char title[96];
    gemini_copy_string(title_ptr, title_len, title, sizeof(title));
    m3ApiReturn((uint32_t)(uintptr_t)gk_win_create((int)x, (int)y,
        (int)width, (int)height, title));
}

m3ApiRawFunction(gemini_window_create_content) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, x);
    m3ApiGetArg(uint32_t, y);
    m3ApiGetArg(uint32_t, width);
    m3ApiGetArg(uint32_t, height);
    m3ApiGetArgMem(void*, title_ptr);
    m3ApiGetArg(uint32_t, title_len);
    if (title_len) m3ApiCheckMem(title_ptr, title_len);
    char title[96];
    gemini_copy_string(title_ptr, title_len, title, sizeof(title));
    m3ApiReturn((uint32_t)(uintptr_t)gk_win_create_content((int)x, (int)y,
        (int)width, (int)height, title));
}

m3ApiRawFunction(gemini_fill_rect) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, win);
    m3ApiGetArg(uint32_t, x);
    m3ApiGetArg(uint32_t, y);
    m3ApiGetArg(uint32_t, width);
    m3ApiGetArg(uint32_t, height);
    m3ApiGetArg(uint32_t, color);
    m3ApiReturn(gk_fill_rect((gk_win_t)(uintptr_t)win, (int)x, (int)y,
        width, height, color));
}

m3ApiRawFunction(gemini_draw_string) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, win);
    m3ApiGetArg(uint32_t, x);
    m3ApiGetArg(uint32_t, y);
    m3ApiGetArgMem(void*, text_ptr);
    m3ApiGetArg(uint32_t, text_len);
    m3ApiGetArg(uint32_t, color);
    if (text_len) m3ApiCheckMem(text_ptr, text_len);
    char text[256];
    gemini_copy_string(text_ptr, text_len, text, sizeof(text));
    m3ApiReturn(gk_draw_string((gk_win_t)(uintptr_t)win, (int)x, (int)y,
        text, color));
}

m3ApiRawFunction(gemini_set_pixel) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, win);
    m3ApiGetArg(uint32_t, x);
    m3ApiGetArg(uint32_t, y);
    m3ApiGetArg(uint32_t, color);
    m3ApiReturn(gk_set_pixel((gk_win_t)(uintptr_t)win, (int)x, (int)y, color));
}

m3ApiRawFunction(gemini_blit) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, win);
    m3ApiGetArg(uint32_t, x);
    m3ApiGetArg(uint32_t, y);
    m3ApiGetArg(uint32_t, width);
    m3ApiGetArg(uint32_t, height);
    m3ApiGetArgMem(uint32_t*, pixels);
    uint64_t bytes = (uint64_t)width * (uint64_t)height * 4u;
    if (bytes > (uint64_t)GK_GUI_MAX_BLIT_PIXELS * 4u) m3ApiReturn(-GK_ERR_INVAL);
    if (bytes) m3ApiCheckMem(pixels, (uint32_t)bytes);
    m3ApiReturn(gk_blit((gk_win_t)(uintptr_t)win, (int)x, (int)y,
        width, height, pixels));
}

typedef struct {
    uint32_t width, height, stride, pixels_offset, capacity_pixels;
} wasm_canvas_view_t;

typedef struct {
    uint32_t first_char, glyph_count, glyph_width, glyph_height;
    uint32_t advance_x, line_height, row_stride_bytes, glyph_stride_bytes;
    uint32_t data_offset, data_capacity, format;
} wasm_bitmap_font_t;

typedef struct {
    uint32_t op;
    int32_t a[8];
    uint32_t u[8];
    uint32_t source_offset;
    uint32_t source_width, source_height, source_stride, source_capacity;
    uint32_t points_offset, point_count;
    uint32_t intersections_offset, intersection_capacity;
    uint32_t font_offset;
    uint32_t text_offset, text_length;
    uint32_t color, window;
    uint32_t present_scratch_offset, present_scratch_capacity;
    uint32_t ttf_fonts_offset, ttf_font_count;
    uint32_t ttf_data_offset, ttf_data_size;
    uint32_t ttf_font_index, ttf_pixel_height_bits;
    uint32_t ttf_result_offset;
} wasm_canvas_request_t;

m3ApiRawFunction(gemini_canvas_dispatch) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, view_offset);
    m3ApiGetArg(uint32_t, request_offset);
    uint8_t* view_bytes = (uint8_t*)m3ApiOffsetToPtr(view_offset);
    uint8_t* request_bytes = (uint8_t*)m3ApiOffsetToPtr(request_offset);
    m3ApiCheckMem(view_bytes, sizeof(wasm_canvas_view_t));
    m3ApiCheckMem(request_bytes, sizeof(wasm_canvas_request_t));

    const wasm_canvas_view_t* guest_view = (const wasm_canvas_view_t*)view_bytes;
    const wasm_canvas_request_t* guest_req =
        (const wasm_canvas_request_t*)request_bytes;
    uint64_t canvas_bytes = (uint64_t)guest_view->capacity_pixels * 4u;
    if (!guest_view->pixels_offset || canvas_bytes > UINT32_MAX)
        m3ApiReturn(-GK_ERR_INVAL);
    uint32_t* canvas_pixels =
        (uint32_t*)m3ApiOffsetToPtr(guest_view->pixels_offset);
    m3ApiCheckMem(canvas_pixels, (uint32_t)canvas_bytes);

    gk_canvas_t canvas = {
        guest_view->width, guest_view->height, guest_view->stride,
        canvas_pixels, guest_view->capacity_pixels
    };
    gk_canvas_request_t request;
    memset(&request, 0, sizeof(request));
    request.op = guest_req->op;
    memcpy(request.a, guest_req->a, sizeof(request.a));
    memcpy(request.u, guest_req->u, sizeof(request.u));
    request.source_width = guest_req->source_width;
    request.source_height = guest_req->source_height;
    request.source_stride = guest_req->source_stride;
    request.source_capacity = guest_req->source_capacity;
    request.point_count = guest_req->point_count;
    request.intersection_capacity = guest_req->intersection_capacity;
    request.text_length = guest_req->text_length;
    request.color = guest_req->color;
    request.window = (gk_win_t)(uintptr_t)guest_req->window;
    request.present_scratch_capacity = guest_req->present_scratch_capacity;
    gk_bitmap_font_t native_font;

    if (guest_req->source_capacity) {
        uint64_t bytes = (uint64_t)guest_req->source_capacity * 4u;
        if (!guest_req->source_offset || bytes > UINT32_MAX)
            m3ApiReturn(-GK_ERR_INVAL);
        request.source = (const uint32_t*)m3ApiOffsetToPtr(
            guest_req->source_offset);
        m3ApiCheckMem(request.source, (uint32_t)bytes);
    }
    if (guest_req->point_count) {
        uint64_t bytes = (uint64_t)guest_req->point_count *
                         sizeof(gk_canvas_point_t);
        if (!guest_req->points_offset || bytes > UINT32_MAX)
            m3ApiReturn(-GK_ERR_INVAL);
        request.points = (const gk_canvas_point_t*)m3ApiOffsetToPtr(
            guest_req->points_offset);
        m3ApiCheckMem(request.points, (uint32_t)bytes);
    }
    if (guest_req->intersection_capacity) {
        uint64_t bytes = (uint64_t)guest_req->intersection_capacity * 4u;
        if (!guest_req->intersections_offset || bytes > UINT32_MAX)
            m3ApiReturn(-GK_ERR_INVAL);
        request.intersections = (int32_t*)m3ApiOffsetToPtr(
            guest_req->intersections_offset);
        m3ApiCheckMem(request.intersections, (uint32_t)bytes);
    }
    if (guest_req->font_offset) {
        m3ApiCheckMem(m3ApiOffsetToPtr(guest_req->font_offset),
                      sizeof(wasm_bitmap_font_t));
        const wasm_bitmap_font_t* guest_font =
            (const wasm_bitmap_font_t*)m3ApiOffsetToPtr(guest_req->font_offset);
        native_font.first_char = guest_font->first_char;
        native_font.glyph_count = guest_font->glyph_count;
        native_font.glyph_width = guest_font->glyph_width;
        native_font.glyph_height = guest_font->glyph_height;
        native_font.advance_x = guest_font->advance_x;
        native_font.line_height = guest_font->line_height;
        native_font.row_stride_bytes = guest_font->row_stride_bytes;
        native_font.glyph_stride_bytes = guest_font->glyph_stride_bytes;
        native_font.data_capacity = guest_font->data_capacity;
        native_font.format = guest_font->format;
        if (guest_font->data_capacity) {
            if (!guest_font->data_offset)
                m3ApiReturn(-GK_ERR_INVAL);
            native_font.data = (const uint8_t*)m3ApiOffsetToPtr(
                guest_font->data_offset);
            m3ApiCheckMem(native_font.data, guest_font->data_capacity);
        } else {
            native_font.data = 0;
        }
        request.font = &native_font;
    }
    if (guest_req->text_length) {
        if (!guest_req->text_offset)
            m3ApiReturn(-GK_ERR_INVAL);
        request.text = (const uint8_t*)m3ApiOffsetToPtr(guest_req->text_offset);
        m3ApiCheckMem(request.text, guest_req->text_length);
    }
    if (guest_req->present_scratch_capacity) {
        uint64_t bytes = (uint64_t)guest_req->present_scratch_capacity * 4u;
        if (!guest_req->present_scratch_offset || bytes > UINT32_MAX)
            m3ApiReturn(-GK_ERR_INVAL);
        request.present_scratch = (uint32_t*)m3ApiOffsetToPtr(
            guest_req->present_scratch_offset);
        m3ApiCheckMem(request.present_scratch, (uint32_t)bytes);
    }
    if (guest_req->op >= GK_CANVAS_OP_TTF_VALIDATE) {
        // TrueType bridge operations. Font handles are 192-byte value
        // storage (GK_TTF_STORAGE_WORDS 32-bit words) the guest owns in its
        // linear memory; init ops write one handle, measure/draw read a
        // contiguous chain of them.
        request.ttf_font_count = guest_req->ttf_font_count;
        request.ttf_data_size = guest_req->ttf_data_size;
        request.ttf_font_index = guest_req->ttf_font_index;
        request.ttf_pixel_height_bits = guest_req->ttf_pixel_height_bits;
        uint32_t font_handles = 0;
        if (guest_req->op == GK_CANVAS_OP_TTF_INIT ||
            guest_req->op == GK_CANVAS_OP_TTF_INIT_CHECKED) {
            font_handles = 1;
        } else if (guest_req->op == GK_CANVAS_OP_TTF_LINE_HEIGHT ||
                   guest_req->op == GK_CANVAS_OP_TTF_MEASURE ||
                   guest_req->op == GK_CANVAS_OP_TTF_DRAW) {
            font_handles = guest_req->ttf_font_count;
            if (!font_handles || font_handles > 16)
                m3ApiReturn(-GK_ERR_INVAL);
        }
        if (font_handles) {
            uint64_t bytes = (uint64_t)font_handles * 192u;
            if (!guest_req->ttf_fonts_offset)
                m3ApiReturn(-GK_ERR_INVAL);
            request.ttf_fonts = m3ApiOffsetToPtr(guest_req->ttf_fonts_offset);
            m3ApiCheckMem(request.ttf_fonts, (uint32_t)bytes);
        }
        if (guest_req->ttf_data_size) {
            if (!guest_req->ttf_data_offset)
                m3ApiReturn(-GK_ERR_INVAL);
            const void* guest_data = m3ApiOffsetToPtr(guest_req->ttf_data_offset);
            m3ApiCheckMem((void*)guest_data, guest_req->ttf_data_size);
            if (guest_req->op == GK_CANVAS_OP_TTF_INIT ||
                guest_req->op == GK_CANVAS_OP_TTF_INIT_CHECKED) {
                // Font bytes must outlive the initialized handle, but the
                // handle stores host pointers into whatever memory they came
                // from. Guest linear memory can be reallocated by
                // memory.grow, which would silently dangle those pointers on
                // every later measure/draw dispatch. Copy the bytes into
                // host memory so the parsed font stays valid no matter how
                // the guest heap moves. Copies are deliberately never freed
                // (handles have no destroy operation); the total is bounded
                // by the fonts an app initializes and released at exit.
                void* copy = malloc(guest_req->ttf_data_size);
                if (!copy)
                    m3ApiReturn(-GK_ERR_NOMEM);
                memcpy(copy, guest_data, guest_req->ttf_data_size);
                request.ttf_data = copy;
            } else {
                request.ttf_data = guest_data;
            }
        }
        if (guest_req->ttf_result_offset) {
            request.ttf_result =
                (uint32_t*)m3ApiOffsetToPtr(guest_req->ttf_result_offset);
            m3ApiCheckMem(request.ttf_result, 4);
        }
        m3ApiReturn(gk_ttf_bridge_dispatch(&canvas, &request));
    }
    m3ApiReturn(gk_canvas_bridge_dispatch(&canvas, &request));
}

m3ApiRawFunction(gemini_read_pixels) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, win);
    m3ApiGetArg(uint32_t, x);
    m3ApiGetArg(uint32_t, y);
    m3ApiGetArg(uint32_t, width);
    m3ApiGetArg(uint32_t, height);
    m3ApiGetArgMem(uint32_t*, pixels);
    uint64_t bytes = (uint64_t)width * (uint64_t)height * 4u;
    if (bytes > (uint64_t)GK_GUI_MAX_BLIT_PIXELS * 4u) m3ApiReturn(-GK_ERR_INVAL);
    if (bytes) m3ApiCheckMem(pixels, (uint32_t)bytes);
    m3ApiReturn(gk_read_pixels((gk_win_t)(uintptr_t)win, (int)x, (int)y,
        width, height, pixels));
}

m3ApiRawFunction(gemini_poll_event) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, win);
    m3ApiGetArgMem(gk_event_t*, ev);
    m3ApiCheckMem(ev, sizeof(gk_event_t));
    m3ApiReturn(gk_poll_event((gk_win_t)(uintptr_t)win, ev));
}

m3ApiRawFunction(gemini_set_title) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, win);
    m3ApiGetArgMem(void*, title_ptr);
    m3ApiGetArg(uint32_t, title_len);
    if (title_len) m3ApiCheckMem(title_ptr, title_len);
    char title[96];
    gemini_copy_string(title_ptr, title_len, title, sizeof(title));
    m3ApiReturn(gk_win_set_title((gk_win_t)(uintptr_t)win, title));
}

m3ApiRawFunction(gemini_window_state) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, win);
    m3ApiGetArg(uint32_t, operation);
    m3ApiGetArg(uint32_t, a);
    m3ApiGetArg(uint32_t, b);
    if (operation == GK_WIN_STATE_GEOMETRY) {
        m3ApiReturn((int32_t)gk_syscall5(GK_SYS_GUI_WIN_STATE, win, operation, a, b, 0));
    }
    m3ApiReturn(gk_win_state((gk_win_t)(uintptr_t)win, operation));
}

m3ApiRawFunction(gemini_ticks) {
    m3ApiReturnType(uint32_t);
    m3ApiReturn(gk_ticks());
}

m3ApiRawFunction(gemini_sleep_ms) {
    m3ApiGetArg(uint32_t, ms);
    gk_sleep_ms(ms);
    m3ApiSuccess();
}

m3ApiRawFunction(gemini_beep) {
    m3ApiReturnType(int32_t);
    m3ApiGetArg(uint32_t, freq_hz);
    m3ApiReturn(gk_beep(freq_hz));
}

m3ApiRawFunction(gemini_abi_version) {
    m3ApiReturnType(uint32_t);
    m3ApiReturn(gk_abi_version());
}

m3ApiRawFunction(gemini_capabilities) {
    m3ApiReturnType(uint32_t);
    m3ApiGetArg(uint32_t, word);
    m3ApiReturn(gk_capabilities(word));
}

static void link_gemini(IM3Module mod) {
    m3_LinkRawFunction(mod, "gemini", "window_create",         "i(iiii*i)", &gemini_window_create);
    m3_LinkRawFunction(mod, "gemini", "window_create_content", "i(iiii*i)", &gemini_window_create_content);
    m3_LinkRawFunction(mod, "gemini", "fill_rect",             "i(iiiiii)", &gemini_fill_rect);
    m3_LinkRawFunction(mod, "gemini", "draw_string",           "i(iii*ii)", &gemini_draw_string);
    m3_LinkRawFunction(mod, "gemini", "set_pixel",             "i(iiii)",   &gemini_set_pixel);
    m3_LinkRawFunction(mod, "gemini", "blit",                  "i(iiiii*)", &gemini_blit);
    /* TinyGo passes these guest pointers as i32 linear-memory offsets. */
    M3Result canvas_link = m3_LinkRawFunction(
        mod, "gemini", "canvas_dispatch", "i(ii)", &gemini_canvas_dispatch);
    if (canvas_link) {
        fprintf(stderr, "wasm: canvas dispatch link failed: %s\n", canvas_link);
    }
    m3_LinkRawFunction(mod, "gemini", "read_pixels",           "i(iiiii*)", &gemini_read_pixels);
    m3_LinkRawFunction(mod, "gemini", "poll_event",            "i(i*)",     &gemini_poll_event);
    m3_LinkRawFunction(mod, "gemini", "set_title",             "i(i*i)",    &gemini_set_title);
    m3_LinkRawFunction(mod, "gemini", "window_state",          "i(iiii)",   &gemini_window_state);
    m3_LinkRawFunction(mod, "gemini", "ticks",                 "i()",       &gemini_ticks);
    m3_LinkRawFunction(mod, "gemini", "sleep_ms",              "v(i)",      &gemini_sleep_ms);
    m3_LinkRawFunction(mod, "gemini", "beep",                  "i(i)",      &gemini_beep);
    m3_LinkRawFunction(mod, "gemini", "abi_version",           "i()",       &gemini_abi_version);
    m3_LinkRawFunction(mod, "gemini", "capabilities",          "i(i)",      &gemini_capabilities);
}

static void link_wasi_lite(IM3Module mod) {
    static const char* names[] = {"wasi_unstable", "wasi_snapshot_preview1"};
    for (int i = 0; i < 2; i++) {
        m3_LinkRawFunction(mod, names[i], "fd_write",  "i(i*i*)", &wasi_fd_write);
        m3_LinkRawFunction(mod, names[i], "proc_exit", "v(i)",    &wasi_proc_exit);
        m3_LinkRawFunction(mod, names[i], "fd_read",   "i(i*i*)", &wasi_fd_read);
        m3_LinkRawFunction(mod, names[i], "fd_close",  "i(i)",    &wasi_fd_close);
        m3_LinkRawFunction(mod, names[i], "fd_seek",   "i(iIi*)", &wasi_fd_seek);
        m3_LinkRawFunction(mod, names[i], "fd_tell",   "i(i*)",   &wasi_fd_tell);
        m3_LinkRawFunction(mod, names[i], "fd_pread",  "i(i*iI*)",&wasi_fd_pread);
        m3_LinkRawFunction(mod, names[i], "fd_pwrite", "i(i*iI*)",&wasi_fd_pwrite);
        m3_LinkRawFunction(mod, names[i], "fd_readdir","i(i*iI*)",&wasi_fd_readdir);
        m3_LinkRawFunction(mod, names[i], "fd_sync",   "i(i)",    &wasi_fd_sync);
        m3_LinkRawFunction(mod, names[i], "fd_datasync","i(i)",   &wasi_fd_datasync);
        m3_LinkRawFunction(mod, names[i], "fd_advise", "i(iIIi)", &wasi_fd_advise);
        m3_LinkRawFunction(mod, names[i], "fd_allocate","i(iII)", &wasi_fd_allocate);
        m3_LinkRawFunction(mod, names[i], "fd_renumber","i(ii)",  &wasi_fd_renumber);
        m3_LinkRawFunction(mod, names[i], "fd_fdstat_get",      "i(i*)", &wasi_fd_fdstat_get);
        m3_LinkRawFunction(mod, names[i], "fd_fdstat_set_flags","i(ii)", &wasi_fd_fdstat_set_flags);
        m3_LinkRawFunction(mod, names[i], "fd_filestat_get",    "i(i*)", &wasi_fd_filestat_get);
        m3_LinkRawFunction(mod, names[i], "fd_filestat_set_size","i(iI)",&wasi_fd_filestat_set_size);
        m3_LinkRawFunction(mod, names[i], "fd_filestat_set_times","i(iIIi)",&wasi_fd_filestat_set_times);
        m3_LinkRawFunction(mod, names[i], "fd_prestat_get",     "i(i*)", &wasi_fd_prestat_get);
        m3_LinkRawFunction(mod, names[i], "fd_prestat_dir_name","i(i*i)",&wasi_fd_prestat_dir_name);
        m3_LinkRawFunction(mod, names[i], "path_open",          "i(ii*iiIIi*)",&wasi_path_open);
        m3_LinkRawFunction(mod, names[i], "path_filestat_get",  "i(ii*i*)",&wasi_path_filestat_get);
        m3_LinkRawFunction(mod, names[i], "path_filestat_set_times","i(ii*iIIi)",&wasi_path_filestat_set_times);
        m3_LinkRawFunction(mod, names[i], "path_create_directory","i(i*i)",&wasi_path_create_directory);
        m3_LinkRawFunction(mod, names[i], "path_remove_directory","i(i*i)",&wasi_path_remove_directory);
        m3_LinkRawFunction(mod, names[i], "path_unlink_file",   "i(i*i)",&wasi_path_unlink_file);
        m3_LinkRawFunction(mod, names[i], "path_rename",        "i(i*ii*i)",&wasi_path_rename);
        m3_LinkRawFunction(mod, names[i], "path_link",          "i(ii*ii*i)",&wasi_path_link);
        m3_LinkRawFunction(mod, names[i], "path_symlink",       "i(*ii*i)",&wasi_path_symlink);
        m3_LinkRawFunction(mod, names[i], "path_readlink",      "i(i*i*i*)",&wasi_path_readlink);
        m3_LinkRawFunction(mod, names[i], "args_sizes_get",     "i(**)", &wasi_args_sizes_get);
        m3_LinkRawFunction(mod, names[i], "args_get",           "i(**)", &wasi_args_get);
        m3_LinkRawFunction(mod, names[i], "environ_sizes_get",  "i(**)", &wasi_environ_sizes_get);
        m3_LinkRawFunction(mod, names[i], "environ_get",        "i(**)", &wasi_environ_get);
        m3_LinkRawFunction(mod, names[i], "random_get",         "i(*i)", &wasi_random_get);
        m3_LinkRawFunction(mod, names[i], "clock_time_get",     "i(iI*)",&wasi_clock_time_get);
        m3_LinkRawFunction(mod, names[i], "clock_res_get",      "i(i*)", &wasi_clock_res_get);
        m3_LinkRawFunction(mod, names[i], "sched_yield",        "i()",   &wasi_sched_yield);
        m3_LinkRawFunction(mod, names[i], "poll_oneoff",        "i(*ii*)",&wasi_poll_oneoff);
        m3_LinkRawFunction(mod, names[i], "proc_raise",         "i(i)",  &wasi_proc_raise);
    }
}

// test/lang/fib32.wasm: exports fib(i32) -> i32 (recursive).
static const uint8_t fib_wasm[] = {
    0x00,0x61,0x73,0x6d,0x01,0x00,0x00,0x00,0x01,0x06,0x01,0x60,0x01,0x7f,0x01,
    0x7f,0x03,0x02,0x01,0x00,0x07,0x07,0x01,0x03,0x66,0x69,0x62,0x00,0x00,0x0a,
    0x1f,0x01,0x1d,0x00,0x20,0x00,0x41,0x02,0x49,0x04,0x40,0x20,0x00,0x0f,0x0b,
    0x20,0x00,0x41,0x02,0x6b,0x10,0x00,0x20,0x00,0x41,0x01,0x6b,0x10,0x00,0x6a,
    0x0f,0x0b
};

static char* read_file(const char* path, uint32_t* out_len) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* buf = (char*)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (out_len) *out_len = (uint32_t)n;
    return buf;
}

static void dump_error(IM3Runtime rt, M3Result res) {
    fprintf(stderr, "wasm: %s\n", res ? res : "unknown error");
    if (rt) {
        M3ErrorInfo info;
        m3_GetErrorInfo(rt, &info);
        if (info.message)
            fprintf(stderr, "wasm: %s\n", info.message);
    }
}

// Load bytes into a runtime; links WASI so all preview1 calls work.
static IM3Runtime load_module(const uint8_t* bytes, uint32_t len, M3Result* err) {
    *err = 0;
    IM3Environment env = m3_NewEnvironment();
    if (!env) { *err = "env alloc failed"; return 0; }
    IM3Runtime rt = m3_NewRuntime(env, 256 * 1024, NULL);
    if (!rt) { m3_FreeEnvironment(env); *err = "runtime alloc failed"; return 0; }
    // Guest linear memory shares the 32MB user heap with wasm3 + libc -
    // cap it at 20MB so structures/dirent caches keep headroom.
    rt->memoryLimit = 20u * 1024 * 1024;
    IM3Module mod = 0;
    *err = m3_ParseModule(env, &mod, bytes, len);
    if (*err) { m3_FreeRuntime(rt); m3_FreeEnvironment(env); return 0; }
    *err = m3_LoadModule(rt, mod);
    if (*err) { m3_FreeRuntime(rt); m3_FreeEnvironment(env); return 0; }
    link_wasi_lite(mod);   // best-effort: pure-compute modules need nothing
    link_gemini(mod);      // Gemini GUI/time/audio host imports
    return rt;
}

static int run_function(IM3Runtime rt, const char* name, int argc, char** argv) {
    IM3Function fn;
    M3Result res = m3_FindFunction(&fn, rt, name);
    if (res) { dump_error(rt, res); return 1; }
    res = m3_CallArgv(fn, (uint32_t)argc, (const char**)argv);
    if (res) { dump_error(rt, res); return 1; }
    uint32_t nret = m3_GetRetCount(fn);
    if (nret > 16) nret = 16;
    if (nret) {
        // m3_GetResults writes raw values into caller buffers.
        uint64_t vals[16];
        const void* ptrs[16];
        for (uint32_t i = 0; i < nret; i++) ptrs[i] = &vals[i];
        res = m3_GetResults(fn, nret, ptrs);
        if (res) { dump_error(rt, res); return 1; }
        for (uint32_t i = 0; i < nret; i++) {
            M3ValueType t = m3_GetRetType(fn, i);
            if (i) printf(" ");
            if (t == c_m3Type_i32) printf("%u", (unsigned)(uint32_t)vals[i]);
            else if (t == c_m3Type_i64) printf("%llu", (unsigned long long)vals[i]);
            else if (t == c_m3Type_f32) { float f; memcpy(&f, &vals[i], 4); printf("%g", (double)f); }
            else if (t == c_m3Type_f64) { double d; memcpy(&d, &vals[i], 8); printf("%g", d); }
        }
    }
    printf("\n");
    return 0;
}

int main(int argc, char** argv) {
    const uint8_t* bytes = fib_wasm;
    uint32_t len = sizeof(fib_wasm);
    int argbase = 1;
    int embedded = 1;

    if (argc >= 2 && strcmp(argv[1], "test") != 0) {
        bytes = (const uint8_t*)read_file(argv[1], &len);
        if (!bytes) { fprintf(stderr, "wasm: cannot open %s\n", argv[1]); return 1; }
        embedded = 0;
    }
    if (argc >= 2 && !strcmp(argv[1], "test")) argbase = 2;

    M3Result err = 0;
    IM3Runtime rt = load_module(bytes, len, &err);
    if (!rt) { dump_error(0, err); return 1; }

    // WASI argv: program name is the wasm file, then any extra args.
    g_wasi_argc = argc - 1;
    g_wasi_argv = argv + 1;
    wasi_fd_init();

    int rc = 0;
    if (embedded) {
        // Self-test: fib(24) = 46368 - exercises call+recursive dispatch.
        char* a[] = { "24" };
        printf("fib(24) = ");
        fflush(stdout);
        rc = run_function(rt, "fib", 1, a);
    } else {
        // WASI modules (export _start/main) take all remaining args as
        // program argv; only modules without them use "call export" mode.
        IM3Function fn = 0;
        int have_start = (m3_FindFunction(&fn, rt, "_start") == 0 ||
                          m3_FindFunction(&fn, rt, "main") == 0);
        if (have_start) {
            M3Result res = m3_CallArgv(fn, 0, 0);
            if (res && strcmp(res, "proc_exit") == 0) {
                rc = (int)g_exit_code;
            } else if (res) { dump_error(rt, res); rc = 1; }
        } else if (argc > argbase + 1) {
            rc = run_function(rt, argv[argbase + 1],
                              argc - argbase - 2, argv + argbase + 2);
        } else {
            fprintf(stderr, "wasm: no _start/main export\n");
            rc = 1;
        }
    }

    IM3Environment env = rt->environment;
    m3_FreeRuntime(rt);
    m3_FreeEnvironment(env);
    if (!embedded) free((void*)bytes);
    return rc;
}
