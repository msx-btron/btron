#include "backend_eegs.h"

#include "grid_map.h"                       /* TGL_GRID_REFUSE_*: the `why=` codes */

#include "../../../drivers/playstation2/ps2_gs_pack.h"
#include "../../../drivers/playstation2/ps2_gs_rec.h"

#define EEGS_CONTEXT 0u

#define EEGS_GRID_XY_LIMIT ((int32_t)(GS_XYOFFSET_PAGE / 16u))

#define EEGS_Z 0u

static uint64_t s_prim_live;
static int      s_prim_valid;
static uint32_t s_prims;

static uint32_t s_brighten_live;

static const gs_tex_t *s_tex_live;
static uint32_t s_tex_switches;
static uint32_t s_tex_missing;
static int      s_depth_test_active;

static uint32_t s_colour_prev;
static uint32_t s_colour_first;
static uint32_t s_colour_last;
static uint32_t s_colour_changes;
static uint32_t s_colour_verts;

static uint32_t s_prim_iip;
static uint32_t s_prim_tme;
static uint32_t s_prim_decl;

static void count_colour(uint32_t rgba)
{
    if (s_colour_verts == 0u) s_colour_first = rgba;
    if (s_colour_verts != 0u && rgba != s_colour_prev) s_colour_changes++;
    s_colour_prev = rgba;
    s_colour_last = rgba;
    s_colour_verts++;
}

#define EEGS_WIDE_TRI_PX 32768u    /* doubled area threshold: 256x128 pixel wedge */

static uint32_t s_wide_tri;
static uint32_t s_wide_flat;
static uint32_t s_big_area;
static uint32_t s_big_c0, s_big_c1, s_big_c2;
static uint32_t s_big_smooth;

static void count_wide(const eegs_vertex_t *a, const eegs_vertex_t *b, const eegs_vertex_t *c,
                       uint32_t smooth)
{
    const int32_t ux = b->x_px - a->x_px, uy = b->y_px - a->y_px;
    const int32_t vx = c->x_px - a->x_px, vy = c->y_px - a->y_px;
    int32_t cross = ux * vy - uy * vx;
    uint32_t area2;

    if (cross < 0) cross = -cross;
    area2 = (uint32_t)cross;
    if (area2 < EEGS_WIDE_TRI_PX) return;

    s_wide_tri++;
    if (a->rgba == b->rgba && b->rgba == c->rgba) s_wide_flat++;
    if (area2 <= s_big_area) return;

    s_big_area = area2;
    s_big_c0 = a->rgba;
    s_big_c1 = b->rgba;
    s_big_c2 = c->rgba;
    s_big_smooth = smooth;
}

static uint32_t s_prim_moves;

static uint32_t s_grid_batch;
static uint32_t s_grid_slow;
static uint32_t s_grid_why;
static uint32_t s_grid_over;

static int      s_dual_context_en = 1;

void eegs_enable_dual_context(int enable)
{
    s_dual_context_en = enable ? 1 : 0;
}

int eegs_is_dual_context(void)
{
    return s_dual_context_en;
}

#define EEGS_CHAIN_EMPTY ((int32_t)0x7FFFFFFF)

static eegs_chain_rec s_chain[EEGS_CHAIN_MAX];
static eegs_chain_rec s_chain_open;
static uint32_t s_chain_n;
static uint32_t s_chain_drop;
static uint32_t s_chain_live;

static uint32_t s_chain_limit;
static uint32_t s_chain_opened;
static uint32_t s_chain_refused;
static uint32_t s_chain_refusing;

void     eegs_chain_set_limit(uint32_t n) { s_chain_limit = n; s_chain_refusing = 0u; }
uint32_t eegs_chain_limit(void)  { return s_chain_limit; }
uint32_t eegs_chain_refused(void) { return s_chain_refused; }

static void chain_begin(uint64_t prim)
{
    if (s_chain_live) {
        if (s_chain_n < EEGS_CHAIN_MAX) s_chain[s_chain_n++] = s_chain_open;
        else s_chain_drop++;
    }
    s_chain_open.prim = (uint32_t)prim;
    s_chain_open.nverts = 0u;
    s_chain_open.nprims = 0u;
    s_chain_open.l = EEGS_CHAIN_EMPTY;
    s_chain_open.t = EEGS_CHAIN_EMPTY;
    s_chain_open.r = 0;
    s_chain_open.b = 0;
    s_chain_open.c0 = 0u;
    s_chain_open.clast = 0u;
    s_chain_live = 1u;
    s_chain_opened++;
}

