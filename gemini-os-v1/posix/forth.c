/* A small, single-task Forth for Gemini. Cells are 32 bits. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include "gemkit.h"

enum { STACK=256, WORDS=256, CODE=4096, TEXT=8192, VARS=256, NEST=64 };
enum op {
    ADD, SUB, MUL, DIV, MOD, DUP, DROP, SWAP, OVER, ROT, DOT, CR, EMIT,
    EQ, LT, GT, ZEROEQ, AND, OR, XOR, INVERT, FETCH, STORE, BEEP, WINDOW,
    RECT, TICKS, DEPTH, EXEC, IFOP, ELSEOP, THENOP, BEGINOP, UNTILOP,
    CALL, LIT, JMP, JZ, PRINT, EXITOP
};
typedef struct { char name[32]; int op, start; } Word;
typedef struct { int op; int32_t arg; } Ins;
static Word words[WORDS];
static Ins code[CODE];
static int32_t stack[STACK], vars[VARS];
static char strings[TEXT];
static int nw, nc, nt, nv, sp, compiling=-1, failed, had_error;
static gk_win_t windows[8];
static int window_count;
static int fix[NEST], kind[NEST], nf;
static const char *cursor;

static void error(const char *s) {
    printf("forth: %s\n", s);
    failed=had_error=1;
}
static int push(int32_t v) {
    if (sp == STACK) { error("stack overflow"); return 0; }
    stack[sp++]=v; return 1;
}
static int need(int n) {
    if (sp < n) { error("stack underflow"); return 0; }
    return 1;
}
static int emit(int op, int32_t arg) {
    if (nc == CODE) { error("dictionary full"); return 0; }
    code[nc].op=op; code[nc].arg=arg; return nc++;
}
static int find(const char *s) {
    for (int i=nw-1;i>=0;i--) if (!strcmp(s,words[i].name)) return i;
    return -1;
}
static int addword(const char *s, int op, int start) {
    if (nw==WORDS || strlen(s)>=sizeof(words[0].name)) {
        error("dictionary full or name too long"); return -1;
    }
    strcpy(words[nw].name,s); words[nw].op=op; words[nw].start=start;
    return nw++;
}
static int token(char *buf) {
    while (*cursor && isspace((unsigned char)*cursor)) cursor++;
    if (!*cursor || *cursor=='\\') return 0;
    if (*cursor=='(') {
        const char *end=strchr(cursor+1,')');
        if (!end) { cursor+=strlen(cursor); return 0; }
        cursor=end+1; return token(buf);
    }
    int n=0;
    while (*cursor && !isspace((unsigned char)*cursor)) {
        if (n<31) buf[n++]=*cursor;
        else { error("token too long"); return 0; }
        cursor++;
    }
    buf[n]=0;
    for (int i=0;i<n;i++) buf[i]=(char)toupper((unsigned char)buf[i]);
    return 1;
}
static void execute(int op, int32_t arg, int level);
static void runword(int index, int level) {
    if (level>=NEST) { error("return stack overflow"); return; }
    Word *w=&words[index];
    if (w->op!=CALL) { execute(w->op,0,level); return; }
    int ip=w->start;
    unsigned budget=1000000;
    while (!failed && ip>=0 && ip<nc && budget--) {
        Ins in=code[ip++];
        if (in.op==EXITOP) return;
        if (in.op==JMP) { ip=in.arg; continue; }
        if (in.op==JZ) {
            if (!need(1)) return;
            if (!stack[--sp]) ip=in.arg;
            continue;
        }
        execute(in.op,in.arg,level+1);
    }
    if (!failed) error("execution limit or invalid instruction");
}
static void execute(int op, int32_t arg, int level) {
    int32_t a,b,c,d,e,f;
    switch (op) {
    case LIT: push(arg); break;
    case CALL: runword(arg,level); break;
    case PRINT: printf("%s",strings+arg); break;
    case DUP: if (need(1)) push(stack[sp-1]); break;
    case DROP: if (need(1)) sp--; break;
    case SWAP: if (need(2)) { a=stack[sp-1]; stack[sp-1]=stack[sp-2]; stack[sp-2]=a; } break;
    case OVER: if (need(2)) push(stack[sp-2]); break;
    case ROT: if (need(3)) { a=stack[sp-3]; stack[sp-3]=stack[sp-2]; stack[sp-2]=stack[sp-1]; stack[sp-1]=a; } break;
    case DEPTH: push(sp); break;
    case DOT: if (need(1)) printf("%d ",stack[--sp]); break;
    case CR: putchar('\n'); break;
    case EMIT: if (need(1)) putchar(stack[--sp]); break;
    case ZEROEQ: if (need(1)) stack[sp-1]=stack[sp-1]==0 ? -1:0; break;
    case INVERT: if (need(1)) stack[sp-1]=~stack[sp-1]; break;
    case ADD: case SUB: case MUL: case DIV: case MOD:
    case EQ: case LT: case GT: case AND: case OR: case XOR:
        if (!need(2)) break;
        b=stack[--sp]; a=stack[--sp];
        if ((op==DIV || op==MOD) && (!b || (a==(int32_t)0x80000000u && b==-1))) {
            error("division error"); break;
        }
        switch(op) {
        case ADD: a=(uint32_t)a+(uint32_t)b; break;
        case SUB: a=(uint32_t)a-(uint32_t)b; break;
        case MUL: a=(uint32_t)a*(uint32_t)b; break;
        case DIV: a/=b; break;
        case MOD: a%=b; break;
        case EQ: a=a==b?-1:0; break;
        case LT: a=a<b?-1:0; break;
        case GT: a=a>b?-1:0; break;
        case AND: a &= b; break;
        case OR: a |= b; break;
        case XOR: a ^= b; break;
        }
        push(a); break;
    case FETCH: case STORE:
        if (!need(op==FETCH?1:2)) break;
        a=stack[--sp];
        /* VARIABLE exposes an address, but only allocated variable cells are valid. */
        if ((uint32_t)a < (uint32_t)(uintptr_t)vars ||
            (uint32_t)a >= (uint32_t)(uintptr_t)(vars+nv) ||
            ((uint32_t)a-(uint32_t)(uintptr_t)vars)%sizeof(int32_t)) {
            error("invalid variable address"); break;
        }
        if (op==FETCH) push(*(int32_t*)(uintptr_t)(uint32_t)a);
        else *(int32_t*)(uintptr_t)(uint32_t)a=stack[--sp];
        break;
    case BEEP:
        if (need(1)) {
            a=stack[--sp];
            if (a<0 || a>20000) { error("invalid frequency"); break; }
            gk_beep(a);
            if (a) { gk_sleep_ms(150); gk_beep(0); }
        }
        break;
    case WINDOW:
        if (need(2)) {
            b=stack[--sp]; a=stack[--sp];
            if (a<=0 || b<=0 || a>1024 || b>768 || window_count==8) {
                error("invalid window size or window limit"); break;
            }
            gk_win_t win=gk_win_create(80,80,a,b,"Gemini Forth");
            if (win) windows[window_count++]=win;
            push((int32_t)(uintptr_t)win);
        }
        break;
    case RECT:
        if (!need(6)) break;
        f=stack[--sp]; e=stack[--sp]; d=stack[--sp];
        c=stack[--sp]; b=stack[--sp]; a=stack[--sp];
        int valid=0;
        for (int i=0;i<window_count;i++)
            if (windows[i]==(gk_win_t)(uintptr_t)(uint32_t)a) valid=1;
        if (!valid || d<=0 || e<=0 || d>1024 || e>768) { error("invalid rectangle"); break; }
        gk_fill_rect((gk_win_t)(uintptr_t)(uint32_t)a,b,c,d,e,(uint32_t)f);
        break;
    case TICKS: push(gk_ticks()); break;
    default: error("invalid instruction");
    }
}

