/* SPDX-License-Identifier: MIT
 * Freestanding memory routines. Build with -fno-builtin to avoid importing a
 * CRT or having these loop bodies replaced with calls to themselves.
 */
#include <stddef.h>
#include <stdint.h>

typedef uint32_t alias_word __attribute__((__may_alias__));

void *memcpy(void *destination, const void *source, size_t bytes)
{
    unsigned char *d = destination;
    const unsigned char *s = source;
    size_t i;
    if (!(((uintptr_t)d | (uintptr_t)s) & 3u)) {
        while (bytes >= 4u) {
            *(alias_word *)d = *(const alias_word *)s;
            d += 4; s += 4; bytes -= 4;
        }
    }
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
    if (!((uintptr_t)d & 3u)) {
        uint32_t pattern = (unsigned char)value * 0x01010101u;
        while (bytes >= 4u) {
            *(alias_word *)d = pattern;
            d += 4; bytes -= 4;
        }
    }
    for (i = 0; i < bytes; ++i) d[i] = (unsigned char)value;
    return destination;
}
