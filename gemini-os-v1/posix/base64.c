// base64 — RFC 4648 encode/decode. Usage: base64 [-d] [file]
// Encodes by default; -d decodes. Reads stdin when no file is given.
#include "stdio.h"
#include "string.h"

static const char B64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64val(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int do_encode(FILE* f) {
    unsigned char in[3];
    char out[5];
    int col = 0, n;
    out[4] = 0;
    while ((n = fread(in, 1, 3, f)) > 0) {
        for (int i = n; i < 3; i++) in[i] = 0;
        out[0] = B64[in[0] >> 2];
        out[1] = B64[((in[0] & 3) << 4) | (in[1] >> 4)];
        out[2] = n > 1 ? B64[((in[1] & 15) << 2) | (in[2] >> 6)] : '=';
        out[3] = n > 2 ? B64[in[2] & 63] : '=';
        fputs(out, stdout);
        if ((col += 4) >= 76) { putchar('\n'); col = 0; }
    }
    if (col) putchar('\n');
    return 0;
}

static int do_decode(FILE* f) {
    int c, v[4], nv = 0;
    while ((c = fgetc(f)) != -1) {
        if (c == '=') break;                    // padding ends the stream
        int x = b64val(c);
        if (x < 0) continue;                    // skip whitespace/garbage
        v[nv++] = x;
        if (nv == 4) {
            putchar((v[0] << 2) | (v[1] >> 4));
            putchar((v[1] << 4) | (v[2] >> 2));
            putchar((v[2] << 6) | v[3]);
            nv = 0;
        }
    }
    if (nv == 2) putchar((v[0] << 2) | (v[1] >> 4));
    else if (nv == 3) {
        putchar((v[0] << 2) | (v[1] >> 4));
        putchar((v[1] << 4) | (v[2] >> 2));
    }
    return 0;
}

int main(int argc, char** argv) {
    int decode = 0;
    const char* path = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-d")) decode = 1;
        else path = argv[i];
    }
    FILE* f = stdin;
    if (path) {
        f = fopen(path, "rb");
        if (!f) { printf("base64: %s: no such file\n", path); return 1; }
    }
    return decode ? do_decode(f) : do_encode(f);
}
