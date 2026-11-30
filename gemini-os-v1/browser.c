#include "browser.h"
#include "http.h"
#include "network.h"
#include "gui.h"
#include "browser.h"
#include "pmm.h"
#include "util.h"
#include "process.h"
#include "gemini_exe.h"

#define BROWSER_MAX_LINES 128
#define BROWSER_LINE_LEN  96
#define BROWSER_URL_LEN   128
#define BROWSER_HISTORY   8

// Inline <script> text is collected at parse time, then run through
// /APPS/QJS.ELF (spawned as a user process) once the page finishes loading.
// The JS driver writes results to /APPDATA/BROWSER.OUT (ring-3 apps may only
// write under /APPDATA) and the browser injects them below the rendered page:
// DW: = document.write, NAV: = navigate,
// ALERT: = alert(), ERR: = JS exception, anything else = console output.
#define BROWSER_JS_CAP      12288   // collected inline <script> bytes
#define BROWSER_JS_FILE_CAP 16384   // /APPDATA/BROWSER.JS capacity (prelude+scripts)
#define BROWSER_OUT_CAP     16384   // /APPDATA/BROWSER.OUT capacity
#define BROWSER_JS_TIMEOUT  3000    // main-loop iterations before force-kill

typedef struct {
    char url[BROWSER_URL_LEN];
    char url_input[BROWSER_URL_LEN];
    int url_input_len;
    char back_history[BROWSER_HISTORY][BROWSER_URL_LEN];
    int history_count;
    char lines[BROWSER_MAX_LINES][BROWSER_LINE_LEN];
    uint32_t line_color[BROWSER_MAX_LINES];
    int line_count;
    int scroll_y;
    char status[64];
    http_state_t http_state;
    uint8_t loading;
    uint8_t url_focused;
    uint8_t pending_navigate;
    int link_line[BROWSER_MAX_LINES];
    char link_url[BROWSER_MAX_LINES][BROWSER_URL_LEN];
    int link_count;
    // --- JavaScript execution state ---
    char js_scripts[BROWSER_JS_CAP];   // all inline scripts, try/catch wrapped
    int  js_scripts_len;
    int  js_count;
    uint32_t js_pid;
    uint32_t js_wait;
    uint8_t js_running;
} browser_state_t;

static window_t* browser_window = NULL;

static void browser_save_page_impl(browser_state_t* st);
static void browser_js_consume(browser_state_t* st);
static void browser_js_run(browser_state_t* st);

// Append one inline <script> body to the collection. Each script is wrapped
// in try/catch so a failure in one doesn't kill the rest.
static void browser_js_collect(browser_state_t* st, const uint8_t* s, uint32_t n) {
    static const char pre[]  = "\ntry{";
    static const char post[] = "\n}catch(__e){print('ERR:'+__e);}\n";
    if (!st || !s || n == 0) return;
    uint32_t need = n + sizeof(pre) + sizeof(post);
    if (st->js_scripts_len + need >= BROWSER_JS_CAP) return;
    memcpy(st->js_scripts + st->js_scripts_len, pre, sizeof(pre) - 1);
    st->js_scripts_len += sizeof(pre) - 1;
    memcpy(st->js_scripts + st->js_scripts_len, s, n);
    st->js_scripts_len += n;
    memcpy(st->js_scripts + st->js_scripts_len, post, sizeof(post) - 1);
    st->js_scripts_len += sizeof(post) - 1;
    st->js_scripts[st->js_scripts_len] = '\0';
    st->js_count++;
}

static int browser_prepare_url(const char* input, char* output, int output_len) {
    if (!input || !output || output_len < 2 || input[0] == '\0') return 0;

    int has_scheme = util_strncmp(input, "http://", 7) == 0 ||
                     util_strncmp(input, "https://", 8) == 0;
    int pos = 0;
    if (!has_scheme) {
        const char* prefix = "http://";
        while (prefix[pos] && pos < output_len - 1) {
            output[pos] = prefix[pos];
            pos++;
        }
    }
    int i = 0;
    while (input[i] && pos < output_len - 1) {
        output[pos++] = input[i++];
    }
    output[pos] = '\0';
    return input[i] == '\0';
}

static void browser_set_status(browser_state_t* st, const char* msg) {
    if (!st || !msg) return;
    int i = 0;
    while (msg[i] && i < 63) {
        st->status[i] = msg[i];
        i++;
    }
    st->status[i] = '\0';
}

static void browser_clear_content(browser_state_t* st) {
    if (!st) return;
    st->line_count = 0;
    st->scroll_y = 0;
    st->link_count = 0;
    for (int i = 0; i < BROWSER_MAX_LINES; i++) {
        st->lines[i][0] = '\0';
        st->line_color[i] = COLOR_BLACK;
        st->link_line[i] = -1;
        st->link_url[i][0] = '\0';
    }
}

static void browser_add_line(browser_state_t* st, const char* text, uint32_t color) {
    if (!st || !text || st->line_count >= BROWSER_MAX_LINES) return;
    int i = 0;
    while (text[i] && i < BROWSER_LINE_LEN - 1) {
        st->lines[st->line_count][i] = text[i];
        i++;
    }
    st->lines[st->line_count][i] = '\0';
    st->line_color[st->line_count] = color;
    st->line_count++;
}

// ---- HTML renderer ----
// Flow layout: characters accumulate into a word buffer; whole words wrap
// into lines. Block-level tags break the line, inline tags don't.

