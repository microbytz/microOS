// lua.c — Gemini OS Lua 5.4 driver. Links vendor/lua-5.4.8/src/*.c via lua.a.
//   lua            -> interactive REPL
//   lua file.lua   -> run a script
//   lua -e 'code'  -> run inline code (extra argv joined with spaces)
#include <stdio.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

static void report(lua_State* L, int status) {
    if (status != LUA_OK) {
        const char* msg = lua_tostring(L, -1);
        if (!msg) msg = "(error object is not a string)";
        printf("lua: %s\n", msg);
        lua_pop(L, 1);
    }
}

// Run one chunk; if it returns values, print them like the standalone REPL.
static int run_chunk(lua_State* L, const char* code, const char* chunkname) {
    int status = luaL_loadbuffer(L, code, strlen(code), chunkname);
    if (status == LUA_OK) status = lua_pcall(L, 0, LUA_MULTRET, 0);
    if (status == LUA_OK) {
        int n = lua_gettop(L);
        for (int i = 1; i <= n; i++) {
            lua_getglobal(L, "tostring");
            lua_pushvalue(L, i);
            lua_call(L, 1, 1);
            const char* s = lua_tostring(L, -1);
            printf("%s", s ? s : "(null)");
            lua_pop(L, 1);
            if (i < n) printf("\t");
        }
        if (n > 0) printf("\n");
        lua_pop(L, n);
    }
    report(L, status);
    return status;
}

// REPL line handler: try "return <line>" first so `6*7` prints 42.
static void repl(lua_State* L) {
    char line[512];
    for (;;) {
        fputs("lua> ", stdout);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        size_t len = strlen(line);
        while (len && (line[len-1] == '\n' || line[len-1] == '\r')) line[--len] = 0;
        if (!len) continue;
        if (!strcmp(line, "exit") || !strcmp(line, "quit")) break;

        char buf[560];
        int status;
        // `return <expr>` makes bare expressions evaluate-and-print.
        int n = snprintf(buf, sizeof(buf), "return %s;", line);
        status = luaL_loadbuffer(L, buf, (size_t)n, "=stdin");
        if (status == LUA_OK) {
            status = lua_pcall(L, 0, LUA_MULTRET, 0);
            if (status == LUA_OK) {
                int nv = lua_gettop(L);
                for (int i = 1; i <= nv; i++) {
                    lua_getglobal(L, "tostring");
                    lua_pushvalue(L, i);
                    lua_call(L, 1, 1);
                    printf("%s", lua_tostring(L, -1));
                    lua_pop(L, 1);
                    if (i < nv) printf("\t");
                }
                if (nv) printf("\n");
                lua_pop(L, nv);
                continue;
            }
            report(L, status);
            continue;
        }
        lua_pop(L, 1); // not an expression — run as a statement
        run_chunk(L, line, "=stdin");
    }
}

int main(int argc, char** argv) {
    lua_State* L = luaL_newstate();
    if (!L) { printf("lua: cannot create state\n"); return 1; }
    luaL_openlibs(L);

    int rc = 0;
    if (argc >= 2 && !strcmp(argv[1], "-e")) {
        // lua -e 'code' — join remaining args with spaces
        char code[1024]; code[0] = 0;
        for (int i = 2; i < argc; i++) {
            if (i > 2) strcat(code, " ");
            strncat(code, argv[i], sizeof(code) - strlen(code) - 2);
        }
        rc = (run_chunk(L, code, "=(command line)") == LUA_OK) ? 0 : 1;
    } else if (argc >= 2) {
        int status = luaL_dofile(L, argv[1]);
        report(L, status);
        rc = (status == LUA_OK) ? 0 : 1;
    } else {
        repl(L);
    }

    lua_close(L);
    return rc;
}
