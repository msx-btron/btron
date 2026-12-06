/*
 * ui_button.h — B-System Global Button Architecture (experimental).
 *
 * Header-only, allocation-free, integer-only (no FPU). Pilot users:
 * Volumes (b_drivesetup.c) and Installer (b_installer.c). Not yet global.
 *
 * Model
 *   One flag word (UI_BTN_*) describes everything about a button. Flags
 *   stack; ui_btn_resolve() reduces them to a single visual look, so
 *   callers never reason about combinations.
 *
 * Palette
 *   Every colour is derived from ONE base colour with Haiku's tint_color()
 *   ladder (BControlLook), so any base works:
 *     UI_PAL_NORMAL  0xFFD8D8D8  Haiku panel grey  (gray windows)
 *     UI_PAL_DARK    0xFF3C3C3C  audio windows (Cassette, Orchestra,
 *                                About, Preferences ...)
 *
 * Anatomy of a raised button (Haiku BControlLook::DrawButtonFrame, 1px
 * outer + 1px inner bevel, 1px rounded corners, vertical gradient fill):
 *
 *   outer   : tint DARKEN_3 (all sides; bottom/right DARKEN_4)
 *   bevel   : top/left LIGHTEN_MAX (white), bottom/right DARKEN_1
 *   fill    : top LIGHTEN_1 -> bottom base-ish (DARKEN_1 step), 1px rows
 *   corners : outer-corner pixel skipped, replaced by outer/bg blend
 *
 * Visual rules (see ui_btn_resolve)
 *   Disabled  inert: flat, light border, embossed-free dim text. Hover,
 *             Pressed, Focused are ignored.
 *   Pressed / Checked / DropdownOpen : sunken (bevel inverted, flat darker
 *             fill, label shifted 1px).
 *   Indeterminate : raised border + flat sunken fill (half-way look).
 *   Hover     fill gradient one tint step brighter. Stacks with anything.
 *   Default   extra 1px near-black frame outside the border (Enter key).
 *   Focused   2px accent ring OUTERMOST, so it never fights the bevel.
 */
#ifndef BTRON_UI_BUTTON_H
#define BTRON_UI_BUTTON_H

#include <btron/dp.h>
#include <btron/troncode.h>
#include <string.h>

/* ── State flags (combine freely) ─────────────────────────────────── */
enum {
    UI_BTN_NORMAL        = 0,
    UI_BTN_HOVER         = 1 << 0,
    UI_BTN_PRESSED       = 1 << 1,
    UI_BTN_FOCUSED       = 1 << 2,
    UI_BTN_DISABLED      = 1 << 3,
    UI_BTN_CHECKED       = 1 << 4,   /* toggle on                    */
    UI_BTN_INDETERMINATE = 1 << 5,   /* mixed (checkbox/toggle)      */
    UI_BTN_DEFAULT       = 1 << 6,   /* activated by Enter/Return    */
    UI_BTN_DROPDOWN_OPEN = 1 << 7    /* attached menu currently open */
};

/* ── Palette ──────────────────────────────────────────────────────── */
typedef struct {
    COLOR base;         /* window face the button sits on          */
    COLOR text;
    COLOR text_off;     /* disabled label                          */
    COLOR focus;        /* focus ring                              */
    COLOR def_frame;    /* default-button outer frame              */
} UI_BTN_PAL;

#define UI_PAL_LIGHT_BASE  0xFFD8D8D8
#define UI_PAL_NORMAL_BASE UI_PAL_LIGHT_BASE
#define UI_PAL_DARK_BASE   0xFF1E222A

static inline UI_BTN_PAL ui_btn_pal_light(void) {
    UI_BTN_PAL p = { UI_PAL_LIGHT_BASE, 0xFF000000, 0xFF8C8C8C, 0xFF3A6EA5, 0xFF000000 };
    return p;
}
static inline UI_BTN_PAL ui_btn_pal_normal(void) {
    return ui_btn_pal_light();
}
static inline UI_BTN_PAL ui_btn_pal_dark(void) {
    UI_BTN_PAL p = { UI_PAL_DARK_BASE, 0xFFE6ECF4, 0xFF5C6472, 0xFF4A90D9, 0xFF6B7A94 };
    return p;
}

