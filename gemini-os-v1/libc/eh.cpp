// Minimal C++ exception runtime for Gemini OS (i386, DWARF-2 unwinding).
// Implements: __cxa_* throw/catch ABI, __gxx_personality_v0 stub,
// _Unwind_RaiseException/_Unwind_Resume, a compact .eh_frame/CFI unwinder,
// an LSDA decoder, and __cxxabiv1 typeinfo vtables for catch matching.
//
// Constraints: single-threaded apps, GCC i386 codegen, no forced unwind.
typedef unsigned int  u32;
typedef unsigned short u16;
typedef unsigned char  u8;
typedef int  i32;
typedef unsigned long long u64;

extern "C" {
void* malloc(unsigned);
void  free(void*);
int   strlen(const char*);
int   strcmp(const char*, const char*);
void* memcpy(void*, const void*, unsigned);
void* memset(void*, int, unsigned);
int   puts(const char*);
void  exit(int) __attribute__((noreturn));
}
extern "C" int printf(const char*, ...);
extern "C" void unwind_capture(u32* ctx);   // eh_support.asm
extern "C" void unwind_jump(u32* ctx);      // eh_support.asm

// ctx: regs[0..8] = eax ecx edx ebx esp ebp esi edi eip ; [9] scratch
#define REG_EAX 0
#define REG_EDX 2
#define REG_ESP 4
#define REG_EIP 8
#define NREGS   10

// ---------------- __cxa_exception / _Unwind_Exception ----------------
struct _Unwind_Exception {
    u64 exception_class;
    void (*exception_cleanup)(int, _Unwind_Exception*);
    u32 private_1, private_2;
};

struct __cxa_exception {
    void* exceptionType;
    void (*exceptionDestructor)(void*);
    void* unexpectedHandler;
    void* terminateHandler;
    __cxa_exception* nextException;
    int  handlerCount;
    int  handlerSwitchValue;
    const u8* actionRecord;
    const u8* languageSpecificData;
    void* catchTemp;
    void* adjustedPtr;
    _Unwind_Exception unwindHeader;
};

#define GCCXX_CLASS 0x474E5543432B2B00ULL   // "GNUCC++\0"

// ---------------- typeinfo: our vtables + do_catch ----------------
namespace std {
class type_info {
public:
    virtual ~type_info();
    const char* name() const { return n_; }
    bool operator==(const type_info& o) const { return strcmp(n_, o.n_) == 0; }
private:
    const char* n_;
};
type_info::~type_info() {}
}

