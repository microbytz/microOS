/* config.c - static module inittab for Gemini CPython.
   Generated from the actual object symbols: everything compiled is
   importable. _imp is REQUIRED for bootstrap. */
#include "Python.h"
extern PyObject* _PyWarnings_Init(void);  /* _warnings module init (renamed, no PyInit_ symbol) */
extern PyObject* PyMarshal_Init(void);   /* marshal module init (renamed) */

extern PyObject* PyInit__abc(void);
extern PyObject* PyInit__ast(void);
extern PyObject* PyInit__bisect(void);
extern PyObject* PyInit__codecs(void);
extern PyObject* PyInit__collections(void);
extern PyObject* PyInit__contextvars(void);
extern PyObject* PyInit__csv(void);
extern PyObject* PyInit__functools(void);
extern PyObject* PyInit__heapq(void);
extern PyObject* PyInit__imp(void);
extern PyObject* PyInit__io(void);
extern PyObject* PyInit__json(void);
extern PyObject* PyInit__opcode(void);
extern PyObject* PyInit__operator(void);
extern PyObject* PyInit__pickle(void);
extern PyObject* PyInit__queue(void);
extern PyObject* PyInit__random(void);
extern PyObject* PyInit__sre(void);
extern PyObject* PyInit__stat(void);
extern PyObject* PyInit__statistics(void);
extern PyObject* PyInit__string(void);
extern PyObject* PyInit__struct(void);
extern PyObject* PyInit__symtable(void);
extern PyObject* PyInit__thread(void);
extern PyObject* PyInit__tokenize(void);
extern PyObject* PyInit__tracemalloc(void);
extern PyObject* PyInit__weakref(void);
extern PyObject* PyInit_array(void);
extern PyObject* PyInit_atexit(void);
extern PyObject* PyInit_binascii(void);
extern PyObject* PyInit_cmath(void);
extern PyObject* PyInit_errno(void);
extern PyObject* PyInit_faulthandler(void);
extern PyObject* PyInit_gc(void);
extern PyObject* PyInit_gemini(void);
extern PyObject* PyInit_itertools(void);
extern PyObject* PyInit_math(void);
extern PyObject* PyInit_posix(void);
extern PyObject* PyInit_time(void);

struct _inittab _PyImport_Inittab[] = {
    {"_abc", PyInit__abc},
    {"_ast", PyInit__ast},
    {"_bisect", PyInit__bisect},
    {"_codecs", PyInit__codecs},
    {"_collections", PyInit__collections},
    {"_contextvars", PyInit__contextvars},
    {"_csv", PyInit__csv},
    {"_functools", PyInit__functools},
    {"_heapq", PyInit__heapq},
    {"_imp", PyInit__imp},
    {"_io", PyInit__io},
    {"_json", PyInit__json},
    {"_opcode", PyInit__opcode},
    {"_operator", PyInit__operator},
    {"_pickle", PyInit__pickle},
    {"_queue", PyInit__queue},
    {"_random", PyInit__random},
    {"_sre", PyInit__sre},
    {"_stat", PyInit__stat},
    {"_statistics", PyInit__statistics},
    {"_string", PyInit__string},
    {"_struct", PyInit__struct},
    {"_symtable", PyInit__symtable},
    {"_thread", PyInit__thread},
    {"_tokenize", PyInit__tokenize},
    {"_tracemalloc", PyInit__tracemalloc},
    {"_weakref", PyInit__weakref},
    {"array", PyInit_array},
    {"atexit", PyInit_atexit},
    {"binascii", PyInit_binascii},
    {"cmath", PyInit_cmath},
    {"errno", PyInit_errno},
    {"faulthandler", PyInit_faulthandler},
    {"gc", PyInit_gc},
    {"gemini", PyInit_gemini},
    {"itertools", PyInit_itertools},
    {"math", PyInit_math},
    {"posix", PyInit_posix},
    {"time", PyInit_time},
    {"_warnings", _PyWarnings_Init},
    {"marshal", PyMarshal_Init},
    {0, 0}
};