static void chain_vertex(const eegs_vertex_t *v)
{
    if (!s_chain_live) return;
    if (s_chain_open.nverts == 0u) s_chain_open.c0 = v->rgba;
    s_chain_open.clast = v->rgba;
    if (s_chain_open.nverts == 0u || v->x_px < s_chain_open.l) s_chain_open.l = v->x_px;
    if (s_chain_open.nverts == 0u || v->x_px > s_chain_open.r) s_chain_open.r = v->x_px;
    if (s_chain_open.nverts == 0u || v->y_px < s_chain_open.t) s_chain_open.t = v->y_px;
    if (s_chain_open.nverts == 0u || v->y_px > s_chain_open.b) s_chain_open.b = v->y_px;
    s_chain_open.nverts++;
}

static void chain_prim(void)
{
    if (s_chain_live && !s_chain_refusing) s_chain_open.nprims++;
}

uint32_t eegs_chain_count(void) { return s_chain_n; }
uint32_t eegs_chain_dropped(void) { return s_chain_drop; }

const eegs_chain_rec *eegs_chain_at(uint32_t i)
{
    return i < s_chain_n ? &s_chain[i] : 0;
}

static uint64_t prim_word(uint32_t op, const eegs_tri_state_t st)
{

    uint32_t ctxt = EEGS_CONTEXT;
    if (s_dual_context_en && st.brighten && !st.textured) {
        ctxt = 1u;
    }
    return gs_pack_prim(op, st.smooth ? 1u : 0u, st.textured ? 1u : 0u,
                        st.blended ? 1u : 0u, ctxt, 0u);
}

static void select_prim(uint64_t prim)
{
    /* Update brighten state from the PRIM word (ABE bit 6 and CTXT bit 9) */
    s_brighten_live = ((prim & (1ULL << 6)) != 0u && (prim & (1ULL << 9)) != 0u) ? 1u : 0u;

    if (s_prim_valid && s_prim_live == prim)
        return;

    /* Record shading mode diagnostics (IIP = Gouraud, TME = Texture Enable) */
    if (prim & (1ULL << 3)) s_prim_iip++;
    if (prim & (1ULL << 4)) s_prim_tme++;

    /* Enforce diagnostic cutoff limit */
    if (s_chain_limit != 0u && s_chain_opened >= s_chain_limit) {
        s_chain_refused++;
        s_chain_refusing = 1u;
        return;
    }
    s_prim_decl++;

    chain_begin(prim);
    gs_rec_prim(prim);
    s_prim_live = prim;
    s_prim_valid = 1;
    s_prim_moves++;
}

static void emit_vertex(const eegs_vertex_t *v)
{
    float s = v->s;
    float t = v->t;
    uint32_t rgba;

    if (s_chain_refusing) return;
    chain_vertex(v);
    rgba = v->rgba;

    if (s_brighten_live) {
        uint32_t r = rgba & 0xFFu;
        uint32_t g = (rgba >> 8) & 0xFFu;
        uint32_t b = (rgba >> 16) & 0xFFu;
        uint32_t max = r > g ? r : g;
        if (b > max) max = b;
        rgba = (rgba & 0x00FFFFFFu) | ((uint32_t)((max * 128u + 127u) / 255u) << 24);
    }

    if (s_tex_live != 0 && (s_tex_live->tw_exp != 0 || s_tex_live->th_exp != 0)) {
        s = gs_float_scale_pow2(s, s_tex_live->tw_exp);
        t = gs_float_scale_pow2(t, s_tex_live->th_exp);
    }
    gs_rec_color(rgba & 0xFFu, (rgba >> 8) & 0xFFu,
                 (rgba >> 16) & 0xFFu, (rgba >> 24) & 0xFFu);
    count_colour(rgba);
    gs_rec_texcoord(s, t);
    gs_rec_vertex(v->x_px, v->y_px, v->z);
}