#define HTML_HEAD_COLOR  COLOR_DARK_BLUE
#define HTML_RULE_COLOR  COLOR_DARK_GRAY

typedef struct {
    browser_state_t* st;
    char     line[BROWSER_LINE_LEN];   // output line under construction
    int      line_len;
    char     word[BROWSER_LINE_LEN];   // current word under construction
    int      word_len;
    uint32_t cur_color;
    int      cur_link;                 // index into link_url, -1 = none
    int      in_title;
    char     title[64];
    int      title_len;
} html_ctx;

static void html_emit_line(html_ctx* cx) {
    cx->line[cx->line_len] = 0;
    browser_add_line(cx->st, cx->line, cx->cur_color);
    if (cx->cur_link >= 0 && cx->st->line_count > 0)
        cx->st->link_line[cx->st->line_count - 1] = cx->cur_link;
    cx->line_len = 0;
}

static void html_flush_word(html_ctx* cx) {
    if (!cx->word_len) return;
    // Wrap if word + space separator doesn't fit on the current line.
    if (cx->line_len && cx->line_len + cx->word_len + 1 > BROWSER_LINE_LEN - 1)
        html_emit_line(cx);
    if (cx->line_len && cx->line_len < BROWSER_LINE_LEN - 1)
        cx->line[cx->line_len++] = ' ';
    // Words longer than the line split mid-word.
    for (int i = 0; i < cx->word_len; i++) {
        if (cx->line_len >= BROWSER_LINE_LEN - 1) html_emit_line(cx);
        cx->line[cx->line_len++] = cx->word[i];
    }
    cx->word_len = 0;
}

// End the current line (like <br>): emits only if there's content.
static void html_newline(html_ctx* cx) {
    html_flush_word(cx);
    if (cx->line_len) html_emit_line(cx);
}

// Blank line before/after a block — deduplicated.
static void html_blank(html_ctx* cx) {
    html_newline(cx);
    int n = cx->st->line_count;
    if (n == 0 || cx->st->lines[n - 1][0] != 0)
        browser_add_line(cx->st, "", cx->cur_color);
}

static void html_text_char(html_ctx* cx, char c) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
        html_flush_word(cx);
        return;
    }
    if (cx->in_title) {
        if (cx->title_len < (int)sizeof(cx->title) - 1)
            cx->title[cx->title_len++] = c;
        return;
    }
    if (cx->word_len < BROWSER_LINE_LEN - 1)
        cx->word[cx->word_len++] = c;
}

// Entity decode: s points just past '&'. Returns chars consumed (0 = not an entity).
static int html_entity(const uint8_t* s, uint32_t rem, char* out) {
    if (rem >= 4 && !util_strncmp((const char*)s, "amp;", 4))  { *out = '&';  return 4; }
    if (rem >= 3 && !util_strncmp((const char*)s, "lt;", 3))   { *out = '<';  return 3; }
    if (rem >= 3 && !util_strncmp((const char*)s, "gt;", 3))   { *out = '>';  return 3; }
    if (rem >= 5 && !util_strncmp((const char*)s, "quot;", 5)) { *out = '"';  return 5; }
    if (rem >= 5 && !util_strncmp((const char*)s, "apos;", 5)) { *out = '\''; return 5; }
    if (rem >= 5 && !util_strncmp((const char*)s, "nbsp;", 5)) { *out = ' ';  return 5; }
    if (rem >= 2 && s[0] == '#') {
        uint32_t i = 1, v = 0;
        while (i < rem && i < 8 && s[i] >= '0' && s[i] <= '9')
            v = v * 10 + (s[i++] - '0');
        if (i < rem && s[i] == ';' && i > 1) {
            *out = (v >= 32 && v <= 126) ? (char)v : ' ';
            return (int)i + 1;
        }
    }
    return 0;
}

