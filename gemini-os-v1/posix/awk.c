// awk.c — mini-awk for Gemini OS built on libc regex.h.
//   awk 'PATTERN { ACTIONS }' [file ...]
// Supports:
//   * /regex/, bare expression, and empty patterns (match all)
//   * BEGIN / END blocks
//   * fields: $0 $1..$NF via NF; builtins NR
//   * actions: print [expr,...], var = expr, if (c) s [else s], next, exit
//   * exprs: + - * / %, parens, comparisons == != < <= > >=, ~ !~ regex match,
//            string concat by adjacency, "literals", numbers, vars
//   * -F<char> field separator (default: whitespace runs)
// Variables are global doubles-or-strings (awk semantics); strings use a
// rotating scratch pool — enough for line-at-a-time processing.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <regex.h>
#include <unistd.h>

#define MAXRULE  32
#define MAXVAR   64
#define MAXNODE  512
#define NBUF     8
#define BUFLEN   1024
#define MAXF     128

// ---------- value cells ----------
typedef struct {
    double num;
    char*  str;      // non-NULL -> string value (borrowed, copy on assign)
    int    is_str;
} val_t;

static val_t vars[MAXVAR];
static char  vnames[MAXVAR][32];
static int   nvars;

static int var_find(const char* n) {
    for (int i = 0; i < nvars; i++) if (!strcmp(vnames[i], n)) return i;
    if (nvars < MAXVAR) { strncpy(vnames[nvars], n, 31); vnames[nvars][31] = 0; return nvars++; }
    return -1;
}

// scratch string pool for eval results
static char sbufs[NBUF][BUFLEN];
static int  sbuf_i;
static char* sbuf(void) { sbuf_i = (sbuf_i + 1) % NBUF; return sbufs[sbuf_i]; }

// ---------- AST ----------
enum { N_NUM, N_STR, N_VAR, N_FIELD, N_BLTIN, N_ADD, N_SUB, N_MUL, N_DIV, N_MOD,
       N_NEG, N_CAT, N_EQ, N_NE, N_LT, N_LE, N_GT, N_GE, N_MATCH, N_NMATCH,
       N_AND, N_OR, N_NOT,
       S_SEQ, S_PRINT, S_ASSIGN, S_IF, S_NEXT, S_EXIT };

typedef struct node {
    int type;
    struct node* a; struct node* b; struct node* c;
    double num;
    char*  str;               // literal / var name / builtin name
    regex_t re;               // compiled when pattern/action uses /re/
    int    has_re;
} node_t;

static node_t nodes[MAXNODE];
static int    nnodes;
static node_t* mknode(int t, node_t* a, node_t* b) {
    if (nnodes >= MAXNODE) { fprintf(stderr, "awk: program too big\n"); exit(2); }
    node_t* n = &nodes[nnodes++];
    memset(n, 0, sizeof(*n));
    n->type = t; n->a = a; n->b = b;
    return n;
}

// ---------- current record ----------
static char*  fld[MAXF];
static int    nf;
static long   nr;
static char   fs_char = 0;        // 0 = whitespace split
static char*  cur_line;           // copy of the raw line ($0)
static char   linebuf[4096];
static int    flag_next, flag_exit;
static double exit_code;

// ---------- tokenizer over the program text ----------
static const char* pc;
static int    tt;                  // current token type
static int    prev_tt;             // last token — resolves '/' div-vs-regex
static char   ttext[256];          // token text (string/var/number/regex)
static double tnum;

enum { T_EOF, T_NUM, T_STR, T_NAME, T_DOLLAR, T_RE,
       T_LP, T_RP, T_LB, T_RB, T_SEMI, T_COMMA, T_QMARK, T_COLON,
       T_PLUS, T_MINUS, T_STAR, T_SLASH, T_PCT, T_ASSIGN,
       T_EQ, T_NE, T_LT, T_LE, T_GT, T_GE, T_MATCH, T_NMATCH, T_NOT,
       T_AND, T_OR };

static void next_impl(void);
static void next(void) { next_impl(); prev_tt = tt; }

