#ifndef PS2_GS_TEX_H
#define PS2_GS_TEX_H

#include <stdint.h>

#define GS_TEX_MAX 8u

typedef struct {
    const void *plane;
    uint32_t px_w, px_h;
    uint32_t pad_w, pad_h;    /* the allocated plane: each axis a power of two */

    uint32_t byte;            /* VRAM base offset, a whole GS_PAGE_TEX_PLANE */
    uint32_t tba;             /* TEX0.TBA and BITBLTBUF.DBA: 256-byte blocks */
    uint32_t tbw;             /* TEX0.TBW and BITBLTBUF.DBW: units of 64 texels */
    uint32_t tw_exp, th_exp;  /* TEX0.TW/TH: exponents of pad_w/pad_h */
    uint32_t qwc;             /* the plane's size in quadwords: pad_w*pad_h*4/16 */

    uint64_t tex0, tex1, clamp;

    int pending;
} gs_tex_t;

void gs_tex_init(void);

typedef void (*gs_tex_sink)(uint32_t index);
void gs_tex_install_sink(gs_tex_sink sink);

const gs_tex_t *gs_tex_register(const void *plane, uint32_t px_w, uint32_t px_h,
                                uint32_t pad_w, uint32_t pad_h);

const gs_tex_t *gs_tex_find(const void *plane);

uint32_t gs_tex_count(void);
const gs_tex_t *gs_tex_at(uint32_t i);
void gs_tex_uploaded(uint32_t i);

uint32_t gs_tex_pending(void);

uint32_t gs_tex_vram_left(void);

int gs_tex_free(const void *plane);

uint32_t gs_tex_evict_all(void);

uint32_t gs_tex_compact(void);

uint32_t gs_tex_zbuf_byte(void);

#endif /* PS2_GS_TEX_H */
