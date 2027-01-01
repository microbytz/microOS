/* Minimal assert.h shim: assertions compile away in this freestanding port. */
#ifndef GEMINI_SWIFT_CLANGSHIM_ASSERT_H
#define GEMINI_SWIFT_CLANGSHIM_ASSERT_H
#define assert(x) ((void)0)
#endif
