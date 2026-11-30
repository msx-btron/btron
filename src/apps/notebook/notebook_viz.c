/*
 * Math Visualizer. Same frame as the Synth Visualizer: 760 by 520,
 * menu, HAL eye, four pills, bottom strip. Left and Right change the
 * station. Up and Down change the part named in the BMF header.
 * The bottom strip edits only that part's expression.
 */
#include "notebook_int.h"

#include <btron/notebook.h>
#include <btron/wnd.h>
#include <btron/dp.h>
#include <btron/app_menu.h>
#include <btron/troncode.h>
#include <btron/event.h>
#include <btron/libc_shim.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HAL_COL_BG      0xFF050609u
#define HAL_COL_PANEL   0xFF0A0D13u
#define HAL_COL_PAPER   0xFFE6E1D6u
#define HAL_COL_AMBER   0xFFE8A454u
#define HAL_COL_CYAN    0xFF7FD4CCu
#define HAL_COL_RED     0xFFD93829u
#define HAL_COL_RED_HI  0xFFFF8877u
#define HAL_COL_DIM     0xFF6B6862u
#define HAL_COL_LINE    0xFF2E2418u
#define HAL_COL_GRID    0xFF141922u
#define HAL_COL_PILL_BG 0xFF0F131Cu

#define NB_NX 18
#define NB_NY 12

enum {
    V_ABOUT = 1,
    V_CLOSE,
    V_PREV_ST,
    V_NEXT_ST,
    V_PREV_PT,
    V_NEXT_PT,
    V_RELOAD
};

typedef struct NbSeg {
    float ax, ay, bx, by, depth;
    int cyan;
} NbSeg;

static WND *s_viz;
static APP_MENU_BAR s_menu;
static int s_menu_ok;
static int s_hold;
static int s_hlr = 1;
static NbSeg s_seg[480];
static int s_nseg;
static int s_built_gen = -1;
static int s_built_w;
static int s_built_h;
static int s_built_hlr = -1;

static void get_top_pills(H w, RECT *r_play, RECT *r_deck, RECT *r_edit, RECT *r_run) {
    H y0 = NB_MENU_H + 8;
    H y1 = NB_MENU_H + 28;
    H x = (H)(w - 10);
    *r_run  = (RECT){ (H)(x - 44), y0, x, y1 }; x = (H)(x - 50);
    *r_edit = (RECT){ (H)(x - 48), y0, x, y1 }; x = (H)(x - 54);
    *r_deck = (RECT){ (H)(x - 48), y0, x, y1 }; x = (H)(x - 54);
    *r_play = (RECT){ (H)(x - 68), y0, x, y1 };
}

static void draw_pill(GDEV *dev, const RECT *r, const char *lbl, COLOR fg, COLOR border) {
    fill_rec(dev, r, HAL_COL_PILL_BG);
    set_col(dev, border, HAL_COL_PILL_BG);
    drw_rec(dev, r);
    drw_tc_string(dev, (H)(r->left + 6), (H)(r->top + 3), lbl, fg, HAL_COL_PILL_BG);
}

static int in_rect(H x, H y, const RECT *r) {
    return x >= r->left && x < r->right && y >= r->top && y < r->bottom;
}

static void draw_clipped(GDEV *dev, H x, H y, H max_right, const char *s, COLOR fg, COLOR bg) {
    char buf[256];
    int avail;
    int len;
    int n;
    if (!s || !s[0] || max_right <= x + 8) return;
    avail = (int)(max_right - x);
    len = (int)strlen(s);
    if (tc_calc_string_width(s, len) <= avail) {
        drw_tc_string(dev, x, y, s, fg, bg);
        return;
    }
    n = (len < (int)sizeof(buf) - 4) ? len : (int)sizeof(buf) - 4;
    while (n > 0) {
        memcpy(buf, s, (size_t)n);
        buf[n] = '.'; buf[n + 1] = '.'; buf[n + 2] = '.'; buf[n + 3] = '\0';
        if (tc_calc_string_width(buf, n + 3) <= avail) break;
        n--;
    }
    if (n > 0) drw_tc_string(dev, x, y, buf, fg, bg);
}

static int seg_far(const void *a, const void *b) {
    const NbSeg *sa = (const NbSeg *)a;
    const NbSeg *sb = (const NbSeg *)b;
    if (sa->depth < sb->depth) return -1;
    if (sa->depth > sb->depth) return 1;
    return 0;
}

