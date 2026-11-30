// tar — USTAR create/list/extract.
//   tar cf archive.tar file...
//   tar tf archive.tar
//   tar xf archive.tar        (extracts flat into cwd; ring-3 writes land
//                              under the app sandbox — /APPDATA)
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "unistd.h"

static void octal(char* p, int n, unsigned long v) {
    memset(p, ' ', n);
    p[n - 1] = 0;
    for (int i = n - 2; i >= 0; i--) { p[i] = '0' + (v & 7); v >>= 3; }
}

static unsigned long deoct(const char* p, int n) {
    unsigned long v = 0;
    for (int i = 0; i < n && p[i] >= '0' && p[i] <= '7'; i++) v = v * 8 + p[i] - '0';
    return v;
}

static const char* base(const char* p) {
    const char* b = p;
    for (; *p; p++) if ((*p == '/' || *p == '\\') && p[1]) b = p + 1;
    return b;
}

static int is_tar(FILE* f, unsigned char* h) {
    if (fread(h, 1, 512, f) != 512) { fseek(f, 0, 0); return 0; }
    int ok = !memcmp(h + 257, "ustar", 5);
    fseek(f, 0, 0);
    return ok;
}

static int do_create(const char* arc, int nfiles, char** files) {
    FILE* out = fopen(arc, "wb");
    if (!out) { printf("tar: cannot create %s\n", arc); return 1; }
    for (int i = 0; i < nfiles; i++) {
        FILE* in = fopen(files[i], "rb");
        if (!in) { printf("tar: %s: skipped (unreadable)\n", files[i]); continue; }
        fseek(in, 0, 2); long size = ftell(in); fseek(in, 0, 0);
        unsigned char h[512];
        memset(h, 0, sizeof(h));
        const char* b = base(files[i]);
        strncpy((char*)h, b, 99);
        octal((char*)h + 100, 8, 0644);
        octal((char*)h + 108, 8, 0);
        octal((char*)h + 116, 8, 0);
        octal((char*)h + 124, 12, (unsigned long)size);
        octal((char*)h + 136, 12, 0);
        memset(h + 148, ' ', 8);
        h[156] = '0';
        memcpy(h + 257, "ustar\0", 6);
        h[263] = '0'; h[264] = '0';
        unsigned sum = 0;
        for (int j = 0; j < 512; j++) sum += h[j];
        octal((char*)h + 148, 8, sum);
        h[156] = ' ';
        fwrite(h, 1, 512, out);
        char buf[512]; long left = size;
        while (left > 0) {
            int n = fread(buf, 1, 512, in);
            if (n <= 0) break;
            if (left < 512 && n < 512) memset(buf + n, 0, 512 - n);
            fwrite(buf, 1, left < 512 ? 512 : n, out);
            left -= n;
        }
        fclose(in);
        printf("a %s\n", files[i]);
    }
    unsigned char z[512]; memset(z, 0, sizeof(z));
    fwrite(z, 1, 512, out); fwrite(z, 1, 512, out);
    fclose(out);
    return 0;
}

static int do_read(const char* arc, int extract) {
    FILE* f = fopen(arc, "rb");
    if (!f) { printf("tar: %s: no such file\n", arc); return 1; }
    unsigned char h[512];
    if (!is_tar(f, h)) { printf("tar: %s: not a ustar archive\n", arc); fclose(f); return 1; }
    while (fread(h, 1, 512, f) == 512 && h[0]) {
        long size = (long)deoct((char*)h + 124, 12);
        char type = h[156];
        const char* b = base((const char*)h);
        if (extract && (type == '0' || type == 0)) {
            FILE* out = fopen(b, "wb");
            char buf[512]; long left = size;
            while (left > 0) {
                int n = fread(buf, 1, 512, f);
                if (n <= 0) break;
                if (out) fwrite(buf, 1, left < 512 ? (int)left : 512, out);
                left -= 512;
            }
            if (out) { fclose(out); printf("x %s\n", b); }
        } else {
            if (!extract) printf("%s\n", (const char*)h);
            fseek(f, (int)((size + 511) & ~511L), 1);   // skip member body
        }
    }
    fclose(f);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        printf("usage: tar cf out.tar file... | tar tf a.tar | tar xf a.tar\n");
        return 2;
    }
    char op = argv[1][0];
    if (op == 'c') return do_create(argv[2], argc - 3, argv + 3);
    if (op == 't') return do_read(argv[2], 0);
    if (op == 'x') return do_read(argv[2], 1);
    printf("tar: unknown mode '%c'\n", op);
    return 2;
}
