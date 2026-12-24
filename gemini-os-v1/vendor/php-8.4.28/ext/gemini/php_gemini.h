#ifndef PHP_GEMINI_H
#define PHP_GEMINI_H

#include "php_version.h"
#define PHP_GEMINI_VERSION PHP_VERSION

extern zend_module_entry gemini_module_entry;
#define phpext_gemini_ptr &gemini_module_entry

#endif