static int sample_h(const char *expr, double x, double y, float *h) {
    NbCx z;
    char err[8];
    if (nb_cx_eval(expr, x, y, &z, err, (int)sizeof err) != 0) return -1;
    if (!isfinite(z.re) || !isfinite(z.im)) return -1;
    *h = (float)nb_cx_height(z);
    return isfinite(*h) ? 0 : -1;
}

static void cam(float x, float y, float z, float *sx, float *sy, float *depth) {
    const float yaw = 0.55f;
    const float pitch = 0.62f;
    float xr = x * cosf(yaw) - y * sinf(yaw);
    float yr = x * sinf(yaw) + y * cosf(yaw);
    float cp = cosf(pitch);
    float sp = sinf(pitch);
    *sx = xr;
    *sy = yr * sp - z * cp;
    *depth = yr * cp + z * sp;
}

static void push_seg(float ax, float ay, float bx, float by, float depth, int cyan) {
    NbSeg *g;
    if (s_nseg >= (int)(sizeof s_seg / sizeof s_seg[0])) return;
    g = &s_seg[s_nseg++];
    g->ax = ax; g->ay = ay; g->bx = bx; g->by = by;
    g->depth = depth;
    g->cyan = cyan;
}

static void rebuild(const NbDraw *d, H left, H top, H right, H bottom) {
    float span_x, span_y;
    s_nseg = 0;
    if (!d || !d->expr[0] || right - left < 20 || bottom - top < 20) return;
    span_x = d->x1 - d->x0;
    span_y = d->y1 - d->y0;
    if (span_x == 0.0f) span_x = 1.0f;
    if (d->kind == NB_CURVE) {
        int n = 96;
        int i;
        float prev_ok = 0;
        float px = 0, py = 0;
        for (i = 0; i < n; i++) {
            double x = (double)d->x0 + (double)span_x * (double)i / (double)(n - 1);
            float h;
            float qx, qy;
            if (sample_h(d->expr, x, 0.0, &h) != 0) { prev_ok = 0; continue; }
            if (h < -6.0f) h = -6.0f;
            if (h > 6.0f) h = 6.0f;
            qx = (float)left + (float)(right - left) * (float)i / (float)(n - 1);
            qy = (float)top + (6.0f - h) / 12.0f * (float)(bottom - top);
            if (prev_ok) push_seg(px, py, qx, qy, 0, 0);
            px = qx; py = qy; prev_ok = 1;
        }
        return;
    }
    if (d->kind == NB_ORBIT) {
        enum { N = 128 };
        float re[N], im[N];
        int ok[N];
        float r0 = 1e9f, r1 = -1e9f, i0 = 1e9f, i1 = -1e9f;
        int i, any = 0;
        for (i = 0; i < N; i++) {
            double t = (double)d->x0 + (double)span_x * (double)i / (double)(N - 1);
            NbCx z;
            char err[8];
            ok[i] = 0;
            if (nb_cx_eval(d->expr, t, 0.0, &z, err, (int)sizeof err) != 0) continue;
            if (!isfinite(z.re) || !isfinite(z.im)) continue;
            re[i] = (float)z.re;
            im[i] = (float)z.im;
            ok[i] = 1;
            any = 1;
            if (re[i] < r0) r0 = re[i];
            if (re[i] > r1) r1 = re[i];
            if (im[i] < i0) i0 = im[i];
            if (im[i] > i1) i1 = im[i];
        }
        if (!any) return;
        if (r1 - r0 < 1e-4f) { r0 -= 1.0f; r1 += 1.0f; }
        if (i1 - i0 < 1e-4f) { i0 -= 1.0f; i1 += 1.0f; }
        for (i = 1; i < N; i++) {
            float ax, ay, bx, by;
            if (!ok[i - 1] || !ok[i]) continue;
            ax = (float)left + (re[i - 1] - r0) / (r1 - r0) * (float)(right - left);
            ay = (float)bottom - (im[i - 1] - i0) / (i1 - i0) * (float)(bottom - top);
            bx = (float)left + (re[i] - r0) / (r1 - r0) * (float)(right - left);
            by = (float)bottom - (im[i] - i0) / (i1 - i0) * (float)(bottom - top);
            push_seg(ax, ay, bx, by, 0, 0);
        }
        return;
    }
    {
        typedef struct { float x, y, z, depth; int ok; } Pt;
        static Pt pt[(NB_NX + 1) * (NB_NY + 1)];
        float sx0 = 1e9f, sx1 = -1e9f, sy0 = 1e9f, sy1 = -1e9f;
        int ix, iy, any = 0;
        int cyan = -1;
        if (d->x0 < 0.5f && d->x1 > 0.5f && strstr(d->expr, "Zeta") != NULL) {
            cyan = (int)(((0.5f - d->x0) / span_x) * (float)NB_NX + 0.5f);
            if (cyan < 0 || cyan > NB_NX) cyan = -1;
        }
        if (span_y == 0.0f) span_y = 1.0f;
        for (iy = 0; iy <= NB_NY; iy++) {
            for (ix = 0; ix <= NB_NX; ix++) {
                Pt *p = &pt[iy * (NB_NX + 1) + ix];
                double x = (double)d->x0 + (double)span_x * (double)ix / (double)NB_NX;
                double y = (double)d->y0 + (double)span_y * (double)iy / (double)NB_NY;
                float h;
                float nx, ny, nz;
                p->ok = 0;
                if (sample_h(d->expr, x, y, &h) != 0) continue;
                nx = (float)ix / (float)NB_NX * 2.0f - 1.0f;
                ny = (float)iy / (float)NB_NY * 2.0f - 1.0f;
                nz = h / 6.0f;
                cam(nx, ny, nz, &p->x, &p->y, &p->z);
                p->depth = p->z;
                p->ok = 1;
                any = 1;
                if (p->x < sx0) sx0 = p->x;
                if (p->x > sx1) sx1 = p->x;
                if (p->y < sy0) sy0 = p->y;
                if (p->y > sy1) sy1 = p->y;
            }
        }
        if (!any || sx1 <= sx0 || sy1 <= sy0) return;
        for (iy = 0; iy <= NB_NY; iy++) {
            for (ix = 0; ix <= NB_NX; ix++) {
                Pt *p = &pt[iy * (NB_NX + 1) + ix];
                if (!p->ok) continue;
                p->x = (float)left + (p->x - sx0) / (sx1 - sx0) * (float)(right - left);
                p->y = (float)top + (p->y - sy0) / (sy1 - sy0) * (float)(bottom - top);
            }
        }
        for (iy = 0; iy <= NB_NY; iy++) {
            for (ix = 0; ix < NB_NX; ix++) {
                Pt *a = &pt[iy * (NB_NX + 1) + ix];
                Pt *b = &pt[iy * (NB_NX + 1) + ix + 1];
                if (!a->ok || !b->ok) continue;
                push_seg(a->x, a->y, b->x, b->y, (a->depth + b->depth) * 0.5f, 0);
            }
        }
        for (ix = 0; ix <= NB_NX; ix++) {
            for (iy = 0; iy < NB_NY; iy++) {
                Pt *a = &pt[iy * (NB_NX + 1) + ix];
                Pt *b = &pt[(iy + 1) * (NB_NX + 1) + ix];
                if (!a->ok || !b->ok) continue;
                push_seg(a->x, a->y, b->x, b->y, (a->depth + b->depth) * 0.5f, ix == cyan);
            }
        }
        if (s_hlr) qsort(s_seg, (size_t)s_nseg, sizeof s_seg[0], seg_far);
    }
}