namespace __cxxabiv1 {
// vtable slot order after the 2 header slots:
// ~type_info, ~type_info, __is_pointer_p, __is_function_p, __do_catch, __do_upcast
typedef std::type_info ti;

static bool ti_eq(const ti* a, const ti* b) {
    return a == b || strcmp(((const char**)a)[1], ((const char**)b)[1]) == 0;
}

extern "C" int class_ti_dtor(void*) { return 0; }
extern "C" int ti_is_pointer_p(const ti*)  { return 0; }
extern "C" int ti_is_function_p(const ti*) { return 0; }
extern "C" int ti_do_upcast_stub()         { return 0; }

// __do_catch semantics: called on the THROWN type's typeinfo; returns true
// if the thrown object is-a `target` (the catch type). *obj holds the thrown
// object pointer and is adjusted to the matched base subobject on success.
//
// __base_class_type_info offsets: offset_flags = (offset << 8) | flags,
// flags bit0 = virtual. For non-virtual bases the offset is a fixed byte
// offset; for virtual bases it's a NEGATIVE byte index into the object's
// vtable, whose entry holds the real vbase offset (vptr[-3] = first vbase).
static bool class_do_catch(const ti* self, const ti* target, void** obj, unsigned) {
    (void)obj;
    return ti_eq(self, target);
}
// __si_class_type_info: {vptr, name, const type_info* base}
// Single non-virtual inheritance — the direct base is always at offset 0.
static bool si_do_catch(const ti* self, const ti* target, void** obj, unsigned outer) {
    if (ti_eq(self, target)) return 1;
    if (outer >= 4) return 0;
    const ti* base = *(const ti* const*)((const char*)self + 2 * sizeof(void*));
    if (!base) return 0;
    void** vt = *(void***)base;
    typedef bool (*dc_t)(const ti*, const ti*, void**, unsigned);
    return ((dc_t)vt[4])(base, target, obj, outer + 1);
}
// __vmi_class_type_info: {vptr, name, flags, base_count, {base*, oflags}[]}
static bool vmi_do_catch(const ti* self, const ti* target, void** obj, unsigned outer) {
    if (ti_eq(self, target)) return 1;
    if (outer >= 4) return 0;
    const char* p = (const char*)self + 2 * sizeof(void*);
    unsigned count = *(const unsigned*)(p + 4);
    p += 8;
    typedef bool (*dc_t)(const ti*, const ti*, void**, unsigned);
    for (unsigned i = 0; i < count; i++, p += 8) {
        const ti* base = *(const ti* const*)p;
        i32 off = (*(const i32*)(p + 4)) >> 8;
        int is_virtual = (*(const i32*)(p + 4)) & 1;
        void* saved = obj ? *obj : 0;
        if (is_virtual) {
            // The stored "offset" is a negative byte index into the object's
            // vtable; the entry there holds the real vbase offset relative
            // to the vptr's position.
            const u8* vptr = saved ? *(const u8* const*)saved : 0;
            if (!vptr) continue;
            off = *(const i32*)(vptr + off);
        }
        if (obj) *obj = (u8*)saved + off;
        void** vt = *(void***)base;
        if (((dc_t)vt[4])(base, target, obj, outer + 1)) return 1;
        if (obj) *obj = saved;   // restore for the next base tried
    }
    return 0;
}

// asm() labels give us the exact mangled symbol names GCC references.
void* class_vt[] asm("__ZTVN10__cxxabiv117__class_type_infoE") = {
    0, 0, (void*)class_ti_dtor, (void*)class_ti_dtor,
    (void*)ti_is_pointer_p, (void*)ti_is_function_p,
    (void*)class_do_catch, (void*)ti_do_upcast_stub
};
void* si_vt[] asm("__ZTVN10__cxxabiv120__si_class_type_infoE") = {
    0, 0, (void*)class_ti_dtor, (void*)class_ti_dtor,
    (void*)ti_is_pointer_p, (void*)ti_is_function_p,
    (void*)si_do_catch, (void*)ti_do_upcast_stub
};
void* vmi_vt[] asm("__ZTVN10__cxxabiv121__vmi_class_type_infoE") = {
    0, 0, (void*)class_ti_dtor, (void*)class_ti_dtor,
    (void*)ti_is_pointer_p, (void*)ti_is_function_p,
    (void*)vmi_do_catch, (void*)ti_do_upcast_stub
};
// __pointer_type_info: {vptr, name, flags, const type_info* pointee}
// A pointer catch binds the pointer VALUE (the handler uses begin_catch's
// result directly as the caught pointer), so *obj is dereferenced from the
// exception slot to the stored pointer, then adjusted to the base subobject
// when matching through a hierarchy. catch(void*) matches any pointer.
extern void* ptr_vt[] asm("__ZTVN10__cxxabiv119__pointer_type_infoE");
static bool ti_is_ptr(const ti* t) {
    return *(void* const*)t == (void*)&ptr_vt[2];
}
static bool ptr_do_catch(const ti* self, const ti* target, void** obj, unsigned outer) {
    if (ti_eq(self, target)) {
        if (obj) *obj = *(void**)*obj;
        return 1;
    }
    if (outer >= 2 || !obj || !ti_is_ptr(target)) return 0;
    const ti* s_pt = *(const ti* const*)((const u8*)self + 12);
    const ti* t_pt = *(const ti* const*)((const u8*)target + 12);
    void* saved = *obj;
    *obj = *(void**)*obj;               // adjust the pointer value
    // catch(void*): pointee name "v" (void, fundamental typeinfo)
    const char* tname = ((const char* const*)t_pt)[1];
    if (tname && tname[0] == 'v' && !tname[1]) return 1;
    void** vt = *(void***)s_pt;
    typedef bool (*dc_t)(const ti*, const ti*, void**, unsigned);
    if (((dc_t)vt[4])(s_pt, t_pt, obj, outer + 1)) return 1;
    *obj = saved;
    return 0;
}

// asm() labels give us the exact mangled symbol names GCC references.
void* ptr_vt[] asm("__ZTVN10__cxxabiv119__pointer_type_infoE") = {
    0, 0, (void*)class_ti_dtor, (void*)class_ti_dtor,
    (void*)ti_is_pointer_p, (void*)ti_is_function_p,
    (void*)ptr_do_catch, (void*)ti_do_upcast_stub
};
void* fund_vt[] asm("__ZTVN10__cxxabiv123__fundamental_type_infoE") = {
    0, 0, (void*)class_ti_dtor, (void*)class_ti_dtor,
    (void*)ti_is_pointer_p, (void*)ti_is_function_p,
    (void*)class_do_catch, (void*)ti_do_upcast_stub
};

// Typeinfo objects for fundamental types GCC may throw/catch.
// Layout: {vptr (-> vtable+2 slots), name}
#define FUND_TI(sym, nm) \
    const void* ti_##nm[] asm(sym) = { (char*)fund_vt + 8, #nm }
FUND_TI("__ZTIi", i);
FUND_TI("__ZTIj", j);
FUND_TI("__ZTIc", c);
FUND_TI("__ZTIs", s);
FUND_TI("__ZTIl", l);
FUND_TI("__ZTIf", f);
FUND_TI("__ZTId", d);
FUND_TI("__ZTIb", b);
FUND_TI("__ZTIv", v);
// __pointer_type_info objects GCC references for pointer catches.
// Layout: {vptr (-> vtable+2 slots), name, flags, pointee ti}
const void* ti_Pv[] asm("__ZTIPv") = { (char*)ptr_vt + 8, "Pv", 0, ti_v };
}