static void next_impl(void) {
    while (*pc && isspace((unsigned char)*pc) && *pc != '\n') pc++;
    ttext[0] = 0;
    if (!*pc) { tt = T_EOF; return; }
    char c = *pc++;
    if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)*pc))) {
        char* e; tnum = strtod(pc - 1, &e); pc = e; tt = T_NUM; return;
    }
    if (isalpha((unsigned char)c) || c == '_') {
        int n = 0; ttext[n++] = c;
        while (*pc && (isalnum((unsigned char)*pc) || *pc == '_') && n < 250)
            ttext[n++] = *pc++;
        ttext[n] = 0;
        tt = T_NAME; return;
    }
    if (c == '"') {
        int n = 0;
        while (*pc && *pc != '"' && n < 250) {
            if (*pc == '\\' && pc[1]) { pc++; char e = *pc;
                ttext[n++] = e == 'n' ? '\n' : e == 't' ? '\t' : e; }
            else ttext[n++] = *pc;
            pc++;
        }
        if (*pc == '"') pc++;
        ttext[n] = 0; tt = T_STR; return;
    }
    if (c == '/' ) {
        // '/' after an operand is division; otherwise it's a regex literal.
        if (prev_tt == T_NUM || prev_tt == T_NAME || prev_tt == T_RP ||
            prev_tt == T_DOLLAR || prev_tt == T_STR) {
            tt = T_SLASH; return;
        }
        int n = 0;
        while (*pc && *pc != '/' && n < 250) {
            if (*pc == '\\' && pc[1]) { ttext[n++] = *pc++; }
            ttext[n++] = *pc++;
        }
        if (*pc == '/') pc++;
        ttext[n] = 0; tt = T_RE; return;
    }
    switch (c) {
        case '$': tt = T_DOLLAR; return;
        case '(': tt = T_LP; return;
        case ')': tt = T_RP; return;
        case '{': tt = T_LB; return;
        case '}': tt = T_RB; return;
        case ';': tt = T_SEMI; return;
        case '\n': tt = T_SEMI; return;      // newline ends a statement
        case ',': tt = T_COMMA; return;
        case '+': tt = T_PLUS; return;
        case '-': tt = T_MINUS; return;
        case '*': tt = T_STAR; return;
        case '%': tt = T_PCT; return;
        case '~': tt = T_MATCH; return;
        case '!':
            if (*pc == '~') { pc++; tt = T_NMATCH; return; }
            if (*pc == '=') { pc++; tt = T_NE; return; }
            tt = T_NOT; return;
        case '=':
            if (*pc == '=') { pc++; tt = T_EQ; return; }
            if (*pc == '~') { pc++; tt = T_MATCH; return; }
            tt = T_ASSIGN; return;
        case '<':
            if (*pc == '=') { pc++; tt = T_LE; return; }
            tt = T_LT; return;
        case '>':
            if (*pc == '=') { pc++; tt = T_GE; return; }
            tt = T_GT; return;
        case '&':
            if (*pc == '&') { pc++; tt = T_AND; return; }
            break;
        case '|':
            if (*pc == '|') { pc++; tt = T_OR; return; }
            break;
    }
    fprintf(stderr, "awk: bad char '%c'\n", c); exit(2);
}

// ---------- expression parser ----------
static node_t* parse_expr(void);

static node_t* parse_primary(void) {
    node_t* n;
    if (tt == T_NUM)  { n = mknode(N_NUM, 0, 0); n->num = tnum; next(); return n; }
    if (tt == T_STR)  { n = mknode(N_STR, 0, 0); n->str = strdup(ttext); next(); return n; }
    if (tt == T_NAME) {
        if (!strcmp(ttext, "NF")) { next(); n = mknode(N_BLTIN, 0, 0); n->str = "NF"; return n; }
        if (!strcmp(ttext, "NR")) { next(); n = mknode(N_BLTIN, 0, 0); n->str = "NR"; return n; }
        if (!strcmp(ttext, "FILENAME")) { next(); n = mknode(N_BLTIN, 0, 0); n->str = "FILENAME"; return n; }
        if (!strcmp(ttext, "FS")) { next(); n = mknode(N_BLTIN, 0, 0); n->str = "FS"; return n; }
        n = mknode(N_VAR, 0, 0); n->str = strdup(ttext); next(); return n;
    }
    if (tt == T_DOLLAR) {
        next();
        node_t* idx;
        if (tt == T_LP) { next(); idx = parse_expr(); if (tt == T_RP) next(); }
        else if (tt == T_NUM) { idx = mknode(N_NUM, 0, 0); idx->num = tnum; next(); }
        else if (tt == T_NAME) { idx = mknode(N_VAR, 0, 0); idx->str = strdup(ttext); next(); }
        else { idx = mknode(N_NUM, 0, 0); idx->num = 0; }
        n = mknode(N_FIELD, 0, 0); n->a = idx; return n;
    }
    if (tt == T_RE)   {
        n = mknode(N_STR, 0, 0); n->str = strdup(ttext); n->has_re = 1;
        if (regcomp(&n->re, n->str, REG_EXTENDED) != 0) {
            fprintf(stderr, "awk: bad regex '%s'\n", n->str); exit(2);
        }
        next(); return n;
    }
    if (tt == T_MINUS) { next(); n = mknode(N_NEG, 0, 0); n->a = parse_primary(); return n; }
    if (tt == T_NOT)   { next(); n = mknode(N_NOT, 0, 0); n->a = parse_primary(); return n; }
    if (tt == T_LP)    { next(); n = parse_expr(); if (tt == T_RP) next(); return n; }
    // empty primary -> $0-ish false
    n = mknode(N_NUM, 0, 0); n->num = 0; return n;
}

