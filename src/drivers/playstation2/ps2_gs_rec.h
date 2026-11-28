#ifndef PS2_GS_REC_H
#define PS2_GS_REC_H

#include <stdint.h>

#define GS_REC_REGS_MAX   3u    /* Maximum registers per vertex (textured) */
#define GS_REC_NREG_TEX   3u    /* Textured: RGBAQ, ST, XYZ2 */
#define GS_REC_NREG_UNTEX 2u    /* Untextured: RGBAQ, XYZ2 */

#define GS_REC_AD_QWC(n) (1u + (n))

#ifndef GS_REC_QW_CAP
#define GS_REC_QW_CAP 4096u
#endif

typedef void (*gs_rec_sink)(void *user, const uint64_t *qw, uint32_t qwc);

void gs_rec_init(gs_rec_sink sink, void *user);

void gs_rec_prim(uint64_t prim);

void gs_rec_color(uint32_t r, uint32_t g, uint32_t b, uint32_t a);
void gs_rec_texcoord(float s, float t);

int gs_rec_vertex(int32_t x_px, int32_t y_px, uint32_t z);

void gs_rec_end(void);

int gs_rec_ad(const uint64_t *data, const uint32_t *gp_offs, uint32_t n);

uint32_t gs_rec_sends(void);
uint32_t gs_rec_verts(void);
uint32_t gs_rec_unsplittable(void);
uint32_t gs_rec_prim_writes(void);

int gs_rec_bbox_first(int32_t *l, int32_t *t, int32_t *r, int32_t *b);

#endif /* PS2_GS_REC_H */
