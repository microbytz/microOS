// gsh — the real Gemini shell.
//   Pipelines:      cmd1 | cmd2 | cmd3        (SYS_PIPE + SYS_SPAWN2 grafts)
//   Redirects:      cmd > f | cmd >> f | cmd < f
//   Sequencing:     cmd1 ; cmd2
//   Background:     cmd &        (tracked by 'jobs')
//   Job control:    kill/stop/cont PID        (real signals)
//   Builtins:       help exit pwd cd echo ls cat rm mkdir mv touch
//                   jobs kill stop cont sleep clear ver
//   Builtins in a pipeline run on a thread — each thread owns a private
//   fd table, so dup2 onto 0/1 wires them into the pipe without touching
//   the shell's own console handles.
//   Script mode:    gsh file.sh | gsh -c "line"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

int open(const char*, int, ...);
int close(int);
int read(int, void*, unsigned);
int write(int, const void*, unsigned);
int lseek(int, int, int);
int pipe(int[2]);
int dup2(int, int);
int spawn2(const char*, const char*, int, int);
int waitpid(int, int*, int);
int kill(int, int);
int getpid(void);
int usleep(unsigned);
unsigned sleep(unsigned);
int chdir(const char*);
char* getcwd(char*, unsigned);
int unlink(const char*);
int mkdir(const char*, unsigned);
int rename(const char*, const char*);
int stdin_release(void);
void exit(int);
void* malloc(unsigned);
char* getenv(const char*);
int   setenv(const char*, const char*, int);
int   unsetenv(const char*);
int   fnmatch(const char*, const char*, int);

typedef struct DIR_ DIR;
DIR* opendir(const char*);
struct dirent* readdir(DIR*);
int closedir(DIR*);

typedef unsigned pthread_t;
typedef struct { void* stack; unsigned stack_size; } pthread_attr_t;
int pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
int pthread_join(pthread_t, void**);
void pthread_exit(void*);

#define WNOHANG  1
#define SIGKILL  9
#define SIGTERM  15
#define SIGTSTP  20
#define SIGCONT  18
#define EAGAINV  (-11)
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR   2
#define O_CREAT  0x40
#define O_TRUNC  0x200
#define O_APPEND 0x400

// ---------------- tokenizer ----------------
#define MAXTOK 48
static char* tok[MAXTOK];
static int   ntok;
static char  specbuf[16][4];          // storage for '|',';','<','>','>>','&' tokens
static int   nspec;

static void tokenize(char* s) {
    ntok = 0; nspec = 0;
    while (*s && ntok < MAXTOK - 1) {
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
        if (!*s || *s == '#') break;                    // '#' = comment to EOL
        if (*s == '"') {                                 // quoted word
            s++;
            tok[ntok++] = s;
            while (*s && *s != '"') s++;
            if (*s) *s++ = 0;
        } else if (*s == '|' || *s == ';' || *s == '<' || *s == '&') {
            if (nspec < 16) {
                specbuf[nspec][0] = *s; specbuf[nspec][1] = 0; specbuf[nspec][2] = 0;
                if ((*s == '&' && s[1] == '&') || (*s == '|' && s[1] == '|')) {
                    specbuf[nspec][1] = s[1]; s++;
                }
                tok[ntok++] = specbuf[nspec++];
            }
            s++;
        } else if (*s == '>') {
            if (nspec < 16) {
                specbuf[nspec][0] = '>';
                specbuf[nspec][1] = (s[1] == '>') ? '>' : 0;
                specbuf[nspec][2] = 0;
                tok[ntok++] = specbuf[nspec++];
            }
            s++; if (*s == '>') s++;
        } else {
            tok[ntok++] = s;
            while (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n' &&
                   *s != '|' && *s != ';' && *s != '>' && *s != '<' &&
                   *s != '&' && *s != '"')
                s++;
            if (*s) *s++ = 0;
        }
    }
    tok[ntok] = 0;
}

// ---------------- stages ----------------
#define MAXARGV 16
#define MAXSTG  8
typedef struct {
    int    argc;
    char*  argv[MAXARGV];
    char*  in_file;
    char*  out_file;
    int    append;
} stage_t;

static stage_t stg[MAXSTG];
static int     nstg, bg_run, last_status;
static int     jobs[16];                // background pids

