#include "ps2_gs_tex.h"

#include "ps2_gs.h"                       /* GS_PSM_CT32, the one format this port uploads */
#include "ps2_gs_pack.h"
#include "ps2_gs_vram.h"

static gs_vram_t s_vram;
static gs_tex_t s_reg[GS_TEX_MAX];
static uint32_t s_n;
static gs_tex_sink s_sink;

static int pow2_exp(uint32_t n, uint32_t *out)
{
    uint32_t e = 0u;

    if (n == 0u || (n & (n - 1u)) != 0u) return -1;
    while ((1u << e) != n) e++;
    *out = e;
    return 0;
}

void gs_tex_install_sink(gs_tex_sink sink)
{
    s_sink = sink;
}

static uint64_t clamp_for(uint32_t px_w, uint32_t px_h, uint32_t pad_w, uint32_t pad_h)
{
    uint32_t wms, wmt, maxu, maxv;

    if (px_w < pad_w && px_w > 0u) {
        wms  = GS_CLAMP_EDGE;
        maxu = px_w - 1u;
    } else {
        wms  = GS_REPEAT;
        maxu = pad_w - 1u;
    }
    if (px_h < pad_h && px_h > 0u) {
        wmt  = GS_CLAMP_EDGE;
        maxv = px_h - 1u;
    } else {
        wmt  = GS_REPEAT;
        maxv = pad_h - 1u;
    }
    return gs_pack_clamp(wms, wmt, 0u, maxu, 0u, maxv);
}

static void hand_over(uint32_t index)
{
    if (s_sink != 0) s_sink(index);
}

void gs_tex_init(void)
{
    uint32_t i;

    gs_vram_init(&s_vram);
    for (i = 0; i < GS_TEX_MAX; i++) s_reg[i] = (gs_tex_t){0};
    s_n = 0u;
    s_sink = 0;
}

const gs_tex_t *gs_tex_register(const void *plane, uint32_t px_w, uint32_t px_h,
                                uint32_t pad_w, uint32_t pad_h)
{
    gs_tex_t *slot = 0;
    uint32_t i, index, tw_exp, th_exp, byte, tba, span;
    int recycled;

    if (plane == 0 || px_w == 0u || px_h == 0u) return 0;
    if (pow2_exp(pad_w, &tw_exp) != 0 || pow2_exp(pad_h, &th_exp) != 0) return 0;

    if (px_w > pad_w || px_h > pad_h) return 0;

    recycled = 0;
    for (i = 0; i < s_n; i++) {
        if (s_reg[i].plane != plane) continue;

        if (s_reg[i].pad_w == pad_w && s_reg[i].pad_h == pad_h) {
            s_reg[i].px_w = px_w;
            s_reg[i].px_h = px_h;
            s_reg[i].clamp = clamp_for(px_w, px_h, pad_w, pad_h);
            s_reg[i].pending = 1;
            hand_over(i);
            return &s_reg[i];
        }

        slot = &s_reg[i];
        index = i;
        recycled = 1;
        break;
    }

    if (slot == 0) {

        for (i = 0u; i < s_n; i++) {
            if (s_reg[i].plane != 0) continue;
            slot  = &s_reg[i];
            index = i;
            break;
        }

        if (slot == 0) {
            if (s_n == GS_TEX_MAX) return 0;
            index = s_n;
            slot = &s_reg[s_n];
        }
    }

    span = gs_vram_tex_bytes(pad_w, pad_h);
    if (gs_vram_take_tex(&s_vram, span, &byte) != 0 || gs_vram_tba(byte, &tba) != 0) {

        if (recycled) {

            gs_vram_free(&s_vram, slot->byte);
            slot->plane = 0;
            slot->pending = 0;
            slot->byte  = 0;
        }
        return 0;
    }

    *slot = (gs_tex_t){0};
    slot->plane   = plane;
    slot->px_w    = px_w;
    slot->px_h    = px_h;
    slot->pad_w   = pad_w;
    slot->pad_h   = pad_h;
    slot->byte    = byte;
    slot->tba     = tba;
    slot->tbw     = gs_vram_fbw(pad_w);
    slot->tw_exp  = tw_exp;
    slot->th_exp  = th_exp;
    slot->qwc     = pad_w * pad_h / 4u;   /* four bytes a texel, sixteen a quadword */

    slot->tex0 = gs_pack_tex0(tba, slot->tbw, GS_PSM_CT32, tw_exp, th_exp,
                              1u, 0u, 0u, 0u, 0u, 0u, 0u);
    slot->tex1 = gs_pack_tex1(0u, 0u, GS_FILTER_LINEAR, GS_FILTER_LINEAR,
                              0u, 0u, 0u);

    slot->clamp = clamp_for(px_w, px_h, pad_w, pad_h);
    slot->pending = 1;

    if (!recycled && index >= s_n) s_n = index + 1u;

    hand_over(index);
    return slot;
}

const gs_tex_t *gs_tex_find(const void *plane)
{
    uint32_t i;

    if (plane == 0) return 0;
    for (i = 0; i < s_n; i++)
        if (s_reg[i].plane == plane) return &s_reg[i];
    return 0;
}

uint32_t gs_tex_count(void) { return s_n; }

const gs_tex_t *gs_tex_at(uint32_t i)
{
    return (i < s_n) ? &s_reg[i] : 0;
}

void gs_tex_uploaded(uint32_t i)
{
    if (i < s_n) s_reg[i].pending = 0;
}

uint32_t gs_tex_pending(void)
{
    uint32_t i, n = 0u;

    for (i = 0; i < s_n; i++)
        if (s_reg[i].pending) n++;
    return n;
}

uint32_t gs_tex_vram_left(void)
{
    return gs_vram_left(&s_vram);
}

int gs_tex_free(const void *plane)
{
    uint32_t i;

    if (plane == 0) return -1;
    for (i = 0; i < s_n; i++) {
        if (s_reg[i].plane == plane) {

            gs_vram_free(&s_vram, s_reg[i].byte);
            s_reg[i].plane = 0;
            s_reg[i].pending = 0;
            s_reg[i].byte = 0;

            gs_tex_compact();
            return 0;
        }
    }
    return -1;
}

uint32_t gs_tex_evict_all(void)
{
    uint32_t i, n = 0u;

    for (i = 0u; i < s_n; i++) {
        if (s_reg[i].plane == 0) continue;
        gs_vram_free(&s_vram, s_reg[i].byte);
        s_reg[i].plane = 0;
        s_reg[i].pending = 0;
        s_reg[i].byte = 0;
        n++;
    }
    gs_tex_compact();
    return n;
}

uint32_t gs_tex_compact(void)
{
    while (s_n > 0 && s_reg[s_n - 1].plane == 0) {
        s_n--;
    }
    return gs_vram_compact(&s_vram);
}

uint32_t gs_tex_zbuf_byte(void)
{

    return (GS_VRAM_BYTES - 122u * GS_PAGE_FRAME);
}
