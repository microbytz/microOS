#include "gemini_exe.h"
#include "process.h"
#include "app_identity.h"
#include "fs.h"
#include "util.h"

#define GEMINI_EXE_MAGIC 0x47455845

// User code maps at 0x08000000 and the user stack starts at 0x08800000 —
// a binary may not grow past the stack base.
#define GEMINI_EXE_MAX_CODE (0x08800000 - 0x08000000)

static int exe_set_capabilities(int pid, fs_node_t* file) {
    if (pid > 0 && file && (file->permissions & FS_EMBEDDED)) {
        fs_node_t* apps = fs_find_child(fs_get_root(), "APPS");
        process_t* proc = process_find_by_pid((uint32_t)pid);
        if (proc && apps && fs_node_under(file, apps))
            proc->capabilities |= PROCESS_CAP_NETWORK | PROCESS_CAP_CONTROL;
    }
    return pid;
}

int gemini_exe_load_args(fs_node_t* file, const char* argline) {
    extern int elf_is_valid_node(fs_node_t*);
    extern int elf_load_args(fs_node_t*, const char*);
    extern uint32_t pmm_free_count(void);
    serial_write_string("SPAWN: free_pages=");
    serial_write_hex(pmm_free_count());
    serial_write_string("\r\n");
    if (elf_is_valid_node(file)) return exe_set_capabilities(elf_load_args(file, argline), file);  // ELF32

    if (!file || file->type != FS_FILE || !file->data || file->size < sizeof(gemini_exe_header_t)) {
        return -1;
    }

    gemini_exe_header_t* hdr = (gemini_exe_header_t*)file->data;
    if (hdr->magic != GEMINI_EXE_MAGIC) return -1;
    if (file->size < sizeof(gemini_exe_header_t) + hdr->code_size) return -1;
    if (hdr->code_size == 0 || hdr->code_size > GEMINI_EXE_MAX_CODE) return -1;
    if (hdr->entry_offset >= hdr->code_size) return -1;

    // Cap the declared stack before the pages computation — a hostile header
    // (stack_size near 4GB) would wrap the +4095 term to a tiny page count.
    uint32_t stack_size = hdr->stack_size;
    if (stack_size > 256 * 1024) stack_size = 256 * 1024;
    uint32_t stack_pages = (stack_size + 4095) / 4096;
    if (stack_pages == 0) stack_pages = 1;

    void* binary = (uint8_t*)file->data + sizeof(gemini_exe_header_t);
    uint32_t pid = process_create_user_ex(file->name, binary, hdr->code_size,
                                          hdr->entry_offset, stack_pages, 1);
    if (pid == 0) return -1;
    serial_write_string("GEMINI.EXE: launched pid=");
    serial_write_hex(pid);
    serial_write_string("\r\n");
    app_identity_set(process_find_by_pid(pid), file);
    return exe_set_capabilities((int)pid, file);
}

int gemini_exe_load(fs_node_t* file) {
    return gemini_exe_load_args(file, 0);
}

int gemini_exe_is_valid(fs_node_t* file) {
    extern int elf_is_valid_node(fs_node_t*);
    if (elf_is_valid_node(file)) return 1;   // ELF32 binaries are launchable
    if (!file || file->type != FS_FILE || !file->data || file->size < sizeof(gemini_exe_header_t)) {
        return 0;
    }
    gemini_exe_header_t* hdr = (gemini_exe_header_t*)file->data;
    if (hdr->magic != GEMINI_EXE_MAGIC) return 0;
    // Mirror the load-time checks so anything that passes validation can run.
    if (hdr->code_size == 0 || hdr->code_size > GEMINI_EXE_MAX_CODE) return 0;
    if (hdr->entry_offset >= hdr->code_size) return 0;
    if (file->size < sizeof(gemini_exe_header_t) + hdr->code_size) return 0;
    return 1;
}
