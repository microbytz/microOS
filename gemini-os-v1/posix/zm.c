// zm.c — lean Z-machine interpreter (version 3 / Infocom era) for Gemini OS.
// Usage: ZM.ELF /APPDATA/GAME.Z3    — text I/O on the console.
// Implements the V3 opcode set (call/ret, objects, props, dictionary sread,
// ZSCII text, abbreviations, random). V4+/V5 opcodes are decoded but mostly
// stubbed — classic Infocom V3 games are the target.
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "unistd.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef signed short   s16;
typedef unsigned int   u32;
typedef signed int     s32;

static u8*  mem;            // whole story file (dynamic memory writable)
static u32  memsz;
static u16  dict_addr, obj_addr, glob_addr, abbrev_addr, static_base, himem;
static u32  pc;
static u8   quit_flag;

#define STK_SZ 4096
static u16  stack[STK_SZ];
static int  sp;

// call frame: return pc (packed byte index), locals[15], saved sp, store byte
#define FRM_SZ 256
static struct { u32 retpc; u16 loc[15]; int sp; u8 store; int nl; } frm[FRM_SZ];
static int  fp = -1;

static u16  g_seed = 0xACE1;

static u16 rd16(u32 a)      { return (u16)((mem[a] << 8) | mem[a + 1]); }
static void wr16(u32 a, u16 v) { mem[a] = (u8)(v >> 8); mem[a + 1] = (u8)v; }
static u8  fetch(void)      { u8 b = mem[pc]; pc = (pc + 1) & 0xFFFFFF; return b; }
static u16 fetch16(void)    { u16 v = rd16(pc); pc += 2; return v; }

static void die(const char* m) { printf("\nZM-FATAL: %s @pc=%X\n", m, (unsigned)pc); quit_flag = 1; }

// ---- variable access (locals 1-15, globals 16-255, stack 0) ----
static u16 var_get(u8 v) {
    if (v == 0) { if (!sp) { die("stack underflow"); return 0; } return stack[--sp]; }
    if (v < 16) { if (fp < 0) return 0; return frm[fp].loc[v - 1]; }
    return rd16(glob_addr + 2u * (v - 16));
}
static void var_set(u8 v, u16 val) {
    if (v == 0) { if (sp >= STK_SZ) { die("stack overflow"); return; } stack[sp++] = val; return; }
    if (v < 16) { if (fp >= 0) frm[fp].loc[v - 1] = val; return; }
    wr16(glob_addr + 2u * (v - 16), val);
}
static void push(u16 v) { if (sp >= STK_SZ) { die("stack overflow"); return; } stack[sp++] = v; }
static void store_result(u16 v) { var_set(fetch(), v); }

// ---- object model (v1-3: 9-byte entries) ----
#define OBJ_ENT 9
static u32 obj_ptr(u16 n)      { return obj_addr + 62 + (u32)(n - 1) * OBJ_ENT; }
static u16 obj_parent(u16 n)   { return mem[obj_ptr(n) + 4]; }
static u16 obj_sibling(u16 n)  { return mem[obj_ptr(n) + 5]; }
static u16 obj_child(u16 n)    { return mem[obj_ptr(n) + 6]; }
static void obj_setparent(u16 n, u16 v) { mem[obj_ptr(n) + 4] = (u8)v; }
static void obj_setsib(u16 n, u16 v)    { mem[obj_ptr(n) + 5] = (u8)v; }
static void obj_setchild(u16 n, u16 v)  { mem[obj_ptr(n) + 6] = (u8)v; }
static int  obj_attr(u16 n, u16 a)      { return (mem[obj_ptr(n) + a / 8] >> (7 - (a & 7))) & 1; }
static void obj_setattr(u16 n, u16 a)   { mem[obj_ptr(n) + a / 8] |= (u8)(1 << (7 - (a & 7))); }
static void obj_clrattr(u16 n, u16 a)   { mem[obj_ptr(n) + a / 8] &= (u8)~(1 << (7 - (a & 7))); }

