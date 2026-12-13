/* SPDX-License-Identifier: MIT. C99 adaptations for the genuine VS2013 CRT. */
#ifndef J250_CRT_COMPAT_H
#define J250_CRT_COMPAT_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
int j250_vsnprintf(char *, size_t, const char *, va_list);
int j250_snprintf(char *, size_t, const char *, ...);
char *j250_strndup(const char *, size_t);
int j250_compiler_atexit(void (__cdecl *callback)(void));
#define snprintf j250_snprintf
#define vsnprintf j250_vsnprintf
#define strndup j250_strndup
#define strtoll _strtoi64
#define strtoull _strtoui64
#define llabs _abs64
#define strtok_r strtok_s
#define localtime_s _localtime32_s
#define time _time32
#define atexit j250_compiler_atexit
/* Only Mesa's private condition-variable helper consumes this errno value. */
#ifndef ETIMEDOUT
#define ETIMEDOUT 138
#endif
#endif
