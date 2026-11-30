#ifndef BROWSER_H
#define BROWSER_H

#include "gui.h"

void launch_browser(void);
void browser_draw(window_t* win);
int browser_handle_click(window_t* win, uint32_t rel_x, uint32_t rel_y);
int browser_handle_key(window_t* win, uint8_t scancode, char ascii);
void browser_on_destroy(window_t* win);
void browser_save_page(void* st);
void browser_input_char(window_t* win, char c);
void browser_tick(void);
void browser_js_selftest_begin(void);
void browser_js_selftest_tick(void);

#endif
