#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <stdint.h>
#include "isr.h"

void init_keyboard();
char keyboard_getchar();
int keyboard_has_char();

#endif

void kbd_push_char(char ch);
