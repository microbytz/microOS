/* pymain.c - PYTHON.ELF driver: real CPython on Gemini OS.
   Boot test mode when no args; REPL/script execution otherwise. */
#include "Python.h"
#include <stdio.h>
#include <string.h>

extern struct _inittab* PyImport_Inittab;  /* config.c extends frozen one */

/* config.c provides gemini-specific inittab additions via _PyImport_Inittab? —
   CPython uses PyImport_Inittab global; config.c defines it here. */

int main(int argc, char** argv) {
    /* wide argv is the modern API, but our wchar_t is 16-bit mingw-style
       while CPython internals expect their configured wchar — use the
       bytes-based config API instead */
    PyStatus status;
    PyConfig config;
    PyConfig_InitPythonConfig(&config);
    config.use_frozen_modules = 1;
    config.pathconfig_warnings = 0;
    config.isolated = 1;
    config.site_import = 0;
    config.buffered_stdio = 0;   /* unbuffered: boot markers survive crashes */

    status = PyConfig_SetBytesArgv(&config, argc, argv);
    if (PyStatus_Exception(status)) goto fail;

    status = Py_InitializeFromConfig(&config);
    if (PyStatus_Exception(status)) goto fail;
    PyConfig_Clear(&config);

    if (argc > 1 && strcmp(argv[1], "-t") != 0) {
        /* run script file */
        FILE* f = fopen(argv[1], "rb");
        if (!f) {
            printf("python: cannot open %s\n", argv[1]);
            return 1;
        }
        int rc = PyRun_AnyFileEx(f, argv[1], 1);
        if (rc != 0) {
            PyErr_Print();
        }
        return Py_FinalizeEx() < 0 ? 120 : (rc != 0);
    }

    if (argc <= 1) {
        /* interactive REPL on the console */
        printf("Python 3.11.9 (gemini os native port)\n");
        fflush(stdout);
        int rc = PyRun_InteractiveLoop(stdin, "<stdin>");
        Py_FinalizeEx();
        return rc;
    }

    /* -t: boot self-test — granular steps so a failure isolates exactly */
#define PYT(code, tag) do { \
        int r_ = PyRun_SimpleString(code); \
        printf("PYTHON: step %s rc=%d\n", tag, r_); fflush(stdout); \
        if (r_ != 0) { \
            PyObject* et = NULL; PyObject* ev = NULL; PyObject* etb = NULL; \
            PyErr_Fetch(&et, &ev, &etb); \
            PyObject* es = ev ? PyObject_Str(ev) : NULL; \
            printf("PYTHON: %s exc: %.120s\n", tag, \
                es ? PyUnicode_AsUTF8(es) : "?"); \
            fflush(stdout); \
            Py_XDECREF(et); Py_XDECREF(ev); Py_XDECREF(etb); Py_XDECREF(es); \
        } \
    } while (0)

    printf("PYTHON: cpython boot test\n");
    fflush(stdout);
    /* diagnose the stdout situation before anything else */
    {
        PyObject* so = PySys_GetObject("stdout");
        PyObject* se = PySys_GetObject("stderr");
        printf("PYTHON: sysout=%s syserr=%s\n",
            so ? (so == Py_None ? "NONE" : "obj") : "missing",
            se ? (se == Py_None ? "NONE" : "obj") : "missing");
        if (so && so != Py_None) {
            PyObject* tn = PyObject_Type(so);
            PyObject* ts = PyObject_Str((PyObject*)Py_TYPE(so));
            printf("PYTHON: sysout type %s\n", ts ? PyUnicode_AsUTF8(ts) : "?");
        }
        fflush(stdout);
    }
    PYT("print('PYTHON: print ok', flush=True)", "print");
    /* frozen-table forensics: which modules does the lookup even see? */
    PYT("import _imp\n"
        "import sys\n"
        "print('PYTHON: metapath', [type(x).__name__ for x in sys.meta_path], flush=True)\n"
        "print('PYTHON: syspath', sys.path, flush=True)\n"
        "for m in ['io','os','json','re','enum','collections','random','string','encodings']:\n"
        "    print('PYTHON: isfrozen', m, _imp.is_frozen(m), flush=True)", "frzprobe");
    PYT("for m in ['json','re','enum','collections','random','string']:\n"
        "    try:\n"
        "        __import__(m)\n"
        "        print('PYTHON: import', m, 'OK', flush=True)\n"
        "    except Exception as e:\n"
        "        print('PYTHON: import', m, 'FAIL', type(e).__name__, e, flush=True)", "impprobe");
    PYT("import _io\n"
        "f = _io.FileIO(1, 'w', closefd=False)\n"
        "f.write(b'PYTHON: raw fd1 write ok\\n')", "rawfd");
    PYT("import gemini\n"
        "print('PYTHON: gemini module ok', gemini.ticks() >= 0, flush=True)", "gemmod");
    PYT("w = gemini.win_create(300, 220, 260, 130, 'cpython')\n"
        "print('PYTHON: win handle', w, flush=True)\n"
        "gemini.fill_rect(w, 0, 0, 260, 130, gemini.BLUE)\n"
        "gemini.draw_string(w, 20, 30, 'cpython window!', gemini.WHITE)\n"
        "gemini.set_pixel(w, 10, 10, gemini.RED)\n"
        "gemini.beep(880)\n"
        "print('PYTHON: gemini gfx ok', flush=True)", "gemgfx");
    PYT("x = sum(i*i for i in range(10))\nprint('PYTHON: genexp ok', x, flush=True)", "genexp");
    PYT("try:\n"
        "    raise ValueError('boom')\n"
        "except ValueError as e:\n"
        "    print('PYTHON: exception ok', e, flush=True)\n", "exc");
    PYT("d = {'a': 1, 'b': 2}\nprint('PYTHON: dict ok', sorted(d.items()), flush=True)", "dict");
    PYT("class Dog:\n"
        "    def speak(self): return 'woof'\n"
        "print('PYTHON: class ok', Dog().speak(), flush=True)\n", "class");
    PYT("import math\nprint('PYTHON: math ok', math.gcd(12, 18), flush=True)", "math");
    PYT("s = 'hello gemini'\nprint('PYTHON: str ok', s.upper(), s.split(), flush=True)", "str");
    PYT("print('PYTHON: done', flush=True)", "final");
    printf("PYTHON: all steps issued\n");
    fflush(stdout);
    return Py_FinalizeEx() < 0 ? 120 : 0;

fail:
    printf("python init failed: %s\n", status.err_msg ? status.err_msg : "?");
    PyConfig_Clear(&config);
    return 1;
}
