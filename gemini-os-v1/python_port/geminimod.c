/* geminimod.c - builtin 'gemini' module for CPython on Gemini OS.
   Same gemkit.h syscall surface as BASIC/MPY/C#/Java/TS:
   win_create/fill_rect/draw_string/set_pixel/poll_key/poll_event/
   beep/sleep_ms/ticks. ASCII-only. */
#include "Python.h"
#include "../posix/gemkit.h"

static PyObject* gem_win_create(PyObject* self, PyObject* args) {
    int x, y, w, h;
    const char* title;
    if (!PyArg_ParseTuple(args, "iiiis", &x, &y, &w, &h, &title))
        return NULL;
    gk_win_t win = gk_win_create(x, y, w, h, title);
    if (!win)
        Py_RETURN_NONE;
    return PyLong_FromVoidPtr((void*)win);
}

static PyObject* gem_fill_rect(PyObject* self, PyObject* args) {
    PyObject* wobj; int x, y, w, h; unsigned long color;
    if (!PyArg_ParseTuple(args, "Oiiiik", &wobj, &x, &y, &w, &h, &color))
        return NULL;
    gk_fill_rect(PyLong_AsVoidPtr(wobj), x, y, w, h, (uint32_t)color);
    Py_RETURN_NONE;
}

static PyObject* gem_draw_string(PyObject* self, PyObject* args) {
    PyObject* wobj; int x, y; const char* s; unsigned long color;
    if (!PyArg_ParseTuple(args, "Oiisk", &wobj, &x, &y, &s, &color))
        return NULL;
    gk_draw_string(PyLong_AsVoidPtr(wobj), x, y, s, (uint32_t)color);
    Py_RETURN_NONE;
}

static PyObject* gem_set_pixel(PyObject* self, PyObject* args) {
    PyObject* wobj; int x, y; unsigned long color;
    if (!PyArg_ParseTuple(args, "Oiiik", &wobj, &x, &y, &color))
        return NULL;
    gk_set_pixel(PyLong_AsVoidPtr(wobj), x, y, (uint32_t)color);
    Py_RETURN_NONE;
}

/* poll_key(win) -> key char code or 0 (non-blocking) */
static PyObject* gem_poll_key(PyObject* self, PyObject* args) {
    PyObject* wobj;
    if (!PyArg_ParseTuple(args, "O", &wobj))
        return NULL;
    gk_event_t ev;
    if (gk_poll_event(PyLong_AsVoidPtr(wobj), &ev) && ev.type == GK_EVT_KEY)
        return PyLong_FromUnsignedLong(ev.d0);
    return PyLong_FromLong(0);
}

/* poll_event(win) -> (type, d0, d1, d2) or None */
static PyObject* gem_poll_event(PyObject* self, PyObject* args) {
    PyObject* wobj;
    if (!PyArg_ParseTuple(args, "O", &wobj))
        return NULL;
    gk_event_t ev;
    if (!gk_poll_event(PyLong_AsVoidPtr(wobj), &ev) || ev.type == GK_EVT_NONE)
        Py_RETURN_NONE;
    return Py_BuildValue("(iiii)", (int)ev.type, (int)ev.d0, (int)ev.d1, (int)ev.d2);
}

static PyObject* gem_beep(PyObject* self, PyObject* args) {
    unsigned long freq;
    if (!PyArg_ParseTuple(args, "k", &freq))
        return NULL;
    gk_beep((uint32_t)freq);
    Py_RETURN_NONE;
}

static PyObject* gem_sleep_ms(PyObject* self, PyObject* args) {
    unsigned long ms;
    if (!PyArg_ParseTuple(args, "k", &ms))
        return NULL;
    gk_sleep_ms((uint32_t)ms);
    Py_RETURN_NONE;
}

static PyObject* gem_ticks(PyObject* self, PyObject* args) {
    (void)args;
    return PyLong_FromUnsignedLong(gk_ticks());
}

static PyMethodDef gemini_methods[] = {
    {"win_create",  gem_win_create,  METH_VARARGS, "win_create(x,y,w,h,title) -> handle"},
    {"fill_rect",   gem_fill_rect,   METH_VARARGS, "fill_rect(win,x,y,w,h,color)"},
    {"draw_string", gem_draw_string, METH_VARARGS, "draw_string(win,x,y,s,color)"},
    {"set_pixel",   gem_set_pixel,   METH_VARARGS, "set_pixel(win,x,y,color)"},
    {"poll_key",    gem_poll_key,    METH_VARARGS, "poll_key(win) -> char code or 0"},
    {"poll_event",  gem_poll_event,  METH_VARARGS, "poll_event(win) -> (type,d0,d1,d2) or None"},
    {"beep",        gem_beep,        METH_VARARGS, "beep(freq)"},
    {"sleep_ms",    gem_sleep_ms,    METH_VARARGS, "sleep_ms(ms)"},
    {"ticks",       gem_ticks,       METH_NOARGS,  "ticks() -> system tick counter"},
    {NULL, NULL, 0, NULL}
};

static struct PyModuleDef gemini_module = {
    PyModuleDef_HEAD_INIT, "gemini", "Gemini OS native GUI/input/sound",
    -1, gemini_methods, NULL, NULL, NULL, NULL
};

PyMODINIT_FUNC PyInit_gemini(void) {
    PyObject* m = PyModule_Create(&gemini_module);
    if (!m) return NULL;
    /* color constants mirror the other language bindings (BGR32) */
    PyModule_AddIntConstant(m, "BLACK",   0x000000);
    PyModule_AddIntConstant(m, "WHITE",   0xFFFFFF);
    PyModule_AddIntConstant(m, "RED",     0x0000FF);
    PyModule_AddIntConstant(m, "GREEN",   0x00FF00);
    PyModule_AddIntConstant(m, "BLUE",    0xFF0000);
    PyModule_AddIntConstant(m, "CYAN",    0xFFFF00);
    PyModule_AddIntConstant(m, "MAGENTA", 0xFF00FF);
    PyModule_AddIntConstant(m, "YELLOW",  0x00FFFF);
    PyModule_AddIntConstant(m, "GRAY",    0x808080);
    PyModule_AddIntConstant(m, "EVT_KEY",         GK_EVT_KEY);
    PyModule_AddIntConstant(m, "EVT_MOUSE_CLICK", GK_EVT_MOUSE_CLICK);
    PyModule_AddIntConstant(m, "EVT_RESIZE",      GK_EVT_RESIZE);
    return m;
}