static bool cxa_type_match(__cxa_exception* exc, const std::type_info* cti) {
    const std::type_info* thr = (const std::type_info*)exc->exceptionType;
    // __do_catch is invoked on the THROWN type's typeinfo — it walks that
    // hierarchy looking for the catch type.
    void** vt = *(void***)thr;
    typedef bool (*dc_t)(const std::type_info*, const std::type_info*, void**, unsigned);
    return ((dc_t)vt[4])(thr, cti, &exc->adjustedPtr, 0);
}

// ---------------- encoded-pointer / leb128 ----------------
// DW_EH_PE_* encodings we support
#define EH_omit    0xFF
#define EH_uleb128 0x01
#define EH_udata4  0x03
#define EH_sdata4  0x0B
#define EH_pcrel   0x10
#define EH_datarel 0x30
#define EH_indirect 0x80

static u32 rd_uleb(const u8*& p) {
    u32 r = 0; int s = 0;
    for (;;) { u8 b = *p++; r |= (u32)(b & 0x7f) << s; if (!(b & 0x80)) break; s += 7; }
    return r;
}
static i32 rd_sleb(const u8*& p) {
    i32 r = 0; int s = 0; u8 b;
    do { b = *p++; r |= (i32)(b & 0x7f) << s; s += 7; } while (b & 0x80);
    if (b & 0x40) r |= -((i32)1 << s);
    return r;
}
// Read an encoded pointer; p advanced; 'base' anchors pcrel fields.
static u32 rd_enc(const u8*& p, u8 enc, u32 indir_ok) {
    if (enc == EH_omit) return 0;
    u32 val = 0;
    u8 form = enc & 0x0F;
    if (form == EH_uleb128)   val = rd_uleb(p);
    else if (form == EH_udata4) { val = *(const u32*)p; p += 4; }
    else if (form == EH_sdata4) { val = (u32)(i32)*(const i32*)p; p += 4; }
    else return 0;
    if (enc & EH_pcrel) val += (u32)p - (form == EH_udata4 || form == EH_sdata4 ? 4 : 0);
    if (enc & EH_indirect) val = *(u32*)val;
    (void)indir_ok;
    return val;
}

// ---------------- .eh_frame parsing ----------------
extern "C" const u8 eh_frame_start[], eh_frame_end[];

struct CIE {
    u8 fde_enc, pers_enc, lsda_enc;
    u8 has_aug;
    i32 code_align, data_align;
    u32 ret_reg;
    u32 personality;
    const u8* cfi;
    u32 cfi_len;
};
struct FDE {
    u32 pc_begin, pc_end;
    const u8* cfi;
    u32 cfi_len;
    u32 lsda;
    CIE* cie;
};