// Extract tag name (lowercased, without '/'), and an attribute value.
static void html_tag_name(const char* tag, int tlen, char* name, int nmax) {
    int i = 0, n = 0;
    while (i < tlen && (tag[i] == ' ' || tag[i] == '/' || tag[i] == '!')) i++;
    while (i < tlen && n < nmax - 1 &&
           tag[i] != ' ' && tag[i] != '\t' && tag[i] != '/' && tag[i] != '>') {
        char c = tag[i++];
        name[n++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
    }
    name[n] = 0;
}

// Find attr="value" (or attr='v' / attr=v) inside a tag body. Returns length or 0.
static int html_tag_attr(const char* tag, int tlen, const char* attr,
                         char* out, int outmax) {
    int alen = 0;
    while (attr[alen]) alen++;
    for (int i = 0; i + alen < tlen; i++) {
        int j = 0;
        while (j < alen && tag[i + j] == attr[j]) j++;
        if (j != alen) continue;
        int k = i + alen;
        while (k < tlen && tag[k] == ' ') k++;
        if (k >= tlen || tag[k] != '=') continue;
        k++;
        while (k < tlen && tag[k] == ' ') k++;
        if (k >= tlen) return 0;
        char q = (tag[k] == '"' || tag[k] == '\'') ? tag[k] : ' ';
        if (q != ' ') k++;
        int n = 0;
        while (k < tlen && tag[k] != q && tag[k] != '>' && n < outmax - 1)
            out[n++] = tag[k++];
        out[n] = 0;
        return n;
    }
    return 0;
}

// Resolve href against the current page URL. Returns 1 if navigable.
static int browser_resolve_url(browser_state_t* st, const char* href,
                               char* out, int outlen) {
    if (!href || !*href || outlen < 8) return 0;
    if (href[0] == '#') return 0;
    if (!util_strncmp(href, "javascript:", 11) ||
        !util_strncmp(href, "mailto:", 7) ||
        !util_strncmp(href, "data:", 5)) return 0;

    if (!util_strncmp(href, "http://", 7) || !util_strncmp(href, "https://", 8)) {
        util_strlcpy(out, href, outlen);
        return 1;
    }

    const char* base = st->url;
    const char* auth_end = 0;   // end of scheme://authority
    const char* p = base;
    while (*p) {
        if (p[0] == ':' && p[1] == '/' && p[2] == '/') {
            const char* q = p + 3;
            while (*q && *q != '/' && *q != '?' && *q != '#') q++;
            auth_end = q;
            break;
        }
        p++;
    }
    if (!auth_end) return 0;

    if (href[0] == '/' && href[1] != '/') {
        // absolute path: scheme://authority + href
        int bl = (int)(auth_end - base);
        if (bl + (int)util_strlen(href) >= outlen) return 0;
        memcpy(out, base, bl);
        util_strlcpy(out + bl, href, outlen - bl);
        return 1;
    }

    // relative (or //host/path — treat leading // as absolute too)
    const char* s = href;
    if (s[0] == '/' && s[1] == '/') s += 2;

    // base directory = base up to last '/' after the authority
    const char* last_slash = auth_end;
    for (const char* q = auth_end; *q && *q != '?' && *q != '#'; q++)
        if (*q == '/') last_slash = q;
    int bl = (int)(last_slash - base) + 1;
    if (bl + (int)util_strlen(s) >= outlen) return 0;
    memcpy(out, base, bl);
    util_strlcpy(out + bl, s, outlen - bl);
    return 1;
}

static void browser_parse_html(browser_state_t* st, const uint8_t* data, uint32_t len) {
    if (!st || !data || len == 0) return;
    browser_clear_content(st);

    html_ctx cx;
    util_memset(&cx, 0, sizeof(cx));
    cx.st = st;
    cx.cur_color = COLOR_BLACK;
    cx.cur_link = -1;
    cx.title[0] = 0;

    for (uint32_t i = 0; i < len && st->line_count < BROWSER_MAX_LINES; i++) {
        char c = (char)data[i];

        if (c == '<') {
            // Comment / doctype / processing instruction — skip to '>'.
            if (i + 1 < len && (data[i + 1] == '!' || data[i + 1] == '?')) {
                int dashes = (i + 3 < len && data[i + 1] == '!' &&
                              data[i + 2] == '-' && data[i + 3] == '-');
                i++;
                while (i < len) {
                    if (dashes && i + 2 < len && data[i] == '-' &&
                        data[i + 1] == '-' && data[i + 2] == '>') { i += 2; break; }
                    if (!dashes && data[i] == '>') break;
                    i++;
                }
                continue;
            }
            // Scan the tag body (bounded).
            uint32_t tstart = i + 1;
            uint32_t tend = tstart;
            while (tend < len && data[tend] != '>' && tend - tstart < 512) tend++;
            if (tend >= len) break;
            char tag[512];
            int tlen = (int)(tend - tstart);
            if (tlen > 511) tlen = 511;
            memcpy(tag, data + tstart, tlen);
            tag[tlen] = 0;
            i = tend;

            int is_close = (tag[0] == '/');
            char name[16];
            html_tag_name(tag, tlen, name, sizeof(name));

            if (!is_close && !util_strncmp(name, "script", 6)) {
                // Inline <script>: collect the body for the post-load JS pass.
                // src= scripts are skipped — there's no subresource fetch yet.
                char src_attr[BROWSER_URL_LEN];
                int has_src = html_tag_attr(tag, tlen, "src",
                                            src_attr, sizeof(src_attr));
                uint32_t body = tend + 1, j = body;
                for (; j + 7 < len; j++) {
                    if (data[j] == '<' && data[j + 1] == '/' &&
                        (data[j + 2] | 32) == 's' && (data[j + 3] | 32) == 'c' &&
                        (data[j + 4] | 32) == 'r' && (data[j + 5] | 32) == 'i' &&
                        (data[j + 6] | 32) == 'p' && (data[j + 7] | 32) == 't')
                        break;
                }
                if (!has_src) browser_js_collect(st, data + body, j - body);
                while (j < len && data[j] != '>') j++;
                i = j;
                continue;
            }
            if (!util_strncmp(name, "script", 6) || !util_strncmp(name, "style", 5) ||
                !util_strncmp(name, "noscript", 8) || !util_strncmp(name, "iframe", 6) ||
                !util_strncmp(name, "svg", 3) || !util_strncmp(name, "template", 8)) {
                if (!is_close) {
                    // Skip until matching close tag.
                    char closer[24];
                    closer[0] = 0;
                    util_strlcpy(closer, "</", sizeof(closer));
                    util_strlcat(closer, name, sizeof(closer));
                    int cl = util_strlen(closer);
                    for (; i + (uint32_t)cl < len; i++) {
                        if ((data[i] | 32) == '<' ) {
                            int ok = 1;
                            for (int j = 1; j < cl; j++) {
                                char a = (char)data[i + j];
                                if (a >= 'A' && a <= 'Z') a += 32;
                                if (a != closer[j]) { ok = 0; break; }
                            }
                            if (ok) {
                                while (i < len && data[i] != '>') i++;
                                break;
                            }
                        }
                    }
                }
                continue;
            }

            if (is_close) {
                if (!util_strncmp(name, "a", 1)) {
                    html_flush_word(&cx);
                    cx.cur_link = -1;
                    cx.cur_color = COLOR_BLACK;
                } else if (!util_strncmp(name, "title", 5)) {
                    cx.in_title = 0;
                } else if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
                    cx.cur_color = COLOR_BLACK;
                    html_blank(&cx);
                } else if (!util_strncmp(name, "p", 1) || !util_strncmp(name, "div", 3) ||
                           !util_strncmp(name, "ul", 2) || !util_strncmp(name, "ol", 2) ||
                           !util_strncmp(name, "table", 5) || !util_strncmp(name, "tr", 2) ||
                           !util_strncmp(name, "body", 4) || !util_strncmp(name, "html", 4)) {
                    html_newline(&cx);
                }
                continue;
            }

            // ---- open tags ----
            if (!util_strncmp(name, "a", 1)) {
                char href[BROWSER_URL_LEN];
                html_flush_word(&cx);
                if (html_tag_attr(tag, tlen, "href", href, sizeof(href)) &&
                    st->link_count < BROWSER_MAX_LINES) {
                    if (browser_resolve_url(st, href,
                                            st->link_url[st->link_count],
                                            BROWSER_URL_LEN)) {
                        cx.cur_link = st->link_count++;
                        cx.cur_color = COLOR_BLUE;
                    }
                }
                continue;
            }
            if (!util_strncmp(name, "title", 5)) {
                cx.in_title = 1;
                cx.title_len = 0;
                continue;
            }
            if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
                html_blank(&cx);
                cx.cur_color = HTML_HEAD_COLOR;
                continue;
            }
            if (!util_strncmp(name, "br", 2)) {
                html_newline(&cx);
                continue;
            }
            if (!util_strncmp(name, "hr", 2)) {
                html_newline(&cx);
                browser_add_line(st, "-------------------------------", HTML_RULE_COLOR);
                continue;
            }
            if (!util_strncmp(name, "p", 1) || !util_strncmp(name, "div", 3) ||
                !util_strncmp(name, "table", 5) || !util_strncmp(name, "tr", 2) ||
                !util_strncmp(name, "section", 7) || !util_strncmp(name, "article", 7) ||
                !util_strncmp(name, "header", 6) || !util_strncmp(name, "footer", 6) ||
                !util_strncmp(name, "nav", 3) || !util_strncmp(name, "form", 4) ||
                !util_strncmp(name, "center", 6) || !util_strncmp(name, "blockquote", 10)) {
                html_newline(&cx);
                if (name[0] == 'p') html_blank(&cx);
                continue;
            }
            if (!util_strncmp(name, "ul", 2) || !util_strncmp(name, "ol", 2)) {
                html_newline(&cx);
                continue;
            }
            if (!util_strncmp(name, "li", 2)) {
                html_newline(&cx);
                // Bullet marker as its own word.
                char b[2] = { '*', 0 };
                cx.word[0] = '*'; cx.word_len = 1;
                html_flush_word(&cx);
                (void)b;
                continue;
            }
            if (!util_strncmp(name, "img", 3)) {
                char alt[64];
                html_flush_word(&cx);
                if (html_tag_attr(tag, tlen, "alt", alt, sizeof(alt)) && alt[0]) {
                    char m[68];
                    util_strlcpy(m, "[img: ", sizeof(m));
                    util_strlcat(m, alt, sizeof(m));
                    util_strlcat(m, "]", sizeof(m));
                    for (char* q = m; *q; q++) html_text_char(&cx, *q);
                    html_flush_word(&cx);
                }
                continue;
            }
            if (!util_strncmp(name, "td", 2) || !util_strncmp(name, "th", 2)) {
                html_flush_word(&cx);   // cell separator = space
                continue;
            }
            // Unknown inline tag — ignored, content flows through.
            continue;
        }

        if (c == '&') {
            char ec = 0;
            int consumed = html_entity(data + i + 1, len - i - 1, &ec);
            if (consumed) {
                i += (uint32_t)consumed;
                html_text_char(&cx, ec);
                continue;
            }
            html_text_char(&cx, c);
            continue;
        }

        html_text_char(&cx, c);
    }

    html_flush_word(&cx);
    if (cx.line_len) html_emit_line(&cx);

    if (cx.title[0]) {
        cx.title[cx.title_len] = 0;
        char status[64];
        util_strlcpy(status, cx.title, sizeof(status));
        browser_set_status(st, status);
    }
    if (st->line_count == 0) {
        browser_add_line(st, "(empty page)", COLOR_GRAY);
    }
}

