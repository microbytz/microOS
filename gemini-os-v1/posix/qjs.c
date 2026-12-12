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
#include "gemkit.h"

static char* read_file(const char* path, size_t* out_len);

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

// ---- gemini native module: windows/drawing/input/speaker via gemkit ----
// Same syscall surface as BASIC/MPY/C#/Java. Window handles are int32s.

static int js_int(JSContext* ctx, JSValueConst v, int* out) {
    return JS_ToInt32(ctx, out, v);
}

static JSValue gem_win_create(JSContext* ctx, JSValueConst this_val,
                              int argc, JSValueConst* argv) {
    (void)this_val;
    if (argc < 5) return JS_UNDEFINED;
    int x, y, w, h;
    if (js_int(ctx, argv[0], &x) || js_int(ctx, argv[1], &y) ||
        js_int(ctx, argv[2], &w) || js_int(ctx, argv[3], &h))
        return JS_UNDEFINED;
    const char* title = JS_ToCString(ctx, argv[4]);
    gk_win_t win = gk_win_create(x, y, w, h, title ? title : "");
    if (title) JS_FreeCString(ctx, title);
    return JS_NewInt32(ctx, (int32_t)(intptr_t)win);
}

static JSValue gem_fill_rect(JSContext* ctx, JSValueConst this_val,
                             int argc, JSValueConst* argv) {
    (void)this_val;
    int v[6];
    if (argc < 6) return JS_UNDEFINED;
    for (int i = 0; i < 6; i++)
        if (js_int(ctx, argv[i], &v[i])) return JS_UNDEFINED;
    gk_fill_rect((gk_win_t)(intptr_t)v[0], v[1], v[2], v[3], v[4], (uint32_t)v[5]);
    return JS_UNDEFINED;
}

static JSValue gem_draw_string(JSContext* ctx, JSValueConst this_val,
                               int argc, JSValueConst* argv) {
    (void)this_val;
    if (argc < 5) return JS_UNDEFINED;
    int win, x, y, color;
    if (js_int(ctx, argv[0], &win) || js_int(ctx, argv[1], &x) ||
        js_int(ctx, argv[2], &y) || js_int(ctx, argv[4], &color))
        return JS_UNDEFINED;
    const char* str = JS_ToCString(ctx, argv[3]);
    if (str) {
        gk_draw_string((gk_win_t)(intptr_t)win, x, y, str, (uint32_t)color);
        JS_FreeCString(ctx, str);
    }
    return JS_UNDEFINED;
}

static JSValue gem_set_pixel(JSContext* ctx, JSValueConst this_val,
                             int argc, JSValueConst* argv) {
    (void)this_val;
    int v[4];
    if (argc < 4) return JS_UNDEFINED;
    for (int i = 0; i < 4; i++)
        if (js_int(ctx, argv[i], &v[i])) return JS_UNDEFINED;
    gk_set_pixel((gk_win_t)(intptr_t)v[0], v[1], v[2], (uint32_t)v[3]);
    return JS_UNDEFINED;
}

static JSValue gem_poll_key(JSContext* ctx, JSValueConst this_val,
                            int argc, JSValueConst* argv) {
    (void)this_val;
    int win = 0;
    if (argc >= 1) js_int(ctx, argv[0], &win);
    gk_event_t ev;
    int32_t key = 0;
    while (gk_poll_event((gk_win_t)(intptr_t)win, &ev) == 1) {
        if (ev.type == GK_EVT_KEY && key == 0) key = (int32_t)ev.d0;
    }
    return JS_NewInt32(ctx, key);
}

static JSValue gem_beep(JSContext* ctx, JSValueConst this_val,
                        int argc, JSValueConst* argv) {
    (void)this_val;
    int freq = 0;
    if (argc >= 1) js_int(ctx, argv[0], &freq);
    gk_beep((uint32_t)freq);
    return JS_UNDEFINED;
}

static JSValue gem_sleep_ms(JSContext* ctx, JSValueConst this_val,
                            int argc, JSValueConst* argv) {
    (void)this_val;
    int ms = 0;
    if (argc >= 1) js_int(ctx, argv[0], &ms);
    gk_sleep_ms((uint32_t)ms);
    // Sleeping is cooperative yielding, not runaway computation; reset the
    // interrupt budget so interactive loops (key-poll with sleep) can run
    // indefinitely while true infinite loops still hit the guard.
    g_interrupt_count = 0;
    return JS_UNDEFINED;
}

static JSValue gem_ticks(JSContext* ctx, JSValueConst this_val,
                         int argc, JSValueConst* argv) {
    (void)this_val; (void)argc; (void)argv;
    return JS_NewInt32(ctx, (int32_t)gk_ticks());
}

