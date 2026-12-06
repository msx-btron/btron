/*
 * ui_scrollbar.h — B-System Global Scrollbar Control.
 *
 * Header-only, allocation-free, integer-only C99. Matches the Global Button
 * Architecture (include/btron/ui_button.h) with Light and Dark modes,
 * vertical and horizontal orientation, 16px standard thickness, crisp 3D
 * arrow buttons, and proportional elevator thumb.
 */
#ifndef BTRON_UI_SCROLLBAR_H
#define BTRON_UI_SCROLLBAR_H

#include <btron/dp.h>
#include <btron/ui_button.h>

#define UI_SB_THICKNESS 16

enum {
    UI_SB_VERTICAL   = 0,
    UI_SB_HORIZONTAL = 1
};

enum {
    UI_SB_HIT_NONE   = 0,
    UI_SB_HIT_PREV   = 1,   /* Up or Left arrow button */
    UI_SB_HIT_NEXT   = 2,   /* Down or Right arrow button */
    UI_SB_HIT_THUMB  = 3,   /* Draggable elevator */
    UI_SB_HIT_PAGE_P = 4,   /* Track before thumb */
    UI_SB_HIT_PAGE_N = 5    /* Track after thumb */
};

typedef struct {
    COLOR track;
    COLOR border;
    COLOR arrow_bg;
    COLOR arrow_fg;
    COLOR thumb_hi;
    COLOR thumb_fill;
    COLOR thumb_lo;
    COLOR thumb_hot;
} UI_SB_PAL;

static inline UI_SB_PAL ui_sb_pal_light(void) {
    UI_SB_PAL p = {
        0xFFE4E4E4, /* track */
        0xFF000000, /* border */
        0xFFD4D0C8, /* arrow_bg (COLOR_LTGRAY) */
        0xFF202020, /* arrow_fg */
        0xFFFFFFFF, /* thumb_hi */
        0xFFC8C4BC, /* thumb_fill */
        0xFF808080, /* thumb_lo */
        0xFFDCD8D0  /* thumb_hot */
    };
    return p;
}

static inline UI_SB_PAL ui_sb_pal_dark(void) {
    UI_SB_PAL p = {
        0xFF14171E, /* track */
        0xFF07090D, /* border */
        0xFF222732, /* arrow_bg */
        0xFFD0D8E4, /* arrow_fg */
        0xFF3A4252, /* thumb_hi */
        0xFF2B3240, /* thumb_fill */
        0xFF101318, /* thumb_lo */
        0xFF363F50  /* thumb_hot */
    };
    return p;
}

/* Compute vertical thumb [thumb_pos .. thumb_pos + thumb_len] inside track. */
static inline void ui_sb_calc_thumb(int track_start, int track_len,
                                    int total, int visible, int offset,
                                    int *out_pos, int *out_len) {
    if (track_len <= 0) {
        if (out_pos) *out_pos = track_start;
        if (out_len) *out_len = 0;
        return;
    }
    int max_sc = (total > visible && visible > 0) ? (total - visible) : 0;
    int tlen = (max_sc > 0 && total > 0) ? ((visible * track_len) / total) : track_len;
    if (tlen < 14) tlen = 14;
    if (tlen > track_len) tlen = track_len;
    if (offset < 0) offset = 0;
    if (offset > max_sc) offset = max_sc;
    int tpos = (max_sc > 0) ? (track_start + (offset * (track_len - tlen)) / max_sc) : track_start;
    if (out_pos) *out_pos = tpos;
    if (out_len) *out_len = tlen;
}

