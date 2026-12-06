/*
 * ui_scrollbar.h — B-System Global Scrollbar Control.
 *
 * Header-only, allocation-free, integer-only C99. Matches the Global Button
 * Architecture (include/btron/ui_button.h) with Light and Orchestra-matched
 * Dark modes, vertical and horizontal orientation, 16px standard thickness,
 * disabled state, interactive cursor-button & slider hover/press bevels, and
 * proportional elevator thumb.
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
    UI_SB_HIT_PREV   = 1,   /* Up or Left cursor button */
    UI_SB_HIT_NEXT   = 2,   /* Down or Right cursor button */
    UI_SB_HIT_THUMB  = 3,   /* Draggable slider / elevator button */
    UI_SB_HIT_PAGE_P = 4,   /* Track before thumb */
    UI_SB_HIT_PAGE_N = 5    /* Track after thumb */
};

enum {
    UI_SB_NORMAL   = 0,
    UI_SB_DISABLED = 1u << 0 /* Inert: muted cursor buttons, empty recessed track, ignores input */
};

typedef struct {
    COLOR track;
    COLOR border;
    COLOR arrow_bg;
    COLOR arrow_fg;
    COLOR arrow_fg_off;
    COLOR thumb_hi;
    COLOR thumb_fill;
    COLOR thumb_lo;
    COLOR thumb_hot;
    COLOR thumb_press;
    bool  is_dark;
} UI_SB_PAL;

static inline UI_SB_PAL ui_sb_pal_light(void) {
    UI_SB_PAL p = {
        0xFFE4E4E4, /* track */
        0xFF000000, /* border */
        0xFFD4D0C8, /* arrow_bg (COLOR_LTGRAY) */
        0xFF202020, /* arrow_fg */
        0xFF8C8C8C, /* arrow_fg_off (disabled) */
        0xFFFFFFFF, /* thumb_hi */
        0xFFC8C4BC, /* thumb_fill */
        0xFF808080, /* thumb_lo */
        0xFFDCD8D0, /* thumb_hot */
        0xFFB4B0A8, /* thumb_press */
        false       /* is_dark */
    };
    return p;
}

/* Dark mode matched to Orchestra (ORCH_COL_INSET_BG track + ui_btn_pal_dark graphite bevels) */
static inline UI_SB_PAL ui_sb_pal_dark(void) {
    UI_SB_PAL p = {
        0xFF090B0E, /* track (ORCH_COL_INSET_BG) */
        0xFF07090C, /* border (ORCH_COL_BORDER_LO) */
        0xFF1E222A, /* arrow_bg (UI_PAL_DARK_BASE) */
        0xFFCBD5E1, /* arrow_fg (ORCH_COL_SILVER) */
        0xFF4A5364, /* arrow_fg_off (disabled) */
        0xFF384050, /* thumb_hi (ui_button dark bev_tl) */
        0xFF232934, /* thumb_fill (Orchestra graphite face) */
        0xFF485264, /* thumb_lo (grip lines) */
        0xFF2E3645, /* thumb_hot (ui_button dark hover) */
        0xFF141821, /* thumb_press (ui_button dark sunken) */
        true        /* is_dark */
    };
    return p;
}

/* Compute thumb [out_pos .. out_pos + out_len] inside track. */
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