static void browser_http_done(const uint8_t* data, uint32_t length, uint32_t status_code, void* user_data) {
    browser_state_t* st = (browser_state_t*)user_data;
    if (!st) return;
    st->loading = 0;
    if (!data || length == 0 || status_code == 0) {
        browser_set_status(st, "Load failed");
        const char* err = http_get_status_message();
        if (err && err[0]) {
            browser_add_line(st, err, COLOR_RED);
        } else {
            browser_add_line(st, "Could not load page.", COLOR_RED);
        }
    } else {
        char code[16];
        util_itoa((int)status_code, code, 16);
        browser_set_status(st, "Done");
        browser_parse_html(st, data, length);
        if (st->js_count > 0) browser_js_run(st);
    }
    if (browser_window) {
        browser_window->dirty = 1;
        extern volatile uint8_t gui_redraw_requested;
        gui_redraw_requested = 1;
    }
}

static void browser_push_history(browser_state_t* st) {
    if (!st || st->url[0] == '\0') return;
    if (st->history_count < BROWSER_HISTORY) {
        util_strcpy(st->back_history[st->history_count], st->url);
        st->history_count++;
    }
}

static void browser_navigate(browser_state_t* st, const char* url) {
    if (!st || !url) return;
    st->js_scripts_len = 0;
    st->js_count = 0;
    if (st->js_running) {
        process_terminate(st->js_pid);
        st->js_running = 0;
    }
    char prepared_url[BROWSER_URL_LEN];
    if (!browser_prepare_url(url, prepared_url, BROWSER_URL_LEN)) {
        browser_set_status(st, "URL too long");
        return;
    }
    if (!network_is_ready()) {
        browser_set_status(st, "Network offline");
        browser_clear_content(st);
        browser_add_line(st, "Network is not available.", COLOR_RED);
        browser_add_line(st, "Check that the RTL8139 NIC initialized.", COLOR_DARK_GRAY);
        if (browser_window) {
            browser_window->dirty = 1;
            extern volatile uint8_t gui_redraw_requested;
            gui_redraw_requested = 1;
        }
        return;
    }
    browser_push_history(st);
    util_strcpy(st->url, prepared_url);
    util_strcpy(st->url_input, prepared_url);
    st->url_input_len = 0;
    while (url[st->url_input_len]) st->url_input_len++;
    st->loading = 1;
    browser_clear_content(st);
    browser_set_status(st, "Loading...");
    if (http_fetch(prepared_url, browser_http_done, st) != 0) {
        st->loading = 0;
        browser_set_status(st, "Busy");
        browser_add_line(st, "Another page is still loading.", COLOR_RED);
        if (browser_window) {
            browser_window->dirty = 1;
            extern volatile uint8_t gui_redraw_requested;
            gui_redraw_requested = 1;
        }
    }
}