static inline void ui_scrollbar_draw_v(GDEV *dev, const RECT *r,
                                       int total, int visible, int offset,
                                       int hot_part, const UI_SB_PAL *pal) {
    if (!dev || !r || !pal) return;
    int x = r->left, y = r->top, w = r->right - r->left, h = r->bottom - r->top;
    if (w < 10 || h < 34) return;

    /* Track + left 1px hairline border separating scrollbar from content pane */
    fill_rec(dev, r, pal->track);
    set_col(dev, pal->border, pal->track);
    drw_lin(dev, (H)x, (H)y, (H)x, (H)(y + h - 1));

    int btn_h = (w < 16) ? w : 16;

    /* Up arrow button */
    RECT up_r = { (H)(x + 1), (H)y, (H)(x + w), (H)(y + btn_h) };
    COLOR up_bg = (hot_part == UI_SB_HIT_PREV) ? pal->thumb_hot : pal->arrow_bg;
    COLOR up_bev_br = ui_btn_tint(up_bg, UI_T_DARKEN_1);
    fill_rec(dev, &up_r, up_bg);
    set_col(dev, pal->thumb_hi, up_bg);
    drw_lin(dev, (H)(x + 1), (H)y, (H)(x + w - 1), (H)y);
    drw_lin(dev, (H)(x + 1), (H)y, (H)(x + 1), (H)(y + btn_h - 2));
    set_col(dev, up_bev_br, up_bg);
    drw_lin(dev, (H)(x + 1), (H)(y + btn_h - 2), (H)(x + w - 1), (H)(y + btn_h - 2));
    set_col(dev, pal->border, up_bg);
    drw_lin(dev, (H)(x + 1), (H)(y + btn_h - 1), (H)(x + w - 1), (H)(y + btn_h - 1));
    /* Crisp filled up triangle */
    int cx = x + 1 + (w - 1) / 2;
    int cy = y + btn_h / 2 - 2;
    set_col(dev, pal->arrow_fg, up_bg);
    for (int row = 0; row < 4; row++) {
        drw_lin(dev, (H)(cx - row), (H)(cy + row), (H)(cx + row), (H)(cy + row));
    }

    /* Down arrow button */
    int dy = y + h - btn_h;
    RECT dn_r = { (H)(x + 1), (H)dy, (H)(x + w), (H)(y + h) };
    COLOR dn_bg = (hot_part == UI_SB_HIT_NEXT) ? pal->thumb_hot : pal->arrow_bg;
    COLOR dn_bev_br = ui_btn_tint(dn_bg, UI_T_DARKEN_1);
    fill_rec(dev, &dn_r, dn_bg);
    set_col(dev, pal->border, dn_bg);
    drw_lin(dev, (H)(x + 1), (H)dy, (H)(x + w - 1), (H)dy);
    set_col(dev, pal->thumb_hi, dn_bg);
    drw_lin(dev, (H)(x + 1), (H)(dy + 1), (H)(x + w - 1), (H)(dy + 1));
    drw_lin(dev, (H)(x + 1), (H)(dy + 1), (H)(x + 1), (H)(y + h - 1));
    set_col(dev, dn_bev_br, dn_bg);
    drw_lin(dev, (H)(x + 1), (H)(y + h - 1), (H)(x + w - 1), (H)(y + h - 1));
    /* Crisp filled down triangle */
    cy = dy + btn_h / 2 + 2;
    set_col(dev, pal->arrow_fg, dn_bg);
    for (int row = 0; row < 4; row++) {
        drw_lin(dev, (H)(cx - row), (H)(cy - row), (H)(cx + row), (H)(cy - row));
    }

    /* Elevator thumb (active slider button with ui_button.h 2-layer bevel & shadow lines) */
    int track_top = y + btn_h;
    int track_h = h - btn_h * 2;
    if (track_h >= 16) {
        int ty = 0, th = 0;
        ui_sb_calc_thumb(track_top, track_h, total, visible, offset, &ty, &th);
        RECT tr = { (H)(x + 1), (H)ty, (H)(x + w), (H)(ty + th) };
        COLOR tf = (hot_part == UI_SB_HIT_THUMB) ? pal->thumb_hot : pal->thumb_fill;
        bool is_dark = (((tf >> 16) & 0xFF) + ((tf >> 8) & 0xFF) + (tf & 0xFF)) < 240;
        COLOR outer_tl = is_dark ? 0xFF0A0D12 : ui_btn_tint(tf, UI_T_DARKEN_3);
        COLOR outer_br = is_dark ? 0xFF06080B : ui_btn_tint(tf, UI_T_DARKEN_4);
        COLOR bev_tl   = pal->thumb_hi;
        COLOR bev_br   = is_dark ? 0xFF11141B : ui_btn_tint(tf, UI_T_DARKEN_1);

        fill_rec(dev, &tr, tf);
        /* Outer border (top & bottom, matching ui_button.h; right edge stays flush with frame) */
        set_col(dev, outer_tl, tf);
        drw_lin(dev, tr.left, tr.top, (H)(tr.right - 1), tr.top);
        set_col(dev, outer_br, tf);
        drw_lin(dev, tr.left, (H)(tr.bottom - 1), (H)(tr.right - 1), (H)(tr.bottom - 1));
        /* Inner 1px bevel highlight (top+1 & left) and shadow (bottom-2) */
        set_col(dev, bev_tl, tf);
        drw_lin(dev, tr.left, (H)(tr.top + 1), (H)(tr.right - 1), (H)(tr.top + 1));
        drw_lin(dev, tr.left, (H)(tr.top + 1), tr.left, (H)(tr.bottom - 2));
        set_col(dev, bev_br, tf);
        drw_lin(dev, (H)(tr.left + 1), (H)(tr.bottom - 2), (H)(tr.right - 1), (H)(tr.bottom - 2));
        /* Subtle 3-line grip in center of thumb */
        if (th >= 22) {
            int my = ty + th / 2;
            set_col(dev, pal->thumb_lo, tf);
            drw_lin(dev, (H)(x + 4), (H)(my - 2), (H)(x + w - 4), (H)(my - 2));
            drw_lin(dev, (H)(x + 4), (H)my,       (H)(x + w - 4), (H)my);
            drw_lin(dev, (H)(x + 4), (H)(my + 2), (H)(x + w - 4), (H)(my + 2));
        }
    }
    set_col(dev, 0xFF000000, 0xFFFFFFFF);
}

