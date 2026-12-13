/* SPDX-License-Identifier: MIT
 * Freestanding memory routines. Build with -fno-builtin to avoid importing a
 * CRT or having these loop bodies replaced with calls to themselves.
 */
#include <stddef.h>

void *memcpy(void *destination, const void *source, size_t bytes)
{
    unsigned char *d = destination;
    const unsigned char *s = source;
    size_t i;
    for (i = 0; i < bytes; ++i) d[i] = s[i];
    return destination;
}

void *memmove(void *destination, const void *source, size_t bytes)
{
    unsigned char *d = destination;
    const unsigned char *s = source;
    size_t i;
    if ((size_t)d < (size_t)s) {
        for (i = 0; i < bytes; ++i) d[i] = s[i];
    } else if (d != s) {
        for (i = bytes; i; --i) d[i - 1u] = s[i - 1u];
    }
    return destination;
}

void *memset(void *destination, int value, size_t bytes)
{
    unsigned char *d = destination;
    size_t i;
    for (i = 0; i < bytes; ++i) d[i] = (unsigned char)value;
    return destination;
}