static void stg_reset(void) {
    nstg = 0; bg_run = 0;
    memset(stg, 0, sizeof(stg));
}

// Resolve + spawn: path, /APPS/x, /APPS/x.ELF, /APPS/UPPER.ELF.
static int spawn_path(const char* prog, const char* args, int in_fd, int out_fd) {
    char cand[96];
    int pid = spawn2(prog, args, in_fd, out_fd);
    if (pid < 0) {
        sprintf(cand, "/APPS/%s", prog);
        pid = spawn2(cand, args, in_fd, out_fd);
    }
    if (pid < 0) {
        sprintf(cand, "/APPS/%s.ELF", prog);
        pid = spawn2(cand, args, in_fd, out_fd);
    }
    if (pid < 0) {
        sprintf(cand, "/APPS/%s.GEXE", prog);
        pid = spawn2(cand, args, in_fd, out_fd);
    }
    if (pid < 0) {
        char up[64];
        unsigned i = 0;
        for (; prog[i] && i < sizeof(up) - 1; i++)
            up[i] = (char)((prog[i] >= 'a' && prog[i] <= 'z') ? prog[i] - 32 : prog[i]);
        up[i] = 0;
        sprintf(cand, "/APPS/%s.ELF", up);
        pid = spawn2(cand, args, in_fd, out_fd);
        if (pid < 0) {
            sprintf(cand, "/APPS/%s.GEXE", up);
            pid = spawn2(cand, args, in_fd, out_fd);
        }
    }
    return pid;
}

static void join_args(stage_t* s, char* out, unsigned outsz) {
    out[0] = 0;
    for (int i = 1; i < s->argc && i < 8; i++) {
        unsigned n = strlen(out), m = strlen(s->argv[i]);
        if (i > 1) out[n++] = ' ';
        if (n + m + 2 >= outsz) { out[n] = 0; break; }
        strcpy(out + n, s->argv[i]);
    }
}

