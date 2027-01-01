// lua.c - Gemini OS Lua 5.4 driver. Links vendor/lua-5.4.8/src/*.c via lua.a.
//   lua            -> interactive REPL
//   lua file.lua   -> run a script
//   lua -e 'code'  -> run inline code (extra argv joined with spaces)
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "gemkit.h"
#include "gemini/truetype.h"
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

// ---- gemini native module -------------------------------------------------
// Window handles are integers. Drawing functions return the raw syscall
// status (zero or positive on success, negative errno on failure).

static int lg_checkint(lua_State* L, int index) {
    return (int)luaL_checkinteger(L, index);
}

static int lg_win_create(lua_State* L) {
    int x = lg_checkint(L, 1);
    int y = lg_checkint(L, 2);
    int w = lg_checkint(L, 3);
    int h = lg_checkint(L, 4);
    const char* title = luaL_optstring(L, 5, "");
    gk_win_t win = gk_win_create(x, y, w, h, title);
    lua_pushinteger(L, (lua_Integer)(intptr_t)win);
    return 1;
}

static int lg_win_create_content(lua_State* L) {
    int x = lg_checkint(L, 1);
    int y = lg_checkint(L, 2);
    int w = lg_checkint(L, 3);
    int h = lg_checkint(L, 4);
    const char* title = luaL_optstring(L, 5, "");
    gk_win_t win = gk_win_create_content(x, y, w, h, title);
    lua_pushinteger(L, (lua_Integer)(intptr_t)win);
    return 1;
}

static int lg_fill_rect(lua_State* L) {
    gk_win_t win = (gk_win_t)(intptr_t)lg_checkint(L, 1);
    int32_t rc = gk_fill_rect(win, lg_checkint(L, 2), lg_checkint(L, 3),
        (uint32_t)lg_checkint(L, 4), (uint32_t)lg_checkint(L, 5),
        (uint32_t)lg_checkint(L, 6));
    lua_pushinteger(L, rc);
    return 1;
}

static int lg_draw_string(lua_State* L) {
    gk_win_t win = (gk_win_t)(intptr_t)lg_checkint(L, 1);
    int x = lg_checkint(L, 2);
    int y = lg_checkint(L, 3);
    const char* text = luaL_checkstring(L, 4);
    uint32_t color = (uint32_t)lg_checkint(L, 5);
    lua_pushinteger(L, gk_draw_string(win, x, y, text, color));
    return 1;
}

static int lg_set_pixel(lua_State* L) {
    gk_win_t win = (gk_win_t)(intptr_t)lg_checkint(L, 1);
    lua_pushinteger(L, gk_set_pixel(win, lg_checkint(L, 2), lg_checkint(L, 3),
        (uint32_t)lg_checkint(L, 4)));
    return 1;
}

static int lg_blit(lua_State* L) {
    gk_win_t win = (gk_win_t)(intptr_t)lg_checkint(L, 1);
    int x = lg_checkint(L, 2);
    int y = lg_checkint(L, 3);
    uint32_t w = (uint32_t)lg_checkint(L, 4);
    uint32_t h = (uint32_t)lg_checkint(L, 5);
    luaL_checktype(L, 6, LUA_TTABLE);
    if (!w || !h || w > 0xFFFFu || h > 0xFFFFu ||
        (uint64_t)w * h > GK_GUI_MAX_BLIT_PIXELS) {
        lua_pushinteger(L, -GK_ERR_INVAL);
        return 1;
    }
    size_t count = (size_t)w * (size_t)h;
    uint32_t* pixels = (uint32_t*)malloc(count * sizeof(uint32_t));
    if (!pixels) {
        lua_pushinteger(L, -GK_ERR_NOMEM);
        return 1;
    }
    for (size_t i = 0; i < count; i++) {
        lua_rawgeti(L, 6, (lua_Integer)i + 1);
        pixels[i] = (uint32_t)lua_tointeger(L, -1);
        lua_pop(L, 1);
    }
    int32_t rc = gk_blit(win, x, y, w, h, pixels);
    free(pixels);
    lua_pushinteger(L, rc);
    return 1;
}