static int tok_binop(void) {
    switch (tt) {
        case T_PLUS:  return N_ADD;
        case T_MINUS: return N_SUB;
        case T_STAR:  return N_MUL;
        case T_SLASH: return N_DIV;
        case T_PCT:   return N_MOD;
        case T_EQ:    return N_EQ;
        case T_NE:    return N_NE;
        case T_LT:    return N_LT;
        case T_LE:    return N_LE;
        case T_GT:    return N_GT;
        case T_GE:    return N_GE;
        case T_MATCH: return N_MATCH;
        case T_NMATCH:return N_NMATCH;
        case T_AND:   return N_AND;
        case T_OR:    return N_OR;
    }
    return -1;
}
static int tok_prec(void) {
    switch (tt) {
        case T_OR:    return 1;
        case T_AND:   return 2;
        case T_EQ: case T_NE: case T_LT: case T_LE: case T_GT: case T_GE:
        case T_MATCH: case T_NMATCH: return 3;
        case T_PLUS: case T_MINUS:   return 5;
        case T_STAR: case T_SLASH: case T_PCT: return 6;
    }
    return -1;
}

// concat sits between additive and comparison, lowest-binding adjacency
static node_t* parse_binop(int minp) {
    node_t* l = parse_primary();
    for (;;) {
        int op = tok_binop();
        int pr = tok_prec();
        if (op < 0 || pr < minp) {
            // adjacency concatenation: primary follows without operator
            if ((tt == T_NUM || tt == T_STR || tt == T_NAME || tt == T_DOLLAR ||
                 tt == T_LP || tt == T_MINUS || tt == T_NOT) && 4 >= minp) {
                node_t* r = parse_binop(4);
                node_t* c = mknode(N_CAT, 0, 0); c->a = l; c->b = r; l = c;
                continue;
            }
            break;
        }
        next();
        node_t* r = parse_binop(pr + 1);
        node_t* n = mknode(op, 0, 0); n->a = l; n->b = r; l = n;
    }
    return l;
}
static node_t* parse_expr(void) { return parse_binop(1); }

// ---------- statement parser ----------
static node_t* parse_stmt(void);

static node_t* parse_block_stmts(void) {
    node_t* list = 0; node_t* tail = 0;
    while (tt != T_RB && tt != T_EOF) {
        if (tt == T_SEMI) { next(); continue; }
        node_t* s = parse_stmt();
        if (!list) { list = tail = s; }
        else { node_t* q = mknode(S_SEQ, 0, 0); q->a = tail; q->b = s; tail = q; }
    }
    if (tt == T_RB) next();
    return list;
}