// File access for scripts (readFile returns string or null; writeFile true/false).
// Sandboxed by the kernel like every posix app: writes only under /APPDATA.
static JSValue gem_read_file(JSContext* ctx, JSValueConst this_val,
                             int argc, JSValueConst* argv) {
    (void)this_val;
    if (argc < 1) return JS_NULL;
    const char* path = JS_ToCString(ctx, argv[0]);
    if (!path) return JS_NULL;
    size_t len = 0;
    char* data = read_file(path, &len);
    JS_FreeCString(ctx, path);
    if (!data) return JS_NULL;
    JSValue r = JS_NewStringLen(ctx, data, len);
    free(data);
    return r;
}

static JSValue gem_write_file(JSContext* ctx, JSValueConst this_val,
                              int argc, JSValueConst* argv) {
    (void)this_val;
    if (argc < 2) return JS_FALSE;
    const char* path = JS_ToCString(ctx, argv[0]);
    const char* data = JS_ToCString(ctx, argv[1]);
    int ok = 0;
    if (path && data) {
        FILE* f = fopen(path, "wb");
        if (f) {
            ok = fwrite(data, 1, strlen(data), f) == strlen(data);
            fclose(f);
        }
    }
    if (path) JS_FreeCString(ctx, path);
    if (data) JS_FreeCString(ctx, data);
    return JS_NewBool(ctx, ok);
}

static void install_gemini(JSContext* ctx) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue g = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, g, "winCreate",  JS_NewCFunction(ctx, gem_win_create, "winCreate", 5));
    JS_SetPropertyStr(ctx, g, "fillRect",   JS_NewCFunction(ctx, gem_fill_rect, "fillRect", 6));
    JS_SetPropertyStr(ctx, g, "drawString", JS_NewCFunction(ctx, gem_draw_string, "drawString", 5));
    JS_SetPropertyStr(ctx, g, "setPixel",   JS_NewCFunction(ctx, gem_set_pixel, "setPixel", 4));
    JS_SetPropertyStr(ctx, g, "pollKey",    JS_NewCFunction(ctx, gem_poll_key, "pollKey", 1));
    JS_SetPropertyStr(ctx, g, "beep",       JS_NewCFunction(ctx, gem_beep, "beep", 1));
    JS_SetPropertyStr(ctx, g, "sleepMs",    JS_NewCFunction(ctx, gem_sleep_ms, "sleepMs", 1));
    JS_SetPropertyStr(ctx, g, "ticks",      JS_NewCFunction(ctx, gem_ticks, "ticks", 0));
    JS_SetPropertyStr(ctx, g, "readFile",   JS_NewCFunction(ctx, gem_read_file, "readFile", 1));
    JS_SetPropertyStr(ctx, g, "writeFile",  JS_NewCFunction(ctx, gem_write_file, "writeFile", 2));
    JS_SetPropertyStr(ctx, g, "BLACK",   JS_NewInt32(ctx, 0x000000));
    JS_SetPropertyStr(ctx, g, "WHITE",   JS_NewInt32(ctx, 0xFFFFFF));
    JS_SetPropertyStr(ctx, g, "RED",     JS_NewInt32(ctx, 0xFF0000));
    JS_SetPropertyStr(ctx, g, "GREEN",   JS_NewInt32(ctx, 0x00FF00));
    JS_SetPropertyStr(ctx, g, "BLUE",    JS_NewInt32(ctx, 0x0000FF));
    JS_SetPropertyStr(ctx, g, "YELLOW",  JS_NewInt32(ctx, 0xFFFF00));
    JS_SetPropertyStr(ctx, g, "CYAN",    JS_NewInt32(ctx, 0x00FFFF));
    JS_SetPropertyStr(ctx, g, "MAGENTA", JS_NewInt32(ctx, 0xFF00FF));
    JS_SetPropertyStr(ctx, g, "GRAY",    JS_NewInt32(ctx, 0x808080));
    JS_SetPropertyStr(ctx, global, "gemini", g);
    JS_FreeValue(ctx, global);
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
    install_gemini(ctx);

    int rc = 0;
    if (argc > argi && !strcmp(argv[argi], "-e")) {
        char code[2048]; code[0] = 0;
        for (int i = argi + 1; i < argc; i++) {
            if (i > argi + 1) strcat(code, " ");
            strncat(code, argv[i], sizeof(code) - strlen(code) - 2);
        }
        rc = eval_code(ctx, code, "<cmdline>", 0);
    } else if (argc > argi) {
        // expose args after the script path as the scriptArgs array
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue arr = JS_NewArray(ctx);
        for (int a = argi + 1; a < argc; a++)
            JS_SetPropertyUint32(ctx, arr, (uint32_t)(a - argi - 1), JS_NewString(ctx, argv[a]));
        JS_SetPropertyStr(ctx, global, "scriptArgs", arr);
        JS_FreeValue(ctx, global);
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
