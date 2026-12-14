/* colon.c, created from C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/colon.def. */
#line 22 "C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/colon.def"

#line 34 "C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/colon.def"

#line 43 "C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/colon.def"

#line 52 "C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/C:/Users/PAWAN SRIVASTAVA/Desktop/Gemini_OS_Workspace/gemini-os-v1/vendor/bash/builtins/colon.def"

#include <config.h>

#if defined (HAVE_UNISTD_H)
#  include <unistd.h>
#endif

#include "../bashansi.h"
#include "../shell.h"

/* Return a successful result. */
int
colon_builtin (ignore)
     WORD_LIST *ignore;
{
  return (0);
}

/* Return an unsuccessful result. */
int
false_builtin (ignore)
     WORD_LIST *ignore;
{
  return (1);
}