static node_t* parse_stmt(void) {
    if (tt == T_LB) { next(); return parse_block_stmts(); }
    if (tt == T_NAME) {
        if (!strcmp(ttext, "print")) {
            next();
            node_t* args = 0;
            if (tt != T_SEMI && tt != T_RB && tt != T_EOF) {
                for (;;) {
                    node_t* e = parse_expr();
                    if (args) {
                        node_t* c = mknode(N_CAT, 0, 0);
                        if (1) { c->a = args; c->b = e; args = c; }
                    } else args = e;
                    if (tt == T_COMMA) {
                        next();
                        node_t* sp = mknode(N_STR, 0, 0); sp->str = " ";
                        node_t* c = mknode(N_CAT, 0, 0); c->a = args; c->b = sp; args = c;
                        continue;
                    }
                    break;
                }
            }
            node_t* n = mknode(S_PRINT, 0, 0); n->a = args; return n;
        }
        if (!strcmp(ttext, "next")) { next(); return mknode(S_NEXT, 0, 0); }
        if (!strcmp(ttext, "exit")) {
            next();
            node_t* e = 0;
            if (tt != T_SEMI && tt != T_RB && tt != T_EOF) e = parse_expr();
            node_t* n = mknode(S_EXIT, 0, 0); n->a = e; return n;
        }
        if (!strcmp(ttext, "if")) {
            next();
            node_t* cond = 0;
            if (tt == T_LP) { next(); cond = parse_expr(); if (tt == T_RP) next(); }
            node_t* th = parse_stmt();
            node_t* el = 0;
            if (tt == T_NAME && !strcmp(ttext, "else")) { next(); el = parse_stmt(); }
            node_t* n = mknode(S_IF, 0, 0); n->a = cond; n->b = th; n->c = el; return n;
        }
        // assignment: var = expr
        {
            char vname[32]; strncpy(vname, ttext, 31); vname[31] = 0;
            next();
            if (tt == T_ASSIGN) {
                next();
                node_t* e = parse_expr();
                node_t* n = mknode(S_ASSIGN, 0, 0); n->str = strdup(vname); n->a = e;
                return n;
            }
            // not an assignment — expression statement (e.g. bare var, no-op)
            node_t* v = mknode(N_VAR, 0, 0); v->str = strdup(vname);
            node_t* n = mknode(S_SEQ, 0, 0); n->a = v;
            return n;
        }
    }
    // expression statement (e.g. "x + 1" — evaluated for side effects)
    node_t* e = parse_expr();
    node_t* n = mknode(S_SEQ, 0, 0); n->a = e;
    return n;
}

// ---------- rules ----------
typedef struct {
    node_t* pat;      // NULL = always
    node_t* act;      // NULL = print $0
    int     begin, end;
} rule_t;
static rule_t rules[MAXRULE];
static int    nrules;

static void add_rule(node_t* pat, node_t* act, int b, int e) {
    if (nrules >= MAXRULE) return;
    rules[nrules].pat = pat; rules[nrules].act = act;
    rules[nrules].begin = b; rules[nrules].end = e; nrules++;
}

static void parse_program(const char* src) {
    pc = src;
    next();
    while (tt != T_EOF) {
        if (tt == T_NAME && !strcmp(ttext, "BEGIN")) {
            next();
            if (tt == T_LB) { next(); add_rule(0, parse_block_stmts(), 1, 0); }
            continue;
        }
        if (tt == T_NAME && !strcmp(ttext, "END")) {
            next();
            if (tt == T_LB) { next(); add_rule(0, parse_block_stmts(), 0, 1); }
            continue;
        }
        node_t* pat = 0;
        if (tt == T_RE) {
            pat = mknode(N_MATCH, 0, 0);
            node_t* lhs = mknode(N_FIELD, 0, 0);
            lhs->a = mknode(N_NUM, 0, 0); lhs->a->num = 0;    // $0
            pat->a = lhs;
            node_t* re = mknode(N_STR, 0, 0); re->str = strdup(ttext);
            re->has_re = 1;
            if (regcomp(&re->re, re->str, REG_EXTENDED) != 0) {
                fprintf(stderr, "awk: bad regex '%s'\n", re->str); exit(2);
            }
            pat->b = re;
            next();
        } else if (tt != T_LB) {
            pat = parse_expr();
        }
        node_t* act = 0;
        if (tt == T_LB) { next(); act = parse_block_stmts(); }
        add_rule(pat, act, 0, 0);
    }
}

// ---------- evaluator ----------
static char* val_str(val_t* v);
static double val_num(val_t* v) {
    if (!v) return 0;
    if (v->is_str && v->str) {
        char* e; double d = strtod(v->str, &e); (void)e; return d;
    }
    return v->num;
}
static int looks_numeric(val_t* v) {
    if (!v || !v->is_str || !v->str) return 1;
    char* s = v->str;
    while (*s == ' ' || *s == '\t') s++;
    return *s == '-' || *s == '+' || isdigit((unsigned char)*s) ||
           (*s == '.' && isdigit((unsigned char)s[1]));
}
static char* val_str(val_t* v) {
    if (!v) return "";
    if (v->is_str) return v->str ? v->str : "";
    char* b = sbuf();
    if (v->num == (double)(long)v->num) snprintf(b, BUFLEN, "%ld", (long)v->num);
    else snprintf(b, BUFLEN, "%g", v->num);
    return b;
}
static int val_bool(val_t* v) {
    if (!v) return 0;
    if (v->is_str) return v->str && v->str[0];
    return v->num != 0;
}

