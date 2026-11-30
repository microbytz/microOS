// duk — Duktape 2.7.0 command line for Gemini OS.
//   duk          interactive REPL (type JS at 'duk>', 'exit' to quit)
//   duk file.js  evaluate a script file
// The whole engine is compiled into this translation unit.
#include <stdio.h>
#include <string.h>
#include "../vendor/duktape/duktape.c"

// print(...) — joins args with spaces, writes a line to stdout.
static duk_ret_t native_print(duk_context* ctx) {
    duk_push_string(ctx, " ");
    duk_insert(ctx, 0);
    duk_join(ctx, (duk_idx_t)duk_get_top(ctx) - 1);
    printf("%s\n", duk_safe_to_string(ctx, -1));
    return 0;
}

int main(int argc, char** argv) {
    duk_context* ctx = duk_create_heap_default();
    if (!ctx) { printf("duk: out of memory\n"); return 1; }
    duk_push_c_function(ctx, native_print, DUK_VARARGS);
    duk_put_global_string(ctx, "print");

    if (argc >= 2) {
        if (!strcmp(argv[1], "-e")) {
            // duk -e code  — eval inline (remaining args joined by spaces).
            static char buf[4096];
            unsigned pos = 0;
            for (int i = 2; i < argc && pos < sizeof(buf) - 2; i++) {
                for (const char* p = argv[i]; *p && pos < sizeof(buf) - 2; p++)
                    buf[pos++] = *p;
                buf[pos++] = ' ';
            }
            buf[pos] = 0;
            int rc = duk_peval_string(ctx, buf);
            if (rc != 0 || !duk_is_undefined(ctx, -1)) {
                printf("%s\n", duk_safe_to_string(ctx, -1));
            }
            duk_destroy_heap(ctx);
            return rc != 0;
        }
        FILE* f = fopen(argv[1], "r");
        if (!f) {
            printf("duk: cannot open '%s'\n", argv[1]);
            return 1;
        }
        static char buf[65536];      // scripts capped at 64KB
        unsigned n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[n] = 0;
        int rc = duk_peval_lstring(ctx, buf, (duk_size_t)n);
        if (rc != 0 || !duk_is_undefined(ctx, -1)) {
            printf("%s\n", duk_safe_to_string(ctx, -1));
        }
        duk_destroy_heap(ctx);
        return rc != 0;
    }

    printf("Duktape 2.7.0 on Gemini OS — type JavaScript, 'exit' to quit\n");
    char line[192];
    for (;;) {
        printf("duk> ");
        fflush((FILE*)0);
        if (!fgets(line, sizeof(line), stdin)) break;
        if (!strncmp(line, "exit", 4) || !strncmp(line, "quit", 4)) break;
        int rc = duk_peval_string(ctx, line);
        if (rc != 0 || !duk_is_undefined(ctx, -1)) {
            printf("%s\n", duk_safe_to_string(ctx, -1));
        }
        duk_pop(ctx);
    }
    duk_destroy_heap(ctx);
    return 0;
}
