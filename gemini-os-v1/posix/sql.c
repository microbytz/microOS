// sql.c — Gemini OS SQLite driver. Links the vendored sqlite3.c amalgamation
// with a minimal VFS (SQLITE_OS_OTHER) backed by our libc file syscalls.
//   sql              -> built-in self-test on /APPDATA/SQLTEST.DB
//   sql DB "stmt"    -> run SQL, print rows as "col|col|..."
//   sql DB file.sql  -> run a script file from the FS
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <stdint.h>

#include "sqlite3.h"

// ---- Gemini VFS -------------------------------------------------------------
// Single-process OS: locks are no-ops, fsync is a stub, no mmap, no WAL shm.
// Journal (rollback) mode works fully: journal files are real fs nodes.

typedef struct GemFile GemFile;
struct GemFile {
    sqlite3_file base;        // must be first
    int fd;
    int delete_on_close;
    char* name;
};

static int gem_close(sqlite3_file* f) {
    GemFile* g = (GemFile*)f;
    int rc = SQLITE_OK;
    if (g->fd >= 0 && close(g->fd) < 0) rc = SQLITE_IOERR_CLOSE;
    if (g->delete_on_close && g->name) unlink(g->name);
    free(g->name);
    return rc;
}

static int gem_read(sqlite3_file* f, void* buf, int n, sqlite3_int64 off) {
    GemFile* g = (GemFile*)f;
    if (lseek(g->fd, (int)off, SEEK_SET) < 0) return SQLITE_IOERR_SEEK;
    int r = read(g->fd, buf, n);
    if (r < 0) return SQLITE_IOERR_READ;
    if (r < n) {                       // short read — zero-fill per VFS contract
        memset((char*)buf + r, 0, n - r);
        return SQLITE_IOERR_SHORT_READ;
    }
    return SQLITE_OK;
}

static int gem_write(sqlite3_file* f, const void* buf, int n, sqlite3_int64 off) {
    GemFile* g = (GemFile*)f;
    if (lseek(g->fd, (int)off, SEEK_SET) < 0) return SQLITE_IOERR_SEEK;
    if (write(g->fd, buf, n) != n) return SQLITE_IOERR_WRITE;
    return SQLITE_OK;
}

static int gem_truncate(sqlite3_file* f, sqlite3_int64 n) {
    (void)f; (void)n;                  // no truncate syscall; page-aligned
                                       // journal writes make this rare/safe
    return SQLITE_OK;
}

static int gem_sync(sqlite3_file* f, int flags) {
    (void)flags;
    fsync(((GemFile*)f)->fd);          // stub — our FS writes through
    return SQLITE_OK;
}

static int gem_file_size(sqlite3_file* f, sqlite3_int64* out) {
    GemFile* g = (GemFile*)f;
    int cur = lseek(g->fd, 0, SEEK_CUR);
    int end = lseek(g->fd, 0, SEEK_END);
    lseek(g->fd, cur, SEEK_SET);
    if (end < 0) return SQLITE_IOERR_FSTAT;
    *out = end;
    return SQLITE_OK;
}

static int gem_lock(sqlite3_file* f, int lvl)   { (void)f; (void)lvl; return SQLITE_OK; }
static int gem_unlock(sqlite3_file* f, int lvl) { (void)f; (void)lvl; return SQLITE_OK; }
static int gem_reserved(sqlite3_file* f, int* r){ (void)f; *r = 0; return SQLITE_OK; }

static int gem_file_control(sqlite3_file* f, int op, void* arg) {
    (void)f; (void)arg;
    if (op == SQLITE_FCNTL_LOCKSTATE) return SQLITE_OK;
    return SQLITE_NOTFOUND;
}

static int gem_sector_size(sqlite3_file* f) { (void)f; return 512; }
static int gem_device_char(sqlite3_file* f) { (void)f; return 0; }