// property: v3 entry = size byte: bits 7-5 = len-1, bits 4-0 = prop id; 0 = end
static u32 prop_table(u16 n) {
    u32 p = obj_ptr(n) + 7;
    u32 addr = rd16(p);
    addr += (u32)mem[addr] * 2 + 1;   // skip short name (word count)
    return addr;
}
static int prop_find(u16 n, u16 id, u32* data, u16* len) {
    u32 p = prop_table(n);
    for (;;) {
        u8 b = mem[p];
        if (b == 0) return 0;
        u8 pid = b & 31;
        u8 plen = (b >> 5) + 1;
        if (pid == id) { *data = p + 1; *len = plen; return 1; }
        if (pid < id) return 0;
        p += 1 + plen;
    }
}

// ---- ZSCII text ----
static const char* alpha = "abcdefghijklmnopqrstuvwxyz";
// A2 table indexed directly by z-value (8..31); 6=10-bit esc, 7=CR handled
// by the caller. Positions match the spec: ^=8, digits 9-18, punct 19-31.
static const char a2tab[32] = {
    0,0,0,0,0,0,0,'\n',
    '^','0','1','2','3','4','5','6','7','8','9',
    '.',',','!','?','_','#','\'','"','/','\\','-',':','('
};
static void zchar(u8 c);   // fwd
static void zstr(u32 a);

static void print_zscii_char(int z, int alph) {
    if (z == 0) return;
    if (alph == 0) { if (z >= 6 && z <= 31) zchar((u8)alpha[z - 6]); return; }
    if (alph == 1) { if (z >= 6 && z <= 31) zchar((u8)(alpha[z - 6] - 'a' + 'A')); return; }
    if (z == 6) return;                       // handled by caller (10-bit seq)
    if (z == 7) { zchar('\r'); zchar('\n'); return; }
    if (z >= 8 && z <= 31) zchar((u8)a2tab[z]);
}

// decode a packed Z-string at addr; writes chars; returns bytes consumed
static int zstr_len_dec(u32 a, int print) {
    int shift = 0, esc = 0;
    u32 p = a;
    for (;;) {
        u16 w = rd16(p); p += 2;
        for (int i = 2; i >= 0; i--) {
            u8 z = (u8)((w >> (i * 5)) & 31);
            if (esc) { if (z) print_zscii_char(z + 96, 0); esc = 0; continue; }
            if (z == 4 || z == 5) { shift = z - 3; continue; }
            if (z == 0) { if (print) zchar(' '); }
            if (z != 4 && z != 5) shift = 0;
        }
        if (w & 0x8000) break;
    }
    return (int)(p - a);
}

// Simple non-abbrev version is above; this full version handles abbreviations:
static void zemit(int z, int* st) {  // st[0]=shift, st[1]=esc, st[2]=pending abbrev
    if (st[2]) {
        // z is the abbrev index: addr = mem[abbrev + 2*(32*(st[2]-1)+z)] * 2
        u32 ap = abbrev_addr + 2u * (32 * (st[2] - 1) + z);
        zstr((u32)rd16(ap) * 2);
        st[2] = 0;
        return;
    }
    if (st[1]) { st[1] = 0; if (z) zchar((u8)(z + 96)); return; }
    if (z == 0) { zchar(' '); }
    else if (z <= 3) { st[2] = z; }
    else if (z == 4 || z == 5) { st[0] = z - 3; }   // 4->A1, 5->A2
    else if (z == 6 && st[0] == 2) { st[1] = 1; }
    else {
        print_zscii_char(z, st[0]);
        st[0] = 0;
    }
}
static void zstr(u32 a) {
    int st[3] = {0, 0, 0};
    for (;;) {
        u16 w = rd16(a); a += 2;
        for (int i = 2; i >= 0; i--) zemit((u8)((w >> (i * 5)) & 31), st);
        if (w & 0x8000) break;
    }
}
static u16 zstr_len(u32 a) {   // bytes the packed string occupies
    u32 p = a;
    while (!(rd16(p) & 0x8000)) p += 2;
    return (u16)(p - a + 2);
}

