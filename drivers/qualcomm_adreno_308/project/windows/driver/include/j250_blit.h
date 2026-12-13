/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef J250_BLIT_H
#define J250_BLIT_H
#include <stddef.h>
#include <stdint.h>

typedef struct J250_RECT {
    int32_t left, top, right, bottom;
} J250_RECT;

/* Rotations are clockwise. Source dimensions are logical; output dimensions
 * are physical. BGRX8888 input is the Windows DOD surface, not GPU commands. */
enum { J250_ROTATE_0 = 0, J250_ROTATE_90 = 1,
       J250_ROTATE_180 = 2, J250_ROTATE_270 = 3 };

int j250_surface_valid(uint32_t width, uint32_t height, uint32_t pitch,
                       uint32_t bytes_per_pixel, size_t bytes);
int j250_rect_valid(const J250_RECT *rect, uint32_t width, uint32_t height);
int j250_blit_rect(volatile uint8_t *destination, size_t destination_bytes,
                   uint32_t destination_pitch, uint32_t destination_width,
                   uint32_t destination_height, uint32_t destination_bpp,
                   const uint8_t *source, size_t source_bytes,
                   uint32_t source_pitch, uint32_t source_width,
                   uint32_t source_height, const J250_RECT *rect,
                   uint32_t rotation);
int j250_blit_tile(volatile uint8_t *destination, size_t destination_bytes,
                   uint32_t destination_pitch, uint32_t destination_width,
                   uint32_t destination_height, uint32_t destination_bpp,
                   const uint8_t *source, size_t source_bytes,
                   uint32_t source_pitch, uint32_t source_width,
                   uint32_t source_height, uint32_t x, uint32_t y);
int j250_move_rect(volatile uint8_t *framebuffer, size_t framebuffer_bytes,
                   uint32_t pitch, uint32_t physical_width, uint32_t physical_height,
                   uint32_t bytes_per_pixel, const J250_RECT *destination,
                   int32_t source_x, int32_t source_y, uint32_t rotation);
void j250_clear_surface(volatile uint8_t *destination, uint32_t pitch,
                        uint32_t width, uint32_t height, uint32_t bpp);
#endif
