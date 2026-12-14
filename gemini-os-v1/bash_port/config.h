/* config.h - hand-written for gemini os bash port. */
#ifndef GEMINI_BASH_CONFIG_H
#define GEMINI_BASH_CONFIG_H

/* ---- feature configuration ---- */
#define ALIAS 1
#define HISTORY 1
#define BANG_HISTORY 1
#define READLINE 1
#define BRACE_EXPANSION 1
#define COND_COMMAND 1
#define DPAREN_ARITHMETIC 1
#define ARITH_FOR_COMMAND 1
#define SELECT_COMMAND 1
#define HELP_BUILTIN 1
#define STATICALLY_LINKED 1
/* no JOB_CONTROL */
/* no ENABLE_NLS */
/* no USE_BASH_MALLOC - use system malloc */
#define HAVE_POSIX_SIGNALS 1

/* ---- headers ---- */
#define HAVE_ALLOCA_H 1
#define HAVE_CTYPE_H 1
#define HAVE_DIRENT_H 1
#define HAVE_FCNTL_H 1
#define HAVE_FNMATCH_H 1
#define HAVE_GLOB_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_LANGINFO_H 1
#define HAVE_LIBGEN_H 1
#define HAVE_LIMITS_H 1
#define HAVE_LOCALE_H 1
#define HAVE_MATH_H 1
#define HAVE_PWD_H 1
#define HAVE_SETJMP_H 1
#define HAVE_SIGNAL_H 1
#define HAVE_STDARG_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_TERMIOS_H 1
#define HAVE_TIME_H 1
#define HAVE_UNISTD_H 1
#define HAVE_UTIME_H 1
#define HAVE_WCHAR_H 1
#define HAVE_WCTYPE_H 1
#define HAVE_SYS_FILE_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_PARAM_H 1
#define HAVE_SYS_RESOURCE_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_TIMES_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_WAIT_H 1
#define STDC_HEADERS 1
#define TIME_WITH_SYS_TIME 1

/* ---- functions present in gemlibc or bashcompat ---- */
#define HAVE_ALARM 1
#define HAVE_BASENAME 1
#define HAVE_CHDIR 1
#define HAVE_CHMOD 1
#define HAVE_CHOWN 1
#define HAVE_CLOSE 1
#define HAVE_DIRNAME 1
#define HAVE_DUP 1
#define HAVE_DUP2 1
#define HAVE_EXECVE 1
#define HAVE_EXECV 1
#define HAVE_EXECVP 1
#define HAVE_FCNTL 1
#define HAVE_FORK 1
#define HAVE_GETCWD 1
#define HAVE_GETDTABLESIZE 1
#define HAVE_GETEGID 1
#define HAVE_GETEUID 1
#define HAVE_GETGID 1
#define HAVE_GETHOSTNAME 1
#define HAVE_GETPID 1
#define HAVE_GETPPID 1
#define HAVE_GETPWNAM 1
#define HAVE_GETPWUID 1
#define HAVE_GETRUSAGE 1
#define HAVE_GETTIMEOFDAY 1
#define HAVE_GETUID 1
#define HAVE_GLOB 1
#define HAVE_ISATTY 1
#define HAVE_KILL 1
#define HAVE_KILLPG 1
#define HAVE_LINK 1
#define HAVE_LSTAT 1
#define HAVE_MEMCHR 1
#define HAVE_MEMCPY 1
#define HAVE_MEMMOVE 1
#define HAVE_MEMSET 1
#define HAVE_MKDIR 1
#define HAVE_MKFIFO 1
#define HAVE_MKSTEMP 1
#define HAVE_OPENDIR 1
#define HAVE_PIPE 1
#define HAVE_PUTENV 1
#define HAVE_READLINK 1
#define HAVE_RENAME 1
#define HAVE_RMDIR 1
#define HAVE_SELECT 1
#define HAVE_SETENV 1
#define HAVE_SETLOCALE 1
#define HAVE_SETPGID 1
#define HAVE_SETSID 1
#define HAVE_SIGACTION 1
#define HAVE_SIGINTERRUPT 1
#define HAVE_SIGLONGJMP 1
#define HAVE_SIGPENDING 1
#define HAVE_SIGPROCMASK 1
#define HAVE_SIGSETJMP 1
#define HAVE_SIGSUSPEND 1
#define HAVE_SLEEP 1
#define HAVE_STAT 1
#define HAVE_STRCASECMP 1
#define HAVE_STRCHR 1
#define HAVE_STRCSPN 1
#define HAVE_STRDUP 1
#define HAVE_STRERROR 1
#define HAVE_STRFTIME 1
#define HAVE_STRNCASECMP 1
#define HAVE_STRPBRK 1
#define HAVE_STRRCHR 1
#define HAVE_STRSPN 1
#define HAVE_STRSTR 1
#define HAVE_STRTOD 1
#define HAVE_STRTOL 1
#define HAVE_STRTOLL 1
#define HAVE_STRTOUL 1
#define HAVE_STRTOULL 1
#define HAVE_SYMLINK 1
#define HAVE_SYSCONF 1
#define HAVE_TIMES 1
#define HAVE_TTYNAME 1
#define HAVE_UMASK 1
#define HAVE_UNAME 1
#define HAVE_UNLINK 1
#define HAVE_UNSETENV 1
#define HAVE_USLEEP 1
#define HAVE_UTIME 1
#define HAVE_UTIMES 1
#define HAVE_WAIT3 1
#define HAVE_WAIT4 1
#define HAVE_WAITPID 1
#define HAVE_WCTYPE 1
#define HAVE_ISWCTYPE 1
#define HAVE_TOWUPPER 1
#define HAVE_TOWLOWER 1
#define HAVE_VPRINTF 1
#define HAVE_VSNPRINTF 1
#define HAVE_SNPRINTF 1
#define HAVE_FSEEKO 1
#define HAVE_FTELLO 1

