#ifndef PS2_GS_PACK_H
#define PS2_GS_PACK_H

#include <stdint.h>

#define GS_NIB_PRIM    0x00u
#define GS_NIB_RGBAQ   0x01u
#define GS_NIB_ST      0x02u
#define GS_NIB_UV      0x03u
#define GS_NIB_XYZF2   0x04u
#define GS_NIB_XYZ2    0x05u
#define GS_NIB_TEX0_1  0x06u
#define GS_NIB_TEX0_2  0x07u
#define GS_NIB_CLAMP_1 0x08u
#define GS_NIB_CLAMP_2 0x09u
#define GS_NIB_FOG     0x0Au
#define GS_NIB_XYZF3   0x0Cu   /* like XYZF2, no drawing kick */
#define GS_NIB_XYZ3    0x0Du   /* like XYZ2, no drawing kick */
#define GS_NIB_AD      0x0Eu   /* data quadword carries a GP register write */
#define GS_NIB_NOP     0x0Fu

#define GS_GP_PRIM       0x00u
#define GS_GP_RGBAQ      0x01u
#define GS_GP_ST         0x02u
#define GS_GP_UV         0x03u
#define GS_GP_XYZF2      0x04u
#define GS_GP_XYZ2       0x05u
#define GS_GP_TEX0_1     0x06u
#define GS_GP_TEX0_2     0x07u
#define GS_GP_CLAMP_1    0x08u
#define GS_GP_CLAMP_2    0x09u
#define GS_GP_FOG        0x0Au
#define GS_GP_TEX1_1     0x14u
#define GS_GP_TEX1_2     0x15u
#define GS_GP_XYOFFSET_1 0x18u
#define GS_GP_XYOFFSET_2 0x19u
#define GS_GP_PRMODECONT 0x1Au
#define GS_GP_PRMODE     0x1Bu
#define GS_GP_SCANMSK    0x22u
#define GS_GP_TEXA       0x3Bu
#define GS_GP_TEXFLUSH   0x3Fu
#define GS_GP_SCISSOR_1  0x40u
#define GS_GP_SCISSOR_2  0x41u
#define GS_GP_ALPHA_1    0x42u
#define GS_GP_ALPHA_2    0x43u
#define GS_GP_COLCLAMP   0x46u
#define GS_GP_TEST_1     0x47u
#define GS_GP_TEST_2     0x48u
#define GS_GP_PABE       0x49u
#define GS_GP_FRAME_1    0x4Cu
#define GS_GP_FRAME_2    0x4Du
#define GS_GP_ZBUF_1     0x4Eu
#define GS_GP_ZBUF_2     0x4Fu
#define GS_GP_BITBLTBUF  0x50u
#define GS_GP_TRXPOS     0x51u
#define GS_GP_TRXREG     0x52u
#define GS_GP_TRXDIR     0x53u
#define GS_GP_HWREG      0x54u

#define GS_GP_SIGNAL     0x60u
#define GS_GP_FINISH     0x61u
#define GS_GP_LABEL      0x62u

#define GS_OP_POINT   0u
#define GS_OP_LINE    1u
#define GS_OP_LINESTP 2u
#define GS_OP_TRI     3u
#define GS_OP_TRISTP  4u
#define GS_OP_TRIFAN  5u
#define GS_OP_SPRITE  6u

#define GS_NLOOP_QUAD 2u

#define GS_Q_ONE 0x3F800000u

#define GS_XYOFFSET_PAGE (2048u << 4)

#define GS_FLG_PACKED  0u
#define GS_FLG_REGLIST 1u
#define GS_FLG_IMAGE   2u

uint64_t gs_pack_prim(uint32_t op, uint32_t iip, uint32_t tme, uint32_t abe,
                      uint32_t ctxt, uint32_t fix);

uint64_t gs_pack_rgbaq(uint32_t r, uint32_t g, uint32_t b, uint32_t a, uint32_t q);

uint64_t gs_pack_st(float s, float t);

uint64_t gs_pack_uv(uint32_t u, uint32_t v);