void browser_draw(window_t* win) {
    browser_state_t* st = (browser_state_t*)win->data;
    if (!st) return;

    win_fill_rect(win, 0, 0, win->allocated_width, win->allocated_height, COLOR_WHITE);

    win_fill_rect(win, 8, 8, win->allocated_width - 16, 28, 0xEEEEEE);
    win_draw_rect(win, 8, 8, win->allocated_width - 16, 28, COLOR_BLACK);
    win_draw_string(win, 14, 16, st->url_input, COLOR_BLACK);

    win_fill_rect(win, 8, 42, 50, 24, 0xCCCCCC);
    win_draw_rect(win, 8, 42, 50, 24, COLOR_BLACK);
    win_draw_string(win, 16, 50, "Back", COLOR_BLACK);

    win_fill_rect(win, 64, 42, 60, 24, 0xCCCCCC);
    win_draw_rect(win, 64, 42, 60, 24, COLOR_BLACK);
    win_draw_string(win, 70, 50, "Refresh", COLOR_BLACK);

    win_fill_rect(win, 130, 42, 60, 24, 0xCCCCCC);
    win_draw_rect(win, 130, 42, 60, 24, COLOR_BLACK);
    win_draw_string(win, 136, 50, "Save", COLOR_BLACK);

    win_draw_string(win, 200, 50, st->status, COLOR_DARK_GRAY);

    uint32_t content_y = 76;
    uint32_t line_h = 14;
    int visible = (int)((win->allocated_height - content_y - 8) / line_h);
    if (st->line_count == 0) {
        const char* hint = st->loading ? "Loading page..." : "No content yet.";
        win_draw_string(win, 12, content_y, hint, COLOR_DARK_GRAY);
    }
    for (int i = 0; i < visible; i++) {
        int idx = i + st->scroll_y;
        if (idx >= st->line_count) break;
        uint32_t color = (st->link_line[idx] >= 0) ? COLOR_BLUE : st->line_color[idx];
        win_draw_string(win, 12, content_y + (uint32_t)(i * line_h), st->lines[idx], color);
    }
}

int browser_handle_click(window_t* win, uint32_t rel_x, uint32_t rel_y) {
    browser_state_t* st = (browser_state_t*)win->data;
    if (!st) return 0;

    if (rel_y >= 8 && rel_y < 36 && rel_x >= 8 && rel_x < win->allocated_width - 8) {
        st->url_focused = 1;
        return 1;
    }

    if (rel_y >= 42 && rel_y < 66) {
        if (rel_x >= 8 && rel_x < 58) {
            if (st->history_count > 0) {
                st->history_count--;
                browser_navigate(st, st->back_history[st->history_count]);
            }
            return 1;
        }
        if (rel_x >= 64 && rel_x < 124) {
            browser_navigate(st, st->url);
            return 1;
        }
        if (rel_x >= 130 && rel_x < 190) {
            browser_save_page_impl(st);
            return 1;
        }
    }

    uint32_t content_y = 76;
    if (rel_y >= content_y) {
        int line = (int)((rel_y - content_y) / 14) + st->scroll_y;
        if (line >= 0 && line < st->line_count && st->link_line[line] >= 0) {
            browser_navigate(st, st->link_url[line]);
            return 1;
        }
    }
    st->url_focused = 0;
    return 0;
}

