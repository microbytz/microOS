#ifndef DESKTOP_POLISH_H
#define DESKTOP_POLISH_H
#include <stdint.h>
typedef struct {
    uint32_t magic, accent, wallpaper, high_contrast, large_text, reduced_motion;
} desktop_preferences_t;
extern desktop_preferences_t desktop_preferences;
uint32_t desktop_accent(void);
void desktop_notify(const char *title, const char *message);
int desktop_global_key(char key);
void desktop_toggle_start(void);
void desktop_snap_focused(int kind);
void desktop_toggle_notifications(void);
int desktop_explorer_context(void);
#endif