/* ---- functions NOT present ---- */
/* no HAVE_GETPWENT / HAVE_GETGRENT / endpwent family */
/* no HAVE_SETRESUID / HAVE_SETRESGID / HAVE_SETEUID / HAVE_SETEGID */
/* no HAVE_GETGROUPS / setgroups */
/* no HAVE_MMAP / HAVE_MUNMAP */
/* no HAVE_SOCKET / HAVE_SOCKETPAIR */
/* no HAVE_ULIMIT_MAX */
/* no HAVE_TCGETPGRP (job control) */
/* no HAVE_DEV_FD / HAVE_DEV_STDIN */
/* no HAVE_GETADDRINFO etc needed */
/* no HAVE_WCSDUP / HAVE_MBSCHR (multibyte optional) */
/* no HAVE_HASH_BANG_EXEC */

/* ---- types ---- */
#define HAVE_LONG_LONG 1
#define HAVE_UNSIGNED_LONG_LONG 1
#define HAVE_SIZE_T 1
#define HAVE_SSIZE_T 1
#define HAVE_PID_T 1
#define HAVE_UID_T 1
#define HAVE_GID_T 1
#define HAVE_MODE_T 1
#define HAVE_TIME_T 1
#define HAVE_INO_T 1
#define HAVE_DEV_T 1
#define HAVE_OFF_T 1
#define RETSIGTYPE void
#define HAVE_STRUCT_TIMEVAL 1
#define HAVE_STRUCT_TIMESPEC 1

/* ---- sizes/limits ---- */
#define DEFAULT_MAIL_CHECK 60
#define HAVE_POSIX_SIGNALS 1
#define HAVE_POSIX_STAT 1

/* ---- path names ---- */
#define DEFAULT_PATH_VALUE "/APPS"
#define STANDARD_UTILS_PATH "/APPS"
#define SYS_BASHRC "/APPS/BASHRC"
#define SYSLOG_SHOPT 0

/* ---- misc behavior ---- */
#define HAVE_SPEED_T 1
#define STRUCT_WINSIZE_IN_SYS_IOCTL 0
#define STRUCT_WINSIZE_IN_TERMIOS 0
#define HAVE_STRUCT_DIRENT_D_INO 1
#define HAVE_STRUCT_DIRENT_D_FILENO 1
#define HAVE_STRUCT_DIRENT_D_TYPE 1
#define HAVE_REWINDDIR 1
#define HAVE_ISBLANK 1
#define HAVE_DECL_ERRNO 1
#define HAVE_DECL_SYS_SIGLIST 1
#define HAVE_SYS_SIGLIST 1
#define SYS_SIGLIST_DECLARED 1
#define HAVE_POSIX_SIGSETJMP 1

