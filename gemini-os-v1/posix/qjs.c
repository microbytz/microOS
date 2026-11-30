// qjs.c — Gemini OS QuickJS driver. Links vendor/quickjs-2024-01-13 via qjs.a.
//   qjs            -> interactive REPL
//   qjs file.js    -> run a script
//   qjs -e 'code'  -> run inline code (extra argv joined with spaces)
//   qjs -o out.txt file.js   -> run script, capture print/console/errors to file
//     (used by the browser: it spawns QJS.ELF -o OUT SCRPT and reads OUT back)
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "quickjs.h"

static JSContext* g_ctx;
static FILE* g_out;            // print/console/error destination (stdout or -o file)

// Runaway-script guard: QuickJS calls this periodically; returning nonzero
// aborts execution with an InternalError. ~30k calls is a few seconds of
// bytecode dispatch — plenty for page scripts, fatal for infinite loops.
static uint32_t g_interrupt_count;
#define QJS_INTERRUPT_LIMIT 30000
static int js_interrupt(JSRuntime* rt, void* opaque) {
    (void)rt; (void)opaque;
    return ++g_interrupt_count > QJS_INTERRUPT_LIMIT;
}

static void js_print_cstr(const char* s, int newline) {
    if (s) fputs(s, g_out);
    if (newline) fputc('\n', g_out);
}

static JSValue js_print(JSContext* ctx, JSValueConst this_val,
                        int argc, JSValueConst* argv) {
    (void)this_val;
    for (int i = 0; i < argc; i++) {
        if (i) fputc(' ', stdout);
        const char* s = JS_ToCString(ctx, argv[i]);
        if (s) { js_print_cstr(s, 0); JS_FreeCString(ctx, s); }
    }
    fputc('\n', g_out);
    return JS_UNDEFINED;
}

// console.log / console.error share the print path.
static void install_globals(JSContext* ctx) {
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "print",
                      JS_NewCFunction(ctx, js_print, "print", 1));
    JSValue console = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, console, "log",
                      JS_NewCFunction(ctx, js_print, "log", 1));
    JS_SetPropertyStr(ctx, console, "error",
                      JS_NewCFunction(ctx, js_print, "error", 1));
    JS_SetPropertyStr(ctx, global, "console", console);
    JS_FreeValue(ctx, global);
}

static void dump_error(JSContext* ctx) {
    JSValue ex = JS_GetException(ctx);
    const char* str = JS_ToCString(ctx, ex);
    if (str) {
        fprintf(g_out, "ERR:%s\n", str);
        JS_FreeCString(ctx, str);
    } else {
        fprintf(g_out, "ERR:(exception)\n");
    }
    if (!JS_IsNull(ex) && !JS_IsUndefined(ex)) {
        JSValue stack = JS_GetPropertyStr(ctx, ex, "stack");
        if (!JS_IsUndefined(stack)) {
            const char* st = JS_ToCString(ctx, stack);
            if (st) { fprintf(g_out, "ERR:%s\n", st); JS_FreeCString(ctx, st); }
        }
        JS_FreeValue(ctx, stack);
    }
    JS_FreeValue(ctx, ex);
}

// Eval a string and print the result when it's not undefined.
static int eval_code(JSContext* ctx, const char* code, const char* name,
                     int print_result) {
    JSValue v = JS_Eval(ctx, code, strlen(code), name, JS_EVAL_TYPE_GLOBAL);
    int rc = 0;
    if (JS_IsException(v)) {
        dump_error(ctx);
        rc = 1;
    } else {
        if (print_result && !JS_IsUndefined(v)) {
            const char* s = JS_ToCString(ctx, v);
            if (s) { js_print_cstr(s, 1); JS_FreeCString(ctx, s); }
        }
    }
    JS_FreeValue(ctx, v);
    // Drive promise jobs to completion (microtasks).
    JSContext* c;
    while (JS_ExecutePendingJob(JS_GetRuntime(ctx), &c) > 0) {}
    return rc;
}

static char* read_file(const char* path, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return 0; }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[n] = 0;
    if (out_len) *out_len = n;
    return buf;
}

static void repl(JSContext* ctx) {
    char line[512];
    for (;;) {
        fputs("qjs> ", stdout);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        size_t len = strlen(line);
        while (len && (line[len-1] == '\n' || line[len-1] == '\r')) line[--len] = 0;
        if (!len) continue;
        if (!strcmp(line, "exit") || !strcmp(line, "quit")) break;
        eval_code(ctx, line, "<stdin>", 1);
    }
}

int main(int argc, char** argv) {
    // Parse "-o <file>" first: captures print/console/error output to a file
    // so the browser (or shell redirects) can read results back.
    FILE* out = NULL;
    int argi = 1;
    if (argc >= 3 && !strcmp(argv[1], "-o")) {
        out = fopen(argv[2], "w");
        argi = 3;
    }
    g_out = out ? out : stdout;

    JSRuntime* rt = JS_NewRuntime();
    if (!rt) { printf("qjs: cannot create runtime\n"); return 1; }
    JS_SetMemoryLimit(rt, 32 * 1024 * 1024);  // bound the JS heap (Kotlin/JS
                                              // bundles carry the whole stdlib)
    JS_SetInterruptHandler(rt, js_interrupt, NULL);
    JSContext* ctx = JS_NewContext(rt);
    if (!ctx) { printf("qjs: cannot create context\n"); JS_FreeRuntime(rt); return 1; }
    g_ctx = ctx;
    install_globals(ctx);

    int rc = 0;
    if (argc > argi && !strcmp(argv[argi], "-e")) {
        char code[2048]; code[0] = 0;
        for (int i = argi + 1; i < argc; i++) {
            if (i > argi + 1) strcat(code, " ");
            strncat(code, argv[i], sizeof(code) - strlen(code) - 2);
        }
        rc = eval_code(ctx, code, "<cmdline>", 0);
    } else if (argc > argi) {
        size_t len = 0;
        char* src = read_file(argv[argi], &len);
        if (!src) {
            fprintf(g_out, "ERR:qjs: cannot open %s\n", argv[argi]);
            rc = 1;
        } else {
            rc = eval_code(ctx, src, argv[argi], 0);
            free(src);
        }
    } else {
        repl(ctx);
    }

    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    if (out) fclose(out);
    return rc;
}
