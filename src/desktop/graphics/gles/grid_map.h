#ifndef BTRON_GL_GRID_MAP_H
#define BTRON_GL_GRID_MAP_H

#include <stdint.h>

/* Refusal reasons returned by tgl_grid_map() when context cannot be batched */
#define TGL_GRID_REFUSE_NONE  0u
#define TGL_GRID_REFUSE_ARG   1u    /* Null parameter pointer */
#define TGL_GRID_REFUSE_STALE 2u    /* Model-projection product is dirty and uncomputed */
#define TGL_GRID_REFUSE_LIGHT 3u    /* Lighting enabled: vertex colors require lighting stage */
#define TGL_GRID_REFUSE_TEX   4u    /* Texture 2D enabled in untextured map request */
#define TGL_GRID_REFUSE_W     5u    /* Homogeneous W coordinate depends on vertex position */
#define TGL_GRID_REFUSE_SKEW  6u    /* Non-diagonal projection couples X and Y axes */
#define TGL_GRID_REFUSE_RECT  7u    /* Viewport bounds rejection (handled by GS hardware scissoring) */
#define TGL_GRID_REFUSE_UNSET 8u    /* Map was never captured (uninitialized struct) */
#define TGL_GRID_REFUSE_RANGE 9u    /* Mapped point exceeds 12-bit GS integer coordinate bounds (-2048..+2047) */
#define TGL_GRID_REFUSE_NOTEX 10u   /* Textured map requested without valid bound and uploaded texture */

/* Snapshot of affine transformation, viewport scaling, and raster state */
typedef struct {
    float    mx, xc;
    float    my, yc;
    float    winv;
    float    scale_x, trans_x;
    float    scale_y, trans_y;
    uint32_t a_byte;
    uint32_t smooth;
    uint32_t blended;
    uint32_t brighten;
    int32_t  vp_x0, vp_x1, vp_y0, vp_y1;
    uint32_t refuse;
    uint32_t ok;
} tgl_grid_map_t;

/* Single mapped vertex point in device integer pixel coordinates */
typedef struct {
    int32_t  x_px, y_px;
    uint32_t rgba;
} tgl_grid_pt_t;

typedef struct {
    tgl_grid_map_t g;
    float          sscale, soff;
    float          tscale, toff;
    const void    *pixmap;
} tgl_tex_map_t;

typedef struct {
    int32_t  x_px, y_px;
    float    s, t;
    uint32_t rgba;
} tgl_tex_pt_t;

int tgl_grid_map(tgl_grid_map_t *out);

void tgl_grid_map_points(const tgl_grid_map_t *m, const float *xs, const float *ys,
                         const float *bri, int n, tgl_grid_pt_t *out);

int tgl_grid_map_tex(tgl_tex_map_t *out);

void tgl_grid_map_tex_points(const tgl_tex_map_t *m, const float *xs, const float *ys,
                             const float *us, const float *vs, const float *cols, int n,
                             tgl_tex_pt_t *out);

#endif /* BTRON_GL_GRID_MAP_H */
