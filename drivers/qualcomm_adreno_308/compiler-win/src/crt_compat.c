/* SPDX-License-Identifier: MIT. Actual C99 semantics over the legacy CRT. */
#include "crt_compat.h"
#include <limits.h>
int j250_vsnprintf(char *dst, size_t size, const char *format, va_list args)
{
    va_list measure;
    int required;
    if (!format || (size && !dst)) return -1;
    va_copy(measure, args);
    required = _vscprintf(format, measure);
    va_end(measure);
    if (size) {
        int written = _vsnprintf(dst, size - 1, format, args);
        if (written >= 0 && (size_t)written < size) dst[written] = 0;
        else dst[size - 1] = 0;
    }
    return required;
}
int j250_snprintf(char *dst, size_t size, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = j250_vsnprintf(dst, size, format, args);
    va_end(args);
    return result;
}
char *j250_strndup(const char *src, size_t limit)
{
    size_t n = 0;
    char *copy;
    if (!src) return NULL;
    while (n < limit && src[n]) ++n;
    if (n == SIZE_MAX) return NULL;
    copy = malloc(n + 1);
    if (!copy) return NULL;
    memcpy(copy, src, n);
    copy[n] = 0;
    return copy;
}
