#ifndef APP_STORE_H
#define APP_STORE_H
#include "gui.h"

#define WINDOW_TYPE_APP_STORE 19
#define STORE_CATALOG_CAPACITY 64
typedef struct {
    char name[32];
    char file[48];
    char description[96];
    unsigned category;
} store_entry_t;

extern store_entry_t store_catalog[STORE_CATALOG_CAPACITY];
extern unsigned store_catalog_count;
extern unsigned store_revision;
extern const char *store_status;
extern const char *const store_categories[5];

int store_refresh(void);
int store_install(const store_entry_t *entry);
int store_update(const store_entry_t *entry);
fs_node_t *store_directory(void);
fs_node_t *store_find_installed(const char *name);
void store_display_name(const fs_node_t *file, char *out, unsigned capacity);
int store_remove(fs_node_t *file);
void store_recover_updates(void);
int store_supported_file(const char *name);
void store_draw(window_t *window);
void store_key(window_t *window, char key);
void store_tick(void);
#endif