/* Haiku tint ladder, per-mille (tint*1000). <1000 lightens, >1000 darkens. */
#define UI_T_LIGHTEN_MAX    0
#define UI_T_LIGHTEN_2    385
#define UI_T_LIGHTEN_1    590
#define UI_T_NO_TINT     1000
#define UI_T_DARKEN_1    1147
#define UI_T_DARKEN_2    1295
#define UI_T_DARKEN_3    1407
#define UI_T_DARKEN_4    1555

static inline int ui_btn_tint_ch(int v, int t) {
    if (t < 1000) return v + ((255 - v) * (1000 - t)) / 1000;
    return (v * (2000 - t)) / 1000;
}
static inline COLOR ui_btn_tint(COLOR c, int t) {
    int r = ui_btn_tint_ch((int)((c >> 16) & 0xFF), t);
    int g = ui_btn_tint_ch((int)((c >> 8) & 0xFF), t);
    int b = ui_btn_tint_ch((int)(c & 0xFF), t);
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    return 0xFF000000u | ((COLOR)r << 16) | ((COLOR)g << 8) | (COLOR)b;
}
static inline COLOR ui_btn_mix(COLOR a, COLOR b) {   /* 50/50 */
    int r = (int)(((a >> 16) & 0xFF) + ((b >> 16) & 0xFF)) / 2;
    int g = (int)(((a >> 8) & 0xFF) + ((b >> 8) & 0xFF)) / 2;
    int bl = (int)((a & 0xFF) + (b & 0xFF)) / 2;
    return 0xFF000000u | ((COLOR)r << 16) | ((COLOR)g << 8) | (COLOR)bl;
}

/* ── Resolved look: flags -> exactly one appearance ───────────────── */
typedef struct {
    bool sunken;     /* inverted bevel + flat fill + label nudge */
    bool flat_fill;  /* no gradient                              */
    bool hot;        /* brighter gradient                        */
    bool inert;      /* disabled                                 */
    bool def;        /* default frame                            */
    bool focus;      /* focus ring                               */
} UI_BTN_LOOK;

static inline UI_BTN_LOOK ui_btn_resolve(unsigned flags) {
    UI_BTN_LOOK l = { false, false, false, false, false, false };
    if (flags & UI_BTN_DISABLED) {            /* truly inert */
        l.inert = true; l.flat_fill = true;
        l.def = (flags & UI_BTN_DEFAULT) != 0;  /* still marks default */
        return l;
    }
    l.sunken = (flags & (UI_BTN_PRESSED | UI_BTN_CHECKED | UI_BTN_DROPDOWN_OPEN)) != 0;
    if (!l.sunken && (flags & UI_BTN_INDETERMINATE)) l.flat_fill = true;
    if (l.sunken) l.flat_fill = true;
    l.hot   = (flags & UI_BTN_HOVER) != 0;
    l.def   = (flags & UI_BTN_DEFAULT) != 0;
    l.focus = (flags & UI_BTN_FOCUSED) != 0;
    return l;
}

/* 1px frame with rounded (skipped) corners; corner pixel blended with bg. */
static inline void ui_btn_px(GDEV *dev, int x, int y, COLOR c) {
    set_col(dev, c, c);
    drw_lin(dev, (H)x, (H)y, (H)x, (H)y);
}
static inline void ui_btn_frame(GDEV *dev, int l, int t, int r, int b,
                                COLOR c_tl, COLOR c_br, COLOR c_corner) {
    /* r/b are inclusive pixel coordinates */
    set_col(dev, c_tl, c_tl);
    drw_lin(dev, (H)(l + 1), (H)t, (H)(r - 1), (H)t);
    drw_lin(dev, (H)l, (H)(t + 1), (H)l, (H)(b - 1));
    set_col(dev, c_br, c_br);
    drw_lin(dev, (H)(l + 1), (H)b, (H)(r - 1), (H)b);
    drw_lin(dev, (H)r, (H)(t + 1), (H)r, (H)(b - 1));
    ui_btn_px(dev, l, t, c_corner);
    ui_btn_px(dev, r, t, c_corner);
    ui_btn_px(dev, l, b, c_corner);
    ui_btn_px(dev, r, b, c_corner);
}