static void parse_cie(const u8* rec, CIE* c) {
    memset(c, 0, sizeof(*c));
    const u8* p = rec + 8;              // skip len + cie_off(0)
    u8 version = *p++;
    (void)version;
    const u8* aug = p;
    while (*p++) ;                      // skip aug string
    c->code_align = (i32)rd_uleb(p);
    c->data_align = rd_sleb(p);
    c->ret_reg = rd_uleb(p);
    c->fde_enc = 0x03;                  // udata4 default
    c->lsda_enc = EH_omit;
    c->pers_enc = EH_omit;
    if (aug[0] == 'z') {
        c->has_aug = 1;
        u32 auglen = rd_uleb(p);
        const u8* ae = p + auglen;
        for (const u8* a = aug + 1; *a && p < ae; a++) {
            if (*a == 'R')      c->fde_enc = *p++;
            else if (*a == 'P') { c->pers_enc = *p++;
                                  c->personality = rd_enc(p, c->pers_enc, 1); }
            else if (*a == 'L') c->lsda_enc = *p++;
            else { /* unknown aug char — bail */ p = ae; break; }
        }
        p = ae;
    }
    c->cfi = p;
    c->cfi_len = (rec + 4 + *(const u32*)rec) - p;
}

static FDE g_fde;   // decoded current FDE
static bool find_fde(u32 pc) {
    const u8* p = eh_frame_start;
    while (p < eh_frame_end) {
        u32 len = *(const u32*)p;
        if (len < 8) break;
        u32 cie_off = *(const u32*)(p + 4);
        if (cie_off != 0) {
            // FDE
            const u8* cie_addr = (p + 4) - cie_off;
            static CIE c;
            parse_cie(cie_addr, &c);
            const u8* q = p + 8;
            u32 pc_begin = rd_enc(q, c.fde_enc, 0);
            u32 pc_range = rd_enc(q, c.fde_enc & 0x0F, 0);
            if (pc >= pc_begin && pc < pc_begin + pc_range) {
                g_fde.pc_begin = pc_begin;
                g_fde.pc_end = pc_begin + pc_range;
                if (c.has_aug) {
                    u32 alen = rd_uleb(q);
                    const u8* ae = q + alen;
                    g_fde.lsda = (c.lsda_enc != EH_omit)
                               ? rd_enc(q, c.lsda_enc, 0) : 0;
                    q = ae;
                } else g_fde.lsda = 0;
                g_fde.cfi = q;
                g_fde.cfi_len = (p + 4 + len) - q;
                g_fde.cie = (CIE*)0;   // unused

                return true;
            }
        }
        p += 4 + len;
    }
    return false;
}

// ---------------- DWARF CFI interpreter ----------------
// rule kinds
#define R_UNDEF 0
#define R_SAME  1
#define R_OFF   2     // value = *(cfa + off)
#define R_REG   3     // value = ctx[reg]
#define R_VOFF  4     // value = cfa + off
#define R_EXPR  5     // value = *(eval_expr(reg-ptr)) — DW_CFA_expression
#define R_VEXPR 6     // value = eval_expr(reg-ptr)   — DW_CFA_val_expression

struct Rule { u8 kind; i32 off; u32 reg; };
struct FrameState {
    Rule rules[9];
    u32 cfa_reg; i32 cfa_off;
    u32 cfa_expr_len;               // valid when cfa_reg == CFA_EXPR_REG
};

#define CFA_EXPR_REG 0xFFFFFFFFu   // cfa_reg sentinel: cfa = eval_expr(cfa_off ptr)