void eegs_frame_begin(gs_rec_sink sink, void *user)
{
    gs_rec_init(sink, user);
    s_prim_valid = 0;
    s_prim_live = 0u;
    s_brighten_live = 0u;
    s_prims = 0u;
    s_tex_live = 0;
    s_tex_switches = 0u;
    s_tex_missing = 0u;
    s_prim_moves = 0u;
    s_colour_prev = s_colour_first = s_colour_last = 0u;
    s_colour_changes = s_colour_verts = 0u;
    s_prim_iip = s_prim_tme = s_prim_decl = 0u;
    s_wide_tri = s_wide_flat = s_big_area = 0u;
    s_big_c0 = s_big_c1 = s_big_c2 = s_big_smooth = 0u;
    s_grid_batch = 0u;
    s_grid_slow = 0u;
    s_grid_why = TGL_GRID_REFUSE_NONE;
    s_grid_over = 0u;
    s_depth_test_active = 0;
    s_chain_n = 0u;
    s_chain_drop = 0u;
    s_chain_live = 0u;
    s_chain_opened = 0u;
    s_chain_refused = 0u;
    s_chain_refusing = 0u;
}

void eegs_frame_end(void)
{
    gs_rec_end();

    if (s_chain_live) {
        if (s_chain_n < EEGS_CHAIN_MAX) s_chain[s_chain_n++] = s_chain_open;
        else s_chain_drop++;
        s_chain_live = 0u;
    }
    s_prim_valid = 0;
    s_tex_live = 0;
}

void eegs_texture(const gs_tex_t *t)
{

    static const uint32_t regs[3] = { GS_GP_CLAMP_1, GS_GP_TEX0_1, GS_GP_TEX1_1 };
    uint64_t words[3];

    if (t == s_tex_live) return;

    s_tex_live = t;
    if (t == 0) return;

    words[0] = t->clamp;
    words[1] = t->tex0;
    words[2] = t->tex1;
    gs_rec_ad(words, regs, 3u);

    s_prim_valid = 0;
    s_tex_switches++;
}

static eegs_tri_state_t need_plane(eegs_tri_state_t st)
{
    if (st.textured && s_tex_live == 0) {
        st.textured = 0u;
        s_tex_missing++;
    }
    return st;
}

void eegs_triangle(const eegs_vertex_t v[3], eegs_tri_state_t st)
{
    if (st.depth_test) s_depth_test_active = 1;
    st = need_plane(st);
    count_wide(&v[0], &v[1], &v[2], st.smooth);
    select_prim(prim_word(GS_OP_TRI, st));
    emit_vertex(&v[0]);
    emit_vertex(&v[1]);
    emit_vertex(&v[2]);
    s_prims++;
    chain_prim();
}

static void emit_point(const tgl_grid_pt_t *p)
{
    eegs_vertex_t v;

    v.x_px = p->x_px;
    v.y_px = p->y_px;
    v.z = 0u;
    v.s = 0.0f;
    v.t = 0.0f;
    v.rgba = p->rgba;
    emit_vertex(&v);
}

int eegs_grid_strip(const tgl_grid_map_t *m, const tgl_grid_pt_t *pts, int rows, int cols)
{
    eegs_tri_state_t st;
    uint32_t         over = 0u;
    const int npts = rows * cols;
    int r, c, i, submitted = 0;

    if (m == 0 || pts == 0 || rows < 2 || cols < 1) {
        s_grid_slow++;
        s_grid_why = TGL_GRID_REFUSE_ARG;
        return -1;
    }
    if (!m->ok) {
        s_grid_slow++;
        s_grid_why = m->refuse ? m->refuse : TGL_GRID_REFUSE_UNSET;
        return -1;
    }

    for (i = 0; i < npts; i++) {
        if (pts[i].x_px < -EEGS_GRID_XY_LIMIT || pts[i].x_px >= EEGS_GRID_XY_LIMIT ||
            pts[i].y_px < -EEGS_GRID_XY_LIMIT || pts[i].y_px >= EEGS_GRID_XY_LIMIT) {
            s_grid_slow++;
            s_grid_why = TGL_GRID_REFUSE_RANGE;
            return -1;
        }
        if (pts[i].x_px < m->vp_x0 || pts[i].x_px > m->vp_x1 ||
            pts[i].y_px < m->vp_y0 || pts[i].y_px > m->vp_y1)
            over++;
    }
    s_grid_over += over;

    /* Clear texture binding for untextured strip */
    eegs_texture(0);

    st.smooth = m->smooth ? 1u : 0u;
    st.textured = 0u;
    st.blended = m->blended ? 1u : 0u;
    st.brighten = m->brighten ? 1u : 0u;
    st.depth_test = 0u;

    select_prim(prim_word(GS_OP_TRISTP, st));

    for (r = 0; r < rows - 1; r++) {
        for (c = 0; c < cols; c++) {
            const int col = (r & 1) ? (cols - 1 - c) : c;

            emit_point(&pts[r * cols + col]);
            emit_point(&pts[(r + 1) * cols + col]);
            submitted += 2;
        }
    }

    /* A strip of n vertices generates n - 2 triangles */
    if (submitted >= 3) s_prims += (uint32_t)(submitted - 2);
    if (s_chain_live && submitted >= 3) s_chain_open.nprims += (uint32_t)(submitted - 2);
    s_grid_batch++;
    return submitted;
}