int browser_handle_key(window_t* win, uint8_t scancode, char ascii) {
    browser_state_t* st = (browser_state_t*)win->data;
    if (!st) return 0;

    if (scancode == 0x48) {
        if (st->scroll_y > 0) st->scroll_y--;
        win->dirty = 1;
        return 1;
    }
    if (scancode == 0x50) {
        if (st->scroll_y < st->line_count - 1) st->scroll_y++;
        win->dirty = 1;
        return 1;
    }

    if (!st->url_focused) return 0;

    if (scancode == 0x1C) {
        st->url_input[st->url_input_len] = '\0';
        browser_navigate(st, st->url_input);
        st->url_focused = 0;
        return 1;
    }
    if (scancode == 0x0E && st->url_input_len > 0) {
        st->url_input_len--;
        st->url_input[st->url_input_len] = '\0';
        win->dirty = 1;
        return 1;
    }
    if (ascii >= 32 && ascii <= 126 && st->url_input_len < BROWSER_URL_LEN - 1) {
        st->url_input[st->url_input_len++] = ascii;
        st->url_input[st->url_input_len] = '\0';
        win->dirty = 1;
        return 1;
    }
    return 0;
}

void browser_tick(void) {
    if (!browser_window || !browser_window->data) return;
    browser_state_t* st = (browser_state_t*)browser_window->data;

    // Poll the spawned QJS process; on exit (or timeout) collect its output.
    if (st->js_running) {
        st->js_wait++;
        process_t* jp = process_find_by_pid(st->js_pid);
        int finished = (!jp || jp->state == PROCESS_STATE_TERMINATED);
        if (!finished && st->js_wait > BROWSER_JS_TIMEOUT) {
            process_terminate(st->js_pid);
            finished = 1;
            browser_add_line(st, "JS: script killed (timeout)", COLOR_RED);
        }
        if (finished) {
            st->js_running = 0;
            browser_js_consume(st);
        }
    }

    if (st->pending_navigate) {
        st->pending_navigate = 0;
        if (network_is_ready()) {
            browser_navigate(st, st->url_input);
        } else {
            browser_add_line(st, "Network offline - cannot load pages.", COLOR_RED);
            browser_set_status(st, "Network offline");
            browser_window->dirty = 1;
            extern volatile uint8_t gui_redraw_requested;
            gui_redraw_requested = 1;
        }
        return;
    }

    if (st->loading) {
        const char* hs = http_get_status_message();
        if (hs && hs[0]) browser_set_status(st, hs);

        http_state_t state = http_get_state();
        if (state == HTTP_ERROR || state == HTTP_DONE) {
            st->loading = 0;
            browser_window->dirty = 1;
            extern volatile uint8_t gui_redraw_requested;
            gui_redraw_requested = 1;
        }
    }
}

void browser_input_char(window_t* win, char c) {
    browser_state_t* st = (browser_state_t*)win->data;
    if (!st) return;
    if (!st->url_focused) {
        if (c == '\n' || c == '\r') {
            st->url_focused = 1;
            win->dirty = 1;
        }
        return;
    }
    if (c == '\n' || c == '\r') {
        st->url_input[st->url_input_len] = '\0';
        browser_navigate(st, st->url_input);
        st->url_focused = 0;
        return;
    }
    if (c == '\b' || c == 127) {
        if (st->url_input_len > 0) {
            st->url_input_len--;
            st->url_input[st->url_input_len] = '\0';
            win->dirty = 1;
        }
        return;
    }
    if (c >= 32 && c <= 126 && st->url_input_len < BROWSER_URL_LEN - 1) {
        st->url_input[st->url_input_len++] = c;
        st->url_input[st->url_input_len] = '\0';
        win->dirty = 1;
    }
}

void browser_save_page(void* st_ptr) {
    browser_save_page_impl((browser_state_t*)st_ptr);
}

// ---- JavaScript via QJS.ELF ----

// Sanitize a URL/title for embedding inside a JS double-quoted string.
static void browser_js_escape(char* dst, const char* src, int max) {
    int n = 0;
    for (int i = 0; src[i] && n < max - 1; i++) {
        char c = src[i];
        if (c == '"' || c == '\\' || c == '\n' || c == '\r') c = ' ';
        dst[n++] = c;
    }
    dst[n] = '\0';
}

static uint32_t browser_js_file_append(fs_node_t* f, const char* s, uint32_t pos) {
    if (!f || !f->data) return pos;
    for (int i = 0; s[i] && pos < f->allocated_size - 1; i++)
        f->data[pos++] = (uint8_t)s[i];
    return pos;
}