// Tiny DWARF-expression evaluator. Supports the ops GCC i386 emits for
// aligned-frame CFIs: literals, bregN, deref, plus_uconst, call_frame_cfa,
// const*, arithmetic, stack ops.
static bool eval_expr(const u8* p, const u8* end, const u32* ctx, u32 cfa, u32* result) {
    u32 st[8]; int sp = 0;
    while (p < end) {
        u8 op = *p++;
        if (op >= 0x30 && op <= 0x4F) { if (sp == 8) return false; st[sp++] = op - 0x30; }
        else if (op >= 0x70 && op <= 0x7F) { i32 o = (i32)rd_sleb(p);
            if (sp == 8) return false; st[sp++] = ctx[op - 0x70] + o; }
        else if (op == 0x06) { if (!sp) return false; st[sp-1] = *(u32*)st[sp-1]; }
        else if (op == 0x9C) { if (sp == 8) return false; st[sp++] = cfa; }
        else if (op == 0x23) { if (!sp) return false; st[sp-1] += rd_uleb(p); }
        else if (op == 0x08) { if (sp == 8) return false; st[sp++] = *p++; }
        else if (op == 0x09) { if (sp == 8) return false; st[sp++] = (u32)(i32)*(const char*)p++; }
        else if (op == 0x0A) { if (sp == 8) return false; st[sp++] = *(const unsigned short*)p; p += 2; }
        else if (op == 0x0B) { if (sp == 8) return false; st[sp++] = (u32)(i32)*(const short*)p; p += 2; }
        else if (op == 0x0C) { if (sp == 8) return false; st[sp++] = *(const u32*)p; p += 4; }
        else if (op == 0x0D) { if (sp == 8) return false; st[sp++] = *(const u32*)p; p += 4; }
        else if (op == 0x1C) { if (sp < 2) return false; st[sp-2] -= st[sp-1]; sp--; }
        else if (op == 0x1D) { if (sp < 2) return false; st[sp-2] *= st[sp-1]; sp--; }
        else if (op == 0x1F) { if (sp < 2) return false; st[sp-2] += st[sp-1]; sp--; }
        else if (op == 0x21) { if (sp < 2) return false; st[sp-2] &= st[sp-1]; sp--; }
        else if (op == 0x24) { if (sp < 2) return false; st[sp-2] <<= st[sp-1]; sp--; }
        else if (op == 0x25) { if (sp < 2) return false; st[sp-2] >>= st[sp-1]; sp--; }
        else if (op == 0x26) { if (sp < 2) return false; st[sp-2] = (u32)((i32)st[sp-2] >> st[sp-1]); sp--; }
        else if (op == 0x12) { if (!sp || sp == 8) return false; st[sp] = st[sp-1]; sp++; }
        else if (op == 0x19) { if (!sp) return false; sp--; }
        else if (op == 0x16) { if (sp < 2) return false; u32 t = st[sp-2]; st[sp-2] = st[sp-1]; st[sp-1] = t; }
        else if (op == 0x00) { }
        else return false;
    }
    if (sp != 1) return false;
    *result = st[0];
    return true;
}

static void run_cfi(const u8* p, const u8* end, FrameState* st,
                    u32 stop_loc, u32* loc, CIE* cie,
                    FrameState* saved, int* has_saved) {
    while (p < end && *loc <= stop_loc) {
        u8 op = *p++;
        if (op >= 0x40 && op < 0x80) {            // advance_loc
            *loc += (op & 0x3f) * cie->code_align;
        } else if (op >= 0x80 && op < 0xC0) {     // offset
            Rule* r = &st->rules[op & 0x3f];
            r->kind = R_OFF; r->off = (i32)(rd_uleb(p) * cie->data_align);
        } else if (op >= 0xC0) {                  // restore
            Rule* r = &st->rules[op & 0x3f];
            if (*has_saved) *r = saved->rules[op & 0x3f]; else r->kind = R_SAME;
        } else switch (op) {
        case 0x00: break;                          // nop
        case 0x01: p += 4; break;                  // set_loc (abs32)
        case 0x02: *loc += *p++ * cie->code_align; break;
        case 0x03: *loc += *(const u16*)p * cie->code_align; p += 2; break;
        case 0x04: *loc += *(const u32*)p * cie->code_align; p += 4; break;
        case 0x05: { u32 r = rd_uleb(p); st->rules[r].kind = R_OFF;
                     st->rules[r].off = (i32)(rd_uleb(p) * cie->data_align); break; }
        case 0x06: { u32 r = rd_uleb(p);
                     if (*has_saved) st->rules[r] = saved->rules[r];
                     else st->rules[r].kind = R_SAME; break; }
        case 0x07: st->rules[rd_uleb(p)].kind = R_UNDEF; break;
        case 0x08: st->rules[rd_uleb(p)].kind = R_SAME; break;
        case 0x09: { u32 r = rd_uleb(p); st->rules[r].kind = R_REG;
                     st->rules[r].reg = rd_uleb(p); break; }
        case 0x0A: if (saved) { *saved = *st; *has_saved = 1; } break;
        case 0x0B: if (*has_saved) *st = *saved; break;
        case 0x0C: st->cfa_reg = rd_uleb(p); st->cfa_off = (i32)rd_uleb(p); break;
        case 0x0D: st->cfa_reg = rd_uleb(p); break;
        case 0x0E: st->cfa_off = (i32)rd_uleb(p); break;
        case 0x0F: { u32 l = rd_uleb(p); st->cfa_reg = CFA_EXPR_REG;
                     st->cfa_off = (i32)(u32)p; st->cfa_expr_len = l; p += l; break; }
        case 0x10: { u32 r = rd_uleb(p); u32 l = rd_uleb(p);
                     if (r < 9) { st->rules[r].kind = R_EXPR;
                                  st->rules[r].off = (i32)(u32)p; st->rules[r].reg = l; }
                     p += l; break; }
        case 0x16: { u32 r = rd_uleb(p); u32 l = rd_uleb(p);
                     if (r < 9) { st->rules[r].kind = R_VEXPR;
                                  st->rules[r].off = (i32)(u32)p; st->rules[r].reg = l; }
                     p += l; break; }
        case 0x11: { u32 r = rd_uleb(p); st->rules[r].kind = R_OFF;
                     st->rules[r].off = (i32)(rd_sleb(p) * cie->data_align); break; }
        case 0x12: { u32 r = rd_uleb(p); i32 o = rd_sleb(p);
                     st->cfa_reg = r; st->cfa_off = (i32)(o * cie->data_align); break; }
        case 0x13: st->cfa_off = (i32)(rd_sleb(p) * cie->data_align); break;
        case 0x14: { u32 r = rd_uleb(p); st->rules[r].kind = R_VOFF;
                     st->rules[r].off = (i32)(rd_uleb(p) * cie->data_align); break; }
        case 0x2E: rd_uleb(p); break;              // GNU_args_size — cdecl: ignore
        case 0x2F: { u32 r = rd_uleb(p); st->rules[r].kind = R_OFF;
                     st->rules[r].off = -(i32)(rd_uleb(p) * cie->data_align); break; }
        default: return;                           // unknown op — stop
        }
    }
}