static void eval(node_t* n, val_t* out) {
    out->num = 0; out->str = 0; out->is_str = 0;
    if (!n) return;
    switch (n->type) {
        case N_NUM: out->num = n->num; return;
        case N_STR: out->is_str = 1; out->str = n->str; return;
        case N_VAR: {
            int i = var_find(n->str);
            if (i < 0) return;
            *out = vars[i]; return;
        }
        case N_BLTIN:
            if (!strcmp(n->str, "NF")) out->num = nf;
            else if (!strcmp(n->str, "NR")) out->num = nr;
            else if (!strcmp(n->str, "FS")) { out->is_str = 1; out->str = fs_char ? " " : " "; }
            else { out->is_str = 1; out->str = ""; }
            return;
        case N_FIELD: {
            val_t idx; eval(n->a, &idx);
            int f = (int)val_num(&idx);
            out->is_str = 1;
            if (f == 0) out->str = cur_line ? cur_line : "";
            else if (f >= 1 && f <= nf) out->str = fld[f - 1];
            else out->str = "";
            return;
        }
        case N_NEG: { val_t a; eval(n->a, &a); out->num = -val_num(&a); return; }
        case N_NOT: { val_t a; eval(n->a, &a); out->num = !val_bool(&a); return; }
        case N_ADD: { val_t a, b; eval(n->a, &a); eval(n->b, &b); out->num = val_num(&a) + val_num(&b); return; }
        case N_SUB: { val_t a, b; eval(n->a, &a); eval(n->b, &b); out->num = val_num(&a) - val_num(&b); return; }
        case N_MUL: { val_t a, b; eval(n->a, &a); eval(n->b, &b); out->num = val_num(&a) * val_num(&b); return; }
        case N_DIV: { val_t a, b; eval(n->a, &a); eval(n->b, &b); double d = val_num(&b); out->num = d ? val_num(&a) / d : 0; return; }
        case N_MOD: { val_t a, b; eval(n->a, &a); eval(n->b, &b); long d = (long)val_num(&b); out->num = d ? (long)val_num(&a) % d : 0; return; }
        case N_CAT: {
            val_t a, b; eval(n->a, &a); eval(n->b, &b);
            char* sa = strdup(val_str(&a));
            char* sb = val_str(&b);
            char* buf = sbuf();
            snprintf(buf, BUFLEN, "%s%s", sa, sb);
            free(sa);
            out->is_str = 1; out->str = buf; return;
        }
        case N_EQ: case N_NE: case N_LT: case N_LE: case N_GT: case N_GE: {
            val_t a, b; eval(n->a, &a); eval(n->b, &b);
            int r;
            if (a.is_str && b.is_str && !(looks_numeric(&a) && looks_numeric(&b)))
                r = strcmp(val_str(&a), val_str(&b));
            else {
                double d = val_num(&a) - val_num(&b);
                r = d < 0 ? -1 : d > 0 ? 1 : 0;
            }
            switch (n->type) {
                case N_EQ: out->num = r == 0; break;
                case N_NE: out->num = r != 0; break;
                case N_LT: out->num = r <  0; break;
                case N_LE: out->num = r <= 0; break;
                case N_GT: out->num = r >  0; break;
                default:   out->num = r >= 0; break;
            }
            return;
        }
        case N_MATCH: case N_NMATCH: {
            val_t a; eval(n->a, &a);
            int m = 0;
            if (n->b && n->b->has_re) m = regexec(&n->b->re, val_str(&a), 0, 0, 0) == 0;
            else if (n->b) {
                val_t bs; eval(n->b, &bs);
                regex_t re;
                if (regcomp(&re, val_str(&bs), REG_EXTENDED) == 0) {
                    m = regexec(&re, val_str(&a), 0, 0, 0) == 0;
                    regfree(&re);
                }
            }
            out->num = (n->type == N_MATCH) ? m : !m;
            return;
        }
        case N_AND: { val_t a, b; eval(n->a, &a); if (!val_bool(&a)) { out->num = 0; return; } eval(n->b, &b); out->num = val_bool(&b); return; }
        case N_OR:  { val_t a, b; eval(n->a, &a); if (val_bool(&a)) { out->num = 1; return; } eval(n->b, &b); out->num = val_bool(&b); return; }
        default: return;
    }
}