void browser_js_run(browser_state_t* st) {
    fs_node_t* root = fs_get_root();
    if (!root) return;
    fs_node_t* tmp = fs_find_child(root, "APPDATA");
    if (!tmp) tmp = fs_create_dir(root, "APPDATA");
    fs_node_t* apps = fs_find_child(root, "APPS");
    fs_node_t* qjs = apps ? fs_find_child(apps, "QJS.ELF") : 0;
    if (!tmp || !qjs) {
        browser_set_status(st, "JS unavailable");
        return;
    }

    fs_node_t* jsf = fs_find_child(tmp, "BROWSER.JS");
    if (!jsf) jsf = fs_create_file(tmp, "BROWSER.JS", BROWSER_JS_FILE_CAP);
    fs_node_t* outf = fs_find_child(tmp, "BROWSER.OUT");
    if (!outf) outf = fs_create_file(tmp, "BROWSER.OUT", BROWSER_OUT_CAP);
    if (!jsf || !jsf->data || !outf) {
        browser_set_status(st, "JS file error");
        return;
    }

    // Prelude: tiny document/window shim. Output protocol = tagged lines.
    char esc_url[BROWSER_URL_LEN];
    browser_js_escape(esc_url, st->url, sizeof(esc_url));
    const char* p1 =
        "var __dw=\"\";\n"
        "var document={title:\"";
    const char* p2 = "\",write:function(s){__dw+=s;var i;"
        "while((i=__dw.indexOf(\"\\n\"))>=0){print(\"DW:\"+__dw.substring(0,i));"
        "__dw=__dw.substring(i+1);}},"
        "writeln:function(s){document.write(s+\"\\n\");},"
        "getElementById:function(id){var e=__els[id];"
        "if(!e)e=__els[id]={id:id,innerHTML:\"\",textContent:\"\",style:{},"
        "setAttribute:function(k,v){},appendChild:function(){}};return e;},"
        "createElement:function(t){return {tagName:t,innerHTML:\"\",style:{}};},"
        "querySelector:function(){return null;},body:{innerHTML:\"\"}};\n"
        "var __els={};\n"
        "var window={location:{href:\"";
    const char* p3 = "\",assign:function(u){print(\"NAV:\"+u);}},"
        "alert:function(s){print(\"ALERT:\"+s);}};\n"
        "function alert(s){print(\"ALERT:\"+s);}\n"
        "function setTimeout(f,t){}\nfunction setInterval(f,t){}\n";
    const char* tail =
        "\nif(document.body.innerHTML)print(\"DW:\"+document.body.innerHTML);"
        "\nfor(var k in __els){var e=__els[k];"
        "var t=e.innerHTML||e.textContent;if(t)print(\"DW:[\"+k+\"] \"+t);}"
        "\nif(__dw.length)print(\"DW:\"+__dw);\n";

    uint32_t pos = 0;
    pos = browser_js_file_append(jsf, p1, pos);
    pos = browser_js_file_append(jsf, "PAGE", pos);   // title kept simple
    pos = browser_js_file_append(jsf, p2, pos);
    pos = browser_js_file_append(jsf, esc_url, pos);
    pos = browser_js_file_append(jsf, p3, pos);
    for (int i = 0; i < st->js_scripts_len &&
         pos < jsf->allocated_size - 64; i++)
        jsf->data[pos++] = (uint8_t)st->js_scripts[i];
    pos = browser_js_file_append(jsf, tail, pos);
    jsf->size = pos;
    jsf->dirty = 1;
    outf->size = 0;   // truncate any previous run's output
    outf->dirty = 1;
    fs_sync();

    int pid = gemini_exe_load_args(qjs,
        "-o /APPDATA/BROWSER.OUT /APPDATA/BROWSER.JS");
    if (pid <= 0) {
        browser_set_status(st, "JS run failed");
        browser_add_line(st, "Could not start QJS.ELF", COLOR_RED);
        return;
    }
    st->js_pid = (uint32_t)pid;
    st->js_wait = 0;
    st->js_running = 1;
    browser_set_status(st, "Running script...");
    browser_add_line(st, "--- JS output ---", COLOR_GRAY);
}

// Read /APPDATA/BROWSER.OUT and inject tagged lines under the rendered page.
static void browser_js_consume(browser_state_t* st) {
    fs_node_t* root = fs_get_root();
    fs_node_t* tmp = root ? fs_find_child(root, "APPDATA") : 0;
    fs_node_t* outf = tmp ? fs_find_child(tmp, "BROWSER.OUT") : 0;
    char nav_url[BROWSER_URL_LEN];
    nav_url[0] = '\0';

    if (outf && outf->data) {
        uint32_t i = 0;
        while (i < outf->size && st->line_count < BROWSER_MAX_LINES) {
            char line[BROWSER_LINE_LEN];
            int L = 0;
            while (i < outf->size && outf->data[i] != '\n' &&
                   L < BROWSER_LINE_LEN - 2)
                line[L++] = (char)outf->data[i++];
            while (i < outf->size && outf->data[i] != '\n') i++;
            if (i < outf->size) i++;
            while (L > 0 && (line[L - 1] == '\r' || line[L - 1] == ' ')) L--;
            line[L] = '\0';
            if (L == 0) continue;

            if (!util_strncmp(line, "DW:", 3)) {
                browser_add_line(st, line + 3, COLOR_BLACK);
            } else if (!util_strncmp(line, "ERR:", 4)) {
                browser_add_line(st, line, COLOR_RED);
            } else if (!util_strncmp(line, "NAV:", 4)) {
                util_strlcpy(nav_url, line + 4, sizeof(nav_url));
            } else if (!util_strncmp(line, "ALERT:", 6)) {
                browser_set_status(st, line + 6);
            } else {
                browser_add_line(st, line, COLOR_DARK_GRAY);
            }
        }
    }

    if (nav_url[0]) {
        browser_navigate(st, nav_url);
        return;
    }
    browser_set_status(st, "Done");
    if (browser_window) {
        browser_window->dirty = 1;
        extern volatile uint8_t gui_redraw_requested;
        gui_redraw_requested = 1;
    }
}