static int lg_read_pixels(lua_State* L) {
    gk_win_t win = (gk_win_t)(intptr_t)lg_checkint(L, 1);
    int x = lg_checkint(L, 2);
    int y = lg_checkint(L, 3);
    uint32_t w = (uint32_t)lg_checkint(L, 4);
    uint32_t h = (uint32_t)lg_checkint(L, 5);
    if (!w || !h || w > 0xFFFFu || h > 0xFFFFu ||
        (uint64_t)w * h > GK_GUI_MAX_BLIT_PIXELS) {
        lua_pushnil(L);
        return 1;
    }
    size_t count = (size_t)w * (size_t)h;
    uint32_t* pixels = (uint32_t*)malloc(count * sizeof(uint32_t));
    if (!pixels) {
        lua_pushnil(L);
        return 1;
    }
    int32_t rc = gk_read_pixels(win, x, y, w, h, pixels);
    if (rc < 0) {
        free(pixels);
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, (int)count, 0);
    for (size_t i = 0; i < count; i++) {
        lua_pushinteger(L, (lua_Integer)pixels[i]);
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    free(pixels);
    return 1;
}

static int lg_poll_key(lua_State* L) {
    gk_win_t win = (gk_win_t)(intptr_t)luaL_optinteger(L, 1, 0);
    gk_event_t ev;
    int32_t key = 0;
    while (gk_poll_event(win, &ev) == 1) {
        if (ev.type == GK_EVT_KEY && key == 0) key = (int32_t)ev.d0;
    }
    lua_pushinteger(L, key);
    return 1;
}

static int lg_set_title(lua_State* L) {
    gk_win_t win = (gk_win_t)(intptr_t)lg_checkint(L, 1);
    const char* title = luaL_checkstring(L, 2);
    lua_pushinteger(L, gk_win_set_title(win, title));
    return 1;
}

static int lg_window_state(lua_State* L) {
    gk_win_t win = (gk_win_t)(intptr_t)lg_checkint(L, 1);
    uint32_t op = (uint32_t)lg_checkint(L, 2);
    lua_pushinteger(L, gk_win_state(win, op));
    return 1;
}

static int lg_beep(lua_State* L) {
    lua_pushinteger(L, gk_beep((uint32_t)lg_checkint(L, 1)));
    return 1;
}

static int lg_sleep_ms(lua_State* L) {
    gk_sleep_ms((uint32_t)lg_checkint(L, 1));
    return 0;
}

static int lg_ticks(lua_State* L) {
    lua_pushinteger(L, (lua_Integer)gk_ticks());
    return 1;
}

// ---- TrueType native rendering -------------------------------------------
// Script canvases keep pixels in Lua tables, so drawing copies the table
// into a native scratch canvas, renders with the C engine and copies the
// pixels back. Font bytes are copied into kernel memory at init so garbage
// collection can never pull them out from under a live handle; handles are
// released explicitly with ttfFree. Always uses checked initialization -
// scripts should never parse unvalidated font bytes.
#define LG_TTF_MAX_FONTS 8
static struct {
    int in_use;
    uint8_t* data;
    gk_ttf_font_t font;
} lg_ttf_fonts[LG_TTF_MAX_FONTS];

static int lg_ttf_slot(lua_State* L, int index) {
    int id = lg_checkint(L, index);
    if (id < 1 || id > LG_TTF_MAX_FONTS ||
        !lg_ttf_fonts[id - 1].in_use) {
        luaL_error(L, "invalid ttf font handle");
    }
    return id - 1;
}

static int lg_ttf_init(lua_State* L) {
    size_t len = 0;
    const char* bytes = luaL_checklstring(L, 1, &len);
    int slot = -1;
    for (int i = 0; i < LG_TTF_MAX_FONTS; i++)
        if (!lg_ttf_fonts[i].in_use) { slot = i; break; }
    if (slot < 0 || !bytes || !len) {
        lua_pushnil(L);
        return 1;
    }
    uint8_t* copy = (uint8_t*)malloc(len);
    if (!copy) {
        lua_pushnil(L);
        return 1;
    }
    memcpy(copy, bytes, len);
    if (gk_ttf_init_checked(&lg_ttf_fonts[slot].font, copy, len) != 0) {
        free(copy);
        lua_pushnil(L);
        return 1;
    }
    lg_ttf_fonts[slot].in_use = 1;
    lg_ttf_fonts[slot].data = copy;
    lua_pushinteger(L, slot + 1);
    return 1;
}

static int lg_ttf_free(lua_State* L) {
    int slot = lg_ttf_slot(L, 1);
    free(lg_ttf_fonts[slot].data);
    lg_ttf_fonts[slot].data = 0;
    lg_ttf_fonts[slot].in_use = 0;
    return 0;
}

static int lg_ttf_line_height(lua_State* L) {
    int slot = lg_ttf_slot(L, 1);
    float ph = (float)luaL_checknumber(L, 2);
    uint32_t height = 0;
    if (gk_ttf_line_height(&lg_ttf_fonts[slot].font, ph, &height) != 0) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, (lua_Integer)height);
    return 1;
}

static int lg_ttf_measure(lua_State* L) {
    int slot = lg_ttf_slot(L, 1);
    float ph = (float)luaL_checknumber(L, 2);
    size_t len = 0;
    const char* text = luaL_checklstring(L, 3, &len);
    uint32_t width = 0;
    if (gk_ttf_measure_text_utf8(&lg_ttf_fonts[slot].font, ph,
                                 text, len, &width) != 0) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, (lua_Integer)width);
    return 1;
}