// Evaluate ctx → caller ctx; also yields the frame's CFA.
static bool unwind_frame(u32* ctx, u32* out, u32* out_cfa) {
    u32 pc = ctx[REG_EIP] - 1;
    if (!find_fde(pc)) return false;
    const u8* cie_addr = 0;
    // re-walk to get the CIE (find_fde stashes only FDE)
    const u8* p = eh_frame_start;
    while (p < eh_frame_end) {
        u32 len = *(const u32*)p;
        if (len < 8) break;
        if (*(const u32*)(p + 4) != 0) {
            const u8* ca = (p + 4) - *(const u32*)(p + 4);
            static CIE cc; parse_cie(ca, &cc);
            const u8* q = p + 8;
            u32 pb = rd_enc(q, cc.fde_enc, 0);
            u32 pr = rd_enc(q, cc.fde_enc & 0x0F, 0);
            if (pc >= pb && pc < pb + pr) { cie_addr = ca; break; }
        }
        p += 4 + len;
    }
    if (!cie_addr) return false;
    static CIE cie; parse_cie(cie_addr, &cie);

    FrameState st, saved; int has_saved = 0;
    memset(&st, 0, sizeof(st));
    for (int i = 0; i < 9; i++) st.rules[i].kind = R_SAME;
    st.cfa_reg = REG_ESP; st.cfa_off = 4;
    u32 loc = 0;
    run_cfi(cie.cfi, cie.cfi + cie.cfi_len, &st, 0xFFFFFFFFu, &loc, &cie, &saved, &has_saved);
    u32 rel = pc - g_fde.pc_begin;
    loc = 0;
    FrameState fsaved; int fhas = 0;
    run_cfi(g_fde.cfi, g_fde.cfi + g_fde.cfi_len, &st, rel, &loc, &cie, &fsaved, &fhas);


    u32 cfa;
    if (st.cfa_reg == CFA_EXPR_REG) {
        const u8* ep = (const u8*)(u32)st.cfa_off;
        if (!eval_expr(ep, ep + st.cfa_expr_len, ctx, 0, &cfa)) return false;
    } else cfa = ctx[st.cfa_reg] + (u32)st.cfa_off;
    // Guard: a miscomputed CFA must fail the unwind, not deref garbage.
    if (cfa < 0x1000 || cfa > 0x0C000000) {
        printf("unwind: bad cfa=0x%x pc=0x%x\n", cfa, pc);
        return false;
    }

    for (int r = 0; r < 8; r++) {
        Rule* ru = &st.rules[r];
        if (ru->kind == R_OFF)      out[r] = *(u32*)(cfa + ru->off);
        else if (ru->kind == R_REG) out[r] = ctx[ru->reg];
        else if (ru->kind == R_VOFF) out[r] = cfa + ru->off;
        else if (ru->kind == R_EXPR || ru->kind == R_VEXPR) {
            const u8* ep = (const u8*)(u32)ru->off;
            u32 v;
            if (!eval_expr(ep, ep + ru->reg, ctx, cfa, &v)) return false;
            out[r] = (ru->kind == R_EXPR) ? *(u32*)v : v;
        }
        else out[r] = ctx[r];                    // SAME / UNDEF → propagate
    }
    Rule* rr = &st.rules[cie.ret_reg];
    if (rr->kind == R_OFF)      out[REG_EIP] = *(u32*)(cfa + rr->off);
    else if (rr->kind == R_REG) out[REG_EIP] = ctx[rr->reg];
    else out[REG_EIP] = *(u32*)(cfa - 4);        // fallback
    out[REG_ESP] = cfa;
    *out_cfa = cfa;
    return true;
}

