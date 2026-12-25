// ELF32 executable loader for ring-3 processes (POSIX apps).
// Parses ELF32 headers, maps PT_LOAD segments at their declared vaddrs,
// zero-fills BSS, and hands off to process_create_user_segments which builds
// the standard initial stack (argc/argv/envp/auxv).

#include "elf.h"
#include "fs.h"
#include "process.h"
#include "app_identity.h"
#include "util.h"

#define ELF_MAGIC      0x464C457F   // 0x7F 'E' 'L' 'F'
#define ELFCLASS32     1
#define ELFDATA2LSB    1
#define ET_EXEC        2
#define EM_386         3
#define PT_LOAD        1

// User-space layout: segments may occupy [USER_BASE, USER_STACK).
#define USER_BASE_ADDR  0x08000000u
#define USER_STACK_ADDR 0x08800000u
#define ELF_MAX_SEGS    8
#define ELF_STACK_PAGES 64            // 256KB user stack for POSIX apps
#define ELF_STACK_PAGES_MRB 256       // 1MB — mruby's parser/codegen recurses deep

typedef struct {
    uint8_t  ident[16];
    uint16_t type, machine;
    uint32_t version, entry, phoff, shoff, flags;
    uint16_t ehsize, phentsize, phnum;
    uint16_t shentsize, shnum, shstrndx;
} __attribute__((packed)) elf32_ehdr_t;

typedef struct {
    uint32_t type, offset, vaddr, paddr, filesz, memsz, flags, align;
} __attribute__((packed)) elf32_phdr_t;

static const elf32_ehdr_t* elf_header(const void* data, uint32_t size) {
    if (!data || size < sizeof(elf32_ehdr_t)) return 0;
    const elf32_ehdr_t* h = (const elf32_ehdr_t*)data;
    uint32_t magic = h->ident[0] | (h->ident[1] << 8) | (h->ident[2] << 16) | (h->ident[3] << 24);
    if (magic != ELF_MAGIC) return 0;
    if (h->ident[4] != ELFCLASS32 || h->ident[5] != ELFDATA2LSB) return 0;
    if (h->type != ET_EXEC || h->machine != EM_386) return 0;
    // objcopy-synthesized ELFs carry one phdr per source section (many empty).
    if (h->phnum == 0 || h->phnum > 128) return 0;
    if (h->phentsize < sizeof(elf32_phdr_t)) return 0;
    if (h->phentsize > 1024) return 0;                     // sanity
    // Overflow-safe: phdr table must fit inside the file.
    if (h->phoff > size || (uint32_t)h->phnum * h->phentsize > size - h->phoff)
        return 0;
    return h;
}

int elf_is_valid_node(fs_node_t* file) {
    if (!file || file->type != FS_FILE || !file->data) return 0;
    return elf_header(file->data, file->size) != 0;
}