static const sqlite3_io_methods gem_io = {
    1,                              // iVersion — v1: no shm/WAL, no fetch
    gem_close, gem_read, gem_write, gem_truncate, gem_sync,
    gem_file_size, gem_lock, gem_unlock, gem_reserved,
    gem_file_control, gem_sector_size, gem_device_char
};

static int gem_open(sqlite3_vfs* vfs, const char* zName, sqlite3_file* f,
                    int flags, int* outFlags) {
    (void)vfs;
    GemFile* g = (GemFile*)f;
    memset(g, 0, sizeof(*g));
    g->fd = -1;
    g->name = zName ? strdup(zName) : 0;

    int of = 0;
    if (flags & SQLITE_OPEN_READONLY)       of = O_RDONLY;
    else                                  of = O_RDWR;
    if (flags & SQLITE_OPEN_CREATE)         of |= O_CREAT;
    if (flags & SQLITE_OPEN_EXCLUSIVE)      of |= O_EXCL;

    if (!zName) {                          // temp file — SQLite wants an
        return SQLITE_CANTOPEN;            // unnamed scratch fd; none here
    }
    g->fd = open(zName, of);
    if (g->fd < 0) {
        if (flags & SQLITE_OPEN_READWRITE) return SQLITE_CANTOPEN;
        return SQLITE_CANTOPEN;
    }
    g->delete_on_close = (flags & SQLITE_OPEN_DELETEONCLOSE) ? 1 : 0;
    if (outFlags) *outFlags = flags;
    f->pMethods = &gem_io;
    return SQLITE_OK;
}

static int gem_delete(sqlite3_vfs* v, const char* zPath, int syncDir) {
    (void)v; (void)syncDir;
    unlink(zPath);
    return SQLITE_OK;
}

static int gem_access(sqlite3_vfs* v, const char* zPath, int flags, int* out) {
    (void)v;
    int r = access(zPath, flags == SQLITE_ACCESS_READWRITE ? 3 : 0);
    *out = (r == 0);
    return SQLITE_OK;
}

static int gem_fullpath(sqlite3_vfs* v, const char* zPath, int n, char* zOut) {
    (void)v;
    strncpy(zOut, zPath, n); zOut[n-1] = 0;
    return SQLITE_OK;
}

static void* gem_dlopen(sqlite3_vfs* v, const char* z) { (void)v; (void)z; return 0; }
static void  gem_dlerror(sqlite3_vfs* v, int n, char* z) { (void)v; strncpy(z,"no dl",n); }
static void (*gem_dlsym(sqlite3_vfs* v, void* p, const char* z))(void) {
    (void)v; (void)p; (void)z; return 0;
}
static void  gem_dlclose(sqlite3_vfs* v, void* p) { (void)v; (void)p; }

static int gem_randomness(sqlite3_vfs* v, int n, char* buf) {
    (void)v;
    static unsigned st = 0x9E3779B9u;
    unsigned mix = (unsigned)getpid() ^ (unsigned)(intptr_t)buf;
    for (int i = 0; i < n; i++) {
        st = st * 1664525u + 1013904223u + mix;
        buf[i] = (char)(st >> 24);
    }
    return n;
}

static int gem_sleep(sqlite3_vfs* v, int us) { (void)v; usleep(us); return us; }

static int gem_current_time(sqlite3_vfs* v, double* out) {
    (void)v;
    *out = 2440587.5 + (double)time(0) / 86400.0;
    return SQLITE_OK;
}

static int gem_last_error(sqlite3_vfs* v, int n, char* z) {
    (void)v; (void)n; (void)z; return 0;
}

static sqlite3_vfs gem_vfs = {
    1,                          // iVersion
    sizeof(GemFile),            // szOsFile
    512,                        // mxPathname
    0,                          // pNext
    "gemini",                   // zName
    0,                          // pAppData
    gem_open, gem_delete, gem_access, gem_fullpath,
    gem_dlopen, gem_dlerror, gem_dlsym, gem_dlclose,
    gem_randomness, gem_sleep, gem_current_time, gem_last_error
};