// print object short name
static void print_obj_name(u16 n) {
    u32 p = obj_ptr(n) + 7;
    u32 t = rd16(p);
    if (mem[t]) zstr(t + 1);
}

// ---- dictionary / sread ----
static u16 dict_lookup(const u8* word, int len) {
    u8 sep_n = mem[dict_addr];
    u32 p = dict_addr + 1 + sep_n;
    u8 esz = mem[p]; u16 cnt = rd16(p + 1); p += 3;
    // pack word into v3: 4 bytes = 6 zchars
    u8 z[6];
    int i;
    for (i = 0; i < 6; i++) z[i] = (i < len) ? word[i] : 5;
    u16 w0 = (u16)((z[0] << 10) | (z[1] << 5) | z[2]);
    u16 w1 = (u16)(0x8000 | (z[3] << 10) | (z[4] << 5) | z[5]);
    for (i = 0; i < cnt; i++) {
        u32 e = p + (u32)i * esz;
        if (rd16(e) == w0 && rd16(e + 2) == w1) return (u16)e;
        if (rd16(e) < w0) break;      // sorted ascending
    }
    return 0;
}
static void tok_word(const char* s, int len, int pos, u32 pbuf) {
    // convert to zchars (lowercase, a0 only)
    u8 z[9]; int n = 0;
    for (int i = 0; i < len && n < 9; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        int code = 0;
        for (int k = 0; k < 26; k++) if (alpha[k] == c) code = k + 6;
        if (!code) for (int k = 8; k < 32; k++) if (a2tab[k] == c) code = k;
        if (code) z[n++] = (u8)code;
    }
    u16 d = dict_lookup(z, n);
    u16 cnt = rd16(pbuf);
    u32 e = pbuf + 2 + (u32)cnt * 4;
    wr16(e, d); mem[e + 2] = (u8)n; mem[e + 3] = (u8)pos;
    wr16(pbuf, (u16)(cnt + 1));
}
static void do_sread(u16 tbuf, u16 pbuf) {
    // show cursor + read a line via stdin
    char line[160];
    int n = 0;
    zchar('>');
    for (;;) {
        char c;
        int r = (int)read(0, &c, 1);
        if (r <= 0) break;
        if (c == '\n' || c == '\r') break;
        if (c == '\b') { if (n) n--; continue; }
        if (n < (int)mem[tbuf] && n < 159) line[n++] = c;
    }
    line[n] = 0;
    zchar('\n');
    // tokenize on spaces
    wr16(pbuf, 0);
    int i = 0, pos = 1;
    while (i < n) {
        while (i < n && (line[i] == ' ' || line[i] == '\t')) { i++; pos++; }
        if (i >= n) break;
        int st = i;
        while (i < n && line[i] != ' ' && line[i] != '\t') { i++; pos++; }
        int wlen = i - st;
        if (rd16(pbuf) < mem[pbuf]) tok_word(line + st, wlen, pos - wlen, pbuf);
        pos++;
    }
}

// ---- routines ----
static void do_call(u32 packed, const u16* args, int nargs, u8 store) {
    if (packed == 0) { var_set(store, 0); return; }
    u32 rpc = packed * 2;
    if (++fp >= FRM_SZ) { die("frame overflow"); return; }
    frm[fp].retpc = pc; frm[fp].sp = sp; frm[fp].store = store;
    int nl = mem[rpc]; rpc++;
    frm[fp].nl = nl;
    for (int i = 0; i < 15; i++) frm[fp].loc[i] = 0;
    for (int i = 0; i < nl; i++) frm[fp].loc[i] = rd16(rpc + 2 * i);
    rpc += 2 * nl;
    for (int i = 0; i < nargs && i < nl; i++) frm[fp].loc[i] = args[i];
    pc = rpc;
}
static void do_ret(u16 v) {
    if (fp < 0) { die("ret with no frame"); return; }
    pc = frm[fp].retpc; sp = frm[fp].sp;
    u8 st = frm[fp].store; fp--;
    var_set(st, v);
}
static void branch(int cond) {
    u8 b = fetch();
    int sense = b & 0x80;
    u16 off;
    if (b & 0x40) off = b & 0x3F;
    else { off = (u16)(((b & 0x3F) << 8) | fetch()); if (off & 0x2000) off |= 0xC000; }
    if (!!cond == !!sense) {
        if (off == 0 || off == 1) do_ret(off);
        else pc = (u32)((int)pc + (s16)off - 2);
    }
}