/* shell characteristics */
#define interactive_comments_default 1
#define DEFAULT_ECHO_TO_XPG 0

/* added in grind round 1 */
#define HAVE_TCGETATTR 1
#define HAVE_TCSETATTR 1
#define HAVE_TGETENT 1
#define _POSIX_VERSION 199309L
#define HAVE_POSIX_TERMIOS 1
typedef int bits32_t;
typedef unsigned int u_bits32_t;
typedef long long bits64_t;
typedef unsigned long long u_bits64_t;
#define HAVE_TIMEVAL_IN_SYS_TIME 1
#define HAVE_TIMEVAL 1

/* round 2: configure substitution values */
typedef short bits16_t;
typedef unsigned short u_bits16_t;
#define SIZEOF_CHAR_P 4
#define SIZEOF_INT 4
#define SIZEOF_LONG 4
#define SIZEOF_LONG_LONG 8
#define SIZEOF_SIZE_T 4
#define SIZEOF_DOUBLE 8
#define SIZEOF_INTMAX_T 8
#define SIZEOF_WCHAR_T 2
#define GETPGRP_VOID 1
#define WEXITSTATUS_OFFSET 0
#define CONF_HOSTTYPE "i686"
#define CONF_OSTYPE "gemini"
#define CONF_MACHTYPE "i686-pc-gemini"
#define HOSTTYPE_CONF 1
#define LOCALEDIR "/APPS"
#define EXTGLOB_DEFAULT 0
#define GLOBASCII_DEFAULT 1
#define SPEED_T speed_t
#define TERMIOS_LDISC 1
#define TM_IN_SYS_TIME 1
#define TIME_H_DEFINES_STRUCT_TIMESPEC 1
#define SYS_TIME_H_DEFINES_STRUCT_TIMESPEC 1
#define FIONREAD_IN_SYS_IOCTL 1
#define GWINSZ_IN_SYS_IOCTL 1
#define HAVE_STRUCT_STAT_ST_BLOCKS 1
#define HAVE_STRUCT_STAT_ST_BLKSIZE 1
#define TYPEOF_STRUCT_STAT_ST_ATIM_IS_STRUCT_TIMESPEC 1
#define HAVE_INTTYPES 1
#define ICONV_CONST
#define PGRP_PIPE 1
#define HAVE_POSIX_SIGNALS 1
#define DEFAULT_TAB_COMPLETION 1

#define DEFAULT_BASHRC "/APPS/BASHRC"
#define HAVE_POSIX_SIGNAL_HANDLERS 1

#define PACKAGE "bash"
#define PACKAGE_NAME "bash"
#define PACKAGE_STRING "bash 5.2"
#define PACKAGE_VERSION "5.2"
#define VERSION "5.2"
#define HAVE_DECL_STRTOL 1
#define HAVE_DECL_STRTOLL 1
#define HAVE_DECL_STRTOUL 1
#define HAVE_DECL_STRTOULL 1
#define HAVE_DECL_STRTOIMAX 1
#define HAVE_DECL_STRTOUMAX 1
#define HAVE_DECL_STRTOLD 1
#define HAVE_DECL_STRTOD 1
#define DEFAULT_COMPAT_LEVEL 52
#define DEFAULT_HOSTS_FILE "/APPS/HOSTS"
#define HAVE_UNSETENV_VOID 0

#define EXTENDED_GLOB 1
#define HAVE_STRTOIMAX 1
#define HAVE_STRTOUMAX 1
#define HAVE_PSELECT 1
#define GETGROUPS_T gid_t

#define HAVE_SETVBUF 1
#define HAVE_STRSIGNAL 1
#define HAVE_DECL_STRSIGNAL 1
#define SYS_SIGLIST_DECLARED 1
#define PROGRAMMABLE_COMPLETION 1
/* autoconf-generated config.h includes these two at the end — they carry
   most of the non-HAVE feature defaults (PREFER_STDARG, EVALNEST_MAX,
   CHECKWINSIZE_DEFAULT, ...) */
#include "config-top.h"
#include "config-bot.h"

#endif
