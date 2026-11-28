#include "ps2_gs_read.h"

#include "ps2_gs_pack.h"
#include "ps2_gs_vram.h"

static const uint32_t s_regs_ad[1] = { GS_NIB_AD };

static gs_read_err s_last_err = GS_READ_OK;

gs_read_err gs_read_last_err(void)
{
    return s_last_err;
}

uint32_t gs_read_bpp(uint32_t psm)
{

    switch (psm & 7u) {
    case 0u: return 32u;
    case 1u: return 24u;
    case 2u: return 16u;
    case 3u: return  8u;
    default: return  0u;
    }
}

uint32_t gs_read_image_qwc(uint32_t w, uint32_t h, uint32_t psm)
{
    const uint32_t bpp = gs_read_bpp(psm);

    if (bpp == 0u) return 0u;

    if (w > GS_READ_MAX_TRX || h > GS_READ_MAX_TRX) return 0u;

    return (w * h * bpp) >> 7;
}

static gs_read_err request_law(const gs_read_req *r, uint32_t *out_sba)
{
    const uint32_t bpp = gs_read_bpp(r->psm);
    const uint32_t bytes_per_px = bpp / 8u;
    uint64_t pitch_bytes, last_row_end;
    uint32_t sba;

    if (bpp == 0u)
        return GS_READ_E_PSM;

    if (r->w == 0u || r->h == 0u || r->w > GS_READ_MAX_TRX || r->h > GS_READ_MAX_TRX)
        return GS_READ_E_SIZE;

    if ((uint64_t)r->w * (uint64_t)r->h * (uint64_t)bpp
            > (uint64_t)GS_READ_MAX_QWC * 128u)
        return GS_READ_E_QWC;

    if (r->x > GS_READ_MAX_SS || r->y > GS_READ_MAX_SS)
        return GS_READ_E_POS;

    if (((uint64_t)r->x * bytes_per_px) % 16u != 0u)
        return GS_READ_E_ALIGN;
    if (((uint64_t)r->w * bytes_per_px) % 16u != 0u)
        return GS_READ_E_ALIGN;

    if (r->sbw64 > 63u)
        return GS_READ_E_PITCH;

    pitch_bytes = (uint64_t)r->sbw64 * 64u * bytes_per_px;
    if ((uint64_t)r->x + r->w > (uint64_t)r->sbw64 * 64u)
        return GS_READ_E_PITCH;

    last_row_end = (uint64_t)r->vram_byte + (uint64_t)r->y * pitch_bytes
                 + (uint64_t)(r->h - 1u) * pitch_bytes
                 + ((uint64_t)r->x + r->w) * bytes_per_px;
    if (last_row_end > GS_VRAM_BYTES)
        return GS_READ_E_PITCH;

    if (gs_vram_tba(r->vram_byte, &sba) != 0)
        return GS_READ_E_PAGE;

    *out_sba = sba;
    return GS_READ_OK;
}

int32_t gs_read_request_packet(const gs_read_req *r, uint64_t *qw, uint32_t cap_qw)
{
    uint32_t sba = 0u;

    s_last_err = GS_READ_OK;

    if (r == 0 || qw == 0) { s_last_err = GS_READ_E_ARGS;  return -1; }
    if (cap_qw < GS_READ_REQ_QWC) { s_last_err = GS_READ_E_ARGS; return -1; }

    s_last_err = request_law(r, &sba);
    if (s_last_err != GS_READ_OK) return -1;

    qw[0] = gs_pack_giftag(GS_READ_REQ_NREG, 1u, 0u, 0u, GS_FLG_PACKED, 1u);
    qw[1] = gs_pack_regs(s_regs_ad, 1u);

    qw[2] = gs_pack_bitbltbuf(sba, r->sbw64, r->psm, 0u, 0u, r->psm);
    qw[3] = GS_GP_BITBLTBUF;

    qw[4] = gs_pack_trxpos(r->x, r->y, 0u, 0u, 0u);
    qw[5] = GS_GP_TRXPOS;

    qw[6] = gs_pack_trxreg(r->w, r->h);
    qw[7] = GS_GP_TRXREG;

    qw[8] = 0u;
    qw[9] = GS_GP_FINISH;

    qw[10] = gs_pack_trxdir(1u);
    qw[11] = GS_GP_TRXDIR;

    return (int32_t)GS_READ_REQ_QWC;
}

int32_t gs_read_block_packet(const gs_read_req *r, uint64_t *qw, uint32_t cap_qw)
{
    int32_t got;

    s_last_err = GS_READ_OK;

    if (qw == 0 || cap_qw < GS_READ_BLOCK_QWC) {

        s_last_err = GS_READ_E_ARGS;
        return -1;
    }

    got = gs_read_request_packet(r, qw + 2u, cap_qw - 1u);
    if (got < 0) return -1;                 /* s_last_err already names the law */

    qw[0] = 0u;                                     /* GS_VIF1_NOP, GS_VIF1_NOP */
    qw[1] = (uint64_t)GS_VIF1_FLUSHA
          | ((uint64_t)GS_VIF1_DIRECT(GS_READ_REQ_QWC) << 32);

    return (int32_t)GS_READ_BLOCK_QWC;
}
