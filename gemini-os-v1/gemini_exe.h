#ifndef GEMINI_EXE_H
#define GEMINI_EXE_H

#include <stdint.h>
#include "fs.h"

#define GEMINI_EXE_MAGIC 0x47455845

typedef struct {
    uint32_t magic;
    uint32_t code_size;
    uint32_t entry_offset;
    uint32_t stack_size;
} gemini_exe_header_t;

int gemini_exe_load(fs_node_t* file);
int gemini_exe_load_args(fs_node_t* file, const char* argline);
int gemini_exe_is_valid(fs_node_t* file);

#endif