// ---------------- builtins ----------------
// Run against the current process's fd 0/1. In a pipeline the stage runs on
// a thread whose fd table was dup2'd onto the pipe ends.
static int bltin(int argc, char** argv) {
    const char* c = argv[0];
    if (!strcmp(c, "help")) {
        puts("gsh builtins: help exit pwd cd echo ls cat rm mkdir mv touch");
        puts("              jobs kill stop cont sleep clear ver");
        puts("syntax: a | b | c   > f >> f < f   ;   &   $?   # comment");
        return 0;
    }
    if (!strcmp(c, "pwd")) {
        char b[256];
        puts(getcwd(b, sizeof(b)) && b[0] ? b : "/");
        return 0;
    }
    if (!strcmp(c, "cd")) {
        const char* d = (argc > 1) ? argv[1] : "/";
        if (chdir(d) < 0) printf("cd: %s: no such directory\n", d);
        return 0;
    }
    if (!strcmp(c, "echo")) {
        int nonl = (argc > 1 && !strcmp(argv[1], "-n"));
        for (int i = 1 + nonl; i < argc; i++) {
            printf("%s", argv[i]);
            if (i + 1 < argc) putchar(' ');
        }
        if (!nonl) putchar('\n');
        fflush(stdout);
        return 0;
    }
    if (!strcmp(c, "ls")) {
        const char* p = (argc > 1) ? argv[1] : ".";
        DIR* d = opendir(p);
        if (!d) { printf("ls: %s: cannot open\n", p); return 1; }
        struct dirent* e;
        while ((e = readdir(d))) puts(e->d_name);
        closedir(d);
        return 0;
    }
    if (!strcmp(c, "cat")) {
        char buf[256];
        if (argc < 2) {                                // stdin -> stdout
            for (;;) {
                int n = read(0, buf, sizeof(buf));
                if (n == 0) break;                     // EOF
                if (n == EAGAINV) { usleep(2000); continue; }
                if (n < 0) break;
                write(1, buf, (unsigned)n);
            }
            return 0;
        }
        for (int a = 1; a < argc; a++) {
            int fd = open(argv[a], O_RDONLY);
            if (fd < 0) { printf("cat: %s: no such file\n", argv[a]); continue; }
            for (;;) {
                int n = read(fd, buf, sizeof(buf));
                if (n <= 0) break;
                write(1, buf, (unsigned)n);
            }
            close(fd);
        }
        return 0;
    }
    if (!strcmp(c, "rm"))    { for (int i = 1; i < argc; i++) unlink(argv[i]); return 0; }
    if (!strcmp(c, "mkdir")) { for (int i = 1; i < argc; i++) mkdir(argv[i], 0); return 0; }
    if (!strcmp(c, "mv"))    { if (argc > 2) rename(argv[1], argv[2]); return 0; }
    if (!strcmp(c, "touch")) {
        for (int i = 1; i < argc; i++) {
            int f = open(argv[i], O_CREAT | O_RDWR);
            if (f >= 0) close(f);
        }
        return 0;
    }
    if (!strcmp(c, "sleep")) { if (argc > 1) sleep((unsigned)atoi(argv[1])); return 0; }
    if (!strcmp(c, "clear")) { for (int i = 0; i < 24; i++) putchar('\n'); return 0; }
    if (!strcmp(c, "ver"))   { puts("Gemini OS — gsh 1.0"); return 0; }
    if (!strcmp(c, "jobs")) {
        for (int i = 0; i < 16; i++) {
            if (!jobs[i]) continue;
            int st = 0;
            int r = waitpid(jobs[i], &st, WNOHANG);
            if (r == jobs[i]) { printf("[%d] %d done (%d)\n", i, jobs[i], st); jobs[i] = 0; }
            else if (r == 0) printf("[%d] %d running\n", i, jobs[i]);
            else { printf("[%d] %d gone\n", i, jobs[i]); jobs[i] = 0; }
        }
        return 0;
    }
    if (!strcmp(c, "kill") || !strcmp(c, "stop") || !strcmp(c, "cont")) {
        if (argc < 2) { printf("%s: need a pid\n", c); return 1; }
        int sig = !strcmp(c, "kill") ? SIGTERM : !strcmp(c, "stop") ? SIGTSTP : SIGCONT;
        if (argc > 2 && !strcmp(c, "kill")) sig = atoi(argv[2]);
        int r = kill(atoi(argv[1]), sig);
        if (r < 0) printf("%s: pid %s: no such process\n", c, argv[1]);
        return r < 0 ? 1 : 0;
    }
    if (!strcmp(c, "export")) {
        for (int i = 1; i < argc; i++) {
            char* eq = strchr(argv[i], '=');
            if (eq) { *eq = 0; setenv(argv[i], eq + 1, 1); *eq = '='; }
        }
        return 0;
    }
    if (!strcmp(c, "unset")) {
        for (int i = 1; i < argc; i++) unsetenv(argv[i]);
        return 0;
    }
    return -1;
}
static int is_builtin(const char* c) {
    static const char* B[] = {"help","exit","pwd","cd","echo","ls","cat","rm",
        "mkdir","mv","touch","sleep","clear","ver","jobs","kill","stop","cont",
        "export","unset",0};
    for (int i = 0; B[i]; i++) if (!strcmp(B[i], c)) return 1;
    return 0;
}

// A builtin pipeline stage runs on a private thread — its fd table is a
// copy of the shell's, so dup2 onto 0/1 redirects it into the pipe.
typedef struct { int infd, outfd; int argc; char** argv; int rc; } bst_t;
static void* bltin_thread(void* p) {
    bst_t* b = (bst_t*)p;
    if (b->infd >= 0)  dup2(b->infd, 0);
    if (b->outfd >= 0) dup2(b->outfd, 1);
    b->rc = bltin(b->argc, b->argv);
    pthread_exit((void*)(unsigned)b->rc);
    return 0;
}

// ---------------- pipeline exec ----------------
static int run_ext(stage_t* s, int in_fd, int out_fd) {
    char args[128];
    join_args(s, args, sizeof(args));
    return spawn_path(s->argv[0], args[0] ? args : 0, in_fd, out_fd);
}

