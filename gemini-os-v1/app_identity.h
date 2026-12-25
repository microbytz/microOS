#ifndef GEMINI_APP_IDENTITY_H
#define GEMINI_APP_IDENTITY_H
#include "process.h"
#include "fs.h"
#include "util.h"
#include "vendor/bearssl-0.6/inc/bearssl.h"

// Storage identity is the first 128 bits of the executable's SHA-256.
// Rebuilding an executable creates a new identity.
static inline void app_identity_set(process_t* p, const fs_node_t* f) {
    if (!p) return;
    p->app_id_valid = 0;
    if (!f || !f->data || !f->size) return;
    br_sha256_context ctx;
    unsigned char digest[32];
    br_sha256_init(&ctx);
    br_sha256_update(&ctx, f->data, f->size);
    br_sha256_out(&ctx, digest);
    memcpy(p->app_id, digest, sizeof(p->app_id));
    p->app_id_valid = 1;
}
#endif
