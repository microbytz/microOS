#ifndef GEMINI_ON_DEVICE_DEBUG_H
#define GEMINI_ON_DEVICE_DEBUG_H
int gemini_debug_point(const char *name, int value, int line, int stop);
#define DEBUG_POINT(name, value) gemini_debug_point((name), (value), __LINE__, 0)
#define DEBUG_BREAK(name, value) gemini_debug_point((name), (value), __LINE__, 1)
#endif