static inline int ui_scrollbar_hit_v(const RECT *r, int mx, int my,
                                     int total, int visible, int offset) {
    if (!r || mx < r->left || mx >= r->right || my < r->top || my >= r->bottom) return UI_SB_HIT_NONE;
    int w = r->right - r->left, h = r->bottom - r->top;
    int btn_h = (w < 16) ? w : 16;
    if (my < r->top + btn_h) return UI_SB_HIT_PREV;
    if (my >= r->bottom - btn_h) return UI_SB_HIT_NEXT;
    int ty = 0, th = 0;
    ui_sb_calc_thumb(r->top + btn_h, h - btn_h * 2, total, visible, offset, &ty, &th);
    if (my < ty) return UI_SB_HIT_PAGE_P;
    if (my >= ty + th) return UI_SB_HIT_PAGE_N;
    return UI_SB_HIT_THUMB;
}

static inline void ui_scrollbar_draw_h(GDEV *dev, const RECT *r,
                                       int total, int visible, int offset,
                                       int hot_part, const UI_SB_PAL *pal) {
    if (!dev || !r || !pal) return;
    int x = r->left, y = r->top, w = r->right - r->left, h = r->bottom - r->top;
    if (h < 10 || w < 34) return;

    /* Track + top 1px hairline border separating scrollbar from content pane */
    fill_rec(dev, r, pal->track);
    set_col(dev, pal->border, pal->track);
    drw_lin(dev, (H)x, (H)y, (H)(x + w - 1), (H)y);

    int btn_w = (h < 16) ? h : 16;

    /* Left arrow button */
    RECT lf_r = { (H)x, (H)(y + 1), (H)(x + btn_w), (H)(y + h) };
    COLOR lf_bg = (hot_part == UI_SB_HIT_PREV) ? pal->thumb_hot : pal->arrow_bg;
    COLOR lf_bev_br = ui_btn_tint(lf_bg, UI_T_DARKEN_1);
    fill_rec(dev, &lf_r, lf_bg);
    set_col(dev, pal->thumb_hi, lf_bg);
    drw_lin(dev, (H)x, (H)(y + 1), (H)(x + btn_w - 2), (H)(y + 1));
    drw_lin(dev, (H)x, (H)(y + 1), (H)x, (H)(y + h - 1));
    set_col(dev, lf_bev_br, lf_bg);
    drw_lin(dev, (H)(x + btn_w - 2), (H)(y + 1), (H)(x + btn_w - 2), (H)(y + h - 1));
    set_col(dev, pal->border, lf_bg);
    drw_lin(dev, (H)(x + btn_w - 1), (H)(y + 1), (H)(x + btn_w - 1), (H)(y + h - 1));
    /* Crisp filled left triangle */
    int cx = x + btn_w / 2 - 2;
    int cy = y + 1 + (h - 1) / 2;
    set_col(dev, pal->arrow_fg, lf_bg);
    for (int col = 0; col < 4; col++) {
        drw_lin(dev, (H)(cx + col), (H)(cy - col), (H)(cx + col), (H)(cy + col));
    }

    /* Right arrow button */
    int rx = x + w - btn_w;
    RECT rt_r = { (H)rx, (H)(y + 1), (H)(x + w), (H)(y + h) };
    COLOR rt_bg = (hot_part == UI_SB_HIT_NEXT) ? pal->thumb_hot : pal->arrow_bg;
    COLOR rt_bev_br = ui_btn_tint(rt_bg, UI_T_DARKEN_1);
    fill_rec(dev, &rt_r, rt_bg);
    set_col(dev, pal->border, rt_bg);
    drw_lin(dev, (H)rx, (H)(y + 1), (H)rx, (H)(y + h - 1));
    set_col(dev, pal->thumb_hi, rt_bg);
    drw_lin(dev, (H)(rx + 1), (H)(y + 1), (H)(x + w - 1), (H)(y + 1));
    drw_lin(dev, (H)(rx + 1), (H)(y + 1), (H)(rx + 1), (H)(y + h - 1));
    set_col(dev, rt_bev_br, rt_bg);
    drw_lin(dev, (H)(x + w - 1), (H)(y + 1), (H)(x + w - 1), (H)(y + h - 1));
    /* Crisp filled right triangle */
    cx = rx + btn_w / 2 + 2;
    set_col(dev, pal->arrow_fg, rt_bg);
    for (int col = 0; col < 4; col++) {
        drw_lin(dev, (H)(cx - col), (H)(cy - col), (H)(cx - col), (H)(cy + col));
    }

    /* Elevator thumb (active slider button with ui_button.h 2-layer bevel & shadow lines) */
    int track_left = x + btn_w;
    int track_w = w - btn_w * 2;
    if (track_w >= 16) {
        int tx = 0, tw = 0;
        ui_sb_calc_thumb(track_left, track_w, total, visible, offset, &tx, &tw);
        RECT tr = { (H)tx, (H)(y + 1), (H)(tx + tw), (H)(y + h) };
        COLOR tf = (hot_part == UI_SB_HIT_THUMB) ? pal->thumb_hot : pal->thumb_fill;
        bool is_dark = (((tf >> 16) & 0xFF) + ((tf >> 8) & 0xFF) + (tf & 0xFF)) < 240;
        COLOR outer_tl = is_dark ? 0xFF0A0D12 : ui_btn_tint(tf, UI_T_DARKEN_3);
        COLOR outer_br = is_dark ? 0xFF06080B : ui_btn_tint(tf, UI_T_DARKEN_4);
        COLOR bev_tl   = pal->thumb_hi;
        COLOR bev_br   = is_dark ? 0xFF11141B : ui_btn_tint(tf, UI_T_DARKEN_1);

        fill_rec(dev, &tr, tf);
        /* Outer border (left & right, matching ui_button.h; bottom edge stays flush) */
        set_col(dev, outer_tl, tf);
        drw_lin(dev, tr.left, tr.top, tr.left, (H)(tr.bottom - 1));
        set_col(dev, outer_br, tf);
        drw_lin(dev, (H)(tr.right - 1), tr.top, (H)(tr.right - 1), (H)(tr.bottom - 1));
        /* Inner 1px bevel highlight (left+1 & top) and shadow (right-2) */
        set_col(dev, bev_tl, tf);
        drw_lin(dev, (H)(tr.left + 1), tr.top, (H)(tr.right - 2), tr.top);
        drw_lin(dev, (H)(tr.left + 1), tr.top, (H)(tr.left + 1), (H)(tr.bottom - 1));
        set_col(dev, bev_br, tf);
        drw_lin(dev, (H)(tr.right - 2), (H)(tr.top + 1), (H)(tr.right - 2), (H)(tr.bottom - 1));
        /* Subtle 3-line vertical grip in center of thumb */
        if (tw >= 22) {
            int mx = tx + tw / 2;
            set_col(dev, pal->thumb_lo, tf);
            drw_lin(dev, (H)(mx - 2), (H)(y + 4), (H)(mx - 2), (H)(y + h - 4));
            drw_lin(dev, (H)mx,       (H)(y + 4), (H)mx,       (H)(y + h - 4));
            drw_lin(dev, (H)(mx + 2), (H)(y + 4), (H)(mx + 2), (H)(y + h - 4));
        }
    }
    set_col(dev, 0xFF000000, 0xFFFFFFFF);
}

static inline int ui_scrollbar_hit_h(const RECT *r, int mx, int my,
                                     int total, int visible, int offset) {
    if (!r || mx < r->left || mx >= r->right || my < r->top || my >= r->bottom) return UI_SB_HIT_NONE;
    int w = r->right - r->left, h = r->bottom - r->top;
    int btn_w = (h < 16) ? h : 16;
    if (mx < r->left + btn_w) return UI_SB_HIT_PREV;
    if (mx >= r->right - btn_w) return UI_SB_HIT_NEXT;
    int tx = 0, tw = 0;
    ui_sb_calc_thumb(r->left + btn_w, w - btn_w * 2, total, visible, offset, &tx, &tw);
    if (mx < tx) return UI_SB_HIT_PAGE_P;
    if (mx >= tx + tw) return UI_SB_HIT_PAGE_N;
    return UI_SB_HIT_THUMB;
}

#endif /* BTRON_UI_SCROLLBAR_H */
