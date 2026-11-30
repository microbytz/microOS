#ifndef ELF_H
#define ELF_H

#include "fs.h"

// ELF32 i386 executable support (static ET_EXEC binaries).
int elf_is_valid_node(fs_node_t* file);
int elf_load(fs_node_t* file);   // returns pid or -1
int elf_load_args(fs_node_t* file, const char* argline);  // argv support
struct process;
// execve: replace cur's user image in place; 0 = frame repointed, <0 = errno.
int elf_execve(struct process* cur, fs_node_t* file, const char* const* argv,
               void* regs);

#endif