static u16 zrandom(u16 r) {
    g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17;
    return (u16)((g_seed % r) + 1);
}

// ---- main interpreter loop ----
static void run(void) {
    u16 ops[8];
    while (!quit_flag) {
        u8 op = fetch();
        int nops = 0, var = 0;
        if (op >= 0x80 && op < 0xB0) {            // 1OP
            u8 t = (op >> 4) & 3;
            if (t == 0) ops[nops++] = fetch16();
            else if (t == 1) ops[nops++] = fetch();
            else ops[nops++] = fetch();
        } else if (op >= 0xB0) {                   // 0OP / VAR-short
            if (op < 0xC0) { /* 0OP: no operands */ }
            else {                                  // VAR form
                var = 1;
                u8 types = fetch();
                int cnt = (op == 0xEC || op == 0xFA) ? 2 : 1; // call_vs2/vn2: two type bytes
                u8 t2 = 0;
                if (cnt == 2) t2 = fetch();
                u32 tmask = ((u32)types << 8) | t2;
                for (int i = 0; i < cnt * 4; i++) {
                    // type bits live at tmask[15-2i:14-2i] — high byte first
                    u8 t = (u8)((tmask >> ((7 - i) * 2)) & 3);
                    if (t == 0) ops[nops++] = fetch16();
                    else if (t == 1) ops[nops++] = fetch();
                    else if (t == 2) ops[nops++] = fetch();
                    else break;
                }
            }
        } else {                                    // 2OP long/small/var forms
            u8 a = op & 0x40, b = op & 0x20;
            ops[nops++] = a ? fetch() : fetch16();
            ops[nops++] = b ? fetch() : fetch16();
        }

        // dispatch — op keeps format bits for 2OP (0x40-0x7F) so mask to 5 bits
        u8 base = op & 0x1F;
        if (!var && op >= 0x40 && op < 0x80) {      // 2OP
            s16 a = (s16)ops[0], b = (s16)ops[1];
            switch (base) {
            case 1:  branch(a == b); break;
            case 2:  branch(a < b); break;
            case 3:  branch(a > b); break;
            case 4: { u8 v = (u8)ops[0]; u16 nv = var_get(v) - 1; var_set(v, nv); branch((s16)nv < b); break; }
            case 5: { u8 v = (u8)ops[0]; u16 nv = var_get(v) + 1; var_set(v, nv); branch((s16)nv > b); break; }
            case 6:  branch(obj_parent(ops[0]) == ops[1]); break;
            case 7:  branch((ops[0] & ops[1]) == ops[1]); break;
            case 8:  store_result(ops[0] | ops[1]); break;
            case 9:  store_result(ops[0] & ops[1]); break;
            case 10: branch(obj_attr(ops[0], ops[1])); break;
            case 11: obj_setattr(ops[0], ops[1]); break;
            case 12: obj_clrattr(ops[0], ops[1]); break;
            case 13: var_set((u8)ops[0], ops[1]); break;
            case 14: {  // insert_obj
                u16 o = ops[0], d = ops[1];
                u16 oldp = obj_parent(o);
                if (oldp) {
                    u16 c = obj_child(oldp);
                    if (c == o) obj_setchild(oldp, obj_sibling(o));
                    else { while (c && obj_sibling(c) != o) c = obj_sibling(c); if (c) obj_setsib(c, obj_sibling(o)); }
                }
                obj_setsib(o, obj_child(d)); obj_setchild(d, o); obj_setparent(o, d);
                break; }
            case 15: store_result(rd16((u32)ops[0] + 2 * (s16)ops[1])); break;
            case 16: store_result(mem[(u32)ops[0] + (u32)(s16)ops[1]]); break;
            case 17: { u32 d; u16 l; store_result(prop_find(ops[0], ops[1], &d, &l) ? (l == 1 ? mem[d] : rd16(d)) : rd16(obj_addr + 2 * (ops[1] - 1))); break; }
            case 18: { u32 d; u16 l; store_result(prop_find(ops[0], ops[1], &d, &l) ? (u16)d : 0); break; }
            case 19: { u32 p = prop_table(ops[0]); u8 found = 0;
                       for (;;) { u8 sb = mem[p]; if (!sb) break; u8 id = sb & 31, pl = (sb >> 5) + 1;
                                  if (id == ops[1]) { found = 1; p += 1 + pl; break; } if (id < ops[1]) break; p += 1 + pl; }
                       u8 nxt = found ? (mem[p] & 31) : 0; store_result(nxt); break; }
            case 20: store_result((u16)(a + b)); break;
            case 21: store_result((u16)(a - b)); break;
            case 22: store_result((u16)((s32)a * (s32)b)); break;
            case 23: if (!b) { printf("\nZM: div by zero\n"); quit_flag = 1; } else store_result((u16)(a / b)); break;
            case 24: if (!b) { printf("\nZM: mod by zero\n"); quit_flag = 1; } else store_result((u16)(a % b)); break;
            case 25: do_call(ops[0], ops + 1, 1, fetch()); break;
            default: die("bad 2OP"); break;
            }
        } else if (!var && op >= 0x80 && op < 0xB0) {  // 1OP
            switch (base) {
            case 0:  branch(ops[0] == 0); break;
            case 1:  { u16 v = obj_sibling(ops[0]); store_result(v); branch(v); break; }
            case 2:  { u16 v = obj_child(ops[0]); store_result(v); branch(v); break; }
            case 3:  store_result(obj_parent(ops[0])); break;
            case 4:  { u32 a = ops[0];   // get_prop_len: size byte precedes data (v3)
                       store_result(a ? (u16)((mem[a - 1] >> 5) + 1) : 0); break; }
            case 5:  { u8 v = (u8)ops[0]; var_set(v, var_get(v) + 1); break; }
            case 6:  { u8 v = (u8)ops[0]; var_set(v, var_get(v) - 1); break; }
            case 7:  zstr((u32)ops[0]); break;
            case 8:  do_call(ops[0], 0, 0, fetch()); break;
            case 9:  { u16 o = ops[0], p = obj_parent(o); u16 c = obj_child(p);
                       if (c == o) obj_setchild(p, obj_sibling(o));
                       else { while (c && obj_sibling(c) != o) c = obj_sibling(c); if (c) obj_setsib(c, obj_sibling(o)); }
                       obj_setparent(o, 0); break; }
            case 10: print_obj_name(ops[0]); break;
            case 11: do_ret(ops[0]); break;
            case 12: pc = (u32)((int)pc + (s16)ops[0] - 2); break;
            case 13: zstr((u32)ops[0] * 2); break;
            case 14: store_result(var_get((u8)ops[0])); break;
            case 15: store_result((u16)~ops[0]); break;
            default: die("bad 1OP"); break;
            }
        } else if (!var) {                            // 0OP (0xB0-0xBF)
            switch (op) {
            case 0xB0: do_ret(1); break;
            case 0xB1: do_ret(0); break;
            case 0xB2: { u32 a = pc; zstr(a); pc += zstr_len(a); break; }
            case 0xB3: { u32 a = pc; zstr(a); zchar('\n'); pc += zstr_len(a); do_ret(1); break; }
            case 0xB4: break;   // nop
            case 0xB5:          // save — stub: succeed
            case 0xB6: store_result(0); branch(0); break;   // restore: fail
            case 0xB7: quit_flag = 1; break;                // restart -> quit politely
            case 0xB8: do_ret(var_get(0)); break;
            case 0xB9: var_get(0); break;                   // pop
            case 0xBA: quit_flag = 1; break;
            case 0xBB: zchar('\n'); break;
            case 0xBC: { /* show_status */ break; }
            case 0xBD: branch(1); break;   // verify: accept
            default: die("bad 0OP"); break;
            }
        } else {                                      // VAR (0xC0-0xFF)
            switch (base) {
            case 0:  { u32 f = ops[0]; u8 st = fetch(); do_call(f, ops + 1, nops - 1, st); break; }
            case 1:  wr16((u32)ops[0] + 2 * (s16)ops[1], ops[2]); break;
            case 2:  mem[(u32)ops[0] + (u32)(s16)ops[1]] = (u8)ops[2]; break;
            case 3:  { u32 d; u16 l;
                       if (!prop_find(ops[0], ops[1], &d, &l)) break;
                       if (l == 1) mem[d] = (u8)ops[2]; else wr16(d, ops[2]); break; }
            case 4:  do_sread(ops[0], ops[1]); break;         // sread (v3: 2 ops)
            case 5:  if (ops[0] >= 32 && ops[0] <= 126) zchar((u8)ops[0]); break;
            case 6:  { char nb[8]; int i = 0; s16 v = (s16)ops[0];
                       if (v < 0) { nb[i++] = '-'; v = -v; }
                       int s = i; while (v) { nb[i++] = '0' + (v % 10); v /= 10; }
                       for (int j = s; j < s + (i - s) / 2; j++) { char t = nb[j]; nb[j] = nb[i - 1 - (j - s)]; nb[i - 1 - (j - s)] = t; }
                       for (int j = 0; j < i; j++) zchar(nb[j]); break; }
            case 7:  { u16 r = ops[0]; store_result(r ? zrandom(r) : 0); break; }
            case 8:  push(ops[0]); break;
            case 9:  var_set((u8)ops[0], var_get(0)); break;
            case 10: case 11: break;      // split_window/set_window: noop
            case 12: do_call(ops[0], ops + 1, nops - 1, fetch()); break;   // call_vs2
            case 13: case 14: case 15: case 16: case 17: break;            // erase/cursor/style/buffer
            case 18: break;              // output_stream: noop (only stream 1 used)
            case 19: break;              // input_stream
            case 20: break;              // sound
            case 21: { char c = 0; read(0, &c, 1); store_result((u8)c); break; }  // read_char
            case 22: store_result(0); break;  // scan_table: not found
            default: die("bad VAR"); break;
            }
        }
        if (!quit_flag && (pc == 0 || pc >= memsz)) die("pc out of bounds");
    }
}

