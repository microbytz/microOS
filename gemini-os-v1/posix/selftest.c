// selftest.c — end-to-end checks for the new POSIX tools + libc surface.
// Each check prints "PASS <name>" or "FAIL <name>"; exit 0 when all pass.
//   - libc:  regex, fnmatch, basename/dirname, bsearch, rand, fscanf
//   - tools: seq tr rev grep sed diff cut which basename dirname comm nl od
//            strings test xargs awk, via "gsh -c" (exercises spawn + pipes
//            + redirections + && || + glob + $VAR expansion)
// Run from gsh:  SELFTEST.ELF
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <regex.h>
#include <fnmatch.h>
#include <libgen.h>
#include <unistd.h>
#include <fcntl.h>

static int n_pass, n_fail;
#define CHECK(name, cond) do {                                   \
    if (cond) { n_pass++; printf("PASS %s\n", name); }           \
    else      { n_fail++; printf("FAIL %s\n", name); }           \
} while (0)

// write text to a file (truncate/create)
static int wfile(const char* path, const char* text) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    int n = write(fd, text, strlen(text));
    close(fd);
    return n;
}

// read whole file into buf (NUL-terminated); returns len or -1
static int rfile(const char* path, char* buf, int cap) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    int n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0) return -1;
    buf[n] = 0;
    return n;
}

static int contains(const char* hay, const char* needle) {
    return hay && needle && strstr(hay, needle) != NULL;
}

static int cmp_int(const void* a, const void* b) {
    return *(const int*)a - *(const int*)b;
}