/* Resolve 2-layer button bevel colors (matches include/btron/ui_button.h). */
static inline void ui_sb_btn_colors(const UI_SB_PAL *pal, COLOR base,
                                    bool hot, bool pressed, bool disabled,
                                    COLOR *fill, COLOR *outer_tl, COLOR *outer_br,
                                    COLOR *bev_tl, COLOR *bev_br) {
    if (disabled) {
        *fill     = pal->is_dark ? 0xFF161A22 : base;
        *outer_tl = pal->is_dark ? 0xFF222732 : ui_btn_tint(base, UI_T_DARKEN_1);
        *outer_br = *outer_tl;
        *bev_tl   = pal->is_dark ? 0xFF1C2028 : ui_btn_tint(base, UI_T_LIGHTEN_2);
        *bev_br   = *bev_tl;
        return;
    }
    if (pressed) {
        *fill     = pal->thumb_press;
        *outer_tl = pal->is_dark ? 0xFF06080B : ui_btn_tint(base, UI_T_DARKEN_4);
        *outer_br = pal->is_dark ? 0xFF0D1016 : ui_btn_tint(base, UI_T_DARKEN_3);
        *bev_tl   = pal->is_dark ? 0xFF0C0F14 : ui_btn_tint(base, UI_T_DARKEN_2);
        *bev_br   = pal->is_dark ? 0xFF2E3544 : ui_btn_tint(base, UI_T_LIGHTEN_2);
        return;
    }
    *fill     = hot ? pal->thumb_hot : base;
    *outer_tl = pal->is_dark ? 0xFF0A0D12 : ui_btn_tint(*fill, UI_T_DARKEN_3);
    *outer_br = pal->is_dark ? 0xFF06080B : ui_btn_tint(*fill, UI_T_DARKEN_4);
    *bev_tl   = pal->is_dark ? (hot ? 0xFF4A5468 : pal->thumb_hi) : pal->thumb_hi;
    *bev_br   = pal->is_dark ? 0xFF11141B : ui_btn_tint(*fill, UI_T_DARKEN_1);
}