// ---------------- LSDA decode (personality work) ----------------
struct CatchInfo { u32 landing; int selector; bool is_catch; };

static bool lsda_match(__cxa_exception* exc, u32 pc, CatchInfo* out) {
    if (!g_fde.lsda) return false;
    const u8* p = (const u8*)g_fde.lsda;
    u8 lp_enc = *p++;
    u32 lp_base = g_fde.pc_begin;
    if (lp_enc != EH_omit) lp_base = rd_enc(p, lp_enc, 0);
    u8 tt_enc = *p++;
    const u8* tt_base = p;   // type table grows downward from tt_base
    if (tt_enc != EH_omit) { u32 tt_off = rd_uleb(p); tt_base = p + tt_off; }
    p++;                      // call_site_encoding (uleb128 � same decode either way)
    u32 cs_len = rd_uleb(p);
    const u8* cs = p;
    const u8* cs_end = p + cs_len;

    u32 rel = (pc - 1) - g_fde.pc_begin;
    while (cs < cs_end) {
        u32 cs_start = rd_uleb(cs);
        u32 cs_len2  = rd_uleb(cs);
        u32 landing  = rd_uleb(cs);
        u32 action   = rd_uleb(cs);
        if (rel >= cs_start && rel < cs_start + cs_len2) {
            if (!landing) return false;                    // no pad in range
            if (!action) {                                 // cleanup pad
                out->landing = lp_base + landing;
                out->selector = 0; out->is_catch = false;
                return true;
            }
            // action chain
            const u8* ap = cs_end + action - 1;
            for (;;) {
                i32 ttype_idx = rd_sleb(ap);
                const u8* disp_field = ap;   // ar_disp base
                i32 next = rd_sleb(ap);
                if (ttype_idx > 0 && tt_enc != EH_omit) {
                    const u8* ep = tt_base - ttype_idx * 4;
                    u32 ti = rd_enc(ep, tt_enc, 1);
                    if (!ti || cxa_type_match(exc, (const std::type_info*)ti)) {
                        out->landing = lp_base + landing;
                        out->selector = ttype_idx;
                        out->is_catch = true;
                        return true;
                    }
                }
                if (!next) break;
                ap = disp_field + next;
            }
            // actions existed but no catch matched � land sel=0 (cleanup pad)
            out->landing = lp_base + landing;
            out->selector = 0;
            out->is_catch = false;
            return true;
        }
    }
    return false;
}

// ---------------- unwinder ----------------
static u32 g_ctx[NREGS];
static u32 g_next[NREGS];
static __cxa_exception* g_exc;      // exception currently in flight
static __cxa_exception* g_caught;   // stack of caught-but-not-ended exceptions

