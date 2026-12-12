// Gemini OS port of MicroPython — REPL + script execution.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>

#include "py/builtin.h"
#include "py/compile.h"
#include "py/runtime.h"
#include "py/repl.h"
#include "py/gc.h"
#include "py/mphal.h"
#include "py/stream.h"
#include "py/mperrno.h"
#include "shared/runtime/pyexec.h"

static char *stack_top;
// Heap is malloc'ed at runtime: a static array this size would be
// loaded as part of the ELF image for no benefit.
static char *heap;

// Execute a string of Python source, printing any uncaught exception.
static void do_str(const char *src) {
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        mp_lexer_t *lex = mp_lexer_new_from_str_len(MP_QSTR__lt_stdin_gt_, src, strlen(src), 0);
        qstr source_name = lex->source_name;
        mp_parse_tree_t parse_tree = mp_parse(lex, MP_PARSE_FILE_INPUT);
        mp_obj_t module_fun = mp_compile(&parse_tree, source_name, true);
        mp_call_function_0(module_fun);
        nlr_pop();
    } else {
        mp_obj_print_exception(&mp_plat_print, (mp_obj_t)nlr.ret_val);
    }
}

int main(int argc, char **argv) {
    int stack_dummy;
    stack_top = (char *)&stack_dummy;

    heap = malloc(MICROPY_HEAP_SIZE);
    if (!heap) {
        mp_hal_stdout_tx_strn("MPY: no heap\n", 13);
        return 1;
    }
    gc_init(heap, heap + MICROPY_HEAP_SIZE);
    mp_init();

    int rc = 0;
    int exit_code = 0;
    if (argc >= 3 && !strcmp(argv[1], "-e")) {
        // mpy -e "code..." — remaining args joined by spaces.
        static char code[2048];
        unsigned pos = 0;
        for (int i = 2; i < argc && pos < sizeof(code) - 2; i++) {
            for (const char *p = argv[i]; *p && pos < sizeof(code) - 2; p++)
                code[pos++] = *p;
            code[pos++] = ' ';
        }
        code[pos] = 0;
        do_str(code);
    } else if (argc >= 2) {
        // mpy file.py — execute a script. pyexec_file returns 1 on success,
        // 0 after an uncaught exception, or PYEXEC_FORCED_EXIT for SystemExit.
        rc = pyexec_file_if_exists(argv[1]);
        exit_code = (rc == 1 || rc == PYEXEC_FORCED_EXIT) ? 0 : 1;
    } else {
        static const char banner[] = "MicroPython on Gemini OS — Ctrl-D or exit() to quit\n";
        mp_hal_stdout_tx_strn(banner, strlen(banner));
        pyexec_friendly_repl();
    }

    mp_deinit();
    return exit_code;
}

void gc_collect(void) {
    void *dummy;
    gc_collect_start();
    gc_collect_root(&dummy, ((mp_uint_t)stack_top - (mp_uint_t)&dummy) / sizeof(mp_uint_t));
    gc_collect_end();
}

// Import: resolve modules/files through the real filesystem.
mp_lexer_t *mp_lexer_new_from_file(qstr filename) {
    const char *fn = qstr_str(filename);
    struct stat st;
    if (stat(fn, &st) != 0) {
        mp_raise_OSError(MP_ENOENT);
    }
    FILE *f = fopen(fn, "r");
    if (!f) {
        mp_raise_OSError(MP_ENOENT);
    }
    // Keep each file's backing store separate and let mp_reader_mem close
    // free it. A static buffer is both a 16 KiB script limit and incorrect
    // for nested imports, where an inner module would overwrite the outer one.
    size_t size = (size_t)st.st_size;
    char *buf = m_new(char, size + 1);
    size_t n = fread(buf, 1, size, f);
    fclose(f);
    buf[n] = 0;
    return mp_lexer_new_from_str_len(filename, buf, n, size + 1);
}

// ---- file object (fd-backed, stream protocol) ----
typedef struct {
    mp_obj_base_t base;
    int fd;
    int binary;
} mp_obj_gemini_file_t;

extern const mp_obj_type_t mp_type_gemini_file;

static void file_print(const mp_print_t *print, mp_obj_t self_in, mp_print_kind_t kind) {
    (void)kind;
    mp_obj_gemini_file_t *f = MP_OBJ_TO_PTR(self_in);
    mp_printf(print, "<file fd=%d>", f->fd);
}

static mp_uint_t file_stream_read(mp_obj_t obj, void *buf, mp_uint_t size, int *errcode) {
    mp_obj_gemini_file_t *f = MP_OBJ_TO_PTR(obj);
    if (f->fd < 0) { *errcode = MP_EBADF; return MP_STREAM_ERROR; }
    int n = read(f->fd, buf, size);
    if (n < 0) { *errcode = errno; return MP_STREAM_ERROR; }
    return (mp_uint_t)n;
}

static mp_uint_t file_stream_write(mp_obj_t obj, const void *buf, mp_uint_t size, int *errcode) {
    mp_obj_gemini_file_t *f = MP_OBJ_TO_PTR(obj);
    if (f->fd < 0) { *errcode = MP_EBADF; return MP_STREAM_ERROR; }
    int n = write(f->fd, (void*)buf, size);
    if (n < 0) { *errcode = errno; return MP_STREAM_ERROR; }
    return (mp_uint_t)n;
}

