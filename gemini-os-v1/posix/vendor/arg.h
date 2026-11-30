/* compat arg.h — ARGBEGIN/ARGEND flag parsing (sbase-equivalent semantics) */
#ifndef _SBASE_ARG_H
#define _SBASE_ARG_H

#define ARGBEGIN \
	argv0 = argv[0]; \
	for (argv++, argc--; argc > 0 && argv[0][0] == '-' && argv[0][1]; \
	     argc--, argv++) { \
		char *_arg = argv[0] + 1; \
		if (*_arg == '-' && !*(_arg + 1)) { argc--; argv++; break; } \
		for (char _c; (_c = *_arg++); ) switch (_c)
#define ARGEND }

#endif
