#include <stdint.h>

// Use the basic feature level: floats, collections, string ops, io — a
// usable Python without the full desktop module set.
#define MICROPY_CONFIG_ROM_LEVEL (MICROPY_CONFIG_ROM_LEVEL_BASIC_FEATURES)

#define MICROPY_ENABLE_COMPILER     (1)
#define MICROPY_ENABLE_GC           (1)
#define MICROPY_HELPER_REPL         (1)
#define MICROPY_HELPER_LEXER_UNIX   (0)

// No frozen bytecode on this port.
#define MICROPY_MODULE_FROZEN_MPY   (0)

// setjmp-based NLR — our libc provides setjmp.h/setjmp.asm.
#define MICROPY_NLR_SETJMP          (1)

#define MICROPY_ALLOC_PATH_MAX      (128)
#define MICROPY_ALLOC_PARSE_CHUNK_INIT (16)

// GC heap — generous: user processes get a large sbrk arena.
#define MICROPY_HEAP_SIZE           (512 * 1024)

// REPL support
#define MICROPY_REPL_EVENT_DRIVEN   (0)
#define MICROPY_ENABLE_EXTERNAL_IMPORT (1)
#define MICROPY_HAS_FILE_READER     (1)

#define MICROPY_PY_SYS_PLATFORM     "gemini"

typedef intptr_t  mp_int_t;
typedef uintptr_t mp_uint_t;
typedef long      mp_off_t;

#define alloca(x) __builtin_alloca(x)

#define MICROPY_HW_BOARD_NAME "gemini"
#define MICROPY_HW_MCU_NAME   "i386-gemini"

#define MP_STATE_PORT MP_STATE_VM

