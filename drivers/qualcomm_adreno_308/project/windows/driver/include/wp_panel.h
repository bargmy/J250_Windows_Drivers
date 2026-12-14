// SPDX-License-Identifier: BSD-2-Clause-Patent
// The 32-bit panel uses fixed 4:3 sampling. Keep the 24-bit fallback filtered.
// No framebuffer reads. The full logical surface is retained for move rects.
#ifndef WP_PANEL_H
#define WP_PANEL_H
#define WP_WIDTH 720U
#define WP_HEIGHT 1280U
#define WP_BYTES (WP_WIDTH * WP_HEIGHT * 4U)
static inline unsigned wp_mix(unsigned a, unsigned b, unsigned weight)
{
    const unsigned rb = 0xff00ffU;
    const unsigned g = 0xff00U;
    unsigned ra = ((a & rb)*(4-weight) + (b & rb)*weight + 0x20002U) >> 2;
    unsigned ga = ((a & g)*(4-weight) + (b & g)*weight + 0x200U) >> 2;
    return (ra & rb) | (ga & g) | 0xff000000U;
}
static inline void wp_panel(volatile unsigned char *fb, unsigned pitch, unsigned bpp,
                     const unsigned *image, unsigned top, unsigned bottom)
{
    if (bpp == 4) {
        for (unsigned y = top*3/4; y < (bottom*3+3)/4; ++y) {
            const unsigned *s = image + ((4*y+2)/3)*WP_WIDTH;
            volatile unsigned *d = (volatile unsigned *)(fb + y*pitch);
            for (unsigned group=0; group<180; ++group, s+=4, d+=3) {
                d[0] = s[0] | 0xff000000U;
                d[1] = s[2] | 0xff000000U;
                d[2] = s[3] | 0xff000000U;
            }
        }
        return;
    }
    for (unsigned y = top*3/4; y < (bottom*3+3)/4; ++y) {
        const unsigned *row = image + y*4/3*WP_WIDTH;
        volatile unsigned char *dst = fb + y*pitch;
        unsigned wy = y%3+1;
        for (unsigned x=0; x<540; ++x) {
            unsigned sx = x*4/3, wx = x%3+1;
            unsigned a = wp_mix(row[sx], row[sx+1], wx);
            unsigned b = wp_mix(row[sx+WP_WIDTH], row[sx+WP_WIDTH+1], wx);
            unsigned c = wp_mix(a,b,wy);
            if (bpp == 4) *(volatile unsigned *)dst = c;
            else { dst[0]=(unsigned char)c; dst[1]=(unsigned char)(c>>8); dst[2]=(unsigned char)(c>>16); }
            dst += bpp;
        }
    }
}
#endif
