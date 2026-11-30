#ifndef USER_PROFILE_H
#define USER_PROFILE_H

#include <stdint.h>

#define MAX_USERS 8
#define MAX_USERNAME_LEN 32
#define USERS_DIR_NAME "USERS"

// User profile structure
typedef struct {
    uint32_t magic;
    uint32_t version;
    char username[MAX_USERNAME_LEN];
    uint32_t user_id;
    
    // User-specific settings
    int mouse_speed;
    int volume;
    int selected_tab;
    int startup_app;
    
    // Additional user preferences
    uint32_t theme_color;
    uint32_t desktop_wallpaper;
    // Time settings
    int timezone_offset_minutes; // minutes offset from UTC (e.g. +330 for IST)
    uint8_t time_format_24h; // 1 = 24-hour, 0 = 12-hour
    
    // Flags
    uint8_t is_admin;
    uint8_t autosave_enabled;
} user_profile_t;

#define USER_PROFILE_MAGIC 0x55535230
#define USER_PROFILE_VERSION 1

// Function declarations
void user_profile_init(void);
uint32_t user_profile_create(const char* username, uint8_t is_admin);
user_profile_t* user_profile_get_current(void);
uint32_t user_profile_login(uint32_t user_id);
void user_profile_logout(void);
uint32_t user_profile_get_count(void);
void user_profile_list_users(void);
void user_profile_save(void);
void user_profile_load_current(void);
uint32_t user_profile_get_settings(user_profile_t* profile);
void user_profile_set_settings(const user_profile_t* profile);

#endif