static mp_uint_t file_stream_ioctl(mp_obj_t obj, mp_uint_t request, uintptr_t arg, int *errcode) {
    mp_obj_gemini_file_t *f = MP_OBJ_TO_PTR(obj);
    switch (request) {
        case MP_STREAM_SEEK: {
            struct mp_stream_seek_t *s = (struct mp_stream_seek_t *)arg;
            int whence = (s->whence == MP_SEEK_SET) ? 0 :
                         (s->whence == MP_SEEK_CUR) ? 1 : 2;
            int off = lseek(f->fd, (int)s->offset, whence);
            if (off < 0) { *errcode = errno; return MP_STREAM_ERROR; }
            s->offset = off;
            return 0;
        }
        case MP_STREAM_FLUSH:
            return 0;
        case MP_STREAM_CLOSE:
            if (f->fd >= 0) { close(f->fd); f->fd = -1; }
            return 0;
        case MP_STREAM_GET_FILENO:
            return (mp_uint_t)f->fd;
        case MP_STREAM_POLL:
            return MP_STREAM_POLL_RD | MP_STREAM_POLL_WR;
    }
    *errcode = MP_EINVAL;
    return MP_STREAM_ERROR;
}

static const mp_stream_p_t file_stream_p = {
    .read = file_stream_read,
    .write = file_stream_write,
    .ioctl = file_stream_ioctl,
    .is_text = 1,
};

static const mp_rom_map_elem_t file_locals_dict_table[] = {
    { MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&mp_stream_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_read1), MP_ROM_PTR(&mp_stream_read1_obj) },
    { MP_ROM_QSTR(MP_QSTR_readinto), MP_ROM_PTR(&mp_stream_readinto_obj) },
    { MP_ROM_QSTR(MP_QSTR_readline), MP_ROM_PTR(&mp_stream_unbuffered_readline_obj) },
    { MP_ROM_QSTR(MP_QSTR_readlines), MP_ROM_PTR(&mp_stream_unbuffered_readlines_obj) },
    { MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&mp_stream_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_seek), MP_ROM_PTR(&mp_stream_seek_obj) },
    { MP_ROM_QSTR(MP_QSTR_tell), MP_ROM_PTR(&mp_stream_tell_obj) },
    { MP_ROM_QSTR(MP_QSTR_flush), MP_ROM_PTR(&mp_stream_flush_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&mp_stream_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___enter__), MP_ROM_PTR(&mp_identity_obj) },
    { MP_ROM_QSTR(MP_QSTR___exit__), MP_ROM_PTR(&mp_stream___exit___obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&mp_stream_close_obj) },
};
static MP_DEFINE_CONST_DICT(file_locals_dict, file_locals_dict_table);

MP_DEFINE_CONST_OBJ_TYPE(
    mp_type_gemini_file,
    MP_QSTR_file,
    MP_TYPE_FLAG_ITER_IS_ITERNEXT,
    print, file_print,
    protocol, &file_stream_p,
    locals_dict, &file_locals_dict,
    iter, mp_stream_unbuffered_iter
    );

// open(path, mode='r') — mode letters: r w a + b t.
mp_obj_t mp_builtin_open(size_t n_args, const mp_obj_t *args, mp_map_t *kwargs) {
    (void)kwargs;
    if (n_args < 1 || !mp_obj_is_str(args[0])) {
        mp_raise_TypeError(MP_ERROR_TEXT("path must be a string"));
    }
    const char *path = mp_obj_str_get_str(args[0]);
    const char *mode = (n_args >= 2 && mp_obj_is_str(args[1]))
                       ? mp_obj_str_get_str(args[1]) : "r";

    int flags = 0;
    int binary = 0;
    for (const char *m = mode; *m; m++) {
        switch (*m) {
            case 'r': flags |= O_RDONLY; break;
            case 'w': flags = O_WRONLY | O_CREAT | O_TRUNC; break;
            case 'a': flags = O_WRONLY | O_CREAT | O_APPEND; break;
            case '+': flags = O_RDWR | (flags & (O_CREAT | O_TRUNC | O_APPEND)); break;
            case 'b': binary = 1; break;
            case 't': break;
        }
    }

    int fd = open(path, flags);
    if (fd < 0) {
        mp_raise_OSError(errno);
    }
    mp_obj_gemini_file_t *o = mp_obj_malloc(mp_obj_gemini_file_t, &mp_type_gemini_file);
    o->fd = fd;
    o->binary = binary;
    return MP_OBJ_FROM_PTR(o);
}
MP_DEFINE_CONST_FUN_OBJ_KW(mp_builtin_open_obj, 0, mp_builtin_open);

mp_import_stat_t mp_import_stat(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        return MP_IMPORT_STAT_NO_EXIST;
    }
    if (st.st_mode & S_IFDIR) {
        return MP_IMPORT_STAT_DIR;
    }
    return MP_IMPORT_STAT_FILE;
}

void nlr_jump_fail(void *val) {
    mp_hal_stdout_tx_strn("MPY: uncaught NLR\n", 18);
    (void)val;
    for (;;) { }
}

void NORETURN __fatal_error(const char *msg) {
    printf("MPY fatal: %s\n", msg);
    for (;;) { }
}

#ifndef NDEBUG
void MP_WEAK __assert_func(const char *file, int line, const char *func, const char *expr) {
    printf("Assertion '%s' failed, at file %s:%d (%s)\n", expr, file, line, func);
    __fatal_error("assert");
}
#endif