int eegs_tex_quads(const tgl_tex_map_t *m, const tgl_tex_pt_t *pts, int nquads)
{
    eegs_tri_state_t st;
    uint32_t         over = 0u;
    const int        npts = nquads * 4;
    int              q, i;

    if (m == 0 || pts == 0 || nquads < 1) {
        s_grid_slow++;
        s_grid_why = TGL_GRID_REFUSE_ARG;
        return -1;
    }
    if (!m->g.ok) {
        s_grid_slow++;
        s_grid_why = m->g.refuse ? m->g.refuse : TGL_GRID_REFUSE_UNSET;
        return -1;
    }

    for (i = 0; i < npts; i++) {
        if (pts[i].x_px < -EEGS_GRID_XY_LIMIT || pts[i].x_px >= EEGS_GRID_XY_LIMIT ||
            pts[i].y_px < -EEGS_GRID_XY_LIMIT || pts[i].y_px >= EEGS_GRID_XY_LIMIT) {
            s_grid_slow++;
            s_grid_why = TGL_GRID_REFUSE_RANGE;
            return -1;
        }
        if (pts[i].x_px < m->g.vp_x0 || pts[i].x_px > m->g.vp_x1 ||
            pts[i].y_px < m->g.vp_y0 || pts[i].y_px > m->g.vp_y1)
            over++;
    }
    s_grid_over += over;

    eegs_texture(gs_tex_find(m->pixmap));

    st.smooth   = m->g.smooth ? 1u : 0u;
    st.textured = 1u;
    st.blended  = m->g.blended ? 1u : 0u;
    st.brighten = m->g.brighten ? 1u : 0u;
    st.depth_test = 0u;

    for (q = 0; q < nquads; q++) {
        const tgl_tex_pt_t *p = &pts[q * 4];
        eegs_vertex_t       v[3];
        int                 k;

        /* Quad decomposition: (v0, v1, v2) then (v0, v2, v3) */
        for (k = 0; k < 3; k++) {
            const tgl_tex_pt_t *s = (k == 0) ? &p[0] : (k == 1) ? &p[1] : &p[2];
            v[k].x_px = s->x_px;
            v[k].y_px = s->y_px;
            v[k].z    = 0u;
            v[k].s    = s->s;
            v[k].t    = s->t;
            v[k].rgba = s->rgba;
        }
        eegs_triangle(v, st);

        v[1].x_px = p[2].x_px; v[1].y_px = p[2].y_px; v[1].z = 0u;
        v[1].s = p[2].s; v[1].t = p[2].t; v[1].rgba = p[2].rgba;
        v[2].x_px = p[3].x_px; v[2].y_px = p[3].y_px; v[2].z = 0u;
        v[2].s = p[3].s; v[2].t = p[3].t; v[2].rgba = p[3].rgba;
        eegs_triangle(v, st);
    }

    s_grid_batch++;
    return nquads * 2;
}

void eegs_line(const eegs_vertex_t v[2], const eegs_tri_state_t st)
{
    if (st.depth_test) s_depth_test_active = 1;
    select_prim(prim_word(GS_OP_LINE, st));
    emit_vertex(&v[0]);
    emit_vertex(&v[1]);
    s_prims++;
    chain_prim();
}

