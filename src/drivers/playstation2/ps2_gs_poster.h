#ifndef PS2_GS_POSTER_H
#define PS2_GS_POSTER_H

#include <stdint.h>

#define GS_POSTER_REGS_N 4u

#define GS_POSTER_QW_PER_RECT (GS_POSTER_REGS_N / 2u)

#define GS_POSTER_QWC(n) (1u + GS_POSTER_QW_PER_RECT * (n))

typedef struct {
    int32_t x0, y0, x1, y1;
} gs_poster_rect;

uint32_t gs_poster_qwc(uint32_t n);

int32_t gs_poster_packet(const gs_poster_rect *r, uint32_t n, uint32_t canvas_px,
                         uint64_t *qw, uint32_t cap_qw);

uint32_t gs_poster_dropped(void);

#define GS_REF_SPRITE_QWC 3u
#define GS_REF_TRI_QWC    4u

#define GS_REF_PAGE       (2048u << 4)
#define GS_REF_START_ADJ  7u
#define GS_REF_END_ADJ    9u

#define GS_REF_AD_QWC     5u
#define GS_REF_PACKED_QWC 5u

int32_t gs_poster_ref_sprite_packet(const gs_poster_rect *r, uint32_t canvas_px, uint32_t nudge,
                                    uint64_t *qw, uint32_t cap_qw);

int32_t gs_poster_ref_sprite_ad_packet(const gs_poster_rect *r, uint32_t canvas_px, uint32_t nudge,
                                       uint64_t *qw, uint32_t cap_qw);

int32_t gs_poster_ref_sprite_packed_packet(const gs_poster_rect *r, uint32_t canvas_px,
                                           uint32_t pre, uint64_t *qw, uint32_t cap_qw);

int32_t gs_poster_ref_tri_packet(const int32_t *v, uint32_t canvas_px,
                                 uint64_t *qw, uint32_t cap_qw);

int32_t gs_poster_ref_sprite_blend_packet(const gs_poster_rect *r, uint32_t canvas_rgb,
                                          uint32_t src_alpha, uint32_t abe,
                                          uint64_t *qw, uint32_t cap_qw);

#endif /* PS2_GS_POSTER_H */
