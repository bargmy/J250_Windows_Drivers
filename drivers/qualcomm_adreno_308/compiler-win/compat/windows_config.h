/* SPDX-License-Identifier: MIT. Standalone Windows compiler configuration. */
#ifndef J250_MESA_WINDOWS_CONFIG_H
#define J250_MESA_WINDOWS_CONFIG_H
#define WIN32_LEAN_AND_MEAN 1
#define NOMINMAX 1
#define _CRT_SECURE_NO_WARNINGS 1
#define _CRT_NONSTDC_NO_DEPRECATE 1
#define _USE_MATH_DEFINES 1
#define _MT 1
#define _DLL 1
#define J250_STANDALONE_COMPILER 1
#define NO_FORMAT_ASM 1
#define HAVE_QSORT_S 1
#ifndef __STDC_NO_THREADS__
#define __STDC_NO_THREADS__ 1
#endif
#define BLAKE3_USE_NEON 0
#define BLAKE3_NO_AVX2 1
#define BLAKE3_NO_AVX512 1
#define BLAKE3_NO_SSE2 1
#define BLAKE3_NO_SSE41 1
#define YY_NO_UNISTD_H 1
#define isatty _isatty
#define fileno _fileno
#define strdup _strdup
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#include "crt_compat.h"
#include "math_compat.h"
#endif
