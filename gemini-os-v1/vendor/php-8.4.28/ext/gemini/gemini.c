/* Gemini OS native GUI extension for the embedded PHP runtime. */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "php.h"
#include "php_gemini.h"
#include "gemini_arginfo.h"
#include "ext/standard/info.h"

#include "../../../../posix/gemkit.h"

static PHP_MINFO_FUNCTION(gemini);

zend_module_entry gemini_module_entry = {
    STANDARD_MODULE_HEADER,
    "gemini",
    ext_functions,
    NULL,
    NULL,
    NULL,
    NULL,
    PHP_MINFO(gemini),
    PHP_GEMINI_VERSION,
    STANDARD_MODULE_PROPERTIES
};

static PHP_MINFO_FUNCTION(gemini)
{
    php_info_print_table_start();
    php_info_print_table_row(2, "Gemini GUI functions", "enabled");
    php_info_print_table_end();
}

PHP_FUNCTION(gemini_win_create)
{
    zend_long x, y, width, height;
    zend_string *title;
    ZEND_PARSE_PARAMETERS_START(5, 5)
        Z_PARAM_LONG(x)
        Z_PARAM_LONG(y)
        Z_PARAM_LONG(width)
        Z_PARAM_LONG(height)
        Z_PARAM_STR(title)
    ZEND_PARSE_PARAMETERS_END();
    gk_win_t win = gk_win_create((int)x, (int)y, (int)width, (int)height, ZSTR_VAL(title));
    RETURN_LONG((zend_long)(intptr_t)win);
}

PHP_FUNCTION(gemini_win_create_content)
{
    zend_long x, y, width, height;
    zend_string *title;
    ZEND_PARSE_PARAMETERS_START(5, 5)
        Z_PARAM_LONG(x)
        Z_PARAM_LONG(y)
        Z_PARAM_LONG(width)
        Z_PARAM_LONG(height)
        Z_PARAM_STR(title)
    ZEND_PARSE_PARAMETERS_END();
    gk_win_t win = gk_win_create_content((int)x, (int)y, (int)width, (int)height, ZSTR_VAL(title));
    RETURN_LONG((zend_long)(intptr_t)win);
}

PHP_FUNCTION(gemini_fill_rect)
{
    zend_long win, x, y, width, height, color;
    ZEND_PARSE_PARAMETERS_START(6, 6)
        Z_PARAM_LONG(win)
        Z_PARAM_LONG(x)
        Z_PARAM_LONG(y)
        Z_PARAM_LONG(width)
        Z_PARAM_LONG(height)
        Z_PARAM_LONG(color)
    ZEND_PARSE_PARAMETERS_END();
    RETURN_LONG(gk_fill_rect((gk_win_t)(intptr_t)win, (int)x, (int)y,
        (uint32_t)width, (uint32_t)height, (uint32_t)color));
}

PHP_FUNCTION(gemini_draw_string)
{
    zend_long win, x, y, color;
    zend_string *text;
    ZEND_PARSE_PARAMETERS_START(5, 5)
        Z_PARAM_LONG(win)
        Z_PARAM_LONG(x)
        Z_PARAM_LONG(y)
        Z_PARAM_STR(text)
        Z_PARAM_LONG(color)
    ZEND_PARSE_PARAMETERS_END();
    RETURN_LONG(gk_draw_string((gk_win_t)(intptr_t)win, (int)x, (int)y,
        ZSTR_VAL(text), (uint32_t)color));
}

PHP_FUNCTION(gemini_set_pixel)
{
    zend_long win, x, y, color;
    ZEND_PARSE_PARAMETERS_START(4, 4)
        Z_PARAM_LONG(win)
        Z_PARAM_LONG(x)
        Z_PARAM_LONG(y)
        Z_PARAM_LONG(color)
    ZEND_PARSE_PARAMETERS_END();
    RETURN_LONG(gk_set_pixel((gk_win_t)(intptr_t)win, (int)x, (int)y, (uint32_t)color));
}

