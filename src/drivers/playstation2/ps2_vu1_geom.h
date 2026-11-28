#ifndef BTRON_PS2_VU1_GEOM_H
#define BTRON_PS2_VU1_GEOM_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

extern const uint32_t VU1GeomPipe_CodeStart[];
extern const uint32_t VU1GeomPipe_CodeEnd[];

#define VU1_MEM_MVP_ROW0    0u
#define VU1_MEM_MVP_ROW1    1u
#define VU1_MEM_MVP_ROW2    2u
#define VU1_MEM_MVP_ROW3    3u
#define VU1_MEM_LIGHT_DIR   4u
#define VU1_MEM_LIGHT_COL   5u

typedef struct {
    float    scale_x;
    float    scale_y;
    float    scale_z;
    float    vert_count;
    uint64_t giftag_lo;     /* GIFTAG with NLOOP=vert_count, FLG=REGLIST */
    uint64_t giftag_hi;     /* REGS=0x5210 (PRIM, RGBAQ, ST, XYZ2) */
} __attribute__((aligned(16))) vu1_packet_header_t;

int ps2_vu1_geom_init(void);

void ps2_vu1_geom_set_mvp(const float mvp[16]);
void ps2_vu1_geom_set_light(const float dir[3], float ambient, const float rgb[3], int enabled);

const float* ps2_vu1_geom_get_mvp(void);
const float* ps2_vu1_geom_get_light_dir(void);
const float* ps2_vu1_geom_get_light_col(void);
int          ps2_vu1_geom_is_inited(void);

void ps2_vu1_transform_batch(const float *in_xyzw, size_t n, float *out_xyzw);

#ifdef __cplusplus
}
#endif

#endif /* BTRON_PS2_VU1_GEOM_H */