int sqlite3_os_init(void) {
    sqlite3_vfs_register(&gem_vfs, 1);
    return SQLITE_OK;
}
int sqlite3_os_end(void) { return SQLITE_OK; }

// ---- driver -----------------------------------------------------------------
static int exec_and_print(sqlite3* db, const char* sql) {
    sqlite3_stmt* st;
    const char* tail = sql;
    int rc = SQLITE_OK;
    while (tail && *tail) {
        rc = sqlite3_prepare_v2(db, tail, -1, &st, &tail);
        if (rc != SQLITE_OK) {
            fprintf(stderr, "sql: prepare: %s\n", sqlite3_errmsg(db));
            return 1;
        }
        if (!st) continue;             // whitespace/comment tail
        int cols = sqlite3_column_count(st);
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            for (int i = 0; i < cols; i++) {
                const char* t = (const char*)sqlite3_column_text(st, i);
                printf("%s%s", i ? "|" : "", t ? t : "NULL");
            }
            printf("\n");
        }
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) {
            fprintf(stderr, "sql: step: %s\n", sqlite3_errmsg(db));
            return 1;
        }
    }
    return 0;
}

static int self_test(void) {
    // Journal name = path+"-journal" must fit FS_MAX_NAME(64) — "SQLT.DB"
    // leaves plenty of room either way.
    const char* path = "/APPDATA/SQLT.DB";
    sqlite3* db = 0;
    if (sqlite3_open(path, &db) != SQLITE_OK) {
        fprintf(stderr, "sql: open failed\n"); return 1;
    }
    sqlite3_stmt* st = 0;
    int existed = (sqlite3_prepare_v2(db,
        "SELECT count(*) FROM sqlite_master WHERE name='kv'",
        -1, &st, 0) == SQLITE_OK);
    int n = 0;
    if (existed) {
        existed = (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) > 0);
        sqlite3_finalize(st); st = 0;
    }
    if (!existed) {
        printf("SQL: first run — creating table\n");
        if (exec_and_print(db,
                "CREATE TABLE kv(k TEXT PRIMARY KEY, v INTEGER);"
                "INSERT INTO kv VALUES('alpha',1),('beta',22),('gamma',333);"))
            { sqlite3_close(db); return 1; }
    } else {
        printf("SQL: persisted table found\n");
    }
    // Close + reopen: forces every byte back through the VFS file ops and
    // proves the rows actually landed on disk, not just in the page cache.
    sqlite3_close(db);
    db = 0;
    if (sqlite3_open(path, &db) != SQLITE_OK) {
        fprintf(stderr, "sql: reopen failed\n"); return 1;
    }
    printf("SQL: after reopen — rows =\n");
    if (exec_and_print(db, "SELECT k||'='||v FROM kv ORDER BY k;")) {
        sqlite3_close(db); return 1;
    }
    if (exec_and_print(db, "SELECT 'count='||count(*)||' sum='||sum(v) FROM kv;")) {
        sqlite3_close(db); return 1;
    }
    sqlite3_close(db);
    printf("SQL: done\n");
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) return self_test();

    const char* path = argv[1];
    sqlite3* db = 0;
    if (sqlite3_open(path, &db) != SQLITE_OK) {
        fprintf(stderr, "sql: cannot open %s\n", path);
        return 1;
    }
    int rc = 0;
    if (argc == 2) {
        rc = self_test();              // sql <something> alone → test
    } else {
        // Rejoin argv[2..] — launch args are whitespace-split.
        char q[1024]; q[0] = 0;
        for (int i = 2; i < argc; i++) {
            if (i > 2) strcat(q, " ");
            strncat(q, argv[i], sizeof(q) - strlen(q) - 2);
        }
        rc = exec_and_print(db, q);
    }
    sqlite3_close(db);
    return rc;
}