extern "C" void _Unwind_Resume(_Unwind_Exception* ue);
static void unwind_loop(void) __attribute__((noreturn));
static void unwind_loop(void) {
    for (;;) {
        u32 cfa;

        if (!unwind_frame(g_ctx, g_next, &cfa)) {
            printf("unwind: no FDE for pc=%u\n", g_ctx[REG_EIP]);

            puts("unwind: no handler / no FDE — terminating");
            exit(1);
        }


        CatchInfo ci;
        if (lsda_match(g_exc, g_ctx[REG_EIP], &ci)) {
            // Install landing ctx: keep this frame's regs — g_ctx[REG_ESP]
            // is already the frame's live esp at the call site, which is
            // exactly what the landing pad expects (fixing it to cfa-N
            // would corrupt esp-relative locals in the handler).
            g_ctx[REG_EIP] = ci.landing;
            g_ctx[REG_EAX] = (u32)&g_exc->unwindHeader;
            g_ctx[REG_EDX] = (u32)ci.selector;

            unwind_jump(g_ctx);   // noreturn
        }
        memcpy(g_ctx, g_next, sizeof(g_ctx));
    }
}

extern "C" void _Unwind_RaiseException(_Unwind_Exception* ue) {
    g_exc = ( __cxa_exception*)((char*)ue - __builtin_offsetof(__cxa_exception, unwindHeader));
    unwind_capture(g_ctx);   // ctx of our caller's frame
    unwind_loop();           // noreturn
}
extern "C" void _Unwind_Resume(_Unwind_Exception* ue) {
    g_exc = (__cxa_exception*)((char*)ue - __builtin_offsetof(__cxa_exception, unwindHeader));
    unwind_capture(g_ctx);
    unwind_loop();
}

// ---------------- __cxa_* ABI ----------------
extern "C" void* __cxa_allocate_exception(unsigned sz) {
    __cxa_exception* e = (__cxa_exception*)malloc(sizeof(__cxa_exception) + sz);
    memset(e, 0, sizeof(*e));
    return (void*)(e + 1);
}
extern "C" void __cxa_free_exception(void* obj) {
    if (obj) free((char*)obj - sizeof(__cxa_exception));
}
extern "C" void __cxa_throw(void* obj, void* tinfo, void (*dest)(void*)) {
    __cxa_exception* e = (__cxa_exception*)((char*)obj - sizeof(__cxa_exception));
    e->exceptionType = tinfo;
    e->exceptionDestructor = dest;
    e->adjustedPtr = obj;           // do_catch may rewrite for base catches
    e->unwindHeader.exception_class = GCCXX_CLASS;
    _Unwind_RaiseException(&e->unwindHeader);
    // never returns
    puts("unwind: fell out of RaiseException");
    exit(1);
}
extern "C" void* __cxa_begin_catch(void* ue_) {
    _Unwind_Exception* ue = (_Unwind_Exception*)ue_;
    __cxa_exception* e = (__cxa_exception*)((char*)ue - __builtin_offsetof(__cxa_exception, unwindHeader));
    e->handlerCount++;
    // Push onto the caught stack — handles nested exceptions correctly
    // (a throw inside a handler, or the same exception re-caught after a
    // rethrow, each get their own stack slot).
    e->nextException = g_caught;
    g_caught = e;
    g_exc = e;
    // do_catch already set adjustedPtr for base-class catches; default is
    // the thrown object itself (set in __cxa_throw).
    return e->adjustedPtr ? e->adjustedPtr : (void*)(e + 1);
}
// GCC i386-mingw stores the raw *thiscall* destructor as exceptionDestructor
// (object expected in %ecx), while a portable runtime would call it cdecl.
// Satisfy both: ecx=obj AND obj on the stack — harmless either way.
static void call_exc_dtor(void (*dest)(void*), void* obj) {
    __asm__ volatile(
        "mov %0, %%ecx\n\t"
        "push %0\n\t"
        "call *%1\n\t"
        "add $4, %%esp"
        : : "r"(obj), "r"(dest)
        : "eax", "ecx", "edx", "memory");
}
extern "C" void __cxa_end_catch(void) {
    __cxa_exception* e = g_caught;
    if (!e) return;
    if (--e->handlerCount <= 0) {
        g_caught = e->nextException;   // pop
        void* obj = (void*)(e + 1);
        if (e->exceptionDestructor) call_exc_dtor(e->exceptionDestructor, obj);
        free(e);
    }
}
extern "C" void __cxa_rethrow(void) {
    // Resume unwinding the innermost caught exception.
    if (g_caught) _Unwind_Resume(&g_caught->unwindHeader);
    exit(1);
}

// The personality routine symbol that GCC's FDEs reference. Our unwinder
// drives the LSDA logic itself, so this is a compatibility stub.
extern "C" int __gxx_personality_v0(int, int, u64, void*, void*) {
    return 0;
}
