// modgemini.c - MicroPython `gemini` module: native windows, graphics,
// input events and PC speaker for Gemini OS.
//
//   import gemini
//   win = gemini.window(x, y, w, h, "title")   -> int handle (0 = failure)
//   gemini.pixel(win, x, y, color)             color = 0xRRGGBB
//   gemini.rect(win, x, y, w, h, color)
//   gemini.text(win, x, y, "str", color)
//   gemini.poll(win)  -> (type, d0, d1, d2) or None
//   gemini.beep(freq)                          freq 0 = silence
//   gemini.sleep(ms)
//   gemini.ticks()    -> pit ticks (~18.2 Hz)
//
// Event types: 1 = key (d0 = char), 2 = mouse click (d0 = x, d1 = y,
// d2 = button), 3 = resize (d0 = width, d1 = height).
#include <stdint.h>
#include "py/runtime.h"
#include "py/objtuple.h"
#include "py/mphal.h"
#include "gemkit.h"

static mp_obj_t gem_window(size_t n_args, const mp_obj_t *args) {
    mp_int_t x = mp_obj_get_int(args[0]);
    mp_int_t y = mp_obj_get_int(args[1]);
    mp_int_t w = mp_obj_get_int(args[2]);
    mp_int_t h = mp_obj_get_int(args[3]);
    const char *title = (n_args >= 5) ? mp_obj_str_get_str(args[4]) : "python";
    gk_win_t win = gk_win_create((int)x, (int)y, (int)w, (int)h, title);
    return mp_obj_new_int_from_uint((mp_uint_t)(uintptr_t)win);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gem_window_obj, 4, 5, gem_window);

static mp_obj_t gem_pixel(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    gk_set_pixel((gk_win_t)(uintptr_t)mp_obj_get_int(args[0]),
                 (int)mp_obj_get_int(args[1]), (int)mp_obj_get_int(args[2]),
                 (uint32_t)mp_obj_get_int(args[3]));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gem_pixel_obj, 4, 4, gem_pixel);

static mp_obj_t gem_rect(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    gk_fill_rect((gk_win_t)(uintptr_t)mp_obj_get_int(args[0]),
                 (int)mp_obj_get_int(args[1]), (int)mp_obj_get_int(args[2]),
                 (int)mp_obj_get_int(args[3]), (int)mp_obj_get_int(args[4]),
                 (uint32_t)mp_obj_get_int(args[5]));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gem_rect_obj, 6, 6, gem_rect);

static mp_obj_t gem_text(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    gk_draw_string((gk_win_t)(uintptr_t)mp_obj_get_int(args[0]),
                   (int)mp_obj_get_int(args[1]), (int)mp_obj_get_int(args[2]),
                   mp_obj_str_get_str(args[3]),
                   (uint32_t)mp_obj_get_int(args[4]));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gem_text_obj, 5, 5, gem_text);

static mp_obj_t gem_poll(mp_obj_t win_in) {
    gk_event_t ev;
    int r = gk_poll_event((gk_win_t)(uintptr_t)mp_obj_get_int(win_in), &ev);
    if (r != 1) {
        return mp_const_none;
    }
    mp_obj_tuple_t *t = MP_OBJ_TO_PTR(mp_obj_new_tuple(4, NULL));
    t->items[0] = mp_obj_new_int_from_uint(ev.type);
    t->items[1] = mp_obj_new_int_from_uint(ev.d0);
    t->items[2] = mp_obj_new_int_from_uint(ev.d1);
    t->items[3] = mp_obj_new_int_from_uint(ev.d2);
    return MP_OBJ_FROM_PTR(t);
}
static MP_DEFINE_CONST_FUN_OBJ_1(gem_poll_obj, gem_poll);

static mp_obj_t gem_beep(mp_obj_t freq_in) {
    mp_int_t f = mp_obj_get_int(freq_in);
    gk_beep(f > 0 ? (uint32_t)f : 0);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gem_beep_obj, gem_beep);

static mp_obj_t gem_sleep(mp_obj_t ms_in) {
    mp_int_t ms = mp_obj_get_int(ms_in);
    if (ms > 0) {
        mp_hal_delay_ms((mp_uint_t)ms);
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gem_sleep_obj, gem_sleep);

static mp_obj_t gem_ticks(void) {
    return mp_obj_new_int_from_uint(gk_ticks());
}
static MP_DEFINE_CONST_FUN_OBJ_0(gem_ticks_obj, gem_ticks);

static const mp_rom_map_elem_t gemini_module_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_gemini) },
    { MP_ROM_QSTR(MP_QSTR_window),   MP_ROM_PTR(&gem_window_obj) },
    { MP_ROM_QSTR(MP_QSTR_pixel),    MP_ROM_PTR(&gem_pixel_obj) },
    { MP_ROM_QSTR(MP_QSTR_rect),     MP_ROM_PTR(&gem_rect_obj) },
    { MP_ROM_QSTR(MP_QSTR_text),     MP_ROM_PTR(&gem_text_obj) },
    { MP_ROM_QSTR(MP_QSTR_poll),     MP_ROM_PTR(&gem_poll_obj) },
    { MP_ROM_QSTR(MP_QSTR_beep),     MP_ROM_PTR(&gem_beep_obj) },
    { MP_ROM_QSTR(MP_QSTR_sleep),    MP_ROM_PTR(&gem_sleep_obj) },
    { MP_ROM_QSTR(MP_QSTR_ticks),    MP_ROM_PTR(&gem_ticks_obj) },
    // event type constants
    { MP_ROM_QSTR(MP_QSTR_KEY),      MP_ROM_INT(GK_EVT_KEY) },
    { MP_ROM_QSTR(MP_QSTR_CLICK),    MP_ROM_INT(GK_EVT_MOUSE_CLICK) },
    { MP_ROM_QSTR(MP_QSTR_RESIZE),   MP_ROM_INT(GK_EVT_RESIZE) },
};
static MP_DEFINE_CONST_DICT(gemini_module_globals, gemini_module_globals_table);

const mp_obj_module_t mp_module_gemini = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&gemini_module_globals,
};

MP_REGISTER_MODULE(MP_QSTR_gemini, mp_module_gemini);