static int run_pipeline(void) {
    if (!nstg || !stg[0].argc) return 0;

    // Single command, no plumbing: builtin inline or fg external.
    if (nstg == 1 && !stg[0].in_file && !stg[0].out_file && !bg_run) {
        stage_t* s = &stg[0];
        if (!strcmp(s->argv[0], "exit") || !strcmp(s->argv[0], "quit"))
            exit(last_status);
        int rc = bltin(s->argc, s->argv);
        if (rc >= 0) return rc;
        int pid = run_ext(s, -1, -1);
        if (pid < 0) { printf("gsh: %s: command not found\n", s->argv[0]); return 127; }
        stdin_release();                          // fg child may take stdin
        int st = 0; waitpid(pid, &st, 0);
        return st;
    }

    int prev_r = -1, k = 0;
    int      pids[MAXSTG];
    int      is_thr[MAXSTG];
    pthread_t tids[MAXSTG];
    static bst_t bst[MAXSTG];
    for (int i = 0; i < nstg; i++) {
        stage_t* s = &stg[i];
        int in_fd = prev_r, out_fd = -1;
        int pf[2] = {0, 0};
        int my_in = -1, my_out = -1;
        if (i < nstg - 1) {
            if (pipe(pf) < 0) { printf("gsh: pipe failed\n"); break; }
            out_fd = pf[1];
        }
        // Stage redirects override pipe ends.
        if (s->in_file) {
            my_in = open(s->in_file, O_RDONLY);
            if (my_in < 0) { printf("gsh: %s: no such file\n", s->in_file); }
            else in_fd = my_in;
        }
        if (s->out_file) {
            my_out = open(s->out_file,
                          O_WRONLY | O_CREAT | (s->append ? O_APPEND : O_TRUNC));
            if (my_out < 0) printf("gsh: %s: cannot create\n", s->out_file);
            else out_fd = my_out;
        }
        if (is_builtin(s->argv[0])) {
            bst[k].infd = in_fd; bst[k].outfd = out_fd;
            bst[k].argc = s->argc; bst[k].argv = s->argv; bst[k].rc = -1;
            pthread_t t;
            if (pthread_create(&t, 0, bltin_thread, &bst[k]) == 0) {
                tids[k] = t; is_thr[k] = 1;
            } else { is_thr[k] = -1; printf("gsh: cannot run %s: no process slot\n", s->argv[0]); }
            pids[k] = 0;
        } else {
            int pid = run_ext(s, in_fd, out_fd);
            if (pid < 0) printf("gsh: %s: command not found\n", s->argv[0]);
            pids[k] = pid; is_thr[k] = 0;
        }
        // Drop the parent's copies of everything it handed to the child.
        if (out_fd >= 0 && out_fd != my_out) close(out_fd);
        if (in_fd >= 0 && in_fd != prev_r && in_fd != my_in) close(in_fd);
        if (my_out >= 0) close(my_out);            // grafted copy lives in the child
        if (my_in >= 0) close(my_in);
        if (prev_r >= 0) close(prev_r);           // done with last stage's read end
        prev_r = pf[0];
        k++;
    }
    if (prev_r >= 0) close(prev_r);

    if (bg_run) {
        for (int i = 0; i < k; i++) if (pids[i] > 0) {
            for (int j = 0; j < 16; j++) if (!jobs[j]) { jobs[j] = pids[i]; break; }
            printf("[bg %d]\n", pids[i]);
        }
        return 0;
    }
    int st = 0;
    for (int i = 0; i < k; i++) {
        if (is_thr[i] == 1) { void* rv = 0; pthread_join(tids[i], &rv); st = (int)(unsigned)rv; }
        else if (pids[i] > 0) { if (i == k - 1) stdin_release(); waitpid(pids[i], &st, 0); }
    }
    return st;
}

// Parse tokens [lo,hi) into stg[] (split on '|', attach redirects) and run.
static int run_toks(int lo, int hi) {
    stg_reset();
    stage_t* s = &stg[0];
    nstg = 1;
    for (int i = lo; i < hi; i++) {
        char* t = tok[i];
        if (!strcmp(t, "|")) { if (nstg < MAXSTG) s = &stg[nstg++]; continue; }
        if (!strcmp(t, "&")) { bg_run = 1; continue; }
        if (!strcmp(t, ">") || !strcmp(t, ">>")) {
            s->append = (t[1] == '>');
            if (i + 1 < hi) s->out_file = tok[++i];
            continue;
        }
        if (!strcmp(t, "<")) { if (i + 1 < hi) s->in_file = tok[++i]; continue; }
        if (s->argc < MAXARGV - 1) s->argv[s->argc++] = t;
    }
    return run_pipeline();
}