static void ensure_mesh(const NbDraw *d, H w, H h, H left, H top, H right, H bottom) {
    int gen = nb_picture_gen();
    if (gen == s_built_gen && w == s_built_w && h == s_built_h && s_hlr == s_built_hlr) return;
    rebuild(d, left, top, right, bottom);
    s_built_gen = gen;
    s_built_w = w;
    s_built_h = h;
    s_built_hlr = s_hlr;
}

static void menu_build(void) {
    int h;
    if (s_menu_ok) return;
    app_menu_init(&s_menu, APP_MENU_STYLE_CLASSIC_3D);
    h = app_menu_add_header(&s_menu, "File(F)", 68);
    (void)app_menu_add_item(&s_menu, h, "About Math Visualizer", "", V_ABOUT, TRUE);
    (void)app_menu_add_separator(&s_menu, h);
    (void)app_menu_add_item(&s_menu, h, "Close", "", V_CLOSE, TRUE);
    h = app_menu_add_header(&s_menu, "Navigate(N)", 96);
    (void)app_menu_add_item(&s_menu, h, "Previous Station", "Left", V_PREV_ST, TRUE);
    (void)app_menu_add_item(&s_menu, h, "Next Station", "Right", V_NEXT_ST, TRUE);
    (void)app_menu_add_item(&s_menu, h, "Previous Part", "Up", V_PREV_PT, TRUE);
    (void)app_menu_add_item(&s_menu, h, "Next Part", "Down", V_NEXT_PT, TRUE);
    (void)app_menu_add_separator(&s_menu, h);
    (void)app_menu_add_item(&s_menu, h, "Reload BMF", "F5", V_RELOAD, TRUE);
    s_menu_ok = 1;
}