void eegs_point(const eegs_vertex_t v[1], const eegs_tri_state_t st)
{
    if (st.depth_test) s_depth_test_active = 1;
    select_prim(prim_word(GS_OP_POINT, st));
    emit_vertex(&v[0]);
    s_prims++;
    chain_prim();
}

void eegs_clear(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t rgba)
{
    eegs_vertex_t v[3];
    eegs_tri_state_t st;
    uint64_t test_off, test_on;
    uint32_t gp_test;
    st.smooth = 0u;
    st.textured = 0u;
    st.blended = 0u;
    st.brighten = 0u;                    /* a clear is a clear: it replaces, whatever the blend state */
    st.depth_test = 0u;

    test_off = gs_pack_test(0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    test_on  = gs_pack_test(0u, 0u, 0u, 0u, 0u, 0u, 1u, 2u);
    gp_test  = GS_GP_TEST_1;
    (void)gs_rec_ad(&test_off, &gp_test, 1u);
    s_prim_valid = 0;

    /* (v0, v1, v2): (x0,y0) -> (x1,y0) -> (x1,y1) */
    v[0].x_px = x0; v[0].y_px = y0; v[0].z = 0u; v[0].s = 0.0f; v[0].t = 0.0f; v[0].rgba = rgba;
    v[1].x_px = x1; v[1].y_px = y0; v[1].z = 0u; v[1].s = 0.0f; v[1].t = 0.0f; v[1].rgba = rgba;
    v[2].x_px = x1; v[2].y_px = y1; v[2].z = 0u; v[2].s = 0.0f; v[2].t = 0.0f; v[2].rgba = rgba;
    eegs_triangle(v, st);

    /* (v0, v2, v3): (x0,y0) -> (x1,y1) -> (x0,y1) */
    v[0].x_px = x0; v[0].y_px = y0; v[0].z = 0u; v[0].s = 0.0f; v[0].t = 0.0f; v[0].rgba = rgba;
    v[1].x_px = x1; v[1].y_px = y1; v[1].z = 0u; v[1].s = 0.0f; v[1].t = 0.0f; v[1].rgba = rgba;
    v[2].x_px = x0; v[2].y_px = y1; v[2].z = 0u; v[2].s = 0.0f; v[2].t = 0.0f; v[2].rgba = rgba;
    eegs_triangle(v, st);

    (void)gs_rec_ad(&test_on, &gp_test, 1u);
    s_prim_valid = 0;
}

uint32_t eegs_prims(void) { return s_prims; }
uint32_t eegs_verts(void) { return gs_rec_verts(); }
uint32_t eegs_grid_batch(void) { return s_grid_batch; }
uint32_t eegs_grid_slow(void) { return s_grid_slow; }
uint32_t eegs_grid_why(void) { return s_grid_why; }
uint32_t eegs_grid_over(void) { return s_grid_over; }
uint32_t eegs_tex_switches(void) { return s_tex_switches; }
uint32_t eegs_tex_missing(void) { return s_tex_missing; }
uint32_t eegs_prim_moves(void) { return s_prim_moves; }
uint32_t eegs_colour_changes(void) { return s_colour_changes; }
uint32_t eegs_colour_first(void) { return s_colour_first; }
uint32_t eegs_colour_last(void) { return s_colour_last; }
uint32_t eegs_colour_verts(void) { return s_colour_verts; }
uint32_t eegs_prim_iip(void) { return s_prim_iip; }
uint32_t eegs_prim_tme(void) { return s_prim_tme; }
uint32_t eegs_prim_decl(void) { return s_prim_decl; }

uint32_t eegs_wide_tri(void)    { return s_wide_tri; }
uint32_t eegs_wide_flat(void)   { return s_wide_flat; }
uint32_t eegs_big_area(void)    { return s_big_area; }
uint32_t eegs_big_c0(void)      { return s_big_c0; }
uint32_t eegs_big_c1(void)      { return s_big_c1; }
uint32_t eegs_big_c2(void)      { return s_big_c2; }
uint32_t eegs_big_smooth(void)  { return s_big_smooth; }
int      eegs_depth_test_active(void) { return s_depth_test_active; }