// Parse an ELF image: collect PT_LOAD segments with bounds checks and
// classify the binary (Linux GNU phdrs, PT_INTERP). Returns the entry VA
// or 0 on rejection. *aux gets phdr-table info for the Linux auxv.
static uint32_t elf_parse(fs_node_t* file, user_seg_t* segs, uint32_t* nsegs_out,
                          int* is_linux_out, int* needs_interp_out,
                          linux_aux_t* aux) {
    const elf32_ehdr_t* eh = elf_header(file->data, file->size);
    if (!eh) return 0;
    uint32_t nsegs = 0;
    const uint8_t* base = (const uint8_t*)file->data;
    int is_linux = 0;
    int needs_interp = 0;

    for (uint32_t i = 0; i < eh->phnum; i++) {
        const elf32_phdr_t* ph = (const elf32_phdr_t*)(base + eh->phoff + i * eh->phentsize);
        // GNU program headers mark a real Linux toolchain binary; objcopy-
        // synthesized Gemini ELFs only ever carry PT_LOAD sections.
        if (ph->type == 3) { is_linux = 1; needs_interp = 1; }   // PT_INTERP
        if (ph->type == 2 ||
            (ph->type >= 0x6474e550u && ph->type <= 0x6474e555u)) is_linux = 1;
        if (ph->type != PT_LOAD || ph->memsz == 0) continue;
        if (nsegs >= ELF_MAX_SEGS) return 0;
        if (ph->filesz > ph->memsz) return 0;
        // Overflow-safe file bounds: offset/filesz can wrap u32.
        if (ph->offset > file->size || ph->filesz > file->size - ph->offset)
            return 0;
        // Segments must land inside the user image region (below the stack).
        if (ph->vaddr < USER_BASE_ADDR || ph->vaddr >= USER_STACK_ADDR) return 0;
        if (ph->memsz > USER_STACK_ADDR - ph->vaddr)
            return 0;

        segs[nsegs].vaddr  = ph->vaddr;
        segs[nsegs].data   = base + ph->offset;
        segs[nsegs].filesz = ph->filesz;
        segs[nsegs].memsz  = ph->memsz;
        segs[nsegs].writable = (ph->flags & 2u) != 0; // ELF PF_W
        nsegs++;
    }
    if (nsegs == 0) return 0;
    if (eh->entry < USER_BASE_ADDR || eh->entry >= USER_STACK_ADDR) return 0;
    // The entry point must lie inside a mapped PT_LOAD range — an entry in
    // an unmapped gap is a guaranteed fault on first instruction.
    int entry_mapped = 0;
    for (uint32_t i = 0; i < nsegs; i++) {
        if (eh->entry >= segs[i].vaddr && eh->entry < segs[i].vaddr + segs[i].memsz) {
            entry_mapped = 1;
            break;
        }
    }
    if (!entry_mapped) return 0;

    *nsegs_out = nsegs;
    *is_linux_out = is_linux;
    *needs_interp_out = needs_interp;
    if (aux) {
        aux->phdrs = base + eh->phoff;
        aux->phnum = eh->phnum;
        aux->phentsize = eh->phentsize;
    }
    return eh->entry;
}

int elf_load_args(fs_node_t* file, const char* argline) {
    if (!file || file->type != FS_FILE || !file->data) return -1;
    user_seg_t segs[ELF_MAX_SEGS];
    uint32_t nsegs = 0;
    int is_linux = 0, needs_interp = 0;
    linux_aux_t aux;
    uint32_t entry = elf_parse(file, segs, &nsegs, &is_linux, &needs_interp, &aux);
    if (!entry) return -1;

    // Dynamically-linked Linux binaries need an ELF interpreter we don't
    // have — only static binaries are supported.
    if (needs_interp) {
        serial_write_string("ELF: dynamic Linux binary (PT_INTERP) unsupported\r\n");
        return -1;
    }

    // argv[0] = app name, then whitespace-split args from argline. Linux
    // follows execve semantics instead: the first argline token IS argv[0]
    // (busybox dispatches on basename(argv[0]), so "busybox echo x" must not
    // get the file name pushed ahead of it). Empty argline → argv[0]=name.
    char argbuf[256];
    const char* argv_v[24];              // 23 args max + NULL terminator
    int argc_v = 0;
    int linux_argv0 = 0;
    if (is_linux && argline) {
        while (*argline == ' ') argline++;
        if (*argline) linux_argv0 = 1;
    }
    if (!linux_argv0) argv_v[argc_v++] = file->name;
    if (argline) {
        uint32_t bi = 0;
        while (*argline && bi < sizeof(argbuf) - 1 && argc_v < 23) {
            while (*argline == ' ') argline++;
            if (!*argline) break;
            argv_v[argc_v++] = argbuf + bi;
            while (*argline && *argline != ' ' && bi < sizeof(argbuf) - 1)
                argbuf[bi++] = *argline++;
            argbuf[bi++] = 0;
        }
        if (bi < sizeof(argbuf)) argbuf[bi] = 0;   // bi may already be == sizeof
    }
    argv_v[argc_v] = 0;
    // The inline TERMCAP entry matches the desktop console's ANSI subset:
    // le=backspace, nd/up/down = CSI C/A/B, ce = CSI K, cl/ho home + CSI 2J,
    // cm = row;col H. No insert/delete-char caps — readline falls back to
    // reprinting the line tail, which the console renders fine. Entry name
    // matches TERM so vendor termcap.c uses it without any /etc/termcap file.
    static const char* envp[] = {
        "HOME=/APPDATA", "PATH=/APPS", "TERM=gemini",
        "PS1=gemini-os# ",
        "TERMCAP=gemini|gemini console:am:co#80:li#24:"
        "cr=^M:le=^H:nd=\E[C:up=\E[A:do=\E[B:"
        "ce=\E[K:cl=\E[H\E[2J:ho=\E[H:cm=\E[%i%d;%dH:",
        0
    };

    // mruby's recursive parser/codegen blows the default 256KB stack while
    // loading mrblib; give it (and future deep-recursion runtimes) more.
    uint32_t stack_pages = ELF_STACK_PAGES;
    if (!util_strcmp(file->name, "MRUBY.ELF")) stack_pages = ELF_STACK_PAGES_MRB;
    uint32_t pid = process_create_user_segments_ex(file->name, segs, nsegs, entry,
                                                   stack_pages, 1, argv_v, envp,
                                                   is_linux ? &aux : NULL);
    if (!pid) return -1;
    app_identity_set(process_find_by_pid(pid), file);

    serial_write_string("ELF: launched ");
    serial_write_string(file->name);
    serial_write_string(" pid=");
    serial_write_hex(pid);
    serial_write_string("\r\n");
    return (int)pid;
}