static inline void ui_scrollbar_draw_v_ex(GDEV *dev, const RECT *r,
                                          int total, int visible, int offset,
                                          int hot_part, int pressed_part,
                                          unsigned flags, const UI_SB_PAL *pal) {
    if (!dev || !r || !pal) return;
    int x = r->left, y = r->top, w = r->right - r->left, h = r->bottom - r->top;
    if (w < 10 || h < 34) return;

    bool disabled = ((flags & UI_SB_DISABLED) != 0) || (total <= visible) || (visible <= 0);
    if (disabled) {
        hot_part = UI_SB_HIT_NONE;
        pressed_part = UI_SB_HIT_NONE;
    }

    /* Track + left 1px hairline border separating scrollbar from content pane */
    fill_rec(dev, r, pal->track);
    set_col(dev, pal->border, pal->track);
    drw_lin(dev, (H)x, (H)y, (H)x, (H)(y + h - 1));

    int btn_h = (w < 16) ? w : 16;
    int cx = x + 1 + (w - 1) / 2;

    /* Up cursor button */
    {
        RECT up_r = { (H)(x + 1), (H)y, (H)(x + w), (H)(y + btn_h) };
        bool is_hot = (hot_part == UI_SB_HIT_PREV);
        bool is_prs = (pressed_part == UI_SB_HIT_PREV);
        COLOR fill, otl, obr, btl, bbr;
        ui_sb_btn_colors(pal, pal->arrow_bg, is_hot, is_prs, disabled, &fill, &otl, &obr, &btl, &bbr);
        (void)otl; (void)obr;
        fill_rec(dev, &up_r, fill);
        set_col(dev, btl, fill);
        drw_lin(dev, (H)(x + 1), (H)y, (H)(x + w - 1), (H)y);
        drw_lin(dev, (H)(x + 1), (H)y, (H)(x + 1), (H)(y + btn_h - 2));
        set_col(dev, bbr, fill);
        drw_lin(dev, (H)(x + 1), (H)(y + btn_h - 2), (H)(x + w - 1), (H)(y + btn_h - 2));
        set_col(dev, pal->border, fill);
        drw_lin(dev, (H)(x + 1), (H)(y + btn_h - 1), (H)(x + w - 1), (H)(y + btn_h - 1));

        int nud = is_prs ? 1 : 0;
        int cy = y + btn_h / 2 - 2 + nud;
        set_col(dev, disabled ? pal->arrow_fg_off : pal->arrow_fg, fill);
        for (int row = 0; row < 4; row++) {
            drw_lin(dev, (H)(cx + nud - row), (H)(cy + row), (H)(cx + nud + row), (H)(cy + row));
        }
    }

    /* Down cursor button */
    int dy = y + h - btn_h;
    {
        RECT dn_r = { (H)(x + 1), (H)dy, (H)(x + w), (H)(y + h) };
        bool is_hot = (hot_part == UI_SB_HIT_NEXT);
        bool is_prs = (pressed_part == UI_SB_HIT_NEXT);
        COLOR fill, otl, obr, btl, bbr;
        ui_sb_btn_colors(pal, pal->arrow_bg, is_hot, is_prs, disabled, &fill, &otl, &obr, &btl, &bbr);
        (void)otl; (void)obr;
        fill_rec(dev, &dn_r, fill);
        set_col(dev, pal->border, fill);
        drw_lin(dev, (H)(x + 1), (H)dy, (H)(x + w - 1), (H)dy);
        set_col(dev, btl, fill);
        drw_lin(dev, (H)(x + 1), (H)(dy + 1), (H)(x + w - 1), (H)(dy + 1));
        drw_lin(dev, (H)(x + 1), (H)(dy + 1), (H)(x + 1), (H)(y + h - 1));
        set_col(dev, bbr, fill);
        drw_lin(dev, (H)(x + 1), (H)(y + h - 1), (H)(x + w - 1), (H)(y + h - 1));

        int nud = is_prs ? 1 : 0;
        int cy = dy + btn_h / 2 + 2 + nud;
        set_col(dev, disabled ? pal->arrow_fg_off : pal->arrow_fg, fill);
        for (int row = 0; row < 4; row++) {
            drw_lin(dev, (H)(cx + nud - row), (H)(cy - row), (H)(cx + nud + row), (H)(cy - row));
        }
    }

    /* Elevator thumb (omitted in disabled mode so track reads clearly inert) */
    int track_top = y + btn_h;
    int track_h = h - btn_h * 2;
    if (!disabled && track_h >= 16) {
        int ty = 0, th = 0;
        ui_sb_calc_thumb(track_top, track_h, total, visible, offset, &ty, &th);
        RECT tr = { (H)(x + 1), (H)ty, (H)(x + w), (H)(ty + th) };
        bool is_hot = (hot_part == UI_SB_HIT_THUMB);
        bool is_prs = (pressed_part == UI_SB_HIT_THUMB);
        COLOR fill, otl, obr, btl, bbr;
        ui_sb_btn_colors(pal, pal->thumb_fill, is_hot, is_prs, false, &fill, &otl, &obr, &btl, &bbr);

        fill_rec(dev, &tr, fill);
        /* Outer border (top & bottom, matching ui_button.h; right edge stays flush with frame) */
        set_col(dev, otl, fill);
        drw_lin(dev, tr.left, tr.top, (H)(tr.right - 1), tr.top);
        set_col(dev, obr, fill);
        drw_lin(dev, tr.left, (H)(tr.bottom - 1), (H)(tr.right - 1), (H)(tr.bottom - 1));
        /* Inner 1px bevel highlight/shadow (inverts when pressed) */
        set_col(dev, btl, fill);
        drw_lin(dev, tr.left, (H)(tr.top + 1), (H)(tr.right - 1), (H)(tr.top + 1));
        drw_lin(dev, tr.left, (H)(tr.top + 1), tr.left, (H)(tr.bottom - 2));
        set_col(dev, bbr, fill);
        drw_lin(dev, (H)(tr.left + 1), (H)(tr.bottom - 2), (H)(tr.right - 1), (H)(tr.bottom - 2));
        /* Subtle 3-line grip in center of thumb */
        if (th >= 22) {
            int nud = is_prs ? 1 : 0;
            int my = ty + th / 2 + nud;
            set_col(dev, pal->thumb_lo, fill);
            drw_lin(dev, (H)(x + 4 + nud), (H)(my - 2), (H)(x + w - 4 + nud), (H)(my - 2));
            drw_lin(dev, (H)(x + 4 + nud), (H)my,       (H)(x + w - 4 + nud), (H)my);
            drw_lin(dev, (H)(x + 4 + nud), (H)(my + 2), (H)(x + w - 4 + nud), (H)(my + 2));
        }
    }
    set_col(dev, 0xFF000000, 0xFFFFFFFF);
}

static inline void ui_scrollbar_draw_v(GDEV *dev, const RECT *r,
                                       int total, int visible, int offset,
                                       int hot_part, const UI_SB_PAL *pal) {
    ui_scrollbar_draw_v_ex(dev, r, total, visible, offset, hot_part, UI_SB_HIT_NONE, UI_SB_NORMAL, pal);
}

