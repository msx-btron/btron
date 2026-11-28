#include "ps2_gs_rec.h"
#include "ps2_gs_pack.h"

#define GS_REC_HEADROOM (2u + 3u * GS_REC_REGS_MAX + 1u)

#define GS_REC_NO_GROUP 0xFFFFFFFFu

#define GS_REC_TME(prim) (((prim) >> 4) & 1ULL)

static const uint32_t s_regs_flat[GS_REC_NREG_UNTEX] = { GS_NIB_RGBAQ, GS_NIB_XYZ2 };
static const uint32_t s_regs_tex[GS_REC_NREG_TEX] = { GS_NIB_RGBAQ, GS_NIB_ST, GS_NIB_XYZ2 };

static const uint32_t s_slot_flat[GS_REC_NREG_UNTEX] = { 0u, 2u };
static const uint32_t s_slot_tex[GS_REC_NREG_TEX] = { 0u, 1u, 2u };

static uint64_t s_qw[GS_REC_QW_CAP * 2u];
static gs_rec_sink s_sink;
static void *s_user;

static uint64_t s_prim;                  /* Active primitive configuration word */
static uint32_t s_op;                    /* Active primitive opcode */
static int      s_prim_set;              /* Non-zero if gs_rec_prim() has been called */
static uint64_t s_rgbaq;
static uint64_t s_st;
static uint32_t s_tag_at = GS_REC_NO_GROUP;  /* Buffer index of active GIF tag */
static uint32_t s_nloop;                 /* Vertex count in active group */
static uint32_t s_w;                     /* 64-bit words written in active buffer */
static uint32_t s_nreg = GS_REC_NREG_UNTEX;  /* Active register count (2 or 3) */

static uint64_t s_tail[2][GS_REC_REGS_MAX];
static uint64_t s_apex[GS_REC_REGS_MAX];

static uint32_t s_sends, s_verts, s_unsplittable;
static uint32_t s_prim_writes;

uint32_t gs_rec_sends(void) { return s_sends; }
uint32_t gs_rec_verts(void) { return s_verts; }
uint32_t gs_rec_unsplittable(void) { return s_unsplittable; }
uint32_t gs_rec_prim_writes(void) { return s_prim_writes; }

static int32_t s_span[4];               /* x low, y low, x high, y high */
static uint32_t s_span_n;              /* vertices in the span so far */
static uint32_t s_span_done;           /* the first group has closed: stop accumulating */
static int32_t s_span0[4];             /* the frozen span, outward-conservative integers */
static uint32_t s_span0_valid;

int gs_rec_bbox_first(int32_t *l, int32_t *t, int32_t *r, int32_t *b)
{
    if (!s_span0_valid) return -1;
    if (l) *l = s_span0[0];
    if (t) *t = s_span0[1];
    if (r) *r = s_span0[2];
    if (b) *b = s_span0[3];
    return 0;
}

void gs_rec_init(gs_rec_sink sink, void *user)
{
    s_sink = sink;
    s_user = user;
    s_prim = 0u;
    s_op = 0u;
    s_prim_set = 0;
    s_rgbaq = gs_pack_rgbaq(255u, 255u, 255u, 255u, GS_Q_ONE);
    s_st = gs_pack_st(0.0f, 0.0f);
    s_tag_at = GS_REC_NO_GROUP;
    s_nloop = 0u;
    s_w = 0u;
    s_nreg = GS_REC_NREG_UNTEX;
    s_sends = 0u;
    s_verts = 0u;
    s_unsplittable = 0u;
    s_prim_writes = 0u;
    s_span_n = 0u;
    s_span_done = 0u;
    s_span0_valid = 0u;
}

static void write_vertex(const uint64_t v[GS_REC_REGS_MAX]);

static int can_split(void)
{
    switch (s_op) {
    case GS_OP_POINT:   return 1;                    /* every vertex is one primitive */
    case GS_OP_LINE:    return (s_nloop % 2u) == 0u;
    case GS_OP_LINESTP: return s_nloop >= 2u;
    case GS_OP_TRI:     return (s_nloop % 3u) == 0u;
    case GS_OP_TRISTP:  return s_nloop >= 2u;
    case GS_OP_TRIFAN:  return s_nloop >= 2u;
    case GS_OP_SPRITE:  return (s_nloop % 2u) == 0u;
    default:            return 0;
    }
}

static void reemit_continuation(void)
{
    const uint64_t *first;
    uint64_t a[GS_REC_REGS_MAX], b[GS_REC_REGS_MAX];
    uint32_t i;

    if (s_op != GS_OP_TRISTP && s_op != GS_OP_LINESTP && s_op != GS_OP_TRIFAN) return;

    first = (s_op == GS_OP_TRIFAN) ? s_apex : s_tail[0];
    for (i = 0; i < GS_REC_REGS_MAX; i++) {
        a[i] = first[i];
        b[i] = s_tail[1][i];
    }

    write_vertex(a);
    write_vertex(b);
}

