
#include "user_profile.h"
#include "pmm.h"
#include "fs.h"
#include "util.h"
#include <stdint.h>

static user_profile_t users[MAX_USERS];
static uint32_t user_count = 0;
static uint32_t current_user_id = 0;

// FS stores names uppercase; fs_find_child compares case-sensitively, so the
// on-disk name must be uppercased before lookup or it will never match.
static void make_profile_filename(char* out, size_t outsz, const char* username) {
    util_strlcpy(out, username, outsz);
    util_strlcat(out, ".CFG", outsz);
    for (char* p = out; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 'a' - 'A';
}

void user_profile_init(void) {
    util_memset(users, 0, sizeof(users));
    user_count = 0;
    current_user_id = 0;
    
    // Ensure USERS directory exists
    fs_node_t* root = fs_get_root();
    if (!root) return;
    
    fs_node_t* users_dir = fs_find_child(root, USERS_DIR_NAME);
    if (!users_dir) {
        users_dir = fs_create_dir(root, USERS_DIR_NAME);
    }
    
    // Load existing user profiles
    if (users_dir) {
        for (uint32_t i = 0; i < users_dir->child_count && user_count < MAX_USERS; i++) {
            fs_node_t* file = fs_get_node(users_dir->children[i]);
            if (file && file->type == FS_FILE && file->data && file->size >= sizeof(user_profile_t)) {
                user_profile_t profile;
                memcpy(&profile, file->data, sizeof(user_profile_t));
                if (profile.magic == USER_PROFILE_MAGIC && profile.version == USER_PROFILE_VERSION) {
                    memcpy(&users[user_count], &profile, sizeof(user_profile_t));
                    user_count++;
                }
            }
        }
    }
    
    // If no users exist, create a default admin user
    if (user_count == 0) {
        user_profile_create("admin", 1);
        current_user_id = users[0].user_id;
    }
}

uint32_t user_profile_create(const char* username, uint8_t is_admin) {
    if (!username || user_count >= MAX_USERS) return 0;
    // username + ".CFG" must fit FS_MAX_NAME (16) or the profile can never
    // be persisted.
    if (util_strlen(username) + 4 >= FS_MAX_NAME) return 0;
    
    // Check if username already exists
    for (uint32_t i = 0; i < user_count; i++) {
        if (util_strcmp(users[i].username, username) == 0) {
            return 0; // Username already exists
        }
    }
    
    user_profile_t* profile = &users[user_count];
    util_memset(profile, 0, sizeof(user_profile_t));
    
    profile->magic = USER_PROFILE_MAGIC;
    profile->version = USER_PROFILE_VERSION;
    util_strlcpy(profile->username, username, MAX_USERNAME_LEN);
    profile->user_id = user_count + 1;
    profile->is_admin = is_admin;
    profile->autosave_enabled = 1;
    
    // Default settings
    profile->mouse_speed = 8;
    profile->volume = 50;
    profile->selected_tab = 0;
    profile->startup_app = 0;
    profile->theme_color = 0x003366;
    profile->desktop_wallpaper = 0;
    // Default time settings (UTC+05:30, 12-hour format with AM/PM)
    profile->timezone_offset_minutes = 330;
    profile->time_format_24h = 0;
    
    // Save to filesystem
    fs_node_t* root = fs_get_root();
    if (!root) return 0;
    
    fs_node_t* users_dir = fs_find_child(root, USERS_DIR_NAME);
    if (!users_dir) {
        users_dir = fs_create_dir(root, USERS_DIR_NAME);
        if (!users_dir) return 0;
    }
    
    char filename[64];
    make_profile_filename(filename, sizeof(filename), username);

    fs_node_t* file = fs_create_file(users_dir, filename, sizeof(user_profile_t));
    if (!file || !file->data) return 0;
    
    util_memset(file->data, 0, file->allocated_size);
    memcpy(file->data, profile, sizeof(user_profile_t));
    file->size = sizeof(user_profile_t);
    fs_mark_dirty(file);
    fs_sync();
    
    user_count++;
    return profile->user_id;
}

user_profile_t* user_profile_get_current(void) {
    if (current_user_id == 0 || current_user_id > user_count) return 0;
    return &users[current_user_id - 1];
}

uint32_t user_profile_login(uint32_t user_id) {
    if (user_id == 0 || user_id > user_count) return 0;
    current_user_id = user_id;
    return user_id;
}

void user_profile_logout(void) {
    current_user_id = 0;
}

uint32_t user_profile_get_count(void) {
    return user_count;
}

void user_profile_list_users(void) {
    for (uint32_t i = 0; i < user_count; i++) {
        // Users can be listed via terminal or GUI
    }
}

void user_profile_save(void) {
    if (current_user_id == 0) return;
    
    user_profile_t* profile = &users[current_user_id - 1];
    
    fs_node_t* root = fs_get_root();
    if (!root) return;
    
    fs_node_t* users_dir = fs_find_child(root, USERS_DIR_NAME);
    if (!users_dir) return;
    
    char filename[64];
    make_profile_filename(filename, sizeof(filename), profile->username);

    fs_node_t* file = fs_find_child(users_dir, filename);
    if (!file) {
        file = fs_create_file(users_dir, filename, sizeof(user_profile_t));
    }
    
    if (!file || !file->data) return;
    
    util_memset(file->data, 0, file->allocated_size);
    memcpy(file->data, profile, sizeof(user_profile_t));
    file->size = sizeof(user_profile_t);
    fs_mark_dirty(file);
    fs_sync();
}

void user_profile_load_current(void) {
    // Current profile is already loaded in memory
    // This function can be used to reload from disk if needed
    if (current_user_id == 0) return;
    
    user_profile_t* profile = &users[current_user_id - 1];
    
    fs_node_t* root = fs_get_root();
    if (!root) return;
    
    fs_node_t* users_dir = fs_find_child(root, USERS_DIR_NAME);
    if (!users_dir) return;
    
    char filename[64];
    make_profile_filename(filename, sizeof(filename), profile->username);

    fs_node_t* file = fs_find_child(users_dir, filename);
    if (!file || !file->data || file->size < sizeof(user_profile_t)) return;
    
    user_profile_t loaded;
    memcpy(&loaded, file->data, sizeof(user_profile_t));
    if (loaded.magic == USER_PROFILE_MAGIC && loaded.version == USER_PROFILE_VERSION) {
        memcpy(profile, &loaded, sizeof(user_profile_t));
    }
}

uint32_t user_profile_get_settings(user_profile_t* profile) {
    if (!profile) return 0;
    user_profile_t* current = user_profile_get_current();
    if (!current) return 0;
    memcpy(profile, current, sizeof(user_profile_t));
    return 1;
}

void user_profile_set_settings(const user_profile_t* profile) {
    if (!profile) return;
    user_profile_t* current = user_profile_get_current();
    if (!current) return;
    
    // Preserve username, user_id, and admin flag
    char username[MAX_USERNAME_LEN];
    uint32_t user_id = current->user_id;
    uint8_t is_admin = current->is_admin;
    util_strlcpy(username, current->username, sizeof(username));
    
    memcpy(current, profile, sizeof(user_profile_t));
    util_strlcpy(current->username, username, MAX_USERNAME_LEN);
    current->user_id = user_id;
    current->is_admin = is_admin;
    
    user_profile_save();
}
