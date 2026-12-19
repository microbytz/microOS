#ifndef GEMLIBC_SEARCH_H
#define GEMLIBC_SEARCH_H
#ifdef __cplusplus
extern "C" {
#endif
#include <dirent.h>

int scandir(const char* dirp, struct dirent*** namelist,
            int (*filter)(const struct dirent*),
            int (*compar)(const struct dirent**, const struct dirent**));
int alphasort(const struct dirent** a, const struct dirent** b);
int versionsort(const struct dirent** a, const struct dirent** b);
void qsort(void* base, unsigned nmemb, unsigned size,
           int (*compar)(const void*, const void*));
void* bsearch(const void* key, const void* base, unsigned nmemb,
              unsigned size, int (*compar)(const void*, const void*));

#ifdef __cplusplus
}
#endif
#endif
