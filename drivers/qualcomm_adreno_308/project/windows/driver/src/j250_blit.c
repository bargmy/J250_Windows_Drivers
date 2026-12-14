/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "j250_blit.h"

int j250_surface_valid(uint32_t width, uint32_t height, uint32_t pitch,
                       uint32_t bpp, size_t bytes)
{
    if (!width || !height || width > 16384U || height > 16384U ||
        (bpp != 3U && bpp != 4U) || pitch < width * bpp ||
        pitch > 0x7fffffffU / height)
        return 0;
    return (size_t)pitch * height <= bytes;
}

int j250_rect_valid(const J250_RECT *r, uint32_t width, uint32_t height)
{
    return r && r->left >= 0 && r->top >= 0 && r->right >= r->left &&
           r->bottom >= r->top && (uint32_t)r->right <= width &&
           (uint32_t)r->bottom <= height;
}

int j250_blit_rect(volatile uint8_t *dst, size_t dst_bytes,
                   uint32_t dp, uint32_t dw, uint32_t dh, uint32_t dbpp,
                   const uint8_t *src, size_t src_bytes,
                   uint32_t sp, uint32_t sw, uint32_t sh,
                   const J250_RECT *r, uint32_t rotation)
{
    uint32_t x, y;
    if (!dst || !src || rotation > J250_ROTATE_270 ||
        !j250_surface_valid(dw, dh, dp, dbpp, dst_bytes) ||
        !j250_surface_valid(sw, sh, sp, 4U, src_bytes) ||
        !j250_rect_valid(r, sw, sh))
        return 0;
    if ((rotation & 1U) ? (dw != sh || dh != sw) : (dw != sw || dh != sh))
        return 0;
    // This variant blits into normal, non-overlapping pool memory.
    if (rotation == J250_ROTATE_0 && dbpp == 4U) {
        for (y = (uint32_t)r->top; y < (uint32_t)r->bottom; ++y)
            __builtin_memcpy((void *)(dst + (size_t)y * dp + r->left * 4U),
                             src + (size_t)y * sp + r->left * 4U,
                             (size_t)(r->right-r->left)*4U);
        return 1;
    }
    for (y = (uint32_t)r->top; y < (uint32_t)r->bottom; ++y) {
        const uint8_t *s = src + (size_t)y * sp + (size_t)r->left * 4U;
        for (x = (uint32_t)r->left; x < (uint32_t)r->right; ++x, s += 4U) {
            uint32_t dx, dy;
            volatile uint8_t *d;
            switch (rotation) {
            case J250_ROTATE_90:  dx = dw - 1U - y; dy = x; break;
            case J250_ROTATE_180: dx = dw - 1U - x; dy = dh - 1U - y; break;
            case J250_ROTATE_270: dx = y; dy = dh - 1U - x; break;
            default: dx = x; dy = y; break;
            }
            d = dst + (size_t)dy * dp + (size_t)dx * dbpp;
            d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            if (dbpp == 4U) d[3] = 0xffU;
        }
    }
    return 1;
}

static size_t j250_rotated_offset(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                                  uint32_t pitch, uint32_t bpp, uint32_t rotation)
{
    uint32_t dx, dy;
    switch (rotation) {
    case J250_ROTATE_90: dx = w - 1U - y; dy = x; break;
    case J250_ROTATE_180: dx = w - 1U - x; dy = h - 1U - y; break;
    case J250_ROTATE_270: dx = y; dy = h - 1U - x; break;
    default: dx = x; dy = y; break;
    }
    return (size_t)dy * pitch + (size_t)dx * bpp;
}

int j250_move_rect(volatile uint8_t *fb, size_t bytes, uint32_t pitch,
                   uint32_t pw, uint32_t ph, uint32_t bpp, const J250_RECT *r,
                   int32_t sx, int32_t sy, uint32_t rotation)
{
    uint32_t lw, lh, w, h, i, j;
    if (!fb || rotation > J250_ROTATE_270 ||
        !j250_surface_valid(pw, ph, pitch, bpp, bytes)) return 0;
    lw = (rotation & 1U) ? ph : pw;
    lh = (rotation & 1U) ? pw : ph;
    if (!j250_rect_valid(r, lw, lh) || sx < 0 || sy < 0) return 0;
    w = (uint32_t)(r->right - r->left); h = (uint32_t)(r->bottom - r->top);
    if ((uint32_t)sx > lw || (uint32_t)sy > lh ||
        w > lw - (uint32_t)sx || h > lh - (uint32_t)sy) return 0;
    /* Logical row/column direction implements memmove semantics. Rotation is
     * a bijection, so the same dependency ordering is valid at every angle. */
    for (i = 0; i < h; ++i) {
        uint32_t y = r->top > sy ? h - 1U - i : i;
        for (j = 0; j < w; ++j) {
            uint32_t x = r->left > sx ? w - 1U - j : j;
            size_t so = j250_rotated_offset((uint32_t)sx + x, (uint32_t)sy + y,
                                             pw, ph, pitch, bpp, rotation);
            size_t dest = j250_rotated_offset((uint32_t)r->left + x, (uint32_t)r->top + y,
                                               pw, ph, pitch, bpp, rotation);
            uint8_t b = fb[so], g = fb[so + 1U], red = fb[so + 2U];
            fb[dest] = b; fb[dest + 1U] = g; fb[dest + 2U] = red;
            if (bpp == 4U) fb[dest + 3U] = 0xffU;
        }
    }
    return 1;
}

int j250_blit_tile(volatile uint8_t *dst, size_t dst_bytes,
                   uint32_t dp, uint32_t dw, uint32_t dh, uint32_t dbpp,
                   const uint8_t *src, size_t src_bytes,
                   uint32_t sp, uint32_t sw, uint32_t sh, uint32_t ox, uint32_t oy)
{
    uint32_t x, y, copy_width, copy_height;
    if (!dst || !src || !j250_surface_valid(dw, dh, dp, dbpp, dst_bytes) ||
        !j250_surface_valid(sw, sh, sp, 4U, src_bytes) || ox >= dw || oy >= dh)
        return 0;
    copy_width = sw < dw - ox ? sw : dw - ox;
    copy_height = sh < dh - oy ? sh : dh - oy;
    for (y = 0; y < copy_height; ++y) {
        const uint8_t *s = src + (size_t)y * sp;
        volatile uint8_t *d = dst + (size_t)(oy + y) * dp + (size_t)ox * dbpp;
        for (x = 0; x < copy_width; ++x) {
            d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
            if (dbpp == 4U) d[3] = 0xffU;
            d += dbpp; s += 4U;
        }
    }
    return 1;
}

void j250_clear_surface(volatile uint8_t *dst, uint32_t pitch,
                        uint32_t width, uint32_t height, uint32_t bpp)
{
    uint32_t x, y;
    for (y = 0; y < height; ++y) {
        volatile uint8_t *row = dst + (size_t)y * pitch;
        for (x = 0; x < width; ++x) {
            row[0] = row[1] = row[2] = 0;
            if (bpp == 4U) row[3] = 0xffU;
            row += bpp;
        }
    }
}
