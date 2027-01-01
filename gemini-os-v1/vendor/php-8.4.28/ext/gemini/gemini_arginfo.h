/* Hand-written arginfo for the small Gemini extension. */

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_win_create, 0, 0, 5)
    ZEND_ARG_INFO(0, x)
    ZEND_ARG_INFO(0, y)
    ZEND_ARG_INFO(0, width)
    ZEND_ARG_INFO(0, height)
    ZEND_ARG_INFO(0, title)
ZEND_END_ARG_INFO()

#define arginfo_gemini_win_create_content arginfo_gemini_win_create

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_fill_rect, 0, 0, 6)
    ZEND_ARG_INFO(0, window)
    ZEND_ARG_INFO(0, x)
    ZEND_ARG_INFO(0, y)
    ZEND_ARG_INFO(0, width)
    ZEND_ARG_INFO(0, height)
    ZEND_ARG_INFO(0, color)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_draw_string, 0, 0, 5)
    ZEND_ARG_INFO(0, window)
    ZEND_ARG_INFO(0, x)
    ZEND_ARG_INFO(0, y)
    ZEND_ARG_INFO(0, text)
    ZEND_ARG_INFO(0, color)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_set_pixel, 0, 0, 4)
    ZEND_ARG_INFO(0, window)
    ZEND_ARG_INFO(0, x)
    ZEND_ARG_INFO(0, y)
    ZEND_ARG_INFO(0, color)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_blit, 0, 0, 6)
    ZEND_ARG_INFO(0, window)
    ZEND_ARG_INFO(0, x)
    ZEND_ARG_INFO(0, y)
    ZEND_ARG_INFO(0, width)
    ZEND_ARG_INFO(0, height)
    ZEND_ARG_INFO(0, pixels)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_read_pixels, 0, 0, 5)
    ZEND_ARG_INFO(0, window)
    ZEND_ARG_INFO(0, x)
    ZEND_ARG_INFO(0, y)
    ZEND_ARG_INFO(0, width)
    ZEND_ARG_INFO(0, height)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_poll_key, 0, 0, 0)
    ZEND_ARG_INFO(0, window)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_set_title, 0, 0, 2)
    ZEND_ARG_INFO(0, window)
    ZEND_ARG_INFO(0, title)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_window_state, 0, 0, 2)
    ZEND_ARG_INFO(0, window)
    ZEND_ARG_INFO(0, operation)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_beep, 0, 0, 1)
    ZEND_ARG_INFO(0, frequency)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_sleep_ms, 0, 0, 1)
    ZEND_ARG_INFO(0, milliseconds)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_ticks, 0, 0, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_ttf_init, 0, 0, 1)
    ZEND_ARG_INFO(0, bytes)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_ttf_free, 0, 0, 1)
    ZEND_ARG_INFO(0, handle)
ZEND_END_ARG_INFO()

#define arginfo_gemini_ttf_cache_clear arginfo_gemini_ticks

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_ttf_line_height, 0, 0, 2)
    ZEND_ARG_INFO(0, handle)
    ZEND_ARG_INFO(0, pixelHeight)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_ttf_measure, 0, 0, 3)
    ZEND_ARG_INFO(0, handle)
    ZEND_ARG_INFO(0, pixelHeight)
    ZEND_ARG_INFO(0, text)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(arginfo_gemini_ttf_draw, 0, 0, 9)
    ZEND_ARG_INFO(0, handle)
    ZEND_ARG_INFO(0, pixels)
    ZEND_ARG_INFO(0, width)
    ZEND_ARG_INFO(0, height)
    ZEND_ARG_INFO(0, x)
    ZEND_ARG_INFO(0, y)
    ZEND_ARG_INFO(0, pixelHeight)
    ZEND_ARG_INFO(0, text)
    ZEND_ARG_INFO(0, color)
ZEND_END_ARG_INFO()

ZEND_FUNCTION(gemini_win_create);
ZEND_FUNCTION(gemini_win_create_content);
ZEND_FUNCTION(gemini_fill_rect);
ZEND_FUNCTION(gemini_draw_string);
ZEND_FUNCTION(gemini_set_pixel);
ZEND_FUNCTION(gemini_blit);
ZEND_FUNCTION(gemini_read_pixels);
ZEND_FUNCTION(gemini_poll_key);
ZEND_FUNCTION(gemini_set_title);
ZEND_FUNCTION(gemini_window_state);
ZEND_FUNCTION(gemini_beep);
ZEND_FUNCTION(gemini_sleep_ms);
ZEND_FUNCTION(gemini_ticks);
ZEND_FUNCTION(gemini_ttf_init);
ZEND_FUNCTION(gemini_ttf_free);
ZEND_FUNCTION(gemini_ttf_line_height);
ZEND_FUNCTION(gemini_ttf_measure);
ZEND_FUNCTION(gemini_ttf_draw);
ZEND_FUNCTION(gemini_ttf_cache_clear);

static const zend_function_entry ext_functions[] = {
    ZEND_FE(gemini_win_create, arginfo_gemini_win_create)
    ZEND_FE(gemini_win_create_content, arginfo_gemini_win_create_content)
    ZEND_FE(gemini_fill_rect, arginfo_gemini_fill_rect)
    ZEND_FE(gemini_draw_string, arginfo_gemini_draw_string)
    ZEND_FE(gemini_set_pixel, arginfo_gemini_set_pixel)
    ZEND_FE(gemini_blit, arginfo_gemini_blit)
    ZEND_FE(gemini_read_pixels, arginfo_gemini_read_pixels)
    ZEND_FE(gemini_poll_key, arginfo_gemini_poll_key)
    ZEND_FE(gemini_set_title, arginfo_gemini_set_title)
    ZEND_FE(gemini_window_state, arginfo_gemini_window_state)
    ZEND_FE(gemini_beep, arginfo_gemini_beep)
    ZEND_FE(gemini_sleep_ms, arginfo_gemini_sleep_ms)
    ZEND_FE(gemini_ticks, arginfo_gemini_ticks)
    ZEND_FE(gemini_ttf_init, arginfo_gemini_ttf_init)
    ZEND_FE(gemini_ttf_free, arginfo_gemini_ttf_free)
    ZEND_FE(gemini_ttf_line_height, arginfo_gemini_ttf_line_height)
    ZEND_FE(gemini_ttf_measure, arginfo_gemini_ttf_measure)
    ZEND_FE(gemini_ttf_draw, arginfo_gemini_ttf_draw)
    ZEND_FE(gemini_ttf_cache_clear, arginfo_gemini_ttf_cache_clear)
    ZEND_FE_END
};