static void init(void) {
    static const struct { const char *s; int op; } builtins[] = {
        {"+",ADD},{"-",SUB},{"*",MUL},{"/",DIV},{"MOD",MOD},
        {"DUP",DUP},{"DROP",DROP},{"SWAP",SWAP},{"OVER",OVER},{"ROT",ROT},
        {".",DOT},{"CR",CR},{"EMIT",EMIT},{"=",EQ},{"<",LT},{">",GT},
        {"0=",ZEROEQ},{"AND",AND},{"OR",OR},{"XOR",XOR},{"INVERT",INVERT},
        {"@",FETCH},{"!",STORE},{"BEEP",BEEP},{"WINDOW",WINDOW},{"RECT",RECT},
        {"TICKS",TICKS},{"DEPTH",DEPTH}
    };
    for (unsigned i=0;i<sizeof(builtins)/sizeof(builtins[0]);i++)
        addword(builtins[i].s,builtins[i].op,0);
}
static void literal(int32_t v) {
    if (compiling>=0) emit(LIT,v); else push(v);
}
static void line(const char *s) {
    char t[32]; cursor=s;
    while (!failed && token(t)) {
        if (!strcmp(t,":")) {
            if (compiling>=0 || !token(t)) { error("expected definition name"); break; }
            compiling=addword(t,CALL,nc); nf=0;
        } else if (!strcmp(t,";")) {
            if (compiling<0 || nf) { error("unmatched ; or control structure"); break; }
            emit(EXITOP,0); compiling=-1;
        } else if (!strcmp(t,"IF") || !strcmp(t,"ELSE") || !strcmp(t,"THEN") ||
                   !strcmp(t,"BEGIN") || !strcmp(t,"UNTIL")) {
            if (compiling<0) { error("control word outside definition"); break; }
            if (!strcmp(t,"IF") || !strcmp(t,"BEGIN")) {
                if (nf==NEST) { error("control stack full"); break; }
                kind[nf]=!strcmp(t,"IF")?IFOP:BEGINOP;
                fix[nf]=kind[nf]==IFOP?emit(JZ,0):nc;
                nf++;
            } else if (!strcmp(t,"ELSE")) {
                if (!nf || kind[nf-1]!=IFOP) { error("ELSE without IF"); break; }
                int j=emit(JMP,0); code[fix[nf-1]].arg=nc; fix[nf-1]=j; kind[nf-1]=ELSEOP;
            } else if (!strcmp(t,"THEN")) {
                if (!nf || (kind[nf-1]!=IFOP && kind[nf-1]!=ELSEOP)) { error("THEN without IF"); break; }
                code[fix[--nf]].arg=nc;
            } else {
                if (!nf || kind[nf-1]!=BEGINOP) { error("UNTIL without BEGIN"); break; }
                emit(JZ,fix[--nf]);
            }
        } else if (!strcmp(t,".\"")) {
            if (*cursor==' ') cursor++;
            const char *end=strchr(cursor,'"');
            if (!end || nt+(end-cursor)+1>TEXT) { error("invalid string"); break; }
            int start=nt;
            while (cursor<end) strings[nt++]=*cursor++;
            strings[nt++]=0; cursor++;
            if (compiling>=0) emit(PRINT,start); else printf("%s",strings+start);
        } else if (!strcmp(t,"VARIABLE") || !strcmp(t,"CONSTANT")) {
            int isvar=!strcmp(t,"VARIABLE");
            if (compiling>=0 || !token(t) || (isvar ? nv==VARS : !need(1))) {
                if (!failed) error("invalid declaration"); break;
            }
            int32_t v;
            if (isvar) { vars[nv]=0; v=(int32_t)(uintptr_t)&vars[nv++]; }
            else v=stack[--sp];
            addword(t,CALL,nc); emit(LIT,v); emit(EXITOP,0);
        } else {
            int w=find(t);
            if (w>=0) {
                if (compiling>=0) {
                    if (words[w].op==CALL) emit(CALL,w); else emit(words[w].op,0);
                } else runword(w,0);
            } else {
                char *end; long v=strtol(t,&end,10);
                if (*t && !*end) literal((int32_t)v);
                else { printf("unknown: %s\n",t); failed=had_error=1; }
            }
        }
    }
    if (failed) {
        /* Discard an incomplete definition and its code. */
        if (compiling>=0) { nc=words[compiling].start; nw=compiling; compiling=-1; nf=0; }
        sp=0; failed=0;
    }
}
int main(int argc, char **argv) {
    char buf[1024]; init();
    FILE *f=stdin;
    if (argc>1) {
        f=fopen(argv[1],"r");
        if (!f) { printf("forth: cannot open %s\n",argv[1]); return 1; }
    } else puts("Gemini Forth 1.0  (type BYE to exit)");
    for (;;) {
        if (f==stdin) { printf(compiling>=0 ? "... " : "ok> "); }
        if (!fgets(buf,sizeof(buf),f)) break;
        if (!strcmp(buf,"BYE\n") || !strcmp(buf,"bye\n") || !strcmp(buf,"BYE")) break;
        line(buf);
    }
    if (f!=stdin) fclose(f);
    if (compiling>=0) { puts("forth: unfinished definition"); return 1; }
    return f!=stdin && had_error ? 1 : 0;
}