PHP_FUNCTION(gemini_blit)
{
    zend_long win, x, y, width, height;
    zval *pixels;
    ZEND_PARSE_PARAMETERS_START(6, 6)
        Z_PARAM_LONG(win)
        Z_PARAM_LONG(x)
        Z_PARAM_LONG(y)
        Z_PARAM_LONG(width)
        Z_PARAM_LONG(height)
        Z_PARAM_ARRAY(pixels)
    ZEND_PARSE_PARAMETERS_END();

    if (width <= 0 || height <= 0 || width > 0xFFFF || height > 0xFFFF ||
        (uint64_t)width > (uint64_t)GK_GUI_MAX_BLIT_PIXELS / (uint64_t)height) {
        RETURN_LONG(-GK_ERR_INVAL);
    }
    size_t count = (size_t)width * (size_t)height;
    if ((size_t)zend_hash_num_elements(Z_ARRVAL_P(pixels)) < count) {
        RETURN_LONG(-GK_ERR_INVAL);
    }
    uint32_t *buf = (uint32_t *)emalloc(count * sizeof(uint32_t));
    size_t index = 0;
    zval *value;
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(pixels), value) {
        if (index >= count) break;
        buf[index++] = (uint32_t)zval_get_long(value);
    } ZEND_HASH_FOREACH_END();
    int32_t rc = gk_blit((gk_win_t)(intptr_t)win, (int)x, (int)y,
        (uint32_t)width, (uint32_t)height, buf);
    efree(buf);
    RETURN_LONG(rc);
}

PHP_FUNCTION(gemini_read_pixels)
{
    zend_long win, x, y, width, height;
    ZEND_PARSE_PARAMETERS_START(5, 5)
        Z_PARAM_LONG(win)
        Z_PARAM_LONG(x)
        Z_PARAM_LONG(y)
        Z_PARAM_LONG(width)
        Z_PARAM_LONG(height)
    ZEND_PARSE_PARAMETERS_END();

    if (width <= 0 || height <= 0 || width > 0xFFFF || height > 0xFFFF ||
        (uint64_t)width > (uint64_t)GK_GUI_MAX_BLIT_PIXELS / (uint64_t)height) {
        RETURN_FALSE;
    }
    size_t count = (size_t)width * (size_t)height;
    uint32_t *buf = (uint32_t *)emalloc(count * sizeof(uint32_t));
    int32_t rc = gk_read_pixels((gk_win_t)(intptr_t)win, (int)x, (int)y,
        (uint32_t)width, (uint32_t)height, buf);
    if (rc < 0) {
        efree(buf);
        RETURN_FALSE;
    }
    array_init_size(return_value, (uint32_t)count);
    for (size_t i = 0; i < count; i++) {
        add_next_index_long(return_value, (zend_long)buf[i]);
    }
    efree(buf);
}

PHP_FUNCTION(gemini_poll_key)
{
    zend_long win = 0;
    ZEND_PARSE_PARAMETERS_START(0, 1)
        Z_PARAM_OPTIONAL
        Z_PARAM_LONG(win)
    ZEND_PARSE_PARAMETERS_END();
    gk_event_t ev;
    int32_t key = 0;
    while (gk_poll_event((gk_win_t)(intptr_t)win, &ev) == 1) {
        if (ev.type == GK_EVT_KEY && key == 0) key = (int32_t)ev.d0;
    }
    RETURN_LONG(key);
}

PHP_FUNCTION(gemini_set_title)
{
    zend_long win;
    zend_string *title;
    ZEND_PARSE_PARAMETERS_START(2, 2)
        Z_PARAM_LONG(win)
        Z_PARAM_STR(title)
    ZEND_PARSE_PARAMETERS_END();
    RETURN_LONG(gk_win_set_title((gk_win_t)(intptr_t)win, ZSTR_VAL(title)));
}

PHP_FUNCTION(gemini_window_state)
{
    zend_long win, operation;
    ZEND_PARSE_PARAMETERS_START(2, 2)
        Z_PARAM_LONG(win)
        Z_PARAM_LONG(operation)
    ZEND_PARSE_PARAMETERS_END();
    RETURN_LONG(gk_win_state((gk_win_t)(intptr_t)win, (uint32_t)operation));
}

PHP_FUNCTION(gemini_beep)
{
    zend_long frequency;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_LONG(frequency)
    ZEND_PARSE_PARAMETERS_END();
    RETURN_LONG(gk_beep((uint32_t)frequency));
}

PHP_FUNCTION(gemini_sleep_ms)
{
    zend_long milliseconds;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_LONG(milliseconds)
    ZEND_PARSE_PARAMETERS_END();
    gk_sleep_ms((uint32_t)milliseconds);
}

PHP_FUNCTION(gemini_ticks)
{
    ZEND_PARSE_PARAMETERS_NONE();
    RETURN_LONG((zend_long)gk_ticks());
}