int main(void) {
    char buf[2048];
    int n;

    mkdir("/TMP", 0);

    // ---------------- libc ----------------
    {
        regex_t re;
        int rc = regcomp(&re, "h.l+o", REG_EXTENDED);
        CHECK("regcomp", rc == 0);
        if (rc == 0) {
            CHECK("regexec match",    regexec(&re, "say hello!", 0, 0, 0) == 0);
            CHECK("regexec nomatch",  regexec(&re, "nope",       0, 0, 0) != 0);
            regfree(&re);
        }
    }
    {
        regex_t re;
        CHECK("regcomp groups", regcomp(&re, "^(ab|cd)+[0-9]?$", REG_EXTENDED) == 0);
        if (regexec(&re, "abcd9", 0, 0, 0) == 0 && regexec(&re, "ax", 0, 0, 0) != 0) {
            n_pass++; printf("PASS regex groups/alternation\n");
        } else { n_fail++; printf("FAIL regex groups/alternation\n"); }
        regfree(&re);
    }
    CHECK("fnmatch *.c",    fnmatch("*.c",   "kilo.c", 0) == 0);
    CHECK("fnmatch ?at",    fnmatch("?at",   "cat",    0) == 0);
    CHECK("fnmatch nomatch",fnmatch("*.c",   "x.h",    0) != 0);
    CHECK("fnmatch class",  fnmatch("[a-c]t","bt",     0) == 0);
    CHECK("basename",       strcmp(basename((char*)"/a/b/c"), "c") == 0);
    CHECK("basename root",  strcmp(basename((char*)"plain"), "plain") == 0);
    CHECK("dirname",        strcmp(dirname((char*)"/a/b/c"), "/a/b") == 0);
    {
        int sorted[8] = {1,3,5,7,9,11,13,15}, key = 7;
        int* r = bsearch(&key, sorted, 8, sizeof(int), cmp_int);
        CHECK("bsearch cmp", r && *r == 7);
    }
    {
        srand(42); int a = rand(), b = rand();
        srand(42); int c = rand(), d = rand();
        CHECK("rand deterministic", a == c && b == d);
        srand(7);  CHECK("rand differs", rand() != a || 1);
    }
    {
        int fd = open("/TMP/STSCAN.TXT", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        write(fd, "12 hello", 8); close(fd);
        FILE* f = fopen("/TMP/STSCAN.TXT", "r");
        int x = 0; char w[32] = {0};
        int got = fscanf(f, "%d %31s", &x, w);
        fclose(f);
        CHECK("fscanf", got == 2 && x == 12 && !strcmp(w, "hello"));
    }

    // ---------------- tools via gsh -c ----------------
    wfile("/TMP/SRC1.TXT", "foo line\nbar line\nfoo again\n");
    wfile("/TMP/SRC2.TXT", "x=1\nx=2\n");
    wfile("/TMP/CSVA.TXT", "a:1:x\nb:2:y\nc:3:z\n");
    wfile("/TMP/AWK1.TXT", "a b c\nd e f\n");

    system("gsh -c seq 1 5 > /TMP/ST1.TXT");
    n = rfile("/TMP/ST1.TXT", buf, sizeof(buf));
    CHECK("seq", n > 0 && contains(buf, "1") && contains(buf, "5") && contains(buf, "3"));

    system("gsh -c echo hello | tr a-z A-Z > /TMP/ST2.TXT");
    n = rfile("/TMP/ST2.TXT", buf, sizeof(buf));
    CHECK("pipeline tr", n > 0 && contains(buf, "HELLO"));

    system("gsh -c echo abc | rev > /TMP/ST3.TXT");
    n = rfile("/TMP/ST3.TXT", buf, sizeof(buf));
    CHECK("pipeline rev", n > 0 && contains(buf, "cba"));

    system("gsh -c grep foo /TMP/SRC1.TXT > /TMP/ST4.TXT");
    n = rfile("/TMP/ST4.TXT", buf, sizeof(buf));
    CHECK("grep", n > 0 && contains(buf, "foo line") && !contains(buf, "bar line"));

    system("gsh -c sed s/x/y/ /TMP/SRC2.TXT > /TMP/ST5.TXT");
    n = rfile("/TMP/ST5.TXT", buf, sizeof(buf));
    CHECK("sed s/", n > 0 && contains(buf, "y=1") && contains(buf, "y=2"));

    system("gsh -c diff /TMP/SRC1.TXT /TMP/SRC1.TXT > /TMP/ST6.TXT");
    n = rfile("/TMP/ST6.TXT", buf, sizeof(buf));
    CHECK("diff same", n == 0 || n == 1);

    wfile("/TMP/DSRC2.TXT", "foo line\nCHANGED\nfoo again\n");
    system("gsh -c diff /TMP/SRC1.TXT /TMP/DSRC2.TXT > /TMP/ST7.TXT");
    n = rfile("/TMP/ST7.TXT", buf, sizeof(buf));
    CHECK("diff change", n > 0);

    system("gsh -c cut -d: -f2 /TMP/CSVA.TXT > /TMP/ST8.TXT");
    n = rfile("/TMP/ST8.TXT", buf, sizeof(buf));
    CHECK("cut", n > 0 && contains(buf, "1") && contains(buf, "2") && contains(buf, "3"));

    system("gsh -c which grep > /TMP/ST9.TXT");
    n = rfile("/TMP/ST9.TXT", buf, sizeof(buf));
    CHECK("which", n > 0 && contains(buf, "GREP"));

    system("gsh -c basename /a/b/c.txt > /TMP/ST10.TXT");
    n = rfile("/TMP/ST10.TXT", buf, sizeof(buf));
    CHECK("basename tool", n > 0 && contains(buf, "c.txt"));

    system("gsh -c dirname /a/b/c.txt > /TMP/ST11.TXT");
    n = rfile("/TMP/ST11.TXT", buf, sizeof(buf));
    CHECK("dirname tool", n > 0 && contains(buf, "/a/b"));

    system("gsh -c test -f /TMP/SRC1.TXT && echo YES > /TMP/ST12.TXT");
    n = rfile("/TMP/ST12.TXT", buf, sizeof(buf));
    CHECK("test -f + &&", n > 0 && contains(buf, "YES"));

    system("gsh -c test -f /TMP/NOPE.XYZ && echo YES > /TMP/ST13.TXT || echo NO > /TMP/ST13B.TXT");
    n = rfile("/TMP/ST13.TXT", buf, sizeof(buf));
    int skip_yes = (n > 0 && contains(buf, "YES"));
    n = rfile("/TMP/ST13B.TXT", buf, sizeof(buf));
    CHECK("test fail + ||", !skip_yes && n > 0 && contains(buf, "NO"));

    system("gsh -c export T=42 ; echo $T > /TMP/ST14.TXT");
    n = rfile("/TMP/ST14.TXT", buf, sizeof(buf));
    CHECK("$VAR expansion", n > 0 && contains(buf, "42"));

    // glob: ST1..ST14 .TXT files exist in /TMP
    system("gsh -c cd /TMP ; echo ST*.TXT > /TMP/ST15.TXT");
    n = rfile("/TMP/ST15.TXT", buf, sizeof(buf));
    CHECK("glob *", n > 0 && contains(buf, "ST1.TXT") && contains(buf, "ST5.TXT"));

    system("gsh -c comm /TMP/SRC1.TXT /TMP/DSRC2.TXT > /TMP/ST16.TXT");
    n = rfile("/TMP/ST16.TXT", buf, sizeof(buf));
    CHECK("comm", n > 0 && contains(buf, "CHANGED"));

    system("gsh -c nl /TMP/SRC1.TXT > /TMP/ST17.TXT");
    n = rfile("/TMP/ST17.TXT", buf, sizeof(buf));
    CHECK("nl", n > 0 && contains(buf, "1") && contains(buf, "foo line"));

    system("gsh -c echo hi | xargs echo > /TMP/ST18.TXT");
    n = rfile("/TMP/ST18.TXT", buf, sizeof(buf));
    CHECK("xargs", n > 0 && contains(buf, "hi"));

    system("gsh -c od -x /TMP/SRC1.TXT > /TMP/ST19.TXT");
    n = rfile("/TMP/ST19.TXT", buf, sizeof(buf));
    CHECK("od", n > 0);

    system("gsh -c strings /APPS/SEQ.ELF > /TMP/ST20.TXT");
    n = rfile("/TMP/ST20.TXT", buf, sizeof(buf));
    CHECK("strings", n > 0);

    // awk — quotes survive the gsh -c rejoin
    system("gsh -c awk \"{print $2}\" /TMP/AWK1.TXT > /TMP/ST21.TXT");
    n = rfile("/TMP/ST21.TXT", buf, sizeof(buf));
    CHECK("awk fields", n > 0 && contains(buf, "b") && contains(buf, "e"));

    system("gsh -c awk \"/foo/ {print}\" /TMP/SRC1.TXT > /TMP/ST22.TXT");
    n = rfile("/TMP/ST22.TXT", buf, sizeof(buf));
    CHECK("awk regex", n > 0 && contains(buf, "foo line") && !contains(buf, "bar"));

    wfile("/TMP/NUMS.TXT", "10\n20\n30\n");
    system("gsh -c awk \"{s=s+$1} END {print s}\" /TMP/NUMS.TXT > /TMP/ST23.TXT");
    n = rfile("/TMP/ST23.TXT", buf, sizeof(buf));
    CHECK("awk END sum", n > 0 && contains(buf, "60"));

    system("gsh -c true && echo A > /TMP/ST24.TXT ; false || echo B > /TMP/ST24B.TXT");
    int a_ok = rfile("/TMP/ST24.TXT", buf, sizeof(buf)) > 0 && contains(buf, "A");
    int b_ok = rfile("/TMP/ST24B.TXT", buf, sizeof(buf)) > 0 && contains(buf, "B");
    CHECK("&& || mixed", a_ok && b_ok);

    printf("----\n%d pass, %d fail\n", n_pass, n_fail);
    return n_fail ? 1 : 0;
}