static void exec_cmd(int cmd) {
    char err[96];
    switch (cmd) {
        case V_PREV_ST: nb_step_station(-1); break;
        case V_NEXT_ST: nb_step_station(1); break;
        case V_PREV_PT: nb_step_part(-1); break;
        case V_NEXT_PT: nb_step_part(1); break;
        case V_RELOAD: (void)nb_reload(err, (int)sizeof err); break;
        case V_ABOUT: (void)open_notebook_about_window(); break;
        case V_CLOSE: if (s_viz) cls_wnd(s_viz); return;
        default: break;
    }
    if (s_viz) inval_wnd(s_viz);
}

static void viz_paint(WND *wnd, GDEV *dev) {
    NbDraw spec;
    RECT full_r, top_r, bot_r;
    RECT r_play, r_deck, r_edit, r_run;
    H w, h, top_y, plot_l, plot_r, plot_t, plot_b;
    char head[120], sub[120], dom[64], row[160];
    const char *err;
    int i;
    (void)wnd;
    nb_session_open();
    nb_paint_spec(&spec);
    w = dev->width;
    h = dev->height;
    full_r = (RECT){ 0, 0, w, h };
    fill_rec(dev, &full_r, HAL_COL_BG);

    top_y = NB_MENU_H;
    top_r = (RECT){ 0, top_y, w, (H)(top_y + NB_TOP_H) };
    fill_rec(dev, &top_r, HAL_COL_PANEL);
    set_col(dev, HAL_COL_LINE, HAL_COL_PANEL);
    drw_lin(dev, 0, (H)(top_r.bottom - 1), w, (H)(top_r.bottom - 1));

    {
        RECT eye = { 12, (H)(top_y + 12), 24, (H)(top_y + 24) };
        fill_ovl(dev, &eye, s_hold ? 0xFF5A1610u : HAL_COL_RED);
        if (!s_hold) {
            RECT inn = { 16, (H)(top_y + 15), 20, (H)(top_y + 19) };
            fill_ovl(dev, &inn, HAL_COL_RED_HI);
        }
    }
    drw_tc_string(dev, 30, (H)(top_y + 6), "HAL 9000", HAL_COL_PAPER, HAL_COL_PANEL);
    drw_tc_string(dev, 30, (H)(top_y + 20), "MATH", HAL_COL_AMBER, HAL_COL_PANEL);

    get_top_pills(w, &r_play, &r_deck, &r_edit, &r_run);
    snprintf(head, sizeof head, "%02d/%02d  %s", nb_station_no(), nb_station_count, nb_station_title());
    snprintf(sub, sizeof sub, "PART %d/%d · %s%s",
             nb_part_index() + 1, nb_part_count(), nb_part_name(),
             nb_debug_active() ? "  · DEBUG" : "");
    draw_clipped(dev, 130, (H)(top_y + 5), (H)(r_play.left - 10), head, HAL_COL_PAPER, HAL_COL_PANEL);
    draw_clipped(dev, 130, (H)(top_y + 20), (H)(r_play.left - 10), sub, HAL_COL_CYAN, HAL_COL_PANEL);

    draw_pill(dev, &r_play, s_hold ? "HELD" : "HOLD",
              s_hold ? HAL_COL_RED_HI : HAL_COL_AMBER,
              s_hold ? HAL_COL_RED : HAL_COL_LINE);
    draw_pill(dev, &r_deck, "CHAT", HAL_COL_CYAN, 0xFF234A48u);
    draw_pill(dev, &r_edit, "HLR", s_hlr ? HAL_COL_CYAN : HAL_COL_AMBER, HAL_COL_LINE);
    draw_pill(dev, &r_run, "EVAL", HAL_COL_PAPER, HAL_COL_LINE);

    plot_l = 16;
    plot_r = (H)(w - 14);
    plot_t = (H)(top_r.bottom + 8);
    plot_b = (H)(h - NB_BOT_H - 10);
    if (plot_r > plot_l && plot_b > plot_t) {
        for (i = 0; i <= 4; i++) {
            H px = (H)(plot_l + (i * (plot_r - plot_l)) / 4);
            H py = (H)(plot_t + (i * (plot_b - plot_t)) / 4);
            set_col(dev, HAL_COL_GRID, HAL_COL_BG);
            drw_lin(dev, px, plot_t, px, plot_b);
            drw_lin(dev, plot_l, py, plot_r, py);
        }
        ensure_mesh(&spec, w, h, plot_l, plot_t, plot_r, plot_b);
        for (i = 0; i < s_nseg; i++) {
            COLOR c = s_seg[i].cyan ? HAL_COL_CYAN :
                      (spec.kind == NB_CURVE ? HAL_COL_AMBER : HAL_COL_PAPER);
            set_col(dev, c, HAL_COL_BG);
            drw_lin(dev, (H)s_seg[i].ax, (H)s_seg[i].ay, (H)s_seg[i].bx, (H)s_seg[i].by);
        }
        draw_clipped(dev, (H)(plot_l + 4), (H)(plot_t + 2), (H)(plot_r - 4),
                     spec.formula[0] ? spec.formula : spec.expr, HAL_COL_DIM, HAL_COL_BG);
    }

    bot_r = (RECT){ 0, (H)(h - NB_BOT_H), w, h };
    fill_rec(dev, &bot_r, HAL_COL_PANEL);
    set_col(dev, HAL_COL_LINE, HAL_COL_PANEL);
    drw_lin(dev, 0, bot_r.top, w, bot_r.top);
    drw_rec(dev, &bot_r);

    snprintf(row, sizeof row, "PART %2d/%-2d %s", nb_part_index() + 1, nb_part_count(), nb_part_name());
    if (spec.kind == NB_SURFACE)
        snprintf(dom, sizeof dom, "x %.3g..%.3g  y %.3g..%.3g", spec.x0, spec.x1, spec.y0, spec.y1);
    else
        snprintf(dom, sizeof dom, "x %.3g..%.3g", spec.x0, spec.x1);
    draw_clipped(dev, 12, (H)(bot_r.top + 6), (H)(w - 220), row, HAL_COL_AMBER, HAL_COL_PANEL);
    draw_clipped(dev, (H)(w - 210), (H)(bot_r.top + 6), (H)(w - 12), dom, HAL_COL_CYAN, HAL_COL_PANEL);

    {
        RECT field = { 12, (H)(bot_r.top + 24), (H)(w - 12), (H)(bot_r.top + 44) };
        char shown[NB_EXPR + 8];
        fill_rec(dev, &field, HAL_COL_PILL_BG);
        set_col(dev, HAL_COL_LINE, HAL_COL_PILL_BG);
        drw_rec(dev, &field);
        snprintf(shown, sizeof shown, "%s", nb_bar_text());
        draw_clipped(dev, 18, (H)(bot_r.top + 28), (H)(field.right - 16), shown, HAL_COL_PAPER, HAL_COL_PILL_BG);
        if (wnd->focused) {
            int tw = tc_calc_string_width(shown, (int)strlen(shown));
            H cx = (H)(18 + tw);
            RECT caret;
            if (cx > field.right - 10) cx = (H)(field.right - 10);
            caret = (RECT){ cx, (H)(bot_r.top + 28), (H)(cx + 6), (H)(bot_r.top + 40) };
            fill_rec(dev, &caret, HAL_COL_AMBER);
        }
    }
    err = nb_last_error();
    if (err && err[0])
        draw_clipped(dev, 12, (H)(bot_r.top + 48), (H)(w - 12), err, HAL_COL_RED_HI, HAL_COL_PANEL);
    else
        draw_clipped(dev, 12, (H)(bot_r.top + 48), (H)(w - 12),
                     nb_part_formula(), HAL_COL_PAPER, HAL_COL_PANEL);
    draw_clipped(dev, 12, (H)(bot_r.top + 66), (H)(w - 12),
                 "Left/Right: Station   Up/Down: Part   Return: Edit Part   F5: Reload BMF",
                 HAL_COL_DIM, HAL_COL_PANEL);

    if (s_menu_ok) {
        app_menu_paint_bar(&s_menu, dev);
        app_menu_paint_dropdown(&s_menu, dev);
    }
}