/* ── Renderer ─────────────────────────────────────────────────────── */
/* r is half-open like the rest of the OS (right/bottom exclusive).
 * label may be NULL. Font metrics: 8px advance, 16px line. */
static inline void ui_button_draw(GDEV *dev, const RECT *rc, const char *label,
                                  unsigned flags, const UI_BTN_PAL *pal) {
    if (!dev || !rc || !pal) return;
    UI_BTN_LOOK lk = ui_btn_resolve(flags);
    COLOR base = pal->base;

    int l = rc->left, t = rc->top, r = rc->right - 1, b = rc->bottom - 1;
    if (r - l < 6 || b - t < 6) { fill_rec(dev, rc, base); return; }

    /* Surrounding layers, outermost first: focus ring (2px), default frame (1px). */
    COLOR bg_corner = base;
    if (lk.focus) {
        COLOR f = pal->focus;
        ui_btn_frame(dev, l, t, r, b, f, f, bg_corner);
        ui_btn_frame(dev, l + 1, t + 1, r - 1, b - 1, f, f, f);
        l += 2; t += 2; r -= 2; b -= 2;
    }
    if (lk.def) {
        ui_btn_frame(dev, l, t, r, b, pal->def_frame, pal->def_frame,
                     ui_btn_mix(pal->def_frame, base));
        l += 1; t += 1; r -= 1; b -= 1;
    }

    /* Colours (dark bases use tuned low-luma graphite stops aligned with near-black windows) */
    bool is_dark = (((base >> 16) & 0xFF) + ((base >> 8) & 0xFF) + (base & 0xFF)) < 240;
    COLOR outer_tl, outer_br, bev_tl, bev_br, fill_top, fill_bot, text;
    if (is_dark) {
        if (lk.inert) {
            outer_tl = outer_br = 0xFF282E3A;
            bev_tl = bev_br = 0xFF1C2028;
            fill_top = fill_bot = 0xFF181C24;
            text = pal->text_off;
        } else if (lk.sunken) {
            outer_tl = 0xFF07090D;
            outer_br = 0xFF0D1016;
            bev_tl   = 0xFF0C0F14;
            bev_br   = 0xFF2E3544;
            fill_top = fill_bot = lk.hot ? 0xFF1A202B : 0xFF12161E;
            text = pal->text;
        } else {
            outer_tl = 0xFF0A0D12;
            outer_br = 0xFF06080B;
            bev_tl   = lk.hot ? 0xFF4A5468 : 0xFF384050;
            bev_br   = 0xFF11141B;
            if (lk.flat_fill) {                           /* indeterminate */
                fill_top = fill_bot = 0xFF1B202A;
            } else {
                fill_top = lk.hot ? 0xFF323A4A : 0xFF272D39;
                fill_bot = lk.hot ? 0xFF232935 : 0xFF1A1F28;
            }
            text = pal->text;
        }
    } else if (lk.inert) {
        outer_tl = outer_br = ui_btn_tint(base, UI_T_DARKEN_1);
        bev_tl = bev_br = ui_btn_tint(base, UI_T_LIGHTEN_2);
        fill_top = fill_bot = base;
        text = pal->text_off;
    } else if (lk.sunken) {
        outer_tl = ui_btn_tint(base, UI_T_DARKEN_4);
        outer_br = ui_btn_tint(base, UI_T_DARKEN_3);
        bev_tl = ui_btn_tint(base, UI_T_DARKEN_2);       /* shadow inside TL */
        bev_br = ui_btn_tint(base, UI_T_LIGHTEN_2);
        fill_top = fill_bot = ui_btn_tint(base, lk.hot ? UI_T_DARKEN_1 - 40 : UI_T_DARKEN_1);
        text = pal->text;
    } else {
        outer_tl = ui_btn_tint(base, UI_T_DARKEN_3);
        outer_br = ui_btn_tint(base, UI_T_DARKEN_4);
        bev_tl = ui_btn_tint(base, UI_T_LIGHTEN_MAX);
        bev_br = ui_btn_tint(base, UI_T_DARKEN_1);
        if (lk.flat_fill) {                               /* indeterminate */
            fill_top = fill_bot = ui_btn_tint(base, UI_T_DARKEN_1 - 60);
        } else {
            fill_top = ui_btn_tint(base, lk.hot ? UI_T_LIGHTEN_MAX + 60 : UI_T_LIGHTEN_1);
            fill_bot = ui_btn_tint(base, lk.hot ? UI_T_NO_TINT - 60 : UI_T_NO_TINT + 80);
        }
        text = pal->text;
    }

    /* Fill: 1px rows inside the bevel */
    int fh = b - t - 2;             /* last row index inside the outer border */
    for (int y = t + 1, i = 0; y <= b - 1; y++, i++) {
        COLOR c = fill_top;
        if (fill_top != fill_bot && fh > 0) {
            int w1 = (i * 256) / fh, w0 = 256 - w1;
            int rr = ((((fill_top >> 16) & 0xFF) * w0) + (((fill_bot >> 16) & 0xFF) * w1)) >> 8;
            int gg = ((((fill_top >> 8) & 0xFF) * w0) + (((fill_bot >> 8) & 0xFF) * w1)) >> 8;
            int bb = (((fill_top & 0xFF) * w0) + ((fill_bot & 0xFF) * w1)) >> 8;
            c = 0xFF000000u | ((COLOR)rr << 16) | ((COLOR)gg << 8) | (COLOR)bb;
        }
        set_col(dev, c, c);
        drw_lin(dev, (H)(l + 1), (H)y, (H)(r - 1), (H)y);
    }

    /* Outer border (rounded) then inner bevel (square, 1px) */
    ui_btn_frame(dev, l, t, r, b, outer_tl, outer_br, ui_btn_mix(outer_tl, base));
    set_col(dev, bev_tl, bev_tl);
    drw_lin(dev, (H)(l + 1), (H)(t + 1), (H)(r - 2), (H)(t + 1));
    drw_lin(dev, (H)(l + 1), (H)(t + 1), (H)(l + 1), (H)(b - 2));
    set_col(dev, bev_br, bev_br);
    drw_lin(dev, (H)(l + 1), (H)(b - 1), (H)(r - 1), (H)(b - 1));
    drw_lin(dev, (H)(r - 1), (H)(t + 1), (H)(r - 1), (H)(b - 1));

    if (label && label[0]) {
        int tw = (int)strlen(label) * 8;
        int tx = l + ((r - l + 1) - tw) / 2;
        int ty = t + ((b - t + 1) - 16) / 2;
        if (tx < l + 3) tx = l + 3;
        if (lk.sunken) { tx++; ty++; }
        /* bg 0 = transparent: label sits on the gradient, no emboss */
        drw_tc_string(dev, (H)tx, (H)ty, label, text, 0x00000000);
    }
    set_col(dev, 0xFF000000, 0xFFFFFFFF);
}

/* Convenience: derive hover from a pointer position. */
static inline unsigned ui_btn_hover_flag(const RECT *r, int mx, int my) {
    return (mx >= r->left && mx < r->right && my >= r->top && my < r->bottom) ? UI_BTN_HOVER : 0;
}

#endif /* BTRON_UI_BUTTON_H */
