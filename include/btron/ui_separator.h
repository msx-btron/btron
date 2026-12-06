/*
 * ui_separator.h — B-System Global Pane Separator Control.
 *
 * Draws 4px horizontal and vertical pane separators that are pixel-identical
 * to the B-System window border/frame (1px BLACK + 2px LTGRAY + 1px BLACK),
 * with seamless T-junction bridging (both internal and against the window
 * frame via wnd.c automatic edge welding).
 */
#ifndef BTRON_UI_SEPARATOR_H
#define BTRON_UI_SEPARATOR_H

#include <btron/dp.h>

#define UI_SEP_FRAME_THICK 4

/* 4px Horizontal Window-Frame Separator (y .. y+3) */
static inline void ui_sep_frame_h(GDEV *dev, H x1, H x2, H y) {
    if (!dev || x2 <= x1) return;
    RECT mid = { x1, (H)(y + 1), x2, (H)(y + 3) };
    fill_rec(dev, &mid, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_lin(dev, x1, y, (H)(x2 - 1), y);
    drw_lin(dev, x1, (H)(y + 3), (H)(x2 - 1), (H)(y + 3));
}

/* 4px Vertical Window-Frame Separator (x .. x+3) */
static inline void ui_sep_frame_v(GDEV *dev, H x, H y1, H y2) {
    if (!dev || y2 <= y1) return;
    RECT mid = { (H)(x + 1), y1, (H)(x + 3), y2 };
    fill_rec(dev, &mid, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_lin(dev, x, y1, x, (H)(y2 - 1));
    drw_lin(dev, (H)(x + 3), y1, (H)(x + 3), (H)(y2 - 1));
}

/* Bridge a vertical separator's 2px gray core seamlessly into a horizontal separator at y */
static inline void ui_sep_bridge_v_to_h(GDEV *dev, H sep_x, H y) {
    if (!dev) return;
    RECT bridge = { (H)(sep_x + 1), y, (H)(sep_x + 3), (H)(y + 3) };
    fill_rec(dev, &bridge, COLOR_LTGRAY);
}

/* Bridge a vertical separator's 2px gray core seamlessly up into a 1px menu bar line at y */
static inline void ui_sep_bridge_v_to_bar(GDEV *dev, H sep_x, H bar_line_y) {
    if (!dev) return;
    RECT bridge = { (H)(sep_x + 1), (H)(bar_line_y - 1), (H)(sep_x + 3), (H)(bar_line_y + 1) };
    fill_rec(dev, &bridge, COLOR_LTGRAY);
}

/* Subtle 2px etched groove separator (for dialog sections / panels) */
static inline void ui_sep_groove_h(GDEV *dev, H x1, H x2, H y, BOOL dark_mode) {
    if (!dev || x2 <= x1) return;
    COLOR hi = dark_mode ? 0xFF363E4E : 0xFFFFFFFF;
    COLOR lo = dark_mode ? 0xFF0B0E14 : 0xFF8C8C8C;
    set_col(dev, lo, lo);
    drw_lin(dev, x1, y, (H)(x2 - 1), y);
    set_col(dev, hi, hi);
    drw_lin(dev, x1, (H)(y + 1), (H)(x2 - 1), (H)(y + 1));
    set_col(dev, 0xFF000000, 0xFFFFFFFF);
}

#endif /* BTRON_UI_SEPARATOR_H */