// ---- console output ----
static void zchar(u8 c) {
    static u8 bol = 1;
    if (c == '\r') return;
    if (c == '\n') { write(1, "\n", 1); bol = 1; return; }
    write(1, (char*)&c, 1);
    bol = 0;
}

int main(int argc, char** argv) {
    const char* path = (argc > 1) ? argv[1] : "/APPDATA/GAME.Z3";
    FILE* f = fopen(path, "r");
    if (!f) { printf("ZM: cannot open %s\n", path); return 1; }
    fseek(f, 0, 2); long sz = ftell(f); fseek(f, 0, 0);
    if (sz < 64 || sz > 512 * 1024) { printf("ZM: bad size %ld\n", sz); fclose(f); return 1; }
    mem = (u8*)malloc((u32)sz);
    if (!mem) { printf("ZM: no mem\n"); fclose(f); return 1; }
    fread(mem, 1, (u32)sz, f); fclose(f);
    memsz = (u32)sz;

    if (mem[0] != 3) { printf("ZM: only v3 story files (this is v%d)\n", mem[0]); return 1; }
    himem    = rd16(0x04); pc = rd16(0x06);
    dict_addr = rd16(0x08); obj_addr = rd16(0x0A);
    glob_addr = rd16(0x0C); static_base = rd16(0x0E);
    abbrev_addr = rd16(0x18);
    if (!dict_addr || !obj_addr || !glob_addr) { printf("ZM: bad header\n"); return 1; }

    sp = 0; fp = -1; quit_flag = 0;
    printf("ZM: v3 story, %ld bytes — starting.\n\n", sz);
    run();
    printf("\n\nZM: end of session.\n");
    free(mem);
    return 0;
}
