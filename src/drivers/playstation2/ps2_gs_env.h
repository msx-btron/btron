#ifndef PS2_GS_ENV_H
#define PS2_GS_ENV_H

#include <stdint.h>

#define GS_ENV_NREG  9u

typedef struct {
    uint32_t frame_byte;    /* VRAM offset of the frame buffer, whole 8 KB pages */
    uint32_t frame_px_w;    /* buffer width in pixels; FBW rounds it up to 64s */
    uint32_t frame_psm;     /* GS_PSM_CT32 and friends, from ps2_gs.h */
    uint32_t frame_fmsk;    /* write mask; 0 writes every channel */
    uint32_t zbuf_byte;
    uint32_t zbuf_psm;
    uint32_t zbuf_zmsk;     /* 1 disables Z writes, which is what a 2D UI wants */

    uint32_t win_x, win_y;

    uint32_t clip_x0, clip_y0, clip_x1, clip_y1;    /* SCISSOR, screen pixels */

    uint64_t reg_alpha;
    uint64_t reg_test;
    uint64_t reg_clamp;
    uint64_t reg_tex0;
    uint64_t reg_tex1;
} gs_draw_env;

uint32_t gs_draw_env_qwc(void);

int gs_draw_env_packet_ctx(const gs_draw_env *e, uint32_t context, uint64_t *qw);

int gs_draw_env_packet(const gs_draw_env *e, uint64_t *qw);

#define GS_DUAL_ENV_NREG (GS_ENV_NREG * 2u)
uint32_t gs_draw_dual_env_qwc(void);
int gs_draw_dual_env_packet(const gs_draw_env *ctx1, const gs_draw_env *ctx2, uint64_t *qw);

int ps2_gs_draw_env_apply(const gs_draw_env *env);
int ps2_gs_draw_dual_env_apply(const gs_draw_env *ctx1, const gs_draw_env *ctx2);

#endif /* PS2_GS_ENV_H */