static void browser_save_page_impl(browser_state_t* st) {
    if (!st) return;
    fs_node_t* root = fs_get_root();
    if (!root) return;
    fs_node_t* downloads = fs_find_child(root, "DOWNLOADS");
    if (!downloads) {
        downloads = fs_create_dir(root, "DOWNLOADS");
    }
    if (!downloads) return;

    const char* fname = "PAGE.HTML";
    fs_node_t* file = fs_find_child(downloads, fname);
    if (!file) {
        file = fs_create_file(downloads, fname, HTTP_MAX_BODY);
    }
    if (!file || !file->data) return;

  {
    http_state_t hs = http_get_state();
    if (hs == HTTP_DONE) {
        /* body stored in http client - rebuild text */
        uint32_t pos = 0;
        for (int i = 0; i < st->line_count && pos < file->allocated_size - 2; i++) {
            for (int j = 0; st->lines[i][j] && pos < file->allocated_size - 2; j++) {
                file->data[pos++] = (uint8_t)st->lines[i][j];
            }
            file->data[pos++] = '\n';
        }
        file->size = pos;
        file->dirty = 1;
        fs_sync();
        browser_set_status(st, "Saved to DOWNLOADS");
    }
  }
}

void launch_browser(void) {
    for (int i = 0; i < window_count; i++) {
        if (windows[i]->type == WINDOW_TYPE_BROWSER && windows[i]->visible) {
            bring_to_front(windows[i]);
            return;
        }
    }

    window_t* win = create_window(80, 60, 640, 480, "Gemini Browser");
    if (!win) return;
    win->type = WINDOW_TYPE_BROWSER;

    browser_state_t* st = (browser_state_t*)gui_alloc_window_data(win, sizeof(browser_state_t));
    if (!st) return;
    util_memset(st, 0, sizeof(browser_state_t));
    util_strcpy(st->url_input, "http://neverssl.com");
    st->url_input_len = 0;
    while (st->url_input[st->url_input_len]) st->url_input_len++;
    util_strcpy(st->url, st->url_input);
    browser_set_status(st, "Ready");
    win->data = st;
    browser_window = win;
    win->dirty = 1;

    if (network_is_ready()) {
        st->pending_navigate = 1;
    } else {
        browser_add_line(st, "Network offline - cannot load pages.", COLOR_RED);
        browser_set_status(st, "Network offline");
    }
}

void browser_on_destroy(window_t* win) {
    if (browser_window == win) {
        browser_state_t* st = (browser_state_t*)win->data;
        if (st && st->js_running) process_terminate(st->js_pid);
        browser_window = NULL;
    }
}

// ---- headless JS pipeline self-test ----
// Feeds a tiny HTML page through the real parser (script collection), runs
// the collected script through QJS.ELF like a page load would, then dumps the
// resulting line buffer to serial. Lets the boot autotest verify the whole
// JS path (parse -> file -> spawn -> consume) without GUI automation.

static browser_state_t* js_selftest_st = 0;
static uint8_t js_selftest_state = 0;   // 0 idle, 1 waiting on QJS, 2 done

void browser_js_selftest_begin(void) {
    if (js_selftest_st) return;
    extern void* pmm_alloc_pages(uint32_t);
    uint32_t pages = (sizeof(browser_state_t) + PAGE_SIZE - 1) / PAGE_SIZE;
    js_selftest_st = (browser_state_t*)pmm_alloc_pages(pages);
    if (!js_selftest_st) { js_selftest_state = 2; return; }
    util_memset(js_selftest_st, 0, sizeof(browser_state_t));
    util_strcpy(js_selftest_st->url, "http://selftest/");

    static const char html[] =
        "<html><body><h1>T</h1>"
        "<script>document.write('dw-sum='+(6*7)+'\\n');"
        "console.log('console line');alert('alert-ok');</script>"
        "<script>document.write('script2-ran\\n');bogus();</script>"
        "</body></html>";
    browser_parse_html(js_selftest_st, (const uint8_t*)html, sizeof(html) - 1);
    serial_write_string("JSSELFTEST: scripts=");
    serial_write_hex((uint32_t)js_selftest_st->js_count);
    serial_write_string("\r\n");
    if (js_selftest_st->js_count > 0) {
        browser_js_run(js_selftest_st);
        js_selftest_state = 1;
    } else {
        js_selftest_state = 2;
    }
}

void browser_js_selftest_tick(void) {
    if (js_selftest_state != 1 || !js_selftest_st) return;
    browser_state_t* st = js_selftest_st;
    st->js_wait++;
    process_t* p = process_find_by_pid(st->js_pid);
    int finished = (!p || p->state == PROCESS_STATE_TERMINATED);
    if (!finished && st->js_wait > BROWSER_JS_TIMEOUT * 4) {
        process_terminate(st->js_pid);
        finished = 1;
    }
    if (!finished) return;

    st->js_running = 0;
    browser_js_consume(st);
    js_selftest_state = 2;

    serial_write_string("JSSELFTEST-BEGIN\r\n");
    for (int i = 0; i < st->line_count; i++) {
        serial_write_string(st->lines[i]);
        serial_write_string("\r\n");
    }
    serial_write_string("JSSELFTEST: status='");
    serial_write_string(st->status);
    serial_write_string("'\r\nJSSELFTEST-END\r\n");
}