static void close_group(void)
{
    if (s_tag_at == GS_REC_NO_GROUP) return;

    if (s_nloop == 0u) {

        s_w = 0u;
        s_tag_at = GS_REC_NO_GROUP;
        return;
    }

    if (!s_span_done) {
        if (s_span_n != 0u) {
            s_span0[0] = s_span[0];
            s_span0[1] = s_span[1];
            s_span0[2] = s_span[2];
            s_span0[3] = s_span[3];
            s_span0_valid = 1u;
        }
        s_span_done = 1u;
    }

    s_qw[s_tag_at] = gs_pack_giftag(s_nloop, 1u, 1u, s_prim, GS_FLG_REGLIST, s_nreg);

    if ((s_w & 1u) != 0u) s_qw[s_w++] = 0u;

    if (s_sink) s_sink(s_user, s_qw, s_w / 2u);
    s_sends++;

    s_w = 0u;
    s_nloop = 0u;
    s_tag_at = GS_REC_NO_GROUP;
}

static const uint32_t s_gp_prim[1] = { GS_GP_PRIM };

static void open_group(void)
{
    const uint32_t *regs;
    uint64_t prim = s_prim;

    if (s_tag_at != GS_REC_NO_GROUP) return;

    if (gs_rec_ad(&prim, s_gp_prim, 1u) == 0) s_prim_writes++;

    s_nreg = GS_REC_TME(s_prim) ? GS_REC_NREG_TEX : GS_REC_NREG_UNTEX;
    regs = (s_nreg == GS_REC_NREG_TEX) ? s_regs_tex : s_regs_flat;

    s_qw[s_w]      = gs_pack_giftag(0u, 1u, 1u, s_prim, GS_FLG_REGLIST, s_nreg);
    s_qw[s_w + 1u] = gs_pack_regs(regs, s_nreg);
    s_tag_at = s_w;
    s_w += 2u;
    s_span_n = 0u;
}

static void write_vertex(const uint64_t v[GS_REC_REGS_MAX])
{
    const uint32_t *slot = (s_nreg == GS_REC_NREG_TEX) ? s_slot_tex : s_slot_flat;
    uint32_t i;

    if (s_nloop == 0u) {
        for (i = 0; i < GS_REC_REGS_MAX; i++) s_apex[i] = v[i];
    }

    for (i = 0; i < GS_REC_REGS_MAX; i++) s_tail[0][i] = s_tail[1][i];
    for (i = 0; i < GS_REC_REGS_MAX; i++) s_tail[1][i] = v[i];

    for (i = 0u; i < s_nreg; i++) s_qw[s_w++] = v[slot[i]];
    s_nloop++;
}

void gs_rec_prim(uint64_t prim)
{
    close_group();

    s_prim = prim;
    s_op = (uint32_t)(prim & 0x7u);
    s_prim_set = 1;
}

void gs_rec_color(uint32_t r, uint32_t g, uint32_t b, uint32_t a)
{

    s_rgbaq = gs_pack_rgbaq(r, g, b, a, GS_Q_ONE);
}

void gs_rec_texcoord(float s, float t)
{
    s_st = gs_pack_st(s, t);
}

int gs_rec_vertex(int32_t x_px, int32_t y_px, uint32_t z)
{
    const uint32_t nreg = GS_REC_TME(s_prim) ? GS_REC_NREG_TEX : GS_REC_NREG_UNTEX;

    uint32_t room = nreg + (nreg & 1u) + (s_tag_at == GS_REC_NO_GROUP ? 2u : 0u);
    uint64_t v[GS_REC_REGS_MAX];

    if (!s_prim_set) return -1;

    v[0] = s_rgbaq;
    v[1] = s_st;
    v[2] = gs_pack_xyz2(gs_vertex_coord16(x_px), gs_vertex_coord16(y_px), z);

    if (!s_span_done) {
        if (s_span_n == 0u) {
            s_span[0] = s_span[2] = x_px;
            s_span[1] = s_span[3] = y_px;
            s_span_n = 1u;
        } else {
            if (x_px < s_span[0]) s_span[0] = x_px;
            if (x_px > s_span[2]) s_span[2] = x_px;
            if (y_px < s_span[1]) s_span[1] = y_px;
            if (y_px > s_span[3]) s_span[3] = y_px;
            s_span_n++;
        }
    }

    if (s_w + room > GS_REC_QW_CAP * 2u) {

        if (!can_split()) {
            s_unsplittable++;
            return -1;
        }
        close_group();
        open_group();
        reemit_continuation();
    } else if (s_w + room > GS_REC_QW_CAP * 2u - GS_REC_HEADROOM && can_split()) {

        close_group();
        open_group();
        reemit_continuation();
    } else if (s_tag_at == GS_REC_NO_GROUP) {
        open_group();
    }

    write_vertex(v);
    s_verts++;
    return 0;
}

void gs_rec_end(void)
{
    close_group();
}

static const uint32_t s_regs_ad[1] = { GS_NIB_AD };

int gs_rec_ad(const uint64_t *data, const uint32_t *gp_offs, uint32_t n)
{
    uint32_t i, total;

    if (n == 0u) return 0;
    if (data == 0 || gp_offs == 0) return -1;

    total = GS_REC_AD_QWC(n);          /* one tag quadword, then one per register write */
    if (total > GS_REC_QW_CAP) return -1;

    close_group();

    s_qw[0]      = gs_pack_giftag(n, 1u, 0u, 0u, GS_FLG_PACKED, 1u);
    s_qw[1]      = gs_pack_regs(s_regs_ad, 1u);
    for (i = 0; i < n; i++) {

        s_qw[2u + 2u * i]      = data[i];
        s_qw[2u + 2u * i + 1u] = (uint64_t)(gp_offs[i] & 0x7Fu);
    }

    if (s_sink) s_sink(s_user, s_qw, total);
    s_sends++;
    return 0;
}