// Expand one glob pattern against cwd entries into names[][64]; returns count.
static int glob_one(const char* pat, char names[][64], int max) {
    DIR* d = opendir(".");
    if (!d) return 0;
    int n = 0;
    struct dirent* e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.' && pat[0] != '.') continue;
        if (!fnmatch(pat, e->d_name, 0)) {
            strncpy(names[n], e->d_name, 63); names[n][63] = 0;
            n++;
        }
    }
    closedir(d);
    return n;
}

static int run_line(char* line) {
    tokenize(line);
    // $ expansion: $? = last status, $FOO = environment variable.
    for (int i = 0; i < ntok; i++) {
        if (tok[i][0] == '$' && tok[i][1]) {
            if (!strcmp(tok[i], "$?")) {
                static char sb[12];
                sprintf(sb, "%d", last_status);
                tok[i] = sb;
            } else {
                const char* v = getenv(tok[i] + 1);
                static char empty[] = "";
                tok[i] = (char*)(v ? v : empty);
            }
        }
    }
    // Glob-expand any word containing * ? [ — unmatched stays literal.
    {
        static char gnames[64][64];
        char* gout[64];
        char* nt[MAXTOK];
        int m = 0, gn = 0;
        for (int i = 0; i < ntok && m < MAXTOK - 1; i++) {
            char* t = tok[i];
            int g = 0;
            if (strpbrk(t, "*?["))
                g = glob_one(t, &gnames[gn], 64 - gn);
            if (g > 0) {
                for (int j = 0; j < g && m < MAXTOK - 1; j++) {
                    gout[gn + j] = gnames[gn + j];
                    nt[m++] = gout[gn + j];
                }
                gn += g;
            } else nt[m++] = t;
        }
        nt[m] = 0;
        for (int i = 0; i <= m; i++) tok[i] = nt[i];
        ntok = m;
    }
    // Sequence on ; && || — && runs only on success, || only on failure.
    int st = 0, lo = 0, skip = 0;
    for (int i = 0; i <= ntok; i++) {
        int sep = 0;
        if (i == ntok)               sep = 3;
        else if (!strcmp(tok[i], "&&")) sep = 1;
        else if (!strcmp(tok[i], "||")) sep = 2;
        else if (!strcmp(tok[i], ";"))  sep = 3;
        if (!sep) continue;
        if (i > lo && !skip) st = run_toks(lo, i);
        if (i < ntok) {
            if (sep == 1)      skip = (st != 0);
            else if (sep == 2) skip = (st == 0);
            else               skip = 0;
        }
        lo = i + 1;
    }
    return st;
}

// ---------------- entry ----------------
int main(int argc, char** argv) {
    if (argc > 1) {
        // -c "script text" — kernel splits argv on whitespace, so rejoin.
        if (!strcmp(argv[1], "-c") && argc > 2) {
            char script[2048]; script[0] = 0;
            for (int i = 2; i < argc; i++) {
                if (i > 2) { unsigned n = strlen(script); script[n] = ' '; script[n+1] = 0; }
                if (strlen(script) + strlen(argv[i]) + 2 < sizeof(script))
                    strcpy(script + strlen(script), argv[i]);
            }
            return run_line(script);
        }
        // gsh file.sh
        char script[2048];
        int f = open(argv[1], O_RDONLY);
        if (f < 0) { printf("gsh: %s: no such script\n", argv[1]); return 1; }
        int n = read(f, script, sizeof(script) - 1);
        close(f);
        if (n <= 0) return 1;
        script[n] = 0;
        int st = 0;
        char* p = script;
        while (*p) {
            char* e = p;
            while (*e && *e != '\n') e++;
            char save = *e; *e = 0;
            if (*p && *p != '#') st = run_line(p);
            *e = save;
            if (!save) break;
            p = e + 1;
        }
        return st;
    }

    puts("gsh — Gemini shell. 'help' for commands.");
    char line[256];
    for (;;) {
        char cwd[128];
        if (!getcwd(cwd, sizeof(cwd))) cwd[0] = 0;
        printf("gsh:%s $ ", cwd[0] ? cwd : "/");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        char* nl = line;
        while (*nl && *nl != '\n') nl++;
        *nl = 0;
        if (!line[0]) continue;
        if (!strcmp(line, "exit") || !strcmp(line, "quit")) break;
        last_status = run_line(line);
    }
    puts("gsh: bye");
    return 0;
}