static inline int ui_scrollbar_hit_v_ex(const RECT *r, int mx, int my,
                                        int total, int visible, int offset,
                                        unsigned flags) {
    if (((flags & UI_SB_DISABLED) != 0) || (total <= visible) || (visible <= 0)) return UI_SB_HIT_NONE;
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

static inline int ui_scrollbar_hit_v(const RECT *r, int mx, int my,
                                     int total, int visible, int offset) {
    return ui_scrollbar_hit_v_ex(r, mx, my, total, visible, offset, UI_SB_NORMAL);
}

static inline void ui_scrollbar_draw_h_ex(GDEV *dev, const RECT *r,
                                          int total, int visible, int offset,
                                          int hot_part, int pressed_part,
                                          unsigned flags, const UI_SB_PAL *pal) {
    if (!dev || !r || !pal) return;
    int x = r->left, y = r->top, w = r->right - r->left, h = r->bottom - r->top;
    if (h < 10 || w < 34) return;

    bool disabled = ((flags & UI_SB_DISABLED) != 0) || (total <= visible) || (visible <= 0);
    if (disabled) {
        hot_part = UI_SB_HIT_NONE;
        pressed_part = UI_SB_HIT_NONE;
    }

    /* Track + top 1px hairline border separating scrollbar from content pane */
    fill_rec(dev, r, pal->track);
    set_col(dev, pal->border, pal->track);
    drw_lin(dev, (H)x, (H)y, (H)(x + w - 1), (H)y);

    int btn_w = (h < 16) ? h : 16;
    int cy = y + 1 + (h - 1) / 2;

    /* Left cursor button */
    {
        RECT lf_r = { (H)x, (H)(y + 1), (H)(x + btn_w), (H)(y + h) };
        bool is_hot = (hot_part == UI_SB_HIT_PREV);
        bool is_prs = (pressed_part == UI_SB_HIT_PREV);
        COLOR fill, otl, obr, btl, bbr;
        ui_sb_btn_colors(pal, pal->arrow_bg, is_hot, is_prs, disabled, &fill, &otl, &obr, &btl, &bbr);
        (void)otl; (void)obr;
        fill_rec(dev, &lf_r, fill);
        set_col(dev, btl, fill);
        drw_lin(dev, (H)x, (H)(y + 1), (H)(x + btn_w - 2), (H)(y + 1));
        drw_lin(dev, (H)x, (H)(y + 1), (H)x, (H)(y + h - 1));
        set_col(dev, bbr, fill);
        drw_lin(dev, (H)(x + btn_w - 2), (H)(y + 1), (H)(x + btn_w - 2), (H)(y + h - 1));
        set_col(dev, pal->border, fill);
        drw_lin(dev, (H)(x + btn_w - 1), (H)(y + 1), (H)(x + btn_w - 1), (H)(y + h - 1));

        int nud = is_prs ? 1 : 0;
        int cx = x + btn_w / 2 - 2 + nud;
        set_col(dev, disabled ? pal->arrow_fg_off : pal->arrow_fg, fill);
        for (int col = 0; col < 4; col++) {
            drw_lin(dev, (H)(cx + col), (H)(cy + nud - col), (H)(cx + col), (H)(cy + nud + col));
        }
    }

    /* Right cursor button */
    int rx = x + w - btn_w;
    {
        RECT rt_r = { (H)rx, (H)(y + 1), (H)(x + w), (H)(y + h) };
        bool is_hot = (hot_part == UI_SB_HIT_NEXT);
        bool is_prs = (pressed_part == UI_SB_HIT_NEXT);
        COLOR fill, otl, obr, btl, bbr;
        ui_sb_btn_colors(pal, pal->arrow_bg, is_hot, is_prs, disabled, &fill, &otl, &obr, &btl, &bbr);
        (void)otl; (void)obr;
        fill_rec(dev, &rt_r, fill);
        set_col(dev, pal->border, fill);
        drw_lin(dev, (H)rx, (H)(y + 1), (H)rx, (H)(y + h - 1));
        set_col(dev, btl, fill);
        drw_lin(dev, (H)(rx + 1), (H)(y + 1), (H)(x + w - 1), (H)(y + 1));
        drw_lin(dev, (H)(rx + 1), (H)(y + 1), (H)(rx + 1), (H)(y + h - 1));
        set_col(dev, bbr, fill);
        drw_lin(dev, (H)(x + w - 1), (H)(y + 1), (H)(x + w - 1), (H)(y + h - 1));

        int nud = is_prs ? 1 : 0;
        int cx = rx + btn_w / 2 + 2 + nud;
        set_col(dev, disabled ? pal->arrow_fg_off : pal->arrow_fg, fill);
        for (int col = 0; col < 4; col++) {
            drw_lin(dev, (H)(cx - col), (H)(cy + nud - col), (H)(cx - col), (H)(cy + nud + col));
        }
    }

    /* Elevator thumb (omitted in disabled mode so track reads clearly inert) */
    int track_left = x + btn_w;
    int track_w = w - btn_w * 2;
    if (!disabled && track_w >= 16) {
        int tx = 0, tw = 0;
        ui_sb_calc_thumb(track_left, track_w, total, visible, offset, &tx, &tw);
        RECT tr = { (H)tx, (H)(y + 1), (H)(tx + tw), (H)(y + h) };
        bool is_hot = (hot_part == UI_SB_HIT_THUMB);
        bool is_prs = (pressed_part == UI_SB_HIT_THUMB);
        COLOR fill, otl, obr, btl, bbr;
        ui_sb_btn_colors(pal, pal->thumb_fill, is_hot, is_prs, false, &fill, &otl, &obr, &btl, &bbr);

        fill_rec(dev, &tr, fill);
        /* Outer border (left & right, matching ui_button.h; bottom edge stays flush) */
        set_col(dev, otl, fill);
        drw_lin(dev, tr.left, tr.top, tr.left, (H)(tr.bottom - 1));
        set_col(dev, obr, fill);
        drw_lin(dev, (H)(tr.right - 1), tr.top, (H)(tr.right - 1), (H)(tr.bottom - 1));
        /* Inner 1px bevel highlight/shadow (inverts when pressed) */
        set_col(dev, btl, fill);
        drw_lin(dev, (H)(tr.left + 1), tr.top, (H)(tr.right - 2), tr.top);
        drw_lin(dev, (H)(tr.left + 1), tr.top, (H)(tr.left + 1), (H)(tr.bottom - 1));
        set_col(dev, bbr, fill);
        drw_lin(dev, (H)(tr.right - 2), (H)(tr.top + 1), (H)(tr.right - 2), (H)(tr.bottom - 1));
        /* Subtle 3-line vertical grip in center of thumb */
        if (tw >= 22) {
            int nud = is_prs ? 1 : 0;
            int mx = tx + tw / 2 + nud;
            set_col(dev, pal->thumb_lo, fill);
            drw_lin(dev, (H)(mx - 2), (H)(y + 4 + nud), (H)(mx - 2), (H)(y + h - 4 + nud));
            drw_lin(dev, (H)mx,       (H)(y + 4 + nud), (H)mx,       (H)(y + h - 4 + nud));
            drw_lin(dev, (H)(mx + 2), (H)(y + 4 + nud), (H)(mx + 2), (H)(y + h - 4 + nud));
        }
    }
    set_col(dev, 0xFF000000, 0xFFFFFFFF);
}

static inline void ui_scrollbar_draw_h(GDEV *dev, const RECT *r,
                                       int total, int visible, int offset,
                                       int hot_part, const UI_SB_PAL *pal) {
    ui_scrollbar_draw_h_ex(dev, r, total, visible, offset, hot_part, UI_SB_HIT_NONE, UI_SB_NORMAL, pal);
}

static inline int ui_scrollbar_hit_h_ex(const RECT *r, int mx, int my,
                                        int total, int visible, int offset,
                                        unsigned flags) {
    if (((flags & UI_SB_DISABLED) != 0) || (total <= visible) || (visible <= 0)) return UI_SB_HIT_NONE;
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

static inline int ui_scrollbar_hit_h(const RECT *r, int mx, int my,
                                     int total, int visible, int offset) {
    return ui_scrollbar_hit_h_ex(r, mx, my, total, visible, offset, UI_SB_NORMAL);
}

#endif /* BTRON_UI_SCROLLBAR_H */
