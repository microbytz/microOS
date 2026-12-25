#ifndef APPGET_H
#define APPGET_H

#include <stdint.h>
#include "gui.h"

// Download a .GEXE app from an HTTP/HTTPS URL and install it into /APPS.
// Async: returns once the fetch starts; the result is printed to `term`
// (or serial only when term is NULL) when the transfer completes.
// name may be NULL/empty to derive the filename from the URL basename.
// Returns 0 on start, <0 on immediate failure (busy, no network, bad args).
int  app_install_from_url(const char* url, const char* name, window_t* term);
int  app_install_busy(void);
void appget_tick(void);   // kernel-loop poll: drives deferred package retries

// Package repo: <repo>/INDEX maps "name file desc" lines to payloads.
// Signed GPK1 packages contain a USTAR archive and install into /APPS.
const char* app_get_repo(void);
int  app_set_repo(const char* url);      // same http/https policy as installs
int  app_pkg_list(window_t* term);       // fetch INDEX and print catalog
int  app_install_pkg(const char* name, window_t* term);  // resolve + install

#endif
