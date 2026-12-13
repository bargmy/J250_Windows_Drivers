/* SPDX-License-Identifier: MIT */
#ifndef J250_DRAW_H
#define J250_DRAW_H
#define J250_DRAW_MAGIC 0x3244334aU
#define J250_DRAW_COMPLETE 0x324b4f4aU
/* Fixed float4 clip position and float4 color. No addresses or shader packets. */
typedef struct J250_DRAW {
    unsigned int magic, background, vertices[24], result, fence;
    unsigned int pixels[4096];
} J250_DRAW;
/* A versioned fixed packet keeps v2 applications compatible. */
#define J250_BATCH_MAGIC 0x3344334aU
#define J250_MAX_VERTICES 192U
typedef struct J250_DRAW_BATCH {
    J250_DRAW frame;
    unsigned int count;
    unsigned int extra[(J250_MAX_VERTICES-3)*8];
} J250_DRAW_BATCH;
#endif