static int lg_ttf_cache_clear(lua_State* L) {
    (void)L;
    gk_ttf_cache_clear();
    return 0;
}

static int lg_ttf_draw(lua_State* L) {
    int slot = lg_ttf_slot(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    uint32_t width = (uint32_t)lg_checkint(L, 3);
    uint32_t height = (uint32_t)lg_checkint(L, 4);
    int x = lg_checkint(L, 5);
    int y = lg_checkint(L, 6);
    float ph = (float)luaL_checknumber(L, 7);
    size_t text_len = 0;
    const char* text = luaL_checklstring(L, 8, &text_len);
    uint32_t color = (uint32_t)lg_checkint(L, 9);
    if (!width || !height || width > 0xFFFFu || height > 0xFFFFu ||
        (uint64_t)width * height > GK_GUI_MAX_BLIT_PIXELS) {
        lua_pushinteger(L, -GK_ERR_INVAL);
        return 1;
    }
    size_t count = (size_t)width * (size_t)height;
    uint32_t* pixels = (uint32_t*)malloc(count * sizeof(uint32_t));
    if (!pixels) {
        lua_pushinteger(L, -GK_ERR_NOMEM);
        return 1;
    }
    for (size_t i = 0; i < count; i++) {
        lua_rawgeti(L, 2, (lua_Integer)i + 1);
        pixels[i] = (uint32_t)lua_tointeger(L, -1);
        lua_pop(L, 1);
    }
    gk_canvas_t canvas;
    canvas.width = width;
    canvas.height = height;
    canvas.stride = width;
    canvas.pixels = pixels;
    canvas.capacity_pixels = count;
    int32_t rc = gk_canvas_draw_ttf_text_utf8(
        &canvas, &lg_ttf_fonts[slot].font, x, y, ph, text, text_len, color);
    if (rc == 0) {
        for (size_t i = 0; i < count; i++) {
            lua_pushinteger(L, (lua_Integer)pixels[i]);
            lua_rawseti(L, 2, (lua_Integer)i + 1);
        }
    }
    free(pixels);
    lua_pushinteger(L, rc);
    return 1;
}

static void install_gemini(lua_State* L) {
    static const luaL_Reg funcs[] = {
        {"winCreate", lg_win_create},
        {"winCreateContent", lg_win_create_content},
        {"fillRect", lg_fill_rect},
        {"drawString", lg_draw_string},
        {"setPixel", lg_set_pixel},
        {"blit", lg_blit},
        {"readPixels", lg_read_pixels},
        {"pollKey", lg_poll_key},
        {"setTitle", lg_set_title},
        {"windowState", lg_window_state},
        {"beep", lg_beep},
        {"sleepMs", lg_sleep_ms},
        {"ticks", lg_ticks},
        {"ttfInit", lg_ttf_init},
        {"ttfFree", lg_ttf_free},
        {"ttfLineHeight", lg_ttf_line_height},
        {"ttfMeasure", lg_ttf_measure},
        {"ttfDraw", lg_ttf_draw},
        {"ttfCacheClear", lg_ttf_cache_clear},
        {NULL, NULL}
    };
    luaL_newlib(L, funcs);
    lua_pushinteger(L, 0x000000); lua_setfield(L, -2, "BLACK");
    lua_pushinteger(L, 0xffffff); lua_setfield(L, -2, "WHITE");
    lua_pushinteger(L, 0xff0000); lua_setfield(L, -2, "RED");
    lua_pushinteger(L, 0x00ff00); lua_setfield(L, -2, "GREEN");
    lua_pushinteger(L, 0x0000ff); lua_setfield(L, -2, "BLUE");
    lua_pushinteger(L, 0xffff00); lua_setfield(L, -2, "YELLOW");
    lua_pushinteger(L, 0x00ffff); lua_setfield(L, -2, "CYAN");
    lua_pushinteger(L, 0xff00ff); lua_setfield(L, -2, "MAGENTA");
    lua_pushinteger(L, 0x808080); lua_setfield(L, -2, "GRAY");
    lua_setglobal(L, "gemini");
}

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
        lua_pop(L, 1); // not an expression - run as a statement
        run_chunk(L, line, "=stdin");
    }
}

int main(int argc, char** argv) {
    lua_State* L = luaL_newstate();
    if (!L) { printf("lua: cannot create state\n"); return 1; }
    luaL_openlibs(L);
    install_gemini(L);

    int rc = 0;
    if (argc >= 2 && !strcmp(argv[1], "-e")) {
        // lua -e 'code' - join remaining args with spaces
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
