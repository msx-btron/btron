#ifndef BTRON_GL_BACKEND_EEGS_H
#define BTRON_GL_BACKEND_EEGS_H

#include <stdint.h>

#include "../../../drivers/playstation2/ps2_gs_rec.h"   /* gs_rec_sink, the type a frame's stream is handed to */
#include "../../../drivers/playstation2/ps2_gs_tex.h"   /* gs_tex_t, the plane a primitive samples */
#include "grid_map.h"                    /* tgl_grid_map_t, tgl_grid_pt_t: the retained mesh */

typedef struct {
    int32_t  x_px, y_px;
    uint32_t z;
    float    s, t;
    uint32_t rgba;            /* r in bits 7:0, g 15:8, b 23:16, a 31:24 */
} eegs_vertex_t;

typedef struct {
    unsigned smooth : 1;      /* IIP: interpolate vertex colours; 0 = flat shade */
    unsigned textured : 1;    /* TME: enable texture mapping */
    unsigned blended : 1;     /* ABE: enable alpha blending */
    unsigned brighten : 1;    /* Destination-brighten blend (CTXT=1, brightness in As) */
    unsigned depth_test : 1;  /* Z test enable */
} eegs_tri_state_t;

#define EEGS_CHAIN_MAX 40u

typedef struct {
    uint32_t prim;            /* PRIM word: OP[2:0] IIP[3] TME[4] FGE[5] ABE[6] AA1[7] FST[8] CTXT[9] */
    uint32_t nverts;          /* Total vertices emitted in this chain */
    uint32_t nprims;          /* Total primitives completed in this chain */
    int32_t  l, t, r, b;      /* Bounding box in local pixels (inclusive); l > r if empty */
    uint32_t c0, clast;       /* First and last RGBA colour words in the chain */
} eegs_chain_rec;

uint32_t eegs_chain_count(void);
uint32_t eegs_chain_dropped(void);
const eegs_chain_rec *eegs_chain_at(uint32_t i);

void     eegs_chain_set_limit(uint32_t n);
uint32_t eegs_chain_limit(void);
uint32_t eegs_chain_refused(void);     /* Count of chain declarations discarded */

void eegs_frame_begin(gs_rec_sink sink, void *user);

void eegs_frame_end(void);

void eegs_enable_dual_context(int enable);
int  eegs_is_dual_context(void);

void eegs_triangle(const eegs_vertex_t v[3], eegs_tri_state_t st);

void eegs_line(const eegs_vertex_t v[2], const eegs_tri_state_t st);
void eegs_point(const eegs_vertex_t v[1], const eegs_tri_state_t st);
void eegs_clear(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t rgba);

int eegs_grid_strip(const tgl_grid_map_t *m, const tgl_grid_pt_t *pts, int rows, int cols);

int eegs_tex_quads(const tgl_tex_map_t *m, const tgl_tex_pt_t *pts, int nquads);

uint32_t eegs_grid_batch(void);
uint32_t eegs_grid_slow(void);
uint32_t eegs_grid_why(void);
uint32_t eegs_grid_over(void);

void eegs_texture(const gs_tex_t *t);

uint32_t eegs_prims(void);
uint32_t eegs_verts(void);

uint32_t eegs_tex_switches(void);
uint32_t eegs_tex_missing(void);

uint32_t eegs_prim_moves(void);

uint32_t eegs_colour_changes(void);
uint32_t eegs_colour_verts(void);
uint32_t eegs_colour_first(void);
uint32_t eegs_colour_last(void);

uint32_t eegs_prim_iip(void);
uint32_t eegs_prim_tme(void);
uint32_t eegs_prim_decl(void);

uint32_t eegs_wide_tri(void);
uint32_t eegs_wide_flat(void);
uint32_t eegs_big_area(void);
uint32_t eegs_big_c0(void);
uint32_t eegs_big_c1(void);
uint32_t eegs_big_c2(void);
uint32_t eegs_big_smooth(void);

/* Returns 1 if any primitive in the current frame requested depth testing. */
int eegs_depth_test_active(void);

#endif /* BTRON_GL_BACKEND_EEGS_H */
