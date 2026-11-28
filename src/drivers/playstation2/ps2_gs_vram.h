#ifndef PS2_GS_VRAM_H
#define PS2_GS_VRAM_H

#include <stdint.h>

#define GS_VRAM_BYTES   (4u * 1024u * 1024u)
#define GS_PAGE_FRAME    8192u   /* FRAME.FBA / ZBUF.ZBA: 9 bits of 2048 words */
#define GS_PAGE_TEX       256u   /* TEX0.TBA / BITBLTBUF: 14 bits of 64 words */

#define GS_FBA_MAX      511u     /* the 9-bit frame/Z page index */
#define GS_TBA_MAX    16383u     /* the 14-bit texture/transfer page index */

#define GS_VRAM_CANVAS_ROWS     600u
#define GS_VRAM_CANVAS_FBW      13u
#define GS_VRAM_CANVAS_BYTES    (GS_VRAM_CANVAS_FBW * 64u * GS_VRAM_CANVAS_ROWS * 4u)

#define GS_VRAM_MAX_BLOCKS 64u

typedef struct {
    uint32_t offset;
    uint32_t size;
    uint8_t  used;
} gs_vram_block_t;

typedef struct {
    uint32_t next;
    uint32_t base;
    uint32_t block_count;
    gs_vram_block_t blocks[GS_VRAM_MAX_BLOCKS];
} gs_vram_t;

void gs_vram_init(gs_vram_t *v);

int gs_vram_free(gs_vram_t *v, uint32_t byte);

uint32_t gs_vram_compact(gs_vram_t *v);

uint32_t gs_vram_frame_bytes(uint32_t pixels_w, uint32_t pixels_h, uint32_t bpp);

int gs_vram_take(gs_vram_t *v, uint32_t bytes, uint32_t *out_byte);

#define GS_PAGE_TEX_PLANE 16384u

uint32_t gs_vram_tex_bytes(uint32_t w_texels, uint32_t h_texels);

int gs_vram_take_tex(gs_vram_t *v, uint32_t bytes, uint32_t *out_byte);

int gs_vram_fba(uint32_t byte, uint32_t *out_fba);
int gs_vram_tba(uint32_t byte, uint32_t *out_tba);

uint32_t gs_vram_fbw(uint32_t pixels_w);

uint32_t gs_vram_left(const gs_vram_t *v);

#define GS_DISP_PX_W   (GS_VRAM_CANVAS_FBW * 64u)   /* 832: the field, not the screen's 800 */
#define GS_DISP_ROWS   GS_VRAM_CANVAS_ROWS          /* 600 */
#define GS_DISP_PAGES  2u                           /* the two a PMODE circuit flip alternates on */

uint32_t gs_disp_bytes_pp(uint32_t psm);

uint32_t gs_disp_px_per_qw(uint32_t psm);

uint32_t gs_disp_page_bytes(uint32_t psm);
uint32_t gs_disp_page_span(uint32_t psm);

uint32_t gs_disp_reserve_bytes(void);

typedef struct {
    uint32_t index;         /* 0 or 1 */
    uint32_t psm;           /* GS_PSM_CT32 or GS_PSM_CT16, from ps2_gs.h */
    uint32_t byte;
    uint32_t fba;           /* byte / 8192 -- FRAME.FBA, ZBUF.ZBA, DISPFB.FBP */
    uint32_t tba;           /* byte / 256  -- BITBLTBUF.DBA/SBA */
    uint32_t fbw;           /* GS_VRAM_CANVAS_FBW: units of 64 pixels */
    uint32_t bytes_pp;
    uint32_t px_per_qw;
    uint32_t row_bytes;
    uint32_t rows;
    uint32_t bytes;
} gs_disp_page_t;

int gs_disp_page(uint32_t index, uint32_t psm, gs_disp_page_t *out);

int gs_disp_set_psm(uint32_t psm);
uint32_t gs_disp_psm(void);

const gs_disp_page_t *gs_disp_shown(void);
const gs_disp_page_t *gs_disp_drawn(void);

int gs_disp_set_double(uint32_t on);
uint32_t gs_disp_is_double(void);

uint32_t gs_disp_flip_commit(void);

#endif /* PS2_GS_VRAM_H */
