/* frozen.c - Gemini replacement for Python/frozen.c: marshal-based frozen
   modules (get_code NULL -> import.c unmarshal fallback). Minimal essential
   set: bootstrap importlib trio + abc/codecs/io for no-site startup. */
#include "Python.h"
#include "pycore_import.h"

#include "frozen_data.h"

static const struct _frozen bootstrap_modules[] = {
    {"_frozen_importlib", _Py_M___frozen_importlib,
        (int)sizeof(_Py_M___frozen_importlib), 0, NULL},
    {"_frozen_importlib_external", _Py_M___frozen_importlib_external,
        (int)sizeof(_Py_M___frozen_importlib_external), 0, NULL},
    {"zipimport", _Py_M__zipimport,
        (int)sizeof(_Py_M__zipimport), 0, NULL},
    {0, 0, 0}
};

static const struct _frozen stdlib_modules[] = {
#include "frozen_stdlib.inc"
    {0, 0, 0}
};

static const struct _frozen test_modules[] = {
    {0, 0, 0}
};

const struct _frozen *_PyImport_FrozenBootstrap = bootstrap_modules;
const struct _frozen *_PyImport_FrozenStdlib = stdlib_modules;
const struct _frozen *_PyImport_FrozenTest = test_modules;
const struct _frozen *PyImport_FrozenModules = NULL;

static const struct _module_alias aliases[] = {
    {"_frozen_importlib", "importlib._bootstrap"},
    {"_frozen_importlib_external", "importlib._bootstrap_external"},
    {0, 0}
};
const struct _module_alias *_PyImport_FrozenAliases = aliases;

/* deepfreeze hooks are empty without the deepfreeze mechanism */
int _Py_Deepfreeze_Init(void) { return 0; }
void _Py_Deepfreeze_Fini(void) {}