static BOOL viz_menu_open(WND *wnd) {
    (void)wnd;
    return (s_menu_ok && s_menu.active_menu >= 0) ? TRUE : FALSE;
}

static void viz_event(WND *wnd, const EVT *evt) {
    H rel_x, rel_y, w;
    int cmd = 0, sub = 0;
    char err[96];
    RECT r_play, r_deck, r_edit, r_run;
    if (!wnd || !evt) return;
    rel_x = (H)(evt->pos.x - wnd->client.left);
    rel_y = (H)(evt->pos.y - wnd->client.top);
    w = (H)(wnd->client.right - wnd->client.left);

    if (evt->type == EV_MOUSE_MOVE) {
        if (s_menu_ok && app_menu_handle_mouse_move(&s_menu, rel_x, rel_y)) inval_wnd(wnd);
        return;
    }
    if (evt->type == EV_KEY_DOWN) {
        UW k = evt->key;
        if (k == BTRON_KEY_LEFT)  { exec_cmd(V_PREV_ST); return; }
        if (k == BTRON_KEY_RIGHT) { exec_cmd(V_NEXT_ST); return; }
        if (k == BTRON_KEY_UP)    { exec_cmd(V_PREV_PT); return; }
        if (k == BTRON_KEY_DOWN)  { exec_cmd(V_NEXT_PT); return; }
        if (k == BTRON_KEY_F5)    { exec_cmd(V_RELOAD); return; }
        if (k == BTRON_KEY_ESCAPE) { nb_bar_reset(); inval_wnd(wnd); return; }
        if (k == BTRON_KEY_RETURN || k == BTRON_KEY_KP_ENTER) {
            (void)nb_bar_commit(err, (int)sizeof err);
            inval_wnd(wnd);
            return;
        }
        if (k == BTRON_KEY_BACKSPACE || k == BTRON_KEY_DELETE) {
            nb_bar_back();
            inval_wnd(wnd);
            return;
        }
        if (k >= 32 && k < 127) {
            nb_bar_type((char)k);
            inval_wnd(wnd);
            return;
        }
        return;
    }
    if (evt->type != EV_BUT_DOWN) return;
    if (s_menu_ok && (rel_y < NB_MENU_H || s_menu.active_menu >= 0)) {
        if (app_menu_handle_mouse_down(&s_menu, rel_x, rel_y, &cmd, &sub)) {
            if (cmd > 0) exec_cmd(cmd);
            else inval_wnd(wnd);
            return;
        }
    }
    get_top_pills(w, &r_play, &r_deck, &r_edit, &r_run);
    if (in_rect(rel_x, rel_y, &r_play)) { s_hold = !s_hold; inval_wnd(wnd); return; }
    if (in_rect(rel_x, rel_y, &r_deck)) { (void)open_notebook_chat_window(); return; }
    if (in_rect(rel_x, rel_y, &r_edit)) { s_hlr = !s_hlr; inval_wnd(wnd); return; }
    if (in_rect(rel_x, rel_y, &r_run)) {
        (void)nb_bar_commit(err, (int)sizeof err);
        inval_wnd(wnd);
    }
}

static void viz_destroy(WND *wnd) {
    (void)wnd;
    s_viz = NULL;
}

void nb_wake_viz(void) {
    if (s_viz) inval_wnd(s_viz);
}

WND *open_notebook_viz_window(void) {
    if (s_viz) {
        top_wnd(s_viz);
        return s_viz;
    }
    nb_session_open();
    s_viz = opn_wnd("HAL 9000 — Math Visualizer",
                    460, 60, NB_WND_W, NB_WND_H,
                    WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_BORDER | WND_ATTR_RESIZE);
    if (!s_viz) return NULL;
    menu_build();
    s_viz->paint = viz_paint;
    s_viz->event_handler = viz_event;
    s_viz->destroy = viz_destroy;
    s_viz->menu_open = viz_menu_open;
    return s_viz;
}
