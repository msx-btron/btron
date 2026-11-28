#ifndef _XMB_WAVE_H_
#define _XMB_WAVE_H_

#include <stdint.h>

#define XB_RIBBON_ROWS 32
#define XB_RIBBON_COLS 32

extern float xb_rib_e0[XB_RIBBON_ROWS][XB_RIBBON_COLS];
extern float xb_rib_e1[XB_RIBBON_ROWS][XB_RIBBON_COLS];
extern float xb_rib_e2[XB_RIBBON_ROWS][XB_RIBBON_COLS];
extern float xb_rib_bri[XB_RIBBON_ROWS][XB_RIBBON_COLS];

extern float xb_rib_px[XB_RIBBON_ROWS][XB_RIBBON_COLS];
extern float xb_rib_py[XB_RIBBON_ROWS][XB_RIBBON_COLS];

extern unsigned xb_hash_hits;
extern unsigned xb_hash_miss;

void xb_wave_step(uint32_t t_bits, int w_px, int h_px);

uint32_t xb_sinf_far_u32(uint32_t x_bits);
uint32_t xb_cosf_far_u32(uint32_t x_bits);

static inline uint32_t xb_bits_f(float f)
{
    uint32_t u;
    __builtin_memcpy(&u, &f, sizeof u);
    return u;
}

static inline float xb_float_u32(uint32_t u)
{
    float f;
    __builtin_memcpy(&f, &u, sizeof f);
    return f;
}

#endif /* _XMB_WAVE_H_ */
