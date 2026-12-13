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

    status = PyConfig_SetBytesArgv(&config, argc, argv);
    if (PyStatus_Exception(status)) goto fail;

    status = Py_InitializeFromConfig(&config);
    if (PyStatus_Exception(status)) goto fail;
    PyConfig_Clear(&config);

    if (argc > 1) {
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

    /* no args: boot self-test */
    printf("PYTHON: cpython boot test\n");
    if (PyRun_SimpleString(
        "print('PYTHON: version ok')\n"
        "x = sum(i*i for i in range(10))\n"
        "print('PYTHON: genexp ok', x)\n"
        "try:\n"
        "    raise ValueError('boom')\n"
        "except ValueError as e:\n"
        "    print('PYTHON: exception ok', e)\n"
        "d = {'a': 1, 'b': 2}\n"
        "print('PYTHON: dict ok', sorted(d.items()))\n"
        "class Dog:\n"
        "    def speak(self): return 'woof'\n"
        "print('PYTHON: class ok', Dog().speak())\n"
        "import math\n"
        "print('PYTHON: math ok', math.gcd(12, 18))\n"
        "s = 'hello gemini'\n"
        "print('PYTHON: str ok', s.upper(), s.split())\n"
        "print('PYTHON: done')\n"
    ) != 0) {
        printf("PYTHON: boot test FAILED\n");
    }
    return Py_FinalizeEx() < 0 ? 120 : 0;

fail:
    printf("python init failed: %s\n", status.err_msg ? status.err_msg : "?");
    PyConfig_Clear(&config);
    return 1;
}