static void run_stmts(node_t* n) {
    if (!n || flag_exit) return;
    switch (n->type) {
        case S_SEQ: run_stmts(n->a); run_stmts(n->b); return;
        case S_PRINT: {
            if (!n->a) { puts(cur_line ? cur_line : ""); return; }
            val_t v; eval(n->a, &v); puts(val_str(&v)); return;
        }
        case S_ASSIGN: {
            int i = var_find(n->str);
            if (i < 0) return;
            eval(n->a, &vars[i]);
            if (vars[i].is_str && vars[i].str && vars[i].str != n->a->str) {
                // keep string values alive
                vars[i].str = strdup(vars[i].str);
            }
            return;
        }
        case S_IF: {
            val_t c; eval(n->a, &c);
            run_stmts(val_bool(&c) ? n->b : n->c);
            return;
        }
        case S_NEXT: flag_next = 1; return;
        case S_EXIT: flag_exit = 1;
            if (n->a) { val_t v; eval(n->a, &v); exit_code = val_num(&v); }
            return;
        default: { val_t v; eval(n, &v); (void)v; return; }
    }
}

// ---------- record processing ----------
static void split_fields(void) {
    nf = 0;
    char* s = linebuf;
    while (*s && nf < MAXF) {
        if (fs_char) {
            fld[nf++] = s;
            while (*s && *s != fs_char) s++;
            if (*s) *s++ = 0;
        } else {
            while (*s == ' ' || *s == '\t') s++;
            if (!*s) break;
            fld[nf++] = s;
            while (*s && *s != ' ' && *s != '\t') s++;
            if (*s) *s++ = 0;
        }
    }
}

static void process_line(void) {
    split_fields();
    for (int i = 0; i < nrules; i++) {
        if (rules[i].begin || rules[i].end) continue;
        int match = 1;
        if (rules[i].pat) {
            val_t v; eval(rules[i].pat, &v);
            match = val_bool(&v);
        }
        if (match) {
            if (rules[i].act) run_stmts(rules[i].act);
            else puts(cur_line ? cur_line : "");
        }
        if (flag_next) { flag_next = 0; break; }
        if (flag_exit) break;
    }
}

int main(int argc, char** argv) {
    const char* prog = 0;
    int argi = 1;
    while (argi < argc && argv[argi][0] == '-' && argv[argi][1]) {
        if (argv[argi][1] == 'F') {
            if (argv[argi][2]) fs_char = argv[argi][2];
            else if (argi + 1 < argc) fs_char = argv[++argi][0];
            argi++; continue;
        }
        if (!strcmp(argv[argi], "-f")) { fprintf(stderr, "awk: -f unsupported\n"); return 2; }
        break;
    }
    if (argi >= argc) { fprintf(stderr, "usage: awk 'prog' [file...]\n"); return 2; }
    prog = argv[argi++];
    parse_program(prog);

    // BEGIN rules
    for (int i = 0; i < nrules && !flag_exit; i++)
        if (rules[i].begin && rules[i].act) run_stmts(rules[i].act);

    int nfile = argc - argi;
    if (nfile == 0) {
        // stdin
        while (!flag_exit && fgets(linebuf, sizeof(linebuf), stdin)) {
            size_t l = strlen(linebuf);
            while (l && (linebuf[l-1] == '\n' || linebuf[l-1] == '\r')) linebuf[--l] = 0;
            cur_line = linebuf;
            nr++;
            process_line();
        }
    } else {
        for (int a = argi; a < argc && !flag_exit; a++) {
            FILE* f = fopen(argv[a], "r");
            if (!f) { fprintf(stderr, "awk: %s: no such file\n", argv[a]); continue; }
            while (!flag_exit && fgets(linebuf, sizeof(linebuf), f)) {
                size_t l = strlen(linebuf);
                while (l && (linebuf[l-1] == '\n' || linebuf[l-1] == '\r')) linebuf[--l] = 0;
                cur_line = linebuf;
                nr++;
                process_line();
            }
            fclose(f);
        }
    }

    // END rules
    flag_next = 0;
    // exit during the main pass still lets END rules run
    flag_exit = 0;
    for (int i = 0; i < nrules; i++)
        if (rules[i].end && rules[i].act) run_stmts(rules[i].act);

    return (int)exit_code;
}