uint32_t gs_vertex_coord16(int32_t px);

static inline float gs_float_scale_pow2(float f, uint32_t shift)
{
    union { float f; uint32_t u; } b;

    b.f = f;

    if ((b.u & 0x7F800000u) != 0u && (b.u & 0x7F800000u) != 0x7F800000u &&
        ((b.u >> 23) & 0xFFu) > shift)
        b.u -= shift << 23;
    else
        b.f = f * (1.0f / (float)(1u << shift));   /* the spelling the callers had before */

    return b.f;
}

uint64_t gs_pack_xyz2(uint32_t x16, uint32_t y16, uint32_t z);

uint64_t gs_pack_xyzf2(uint32_t x16, uint32_t y16, uint32_t z, uint32_t fog);

uint64_t gs_pack_tex0(uint32_t tba, uint32_t tbw, uint32_t psm, uint32_t tw, uint32_t th,
                      uint32_t tint, uint32_t tfunc, uint32_t cba, uint32_t cpsm,
                      uint32_t csm, uint32_t csa, uint32_t cld);

uint64_t gs_pack_tex1(uint32_t lcm, uint32_t mxl, uint32_t mmag, uint32_t mmin,
                      uint32_t mtba, uint32_t l, uint32_t k);

#define GS_FILTER_NEAREST 0u
#define GS_FILTER_LINEAR  1u

#define GS_CLAMP_ZERO 0u
#define GS_REPEAT     1u
#define GS_CLAMP_EDGE 2u

uint64_t gs_pack_clamp(uint32_t wms, uint32_t wmt, uint32_t minu, uint32_t maxu,
                       uint32_t minv, uint32_t maxv);

uint64_t gs_pack_xyoffset(uint32_t x16, uint32_t y16);

uint64_t gs_pack_scissor(uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1);

#define GS_BLEND_CS   0u
#define GS_BLEND_CD   1u
#define GS_BLEND_ZERO 2u
#define GS_ALPHA_AS   0u
#define GS_ALPHA_AD   1u
#define GS_ALPHA_FIX  2u

uint64_t gs_pack_alpha(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t fix);

uint64_t gs_pack_test(uint32_t atest_en, uint32_t atest_meth, uint32_t atest_ref,
                      uint32_t atest_fail, uint32_t dtest_en, uint32_t dtest_md,
                      uint32_t ztest_en, uint32_t ztest_meth);

uint64_t gs_pack_frame(uint32_t fba, uint32_t fbw, uint32_t psm, uint32_t fmsk);

uint64_t gs_pack_zbuf(uint32_t zba, uint32_t zsm, uint32_t zmsk);

uint64_t gs_pack_bitbltbuf(uint32_t sba, uint32_t sbw, uint32_t spsm,
                           uint32_t dba, uint32_t dbw, uint32_t dpsm);

uint64_t gs_pack_trxpos(uint32_t sasx, uint32_t sasy, uint32_t dasx, uint32_t dasy,
                        uint32_t dir);

uint64_t gs_pack_trxreg(uint32_t w, uint32_t h);

uint64_t gs_pack_trxdir(uint32_t dir);

uint16_t gs_pack_5551(uint32_t canvas_word, uint32_t x, uint32_t y, uint32_t dither);

void gs_pack_5551_row(const uint32_t *src, uint16_t *dst, uint32_t n,
                      uint32_t x, uint32_t y, uint32_t dither);

uint32_t gs_unpack_5551(uint16_t half);

void gs_unpack_5551_image(uint32_t *buf, uint32_t n);

uint64_t gs_pack_giftag(uint32_t nloop, uint32_t eop, uint32_t pre, uint64_t prim,
                        uint32_t flg, uint32_t nreg);

#define GS_REGS_N_MAX 10u

uint64_t gs_pack_regs(const uint32_t *regs, uint32_t n);

uint64_t *gs_pack_pair(uint64_t *cursor, uint64_t data, uint32_t gp_offset);

#endif /* PS2_GS_PACK_H */