int elf_load(fs_node_t* file) {
    return elf_load_args(file, 0);
}

// execve(): replace the CURRENT process's user image with a new ELF.
// argv_v is a NULL-terminated user argv already copied to kernel buffers.
// On success regs is repointed at the new entry/stack and 0 is returned;
// the caller resumes the frame and lands in the new program. On parse
// failure returns a negative errno; on image-rebuild failure the caller's
// address space is already gone so the process is killed.
int elf_execve(process_t* cur, fs_node_t* file, const char* const* argv_v,
               void* regs_) {
    registers_t* regs = (registers_t*)regs_;
    if (!cur || !file || file->type != FS_FILE || !file->data) return -2;   // ENOENT
    user_seg_t segs[ELF_MAX_SEGS];
    uint32_t nsegs = 0;
    int is_linux = 0, needs_interp = 0;
    linux_aux_t aux;
    uint32_t entry = elf_parse(file, segs, &nsegs, &is_linux, &needs_interp, &aux);
    if (!entry) return -2;
    if (needs_interp) return -8;                          // ENOEXEC
    static const char* envp[] = {
        "HOME=/APPDATA", "PATH=/APPS", "TERM=gemini",
        "PS1=gemini-os# ",
        "TERMCAP=gemini|gemini console:am:co#80:li#24:"
        "cr=^M:le=^H:nd=\E[C:up=\E[A:do=\E[B:"
        "ce=\E[K:cl=\E[H\E[2J:ho=\E[H:cm=\E[%i%d;%dH:",
        0
    };
    cur->capabilities = 0;
    uint32_t sp = process_exec_replace(cur, segs, nsegs, entry,
                                       ELF_STACK_PAGES, argv_v, envp,
                                       is_linux ? &aux : NULL, file->name);
    if (!sp) {                                            // image destroyed
        cur->exit_code = -1;
        process_kill_current();
        return 0;
    }
    cur->is_linux = is_linux;
    app_identity_set(cur, file);
    // Repoint the saved frame at the fresh image: iret lands at entry with
    // the new stack. EFLAGS keeps IF; segment selectors are unchanged.
    regs->eip = entry;
    regs->useresp = sp;
    regs->ebp = 0;
    regs->eax = 0;
    regs->ebx = 0;
    regs->ecx = 0;
    regs->edx = 0;
    regs->esi = 0;
    regs->edi = 0;
    serial_write_string("ELF: execve -> ");
    serial_write_string(file->name);
    serial_write_string("\r\n");
    return 0;
}
