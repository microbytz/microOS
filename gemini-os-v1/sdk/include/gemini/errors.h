#ifndef GEMINI_ERRORS_H
#define GEMINI_ERRORS_H

#include <stdint.h>
#include "abi.h"

// SDK 1.3 typed error helpers. Raw syscalls still return positive values on
// success and negative errno-style values on failure.
static inline int gk_is_error(int32_t result) {
    return result < 0;
}

static inline gk_error_t gk_error_code(int32_t result) {
    return result < 0 ? (gk_error_t)(-result) : GK_ERR_NONE;
}

static inline int32_t gk_error_result(gk_error_t error) {
    return error == GK_ERR_NONE ? 0 : -(int32_t)error;
}

static inline const char* gk_error_name(gk_error_t error) {
    return gk_abi_error_name(error);
}

#endif
