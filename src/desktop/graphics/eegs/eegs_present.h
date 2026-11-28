#ifndef BTRON_GL_EEGS_PRESENT_H
#define BTRON_GL_EEGS_PRESENT_H

#include <btron/types.h>

void eegs_present_begin(void);

void eegs_present_end(void);

int eegs_present_send(const RECT *client);

int eegs_present_replay(const RECT *client);

void eegs_present_invalidate(void);

/* Frame presentation and hardware pipeline diagnostic statistics */
typedef struct {
    uint32_t groups;         /* Total GIF packet groups dispatched to DMAC */
    uint32_t qw;             /* Total 128-bit quadwords transferred */
    uint32_t verts;          /* Total vertices processed this frame */
    uint32_t prims;          /* Total primitives rasterised this frame */
    uint32_t dropped;        /* Packets dropped due to staging overflow (must be 0) */
    uint32_t unsplittable;   /* Refused packet splits (must be 0) */

    uint32_t prim_writes;
    uint32_t tex_switches;   /* Mid-stream texture register state transitions */
    uint32_t tex_missing;    /* Textured primitive missing texture plane (must be 0) */
    uint32_t prim_moves;     /* PRIM re-declarations requiring new group boundary */

    /* Shading and vertex colour telemetry */
    uint32_t colour_changes; /* Vertex color transitions across primitives */
    uint32_t colour_verts;   /* Vertices carrying explicit RGBAQ color */
    uint32_t colour_first;   /* First vertex color word */
    uint32_t colour_last;    /* Last vertex color word */

    /* Shading modes requested in PRIM descriptors */
    uint32_t prim_iip;       /* Flat (0) vs Gouraud (1) shading modes */
    uint32_t prim_tme;       /* Texture mapping enabled count */
    uint32_t prim_decl;      /* Total PRIM declarations */

    /* Triangle coverage analysis */
    uint32_t wide_tri, wide_flat;
    uint32_t big_area, big_c0, big_c1, big_c2, big_smooth;

    /* Retained mesh batch fast-path telemetry */
    uint32_t grid_batch;     /* Meshes successfully dispatched via fast-path batching */
    uint32_t grid_slow;      /* Meshes falling back to immediate-mode vertex walk */
    uint32_t grid_why;       /* Refusal reason code (TGL_GRID_REFUSE_*) for last fallback */
    uint32_t grid_over;      /* Vertices clipped by GS hardware SCISSOR rect */

    /* Framebuffer plating coverage */
    uint32_t clip_w, clip_h;
    int32_t  b0_l, b0_t, b0_r, b0_b;
    uint32_t has_bbox;
    uint32_t plate_covers;

    uint32_t ident_frames;
    uint32_t ident_groups_prev;   /* Group count of previous frame */
    uint32_t same_groups, same_qw;
    uint32_t diff_groups, diff_qw;
    uint32_t tail_groups, tail_qw;
    uint32_t diff_first, diff_last;
    uint32_t diff_more;

    /* Per-register lane invariance (XYZ2 coordinate, RGBAQ colour, ST texels) */
    uint32_t ident_xyz, ident_rgb, ident_st, ident_shape;
    uint32_t ident_vertex_groups;
} eegs_present_stats;

/* Retrieve statistics for the most recently presented frame */
void eegs_present_get_stats(eegs_present_stats *out);

const char *eegs_present_ident_at(void);

/* Number of packet groups currently staged for the active frame */
uint32_t eegs_present_groups_staged(void);

/* Number of packet groups dispatched in the last eegs_present_send() call */
uint32_t eegs_present_groups_sent(void);

uint32_t eegs_present_group_peek(uint32_t group, uint64_t *out, uint32_t max_u64);

#endif /* BTRON_GL_EEGS_PRESENT_H */
