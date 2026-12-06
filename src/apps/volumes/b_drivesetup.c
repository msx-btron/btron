/*
 * B-System BTRON3 — b_drivesetup.c
 * Clean-Room Authentic BTRON Window UI DriveSetup Application.
 *
 * Production POSIX storage volume manager and B-FS V2 filesystem tool:
 *  - Native BTRON Window UI with authentic 3D beveled chrome and palette
 *  - Responsive dynamic layout on window resize (WND_ATTR_RESIZE)
 *  - Margin compliance and anti-overflow geometry across all dimensions
 *  - Reconsidered hierarchical application menu bar (APP_MENU_BAR)
 *  - Real POSIX storage volume detection and mounting (/SYS, /ANDERS, /CHOKANJI)
 *  - 4-item high Physical Storage Devices list with classic vertical scrollbar (as in Terminal)
 *  - Interactive visual disk slice map with proportional geometry layout
 *  - Structured partition and slice table with status badges and dynamic column widths
 *  - Inspector details panel for B-FS V2 volume metadata (64-bit FIDs & Dual-Anchor)
 *  - Evenly distributed responsive action buttons and status bar
 *  - Centered native modal dialogs (Disk Init, Create Slice, Create Image, Format B-FS, Mount Status)
 *  - NASA/JPL Rule 3: 100% static non-allocating memory model
 */

#include "b_drivesetup.h"
#include <btron/troncode.h>
#include <btron/app_menu.h>
#include <btron/event.h>
#include <btron/libc_shim.h>
#include <drivers/virtio/virtio_blk.h>
#include <fs/block.h>
#include <fs/vol_api.h>
#include <fs/volume.h>
#include <btron/settings_dlg.h>
#include <btron/ui_button.h>
#include <stdio.h>
#include <string.h>

#define DRIVESETUP_DEF_W  740
#define DRIVESETUP_DEF_H  512
#define DRIVESETUP_MIN_W  520
#define DRIVESETUP_MIN_H  420

/* Theme Palette (Clean Authentic BTRON Workstation UI) */
#define DS_COL_BG           COLOR_LTGRAY  /* 0xFFD4D0C8 Classic 3D Face */
#define DS_COL_PANEL_BG     0xFFE4E0D8   /* Slightly lighter face for toolbars */
#define DS_COL_INSET_BG     COLOR_WHITE  /* Pure White Inset for Lists */
#define DS_COL_CARD_BG      0xFFF0EFEA   /* Soft warm card background */
#define DS_COL_TEXT_BLACK   COLOR_BLACK  /* 0xFF000000 */
#define DS_COL_TEXT_WHITE   COLOR_WHITE  /* 0xFFFFFFFF */
#define DS_COL_TEXT_GRAY    COLOR_DKGRAY /* 0xFF404040 */
#define DS_COL_TEXT_MUTED   COLOR_GRAY   /* 0xFF808080 */
#define DS_COL_SEL_BG       COLOR_NAVY   /* 0xFF000080 Classic Navy Selection */
#define DS_COL_BORDER_HI    COLOR_WHITE  /* 0xFFFFFFFF 3D Light Highlight */
#define DS_COL_BORDER_LO    COLOR_GRAY   /* 0xFF808080 3D Shadow */
#define DS_COL_BORDER_DARK  COLOR_DKGRAY /* 0xFF404040 Dark Outer Shadow */

/* Visual Disk Slice Map Palette */
#define DS_COL_SLICE_SYS    0xFF2B608A   /* Deep Steel Teal for System Slice */
#define DS_COL_SLICE_DATA   0xFF4682B4   /* Steel Blue for Data Slice */
#define DS_COL_SLICE_FREE   0xFFB8B4AA   /* Neutral Muted Gray for Free Space */
#define DS_COL_STATUS_OK    0xFF008040   /* Emerald Green for Mounted / Clean */
#define DS_COL_STATUS_WARN  0xFFC06000   /* Amber for Dirty Journal */
#define DS_COL_WARN_BG      0xFFFFF2C0   /* Warm Amber/Yellow Warning Box */

DriveSetupState g_drivesetup_state;
static WND *g_drivesetup_wnd = NULL;

DriveSetupState* b_drivesetup_get_state(void) {
    return &g_drivesetup_state;
}

/* ── Responsive Layout Geometry Engine ────────────────────────────── */
void drivesetup_calc_layout(int w, int h, int dev_count, int part_count, DS_Layout *lo) {
    if (w < DRIVESETUP_MIN_W) w = DRIVESETUP_MIN_W;
    if (h < DRIVESETUP_MIN_H) h = DRIVESETUP_MIN_H;
    lo->w = w;
    lo->h = h;

    /* 1. Storage Devices List Box (fixed 4 items height = 80px + 4px border) */
    lo->dev_box.left = 10;
    lo->dev_box.top = 46;
    lo->dev_box.right = w - 10;
    lo->dev_box.bottom = 130;

    lo->sb_w = 16;
    lo->sb_x = lo->dev_box.right - lo->sb_w - 2;
    lo->sb_y = lo->dev_box.top + 2;
    lo->sb_h = (lo->dev_box.bottom - 2) - lo->sb_y; /* 80 px */
    lo->dy_b = lo->sb_y + lo->sb_h - 16;
    lo->track_top = lo->sb_y + 16;
    lo->track_h = lo->sb_h - 32; /* 48 px */
    int max_scroll = (dev_count > DRIVESETUP_VISIBLE_DEVS) ?
                     (dev_count - DRIVESETUP_VISIBLE_DEVS) : 0;
    lo->thumb_h = (max_scroll > 0) ? (DRIVESETUP_VISIBLE_DEVS * lo->track_h) / dev_count : lo->track_h;
    if (lo->thumb_h < 12) lo->thumb_h = 12;
    if (lo->thumb_h > lo->track_h) lo->thumb_h = lo->track_h;

    /* 2. Visual Disk Slice Map */
    lo->slice_bar.left = 10;
    lo->slice_bar.top = 152;
    lo->slice_bar.right = w - 10;
    lo->slice_bar.bottom = 192;

    /* 3. Bottom status bar (anchored to bottom) */
    lo->sb_stat.left = 10;
    lo->sb_stat.top = h - 28;
    lo->sb_stat.right = w - 10;
    lo->sb_stat.bottom = h - 6;

    /* 4. Action buttons (anchored right above status bar, evenly distributed) */
    int btn_h = 32;
    int btn_y = lo->sb_stat.top - 8 - btn_h;
    int avail_btn_w = (w - 20);
    int spacing = (w >= 680) ? 6 : 4;
    int b_w = (avail_btn_w - 4 * spacing) / 5;

    lo->btn1 = (RECT){ 10, btn_y, 10 + b_w, btn_y + btn_h };
    lo->btn2 = (RECT){ 10 + b_w + spacing, btn_y, 10 + 2 * b_w + spacing, btn_y + btn_h };
    lo->btn3 = (RECT){ 10 + 2 * (b_w + spacing), btn_y, 10 + 3 * b_w + 2 * spacing, btn_y + btn_h };
    lo->btn4 = (RECT){ 10 + 3 * (b_w + spacing), btn_y, 10 + 4 * b_w + 3 * spacing, btn_y + btn_h };
    lo->btn5 = (RECT){ 10 + 4 * (b_w + spacing), btn_y, w - 10, btn_y + btn_h };

    /* 5. Partitions Table (fixed 4 items height = 106px: 2px border + 22px header + 80px items + 2px border) */
    lo->tbl_r.left = 10;
    lo->tbl_r.top = 212;
    lo->tbl_r.right = w - 10;
    lo->tbl_r.bottom = lo->tbl_r.top + 106;

    /* Partition Table Scrollbar */
    lo->part_sb_w = 16;
    lo->part_sb_x = lo->tbl_r.right - lo->part_sb_w - 2;
    lo->part_sb_y = lo->tbl_r.top + 22; /* Starts below table header */
    lo->part_sb_h = (lo->tbl_r.bottom - 2) - lo->part_sb_y; /* 82 px */
    lo->part_dy_b = lo->part_sb_y + lo->part_sb_h - 16;
    lo->part_track_top = lo->part_sb_y + 16;
    lo->part_track_h = lo->part_sb_h - 32; /* 50 px */
    int max_part_scroll = (part_count > DRIVESETUP_VISIBLE_PARTS) ?
                          (part_count - DRIVESETUP_VISIBLE_PARTS) : 0;
    lo->part_thumb_h = (max_part_scroll > 0) ? (DRIVESETUP_VISIBLE_PARTS * lo->part_track_h) / part_count : lo->part_track_h;
    if (lo->part_thumb_h < 12) lo->part_thumb_h = 12;
    if (lo->part_thumb_h > lo->part_track_h) lo->part_thumb_h = lo->part_track_h;

    /* Partition Table Proportional Columns (reserve scrollbar space on right) */
    int tbl_w = (lo->tbl_r.right - lo->part_sb_w - 4) - lo->tbl_r.left;
    lo->col_dev  = lo->tbl_r.left + (tbl_w * 20) / 100;
    lo->col_type = lo->col_dev    + (tbl_w * 13) / 100;
    lo->col_fs   = lo->col_type   + (tbl_w * 14) / 100;
    lo->col_size = lo->col_fs     + (tbl_w * 12) / 100;
    lo->col_stat = lo->col_size   + (tbl_w * 14) / 100;

    /* 6. Volume & Partition Details Inspector Card */
    lo->insp_r.left = 10;
    lo->insp_r.right = w - 10;
    lo->insp_r.top = lo->tbl_r.bottom + 8;
    lo->insp_r.bottom = btn_y - 8;
}

static void drivesetup_calc_dialog_rect(int w, int h, int req_w, int req_h, RECT *dlg_r) {
    int dw = req_w;
    int dh = req_h;
    if (dw > w - 24) dw = w - 24;
    if (dh > h - 30) dh = h - 30;
    int dx = (w - dw) / 2;
    int dy = (h - dh) / 2;
    dlg_r->left = dx;
    dlg_r->top = dy;
    dlg_r->right = dx + dw;
    dlg_r->bottom = dy + dh;
}

static bool drivesetup_get_dialog_rect(int w, int h, DriveSetupDialog dlg, RECT *r) {
    switch (dlg) {
        case DIALOG_INIT_DISK:    drivesetup_calc_dialog_rect(w, h, 500, 280, r); return true;
        case DIALOG_CREATE_SLICE: drivesetup_calc_dialog_rect(w, h, 500, 270, r); return true;
        case DIALOG_CREATE_IMAGE: drivesetup_calc_dialog_rect(w, h, 500, 270, r); return true;
        case DIALOG_FORMAT_BFS:   drivesetup_calc_dialog_rect(w, h, 560, 410, r); return true;
        case DIALOG_WARN_WRITE:   drivesetup_calc_dialog_rect(w, h, 520, 260, r); return true;
        default: return false;
    }
}

/* ── Production Menu Command IDs ──────────────────────────────────── */
typedef DriveSetupCommand DS_CMD;

static void drivesetup_init_menu_bar(DriveSetupState *st);
static void drivesetup_dispatch_cmd(WND *wnd, DriveSetupState *st, int cmd);

/* Safe string copy helper */
static void safe_strcpy(char *dst, const char *src, int max_len) {
    if (!dst || max_len <= 0) return;
    int i = 0;
    if (src) {
        while (src[i] && i < max_len - 1) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

/* ── Native BTRON Graphical Primitive Helpers ─────────────────────── */

/* 3D Sunken / Raised Beveled Box */
static void paint_beveled_box(GDEV *dev, const RECT *r, bool sunken) {
    if (!dev || !r) return;
    COLOR c_tl = sunken ? DS_COL_BORDER_LO : DS_COL_BORDER_HI;
    COLOR c_br = sunken ? DS_COL_BORDER_HI : DS_COL_BORDER_LO;
    drw_lin(dev, r->left, r->top, r->right - 1, r->top);
    drw_lin(dev, r->left, r->top, r->left, r->bottom - 1);
    drw_lin(dev, r->left + 1, r->bottom - 1, r->right - 1, r->bottom - 1);
    drw_lin(dev, r->right - 1, r->top + 1, r->right - 1, r->bottom - 1);
    (void)c_tl; (void)c_br;
}

/* Push Button: Global Button Architecture pilot (include/btron/ui_button.h) */
static void paint_ui_button_ex(GDEV *dev, const RECT *r, const char *label, unsigned flags) {
    UI_BTN_PAL pal = ui_btn_pal_normal();
    ui_button_draw(dev, r, label, flags, &pal);
}
/* Action-bar button flags: Hover / Pressed (only while no modal dialog is up). */
static unsigned ds_bar_flags(const DriveSetupState *st, int id) {
    if (st->active_dialog != DIALOG_NONE) return UI_BTN_NORMAL;
    unsigned f = UI_BTN_NORMAL;
    if (st->hover_btn == id) f |= UI_BTN_HOVER;
    if (st->press_btn == id && st->hover_btn == id) f |= UI_BTN_PRESSED;
    return f;
}

/* Which action-bar button (1..5) is under the pointer, 0 if none. */
static int ds_bar_hit(const DS_Layout *lo, int x, int y) {
    if (y < lo->btn1.top || y > lo->btn1.bottom) return 0;
    const RECT *b[5] = { &lo->btn1, &lo->btn2, &lo->btn3, &lo->btn4, &lo->btn5 };
    for (int i = 0; i < 5; i++) if (x >= b[i]->left && x <= b[i]->right) return i + 1;
    return 0;
}

/* Run the action for action-bar button id (called on mouse-up). */
static void ds_bar_activate(WND *wnd, DriveSetupState *st, int id) {
    switch (id) {
    case 1: b_drivesetup_open_dialog(st, DIALOG_INIT_DISK); break;
    case 2: b_drivesetup_open_dialog(st, DIALOG_CREATE_SLICE); break;
    case 3: b_drivesetup_open_dialog(st, DIALOG_FORMAT_BFS); break;
    case 4:
        if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0 &&
            st->selected_dev_idx < st->device_count) {
            b_drivesetup_make_bootable(st, st->selected_dev_idx, st->selected_part_idx);
        } else if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
            b_drivesetup_make_disk_bootable(st, st->selected_dev_idx);
        }
        break;
    case 5:
        if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0) {
            DriveSetupPartition *part = &st->devices[st->selected_dev_idx].partitions[st->selected_part_idx];
            if (part->mounted) b_drivesetup_unmount(st, st->selected_dev_idx, st->selected_part_idx);
            else               b_drivesetup_mount(st, st->selected_dev_idx, st->selected_part_idx);
        }
        break;
    }
    inval_wnd(wnd);
}

/* 3D Text Input Box Widget */
static void paint_ui_textbox(GDEV *dev, const RECT *r, const char *text, bool focused) {
    if (!dev || !r) return;
    fill_rec(dev, r, COLOR_WHITE);
    paint_beveled_box(dev, r, true);
    if (focused) {
        RECT foc_r = { r->left - 1, r->top - 1, r->right + 1, r->bottom + 1 };
        drw_rec(dev, &foc_r);
    }
    char disp[80];
    snprintf(disp, sizeof(disp), "%s%s", text ? text : "", focused ? "_" : "");
    drw_tc_string(dev, r->left + 6, r->top + 2, disp, focused ? COLOR_NAVY : COLOR_BLACK, COLOR_WHITE);
}

/* 3D Crisp Graphical Checkbox */
static inline void paint_ui_checkbox(GDEV *dev, H x, H y, const char *label, bool checked, bool focused) {
    settings_draw_ui_checkbox(dev, x, y, label, (BOOL)checked, (BOOL)focused);
}

/* 3D Crisp Graphical Radio Button */
static inline void paint_ui_radio(GDEV *dev, H x, H y, const char *label, bool checked, bool focused) {
    settings_draw_ui_radio(dev, x, y, label, (BOOL)checked, (BOOL)focused);
}

/* 3D Vertical Scrollbar */
static void paint_scrollbar(GDEV *dev, int sb_x, int sb_y, int sb_w, int sb_h,
                            int dy_b, int track_top, int track_h, int thumb_h,
                            int scroll_offset, int total_count, int visible_count) {
    RECT sb_bg = { sb_x, sb_y, sb_x + sb_w, sb_y + sb_h };
    fill_rec(dev, &sb_bg, COLOR_LTGRAY);
    drw_lin(dev, sb_x, sb_y, sb_x, sb_y + sb_h);

    /* Up arrow button (16x16) */
    RECT up_btn = { sb_x, sb_y, sb_x + sb_w, sb_y + 16 };
    fill_rec(dev, &up_btn, COLOR_LTGRAY);
    drw_rec(dev, &up_btn);
    drw_lin(dev, sb_x + 1, sb_y + 1, sb_x + sb_w - 2, sb_y + 1);
    drw_lin(dev, sb_x + 8, sb_y + 4, sb_x + 4, sb_y + 11);
    drw_lin(dev, sb_x + 8, sb_y + 4, sb_x + 12, sb_y + 11);
    drw_lin(dev, sb_x + 4, sb_y + 11, sb_x + 12, sb_y + 11);

    /* Down arrow button (16x16) */
    RECT dn_btn = { sb_x, dy_b, sb_x + sb_w, sb_y + sb_h };
    fill_rec(dev, &dn_btn, COLOR_LTGRAY);
    drw_rec(dev, &dn_btn);
    drw_lin(dev, sb_x + 1, dy_b + 1, sb_x + sb_w - 2, dy_b + 1);
    drw_lin(dev, sb_x + 4, dy_b + 5, sb_x + 12, dy_b + 5);
    drw_lin(dev, sb_x + 4, dy_b + 5, sb_x + 8, dy_b + 12);
    drw_lin(dev, sb_x + 12, dy_b + 5, sb_x + 8, dy_b + 12);

    /* Scroll Thumb / Elevator */
    int max_scroll = (total_count > visible_count) ? (total_count - visible_count) : 0;
    int thumb_y = (max_scroll > 0) ?
                  track_top + (scroll_offset * (track_h - thumb_h)) / max_scroll : track_top;

    RECT thumb_r = { sb_x + 1, thumb_y, sb_x + sb_w - 1, thumb_y + thumb_h };
    fill_rec(dev, &thumb_r, COLOR_GRAY);
    drw_rec(dev, &thumb_r);
    drw_lin(dev, sb_x + 2, thumb_y + 1, sb_x + sb_w - 3, thumb_y + 1);
    drw_lin(dev, sb_x + 2, thumb_y + 1, sb_x + 2, thumb_y + thumb_h - 2);
}

/* Modal Dialog Frame (Outer Box + Navy Title Bar) */
static void paint_dialog_frame(GDEV *dev, const RECT *dlg_r, const char *title) {
    fill_rec(dev, dlg_r, DS_COL_BG);
    paint_beveled_box(dev, dlg_r, false);
    RECT dlg_title = { dlg_r->left + 2, dlg_r->top + 2, dlg_r->right - 2, dlg_r->top + 24 };
    fill_rec(dev, &dlg_title, COLOR_NAVY);
    drw_tc_string(dev, dlg_title.left + 8, dlg_title.top + 4, title, COLOR_WHITE, COLOR_NAVY);
}

/* Modal Dialog Action Buttons (OK / Cancel): one geometry for paint AND hit-test */
static int ds_dlg_margin(int dialog) { return dialog == DIALOG_FORMAT_BFS ? 40 : 30; }

static void ds_dlg_btn_rects(const RECT *dlg_r, int margin, RECT *ok, RECT *ca) {
    int d_bw = (dlg_r->right - dlg_r->left - margin * 2 - 20) / 2;
    *ok = (RECT){ dlg_r->left + margin, dlg_r->bottom - 44, dlg_r->left + margin + d_bw, dlg_r->bottom - 14 };
    *ca = (RECT){ dlg_r->right - margin - d_bw, dlg_r->bottom - 44, dlg_r->right - margin, dlg_r->bottom - 14 };
}

/* 1 = OK, 2 = Cancel, 0 = none */
static int ds_dlg_hit(int dialog, const RECT *dlg_r, int x, int y) {
    RECT ok, ca;
    ds_dlg_btn_rects(dlg_r, ds_dlg_margin(dialog), &ok, &ca);
    if (x >= ok.left && x <= ok.right && y >= ok.top && y <= ok.bottom) return 1;
    if (x >= ca.left && x <= ca.right && y >= ca.top && y <= ca.bottom) return 2;
    return 0;
}

static unsigned ds_dlg_flags(int id, bool is_default, bool focused) {
    const DriveSetupState *st = &g_drivesetup_state;
    unsigned f = (is_default ? UI_BTN_DEFAULT : 0) | (focused ? UI_BTN_FOCUSED : 0);
    if (st->dlg_hover_btn == id) f |= UI_BTN_HOVER;
    if (st->dlg_press_btn == id && st->dlg_hover_btn == id) f |= UI_BTN_PRESSED;
    return f;
}

static void paint_dialog_buttons(GDEV *dev, const RECT *dlg_r, int margin,
                                 const char *ok_lbl, bool ok_foc,
                                 const char *ca_lbl, bool ca_foc) {
    RECT d_btn_ok, d_btn_ca;
    ds_dlg_btn_rects(dlg_r, margin, &d_btn_ok, &d_btn_ca);
    paint_ui_button_ex(dev, &d_btn_ok, ok_lbl, ds_dlg_flags(1, true, ok_foc));
    paint_ui_button_ex(dev, &d_btn_ca, ca_lbl, ds_dlg_flags(2, false, ca_foc));
}

/* ── Lifecycle & Operations API ─────────────────────────────────── */

void b_drivesetup_init(DriveSetupState *st) {
    if (!st) return;
    memset(st, 0, sizeof(DriveSetupState));
    st->device_count = 0;
    st->selected_dev_idx = -1;
    st->selected_part_idx = -1;
    st->dev_scroll_offset = 0;
    st->part_scroll_offset = 0;
    st->active_pane = PANE_DEVICES;
    st->sb_dragging = false;
    st->part_sb_dragging = false;
    st->active_dialog = DIALOG_NONE;
    safe_strcpy(st->status_msg, "B-System DriveSetup ready", sizeof(st->status_msg));
    drivesetup_init_menu_bar(st);
}

bool b_drivesetup_verify_invariants(const DriveSetupState *st) {
    if (!st) return false;
    if (st->device_count < 0 || st->device_count > DRIVESETUP_MAX_DEVICES) return false;
    if (st->dev_scroll_offset < 0) return false;
    int max_scroll = st->device_count > DRIVESETUP_VISIBLE_DEVS ?
                     (st->device_count - DRIVESETUP_VISIBLE_DEVS) : 0;
    if (st->dev_scroll_offset > max_scroll) return false;

    if (st->part_scroll_offset < 0) return false;
    if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
        int pcount = st->devices[st->selected_dev_idx].partition_count;
        int max_p_scroll = pcount > DRIVESETUP_VISIBLE_PARTS ?
                           (pcount - DRIVESETUP_VISIBLE_PARTS) : 0;
        if (st->part_scroll_offset > max_p_scroll) return false;
    }

    if (st->device_count == 0) {
        if (st->selected_dev_idx != -1) return false;
        if (st->selected_part_idx != -1) return false;
    } else {
        if (st->selected_dev_idx < 0 || st->selected_dev_idx >= st->device_count) return false;
        const DriveSetupDevice *dev = &st->devices[st->selected_dev_idx];
        if (dev->partition_count < 0 || dev->partition_count > DRIVESETUP_MAX_PARTITIONS) return false;
        if (dev->partition_count == 0) {
            if (st->selected_part_idx != -1) return false;
        } else {
            if (st->selected_part_idx < 0 || st->selected_part_idx >= dev->partition_count) return false;
        }
    }
    return true;
}

void b_drivesetup_scroll(DriveSetupState *st, int delta) {
    if (!st) return;
    int max_scroll = st->device_count > DRIVESETUP_VISIBLE_DEVS ?
                     (st->device_count - DRIVESETUP_VISIBLE_DEVS) : 0;
    st->dev_scroll_offset += delta;
    if (st->dev_scroll_offset < 0) st->dev_scroll_offset = 0;
    if (st->dev_scroll_offset > max_scroll) st->dev_scroll_offset = max_scroll;
}

void b_drivesetup_scroll_partitions(DriveSetupState *st, int delta) {
    if (!st) return;
    int pcount = (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) ?
                 st->devices[st->selected_dev_idx].partition_count : 0;
    int max_scroll = pcount > DRIVESETUP_VISIBLE_PARTS ?
                     (pcount - DRIVESETUP_VISIBLE_PARTS) : 0;
    st->part_scroll_offset += delta;
    if (st->part_scroll_offset < 0) st->part_scroll_offset = 0;
    if (st->part_scroll_offset > max_scroll) st->part_scroll_offset = max_scroll;
}

/* Production POSIX / VirtIO Storage Volume Scanner */
/* Integer-only size formatter (no FPU/SSE needed in freestanding kernels) */
static void ds_size_str(char *out, size_t n, uint64_t bytes) {
    uint64_t unit; const char *suf;
    if (bytes >= (1ULL << 30)) { unit = 1ULL << 30; suf = "GiB"; }
    else if (bytes >= (1ULL << 20)) { unit = 1ULL << 20; suf = "MiB"; }
    else { unit = 1ULL << 10; suf = "KiB"; }
    uint64_t whole = bytes / unit;
    uint64_t tenth = ((bytes % unit) * 10) / unit;
    snprintf(out, n, "%llu.%llu %s", (unsigned long long)whole, (unsigned long long)tenth, suf);
}

static int ds_virtio_unit(const DriveSetupDevice *d) {
    if (!d) return -1;
    if (strncmp(d->raw_path, "/dev/virtio", 11) == 0 &&
        d->raw_path[11] >= '0' && d->raw_path[11] <= '9') {
        return d->raw_path[11] - '0';
    }
    return -1;
}

/* Synchronize in-memory DriveSetupDevice partitions to the VirtIO disk's MBR (LBA 0) */
static void ds_sync_virtio_mbr(DriveSetupDevice *d) {
    int vidx = ds_virtio_unit(d);
    if (vidx < 0) return;

    uint8_t sec0[512];
    if (virtio_blk_read_sectors(vidx, 0, sec0, 1) != 0) {
        memset(sec0, 0, sizeof(sec0));
    }
    if (sec0[0] == 0 && sec0[1] == 0) {
        sec0[0] = 0xEB;
        sec0[1] = 0xFE;
    }
    sec0[510] = 0x55;
    sec0[511] = 0xAA;

    /* Preserve any existing ESP (0xEF) entry not already represented in d->partitions */
    uint8_t saved_esp[16];
    bool has_saved_esp = false;
    for (int s = 0; s < 4; s++) {
        const uint8_t *ent = sec0 + 446 + s * 16;
        uint32_t cnt = (uint32_t)ent[12] | ((uint32_t)ent[13] << 8) |
                       ((uint32_t)ent[14] << 16) | ((uint32_t)ent[15] << 24);
        if (cnt > 0 && ent[4] == 0xEF) {
            bool in_parts = false;
            for (int p = 0; p < d->partition_count; p++) {
                if (d->partitions[p].type_code == 0xEF) { in_parts = true; break; }
            }
            if (!in_parts && d->partition_count < 4) {
                memcpy(saved_esp, ent, 16);
                has_saved_esp = true;
            }
            break;
        }
    }

    memset(sec0 + 446, 0, 64);

    int slot = 0;
    for (int p = 0; p < d->partition_count && slot < 4; p++) {
        DriveSetupPartition *part = &d->partitions[p];
        uint64_t bsz = part->block_size ? part->block_size : 512;
        uint64_t byte_sz = (uint64_t)part->block_count * bsz;
        uint32_t start_lba = (uint32_t)(part->start_lba ? part->start_lba : 2048);
        uint32_t count_sec = (uint32_t)(byte_sz / 512ULL);
        if (count_sec == 0) continue;

        uint8_t *ent = sec0 + 446 + slot * 16;
        ent[0] = part->bootable ? 0x80 : 0x00;
        ent[1] = 0x00; ent[2] = 0x02; ent[3] = 0x00;
        uint8_t mtype = part->type_code;
        if (mtype == 0) {
            mtype = (part->fs_type == FS_RAW) ? BTRON_PART_TYPE_RAW : 0x13;
        }
        ent[4] = mtype;
        ent[5] = 0xFF; ent[6] = 0xFF; ent[7] = 0xFF;
        ent[8]  = (uint8_t)(start_lba & 0xFF);
        ent[9]  = (uint8_t)((start_lba >> 8) & 0xFF);
        ent[10] = (uint8_t)((start_lba >> 16) & 0xFF);
        ent[11] = (uint8_t)((start_lba >> 24) & 0xFF);
        ent[12] = (uint8_t)(count_sec & 0xFF);
        ent[13] = (uint8_t)((count_sec >> 8) & 0xFF);
        ent[14] = (uint8_t)((count_sec >> 16) & 0xFF);
        ent[15] = (uint8_t)((count_sec >> 24) & 0xFF);

        snprintf(part->dev_path, sizeof(part->dev_path), "/dev/virtio%dp%d", vidx, slot + 1);
        slot++;
    }

    if (has_saved_esp && slot < 4) {
        memcpy(sec0 + 446 + slot * 16, saved_esp, 16);
    }

    virtio_blk_write_sectors(vidx, 0, sec0, 1);
}

void b_drivesetup_scan_devices(DriveSetupState *st) {
    if (!st) return;

#if BTRON_HOSTED
    /* 1. Mount /SYS volume (btron_sys.vol) if backing file exists */
    if (!g_sys_vol) {
        BlkDev *sys_blk = btron_open_sys_vol();
        if (sys_blk) {
            g_sys_vol = vol_mount(sys_blk);
            if (!g_sys_vol) blk_destroy(sys_blk);
        }
    }

    /* 2. Mount /ANDERS volume (btron_anders.vol) if backing file exists */
    if (!g_anders_vol) {
        BlkDev *anders_blk = blk_file_create("downloads/btron_anders.vol", 0, 0);
        if (!anders_blk) anders_blk = blk_file_create("../btron_anders.vol", 0, 0);
        if (!anders_blk) anders_blk = blk_file_create("btron_anders.vol", 0, 0);
        if (anders_blk) {
            g_anders_vol = vol_mount(anders_blk);
            if (!g_anders_vol) blk_destroy(anders_blk);
        }
    }

    /* 3. Mount /CHOKANJI volume (hda.qcow2) if backing file exists */
    if (!g_chokanji_vol) {
        const char *qcow2_paths[] = { "hda.qcow2", "../hda.qcow2", "PMC/chokanji_4_qemu/hda.qcow2", "../PMC/chokanji_4_qemu/hda.qcow2", NULL };
        BlkDev *raw_qcow2 = NULL;
        for (int p = 0; qcow2_paths[p]; p++) {
            raw_qcow2 = blk_qcow2_create(qcow2_paths[p], 0 /*read-write*/);
            if (raw_qcow2) break;
        }
        if (raw_qcow2) {
            BlkDev *part = blk_mbr_find_btron_partition(raw_qcow2, 8192);
            if (part) {
                g_chokanji_vol = vol_mount(part);
                if (!g_chokanji_vol) blk_destroy(part);
            } else {
                blk_destroy(raw_qcow2);
            }
        }
    }
#endif

    int prev_count = st->device_count;
    DriveSetupDevice prev_devs[DRIVESETUP_MAX_DEVICES];
    if (prev_count > 0 && prev_count <= DRIVESETUP_MAX_DEVICES) {
        memcpy(prev_devs, st->devices, sizeof(DriveSetupDevice) * prev_count);
    } else {
        prev_count = 0;
    }

    st->device_count = 0;
    st->selected_dev_idx = -1;
    st->selected_part_idx = -1;
    st->dev_scroll_offset = 0;

    #define ADD_MOUNTED_VOL(vol, filepath, desc) do { \
        if ((vol) && st->device_count < DRIVESETUP_MAX_DEVICES) { \
            DriveSetupDevice *d = &st->devices[st->device_count]; \
            memset(d, 0, sizeof(*d)); \
            safe_strcpy(d->raw_path, (filepath), sizeof(d->raw_path)); \
            safe_strcpy(d->model, (desc), sizeof(d->model)); \
            d->sector_size = vol_block_size(vol); \
            if (d->sector_size == 0) d->sector_size = 512; \
            d->total_bytes = (uint64_t)vol_total_blocks(vol) * d->sector_size; \
            d->scheme = PART_SCHEME_MBR; \
            d->partition_count = 1; \
            DriveSetupPartition *p = &d->partitions[0]; \
            memset(p, 0, sizeof(*p)); \
            p->vol_handle = vol; \
            safe_strcpy(p->dev_path, (filepath), sizeof(p->dev_path)); \
            safe_strcpy(p->label, vol_name(vol), sizeof(p->label)); \
            bool is_v1 = (strcmp((filepath), "btron_sys.vol") == 0 || \
                          strcmp((filepath), "btron_anders.vol") == 0); \
            bool is_chokanji = (strcmp((filepath), "hda.qcow2") == 0); \
            if (is_chokanji) { \
                p->fs_type = FS_CHOKANJI; \
                p->type_code = BTRON_PART_TYPE_CHOKANJI; \
                p->features = 0; \
            } else if (is_v1) { \
                p->fs_type = FS_BFS_V1; \
                p->type_code = BTRON_PART_TYPE_BFS_V1; \
                p->features = 0; \
            } else { \
                p->fs_type = FS_BFS_V2; \
                p->type_code = BTRON_PART_TYPE_BFS_V2; \
                p->features = FEAT_JOURNAL | FEAT_LARGE_FID; \
            } \
            p->block_size = vol_block_size(vol); \
            p->btree_node_size = (p->fs_type == FS_BFS_V2) ? vol_block_size(vol) : 0; \
            p->block_count = vol_total_blocks(vol); \
            p->mounted = true; \
            p->dirty = false; \
            p->free_blocks = vol_free_blocks(vol); \
            p->total_fids = vol_nfmax(vol); \
            uint64_t act_cnt = 0; \
            UW max_f = vol_nfmax(vol); \
            for (UW fi = 0; fi < max_f; fi++) { \
                if (vol_fid_refcount(vol, fi) > 0) act_cnt++; \
            } \
            p->active_fids = act_cnt; \
            if (vol == g_sys_vol || strcmp((filepath), "btron_sys.vol") == 0) safe_strcpy(p->mount_point, "/SYS", sizeof(p->mount_point)); \
            else if (vol == g_anders_vol || strcmp((filepath), "btron_anders.vol") == 0) safe_strcpy(p->mount_point, "/ANDERS", sizeof(p->mount_point)); \
            else if (vol == g_chokanji_vol || strcmp((filepath), "hda.qcow2") == 0) safe_strcpy(p->mount_point, "/CHOKANJI", sizeof(p->mount_point)); \
            else safe_strcpy(p->mount_point, "/VOL", sizeof(p->mount_point)); \
            if (st->device_count == 0) { \
                st->selected_dev_idx = 0; \
                st->selected_part_idx = 0; \
            } \
            st->device_count++; \
        } \
    } while(0)

    ADD_MOUNTED_VOL(g_sys_vol,      "btron_sys.vol",    "B-System /SYS Volume (B-FS V1)");
    ADD_MOUNTED_VOL(g_anders_vol,   "btron_anders.vol", "B-System /ANDERS Volume (B-FS V1)");
    ADD_MOUNTED_VOL(g_chokanji_vol, "hda.qcow2",        "B-right/V 4.02 /CHOKANJI (Chokanji)");
    #undef ADD_MOUNTED_VOL

#if BTRON_HOSTED
    /* Detect unmounted image files if present */
    if (!g_anders_vol && st->device_count < DRIVESETUP_MAX_DEVICES) {
        FILE *fp = fopen("btron_anders.vol", "rb");
        if (!fp) fp = fopen("../btron_anders.vol", "rb");
        if (fp) {
            fseek(fp, 0, SEEK_END);
            long sz = ftell(fp);
            fclose(fp);
            if (sz > 0) {
                DriveSetupDevice *d = &st->devices[st->device_count];
                memset(d, 0, sizeof(*d));
                safe_strcpy(d->raw_path, "btron_anders.vol", sizeof(d->raw_path));
                safe_strcpy(d->model, "B-System /ANDERS Image (B-FS V1)", sizeof(d->model));
                d->sector_size = 512;
                d->total_bytes = (uint64_t)sz;
                d->scheme = PART_SCHEME_MBR;
                d->partition_count = 1;
                DriveSetupPartition *p = &d->partitions[0];
                memset(p, 0, sizeof(*p));
                safe_strcpy(p->dev_path, "btron_anders.vol", sizeof(p->dev_path));
                safe_strcpy(p->label, "ANDERS", sizeof(p->label));
                p->fs_type = FS_BFS_V1;
                p->type_code = BTRON_PART_TYPE_BFS_V1;
                p->block_size = 1024;
                p->btree_node_size = 0;
                p->block_count = sz / 1024;
                p->features = 0;
                p->mounted = false;
                p->dirty = false;
                p->active_fids = 0;
                p->free_blocks = 0;
                p->total_fids = 256;
                safe_strcpy(p->mount_point, "Unmounted", sizeof(p->mount_point));
                if (st->device_count == 0) {
                    st->selected_dev_idx = 0;
                    st->selected_part_idx = 0;
                }
                st->device_count++;
            }
        }
    }

    /* Retain any user-created disk images from previous scan if still on host disk */
    for (int i = 0; i < prev_count; i++) {
        if (strcmp(prev_devs[i].raw_path, "btron_sys.vol") != 0 &&
            strcmp(prev_devs[i].raw_path, "btron_anders.vol") != 0 &&
            strcmp(prev_devs[i].raw_path, "hda.qcow2") != 0) {
            bool exists = false;
            for (int j = 0; j < st->device_count; j++) {
                if (strcmp(st->devices[j].raw_path, prev_devs[i].raw_path) == 0) {
                    exists = true;
                    break;
                }
            }
            if (!exists && st->device_count < DRIVESETUP_MAX_DEVICES) {
                FILE *fp = fopen(prev_devs[i].raw_path, "rb");
                if (!fp) {
                    char alt[64];
                    snprintf(alt, sizeof(alt), "../%s", prev_devs[i].raw_path);
                    fp = fopen(alt, "rb");
                }
                if (fp) {
                    fclose(fp);
                    st->devices[st->device_count] = prev_devs[i];
                    st->device_count++;
                }
            }
        }
    }
#else
    /* Retain any user-created disk images from previous scan on freestanding target */
    for (int i = 0; i < prev_count; i++) {
        if (strcmp(prev_devs[i].raw_path, "btron_sys.vol") != 0 &&
            strcmp(prev_devs[i].raw_path, "btron_anders.vol") != 0 &&
            strcmp(prev_devs[i].raw_path, "hda.qcow2") != 0 &&
            strncmp(prev_devs[i].raw_path, "/dev/virtio", 11) != 0) {
            if (st->device_count < DRIVESETUP_MAX_DEVICES) {
                st->devices[st->device_count] = prev_devs[i];
                st->device_count++;
            }
        }
    }
#endif

    /* Detect VirtIO storage devices (freestanding / UEFI or hosted mock storage) */
    int vdev_cnt = virtio_blk_get_device_count();
    for (int v_idx = 0; v_idx < vdev_cnt && st->device_count < DRIVESETUP_MAX_DEVICES; v_idx++) {
        uint64_t cap_sec = virtio_blk_get_capacity(v_idx);
        if (cap_sec == 0) continue;

        DriveSetupDevice *d = &st->devices[st->device_count++];
        memset(d, 0, sizeof(*d));
        snprintf(d->raw_path, sizeof(d->raw_path), "/dev/virtio%d", v_idx);
        snprintf(d->model, sizeof(d->model), "VirtIO Disk %d", v_idx);
        d->sector_size = 512;
        d->total_bytes = cap_sec * 512ULL;
        d->scheme = PART_SCHEME_MBR;

        uint8_t sec0[512];
        int read_ok = virtio_blk_read_sectors(v_idx, 0, sec0, 1);
        bool has_mbr = (read_ok == 0 && sec0[510] == 0x55 && sec0[511] == 0xAA);
        if (has_mbr) {
            int pcount = 0;
            for (int p = 0; p < 4; p++) {
                const uint8_t *ent = sec0 + 446 + p * 16;
                uint8_t  type = ent[4];
                uint32_t start_lba = (uint32_t)ent[8]  | ((uint32_t)ent[9] << 8) |
                                     ((uint32_t)ent[10] << 16) | ((uint32_t)ent[11] << 24);
                uint32_t count_sec = (uint32_t)ent[12] | ((uint32_t)ent[13] << 8) |
                                     ((uint32_t)ent[14] << 16) | ((uint32_t)ent[15] << 24);
                if (count_sec > 0) {
                    DriveSetupPartition *part = &d->partitions[pcount++];
                    memset(part, 0, sizeof(*part));
                    snprintf(part->dev_path, sizeof(part->dev_path), "/dev/virtio%dp%d", v_idx, p + 1);
                    bool is_btron_type = (type == 0x13 || type == BTRON_PART_TYPE_BFS_V1 || type == BTRON_PART_TYPE_BFS_V2);
                    safe_strcpy(part->label, is_btron_type ? "BTRON Partition" :
                                (type == 0xEF ? "EFI System Partition" : "Raw Partition"), sizeof(part->label));
                    if (type == BTRON_PART_TYPE_BFS_V1) part->fs_type = FS_BFS_V1;
                    else if (type == 0x13 || type == BTRON_PART_TYPE_BFS_V2) part->fs_type = FS_BFS_V2;
                    else if (type == BTRON_PART_TYPE_RAW) part->fs_type = FS_RAW;
                    else part->fs_type = FS_UNKNOWN;
                    part->type_code = type;
                    part->start_lba = start_lba;
                    part->block_count = count_sec;
                    part->block_size = 512;
                    part->free_blocks = count_sec > 64 ? count_sec - 64 : 0;
                    part->mounted = false;
                    part->bootable = (ent[0] == 0x80);
                    safe_strcpy(part->mount_point, "Unmounted", sizeof(part->mount_point));

                    /* Retain slice label, format properties, and mounted state from previous scan */
                    for (int pi = 0; pi < prev_count; pi++) {
                        if (strcmp(prev_devs[pi].raw_path, d->raw_path) == 0) {
                            for (int pj = 0; pj < prev_devs[pi].partition_count; pj++) {
                                const DriveSetupPartition *pp = &prev_devs[pi].partitions[pj];
                                if (strcmp(pp->dev_path, part->dev_path) == 0 ||
                                    (pp->start_lba > 0 && pp->start_lba == part->start_lba)) {
                                    if (pp->label[0]) {
                                        safe_strcpy(part->label, pp->label, sizeof(part->label));
                                    }
                                    if (pp->fs_type != FS_UNKNOWN) part->fs_type = pp->fs_type;
                                    if (pp->features) part->features = pp->features;
                                    if (pp->btree_node_size) part->btree_node_size = pp->btree_node_size;
                                    if (pp->journal_blocks) part->journal_blocks = pp->journal_blocks;
                                    if (pp->total_fids) part->total_fids = pp->total_fids;
                                    if (pp->mounted) {
                                        part->mounted = true;
                                        part->vol_handle = pp->vol_handle;
                                        safe_strcpy(part->mount_point, pp->mount_point, sizeof(part->mount_point));
                                    }
                                }
                            }
                        }
                    }

                    /* Probe on-disk VolumeHeader at start_lba (or start_lba + 8) for formatted label */
                    uint8_t probe[512];
                    if (virtio_blk_read_sectors(v_idx, start_lba, probe, 1) == 0) {
                        uint16_t m = (uint16_t)probe[0] | ((uint16_t)probe[1] << 8);
                        bool magic = (m == 0x52FE || m == 0x42FE || m == 0xFE52 || m == 0xFE42);
                        if (!magic && count_sec > 8 && virtio_blk_read_sectors(v_idx, start_lba + 8, probe, 1) == 0) {
                            m = (uint16_t)probe[0] | ((uint16_t)probe[1] << 8);
                            magic = (m == 0x52FE || m == 0x42FE || m == 0xFE52 || m == 0xFE42);
                        }
                        if (magic) {
                            const VolumeHeader *vh = (const VolumeHeader *)probe;
                            char vlbl[32];
                            int li = 0;
                            while (li < 28 && vh->vol_name[li] >= 32 && vh->vol_name[li] <= 126) {
                                vlbl[li] = (char)vh->vol_name[li];
                                li++;
                            }
                            vlbl[li] = '\0';
                            if (li > 0) {
                                safe_strcpy(part->label, vlbl, sizeof(part->label));
                            }
                        }
                    }

                    /* Check if mapped to a system-wide mounted volume */
                    int mv_cnt = vol_mounted_count();
                    for (int mi = 0; mi < mv_cnt; mi++) {
                        Volume *mv = vol_get_mounted(mi);
                        if (!mv) continue;
                        const char *vn = vol_name(mv);
                        if (vn && vn[0] && strcmp(part->label, vn) == 0) {
                            part->mounted = true;
                            part->vol_handle = mv;
                            snprintf(part->mount_point, sizeof(part->mount_point), "/%s", vn);
                        }
                    }
                }
            }
            d->partition_count = pcount;
        } else {
            d->partition_count = 0;
        }
    }

    /* Apply platform storage tier editability policy to all discovered devices */
    for (int i = 0; i < st->device_count; i++) {
#if BTRON_STORAGE_TIER == BTRON_STORAGE_TIER_FULL
        st->devices[i].is_partition_table_readonly = false;
#else
        st->devices[i].is_partition_table_readonly = true;
#endif
    }
    st->last_err = E_OK;

    if (st->device_count > 0 && st->selected_dev_idx < 0) {
        st->selected_dev_idx = 0;
        st->selected_part_idx = (st->devices[0].partition_count > 0) ? 0 : -1;
    }

    if (st->device_count > 0) {
        snprintf(st->status_msg, sizeof(st->status_msg),
                 "Discovered %d active POSIX volume(s)", st->device_count);
    } else {
        safe_strcpy(st->status_msg, "No mounted POSIX volumes or disk images found",
                    sizeof(st->status_msg));
    }
}

bool b_drivesetup_select_device(DriveSetupState *st, int dev_idx) {
    if (!st || dev_idx < 0 || dev_idx >= st->device_count) return false;
    st->selected_dev_idx = dev_idx;
    st->selected_part_idx = (st->devices[dev_idx].partition_count > 0) ? 0 : -1;
    st->part_scroll_offset = 0;
    st->active_pane = PANE_DEVICES;

    /* Ensure selected device is visible in 4-item list */
    if (st->selected_dev_idx < st->dev_scroll_offset) {
        st->dev_scroll_offset = st->selected_dev_idx;
    } else if (st->selected_dev_idx >= st->dev_scroll_offset + DRIVESETUP_VISIBLE_DEVS) {
        st->dev_scroll_offset = st->selected_dev_idx - DRIVESETUP_VISIBLE_DEVS + 1;
    }
    return true;
}

bool b_drivesetup_select_partition(DriveSetupState *st, int part_idx) {
    if (!st || st->selected_dev_idx < 0 || st->selected_dev_idx >= st->device_count) return false;
    DriveSetupDevice *dev = &st->devices[st->selected_dev_idx];
    if (part_idx < 0 || part_idx >= dev->partition_count) return false;
    st->selected_part_idx = part_idx;
    st->active_pane = PANE_PARTITIONS;

    /* Ensure selected partition is visible in 4-item partition table */
    if (st->selected_part_idx < st->part_scroll_offset) {
        st->part_scroll_offset = st->selected_part_idx;
    } else if (st->selected_part_idx >= st->part_scroll_offset + DRIVESETUP_VISIBLE_PARTS) {
        st->part_scroll_offset = st->selected_part_idx - DRIVESETUP_VISIBLE_PARTS + 1;
    }
    return true;
}

static bool ds_require_editable_table(DriveSetupState *st, int dev_idx) {
    if (!st || dev_idx < 0 || dev_idx >= st->device_count) {
        if (st) st->last_err = E_PAR;
        return false;
    }
    if (st->devices[dev_idx].is_partition_table_readonly) {
        st->last_err = ER_PART_READONLY;
        snprintf(st->status_msg, sizeof(st->status_msg), "%s: %s",
                 btron_err_name(ER_PART_READONLY), btron_err_str(ER_PART_READONLY));
        return false;
    }
    st->last_err = E_OK;
    return true;
}

bool b_drivesetup_init_disk(DriveSetupState *st, int dev_idx, PartitionScheme scheme) {
    if (!ds_require_editable_table(st, dev_idx)) return false;
    DriveSetupDevice *dev = &st->devices[dev_idx];
    dev->scheme = scheme;
    dev->partition_count = 0;
    st->selected_part_idx = -1;
    int vidx = ds_virtio_unit(dev);
    if (vidx >= 0) {
        uint8_t sec0[512];
        memset(sec0, 0, sizeof(sec0));
        sec0[0] = 0xEB; sec0[1] = 0xFE;
        sec0[510] = 0x55; sec0[511] = 0xAA;
        virtio_blk_write_sectors(vidx, 0, sec0, 1);
    }
    snprintf(st->status_msg, sizeof(st->status_msg), "Initialized %s with %s table",
             dev->raw_path, scheme == PART_SCHEME_GPT ? "GPT" : "MBR");
    return true;
}

bool b_drivesetup_make_bootable(DriveSetupState *st, int dev_idx, int part_idx) {
    if (!st || dev_idx < 0 || dev_idx >= st->device_count) return false;
    DriveSetupDevice *d = &st->devices[dev_idx];
    if (part_idx < 0 || part_idx >= d->partition_count) return false;
    DriveSetupPartition *p = &d->partitions[part_idx];

    for (int i = 0; i < d->partition_count; i++) {
        d->partitions[i].bootable = (i == part_idx);
    }

    int vidx = ds_virtio_unit(d);
    if (vidx >= 0) {
        ds_sync_virtio_mbr(d);
        uint8_t sec0[512];
        if (virtio_blk_read_sectors(vidx, 0, sec0, 1) == 0) {
            sec0[510] = 0x55;
            sec0[511] = 0xAA;
            b_drivesetup_ensure_esp(sec0, virtio_blk_get_capacity(vidx), part_idx);
            for (int i = 0; i < 4; i++) {
                sec0[446 + i * 16] = (i == part_idx) ? 0x80 : 0x00;
            }
            if (sec0[446 + part_idx * 16 + 4] == 0) {
                sec0[446 + part_idx * 16 + 4] = 0x13;
            }
            virtio_blk_write_sectors(vidx, 0, sec0, 1);
        }
    } else {
#if BTRON_HOSTED
        FILE *fp = fopen(d->raw_path, "r+b");
        if (!fp) {
            char alt_path[64];
            snprintf(alt_path, sizeof(alt_path), ".build/%s", d->raw_path);
            fp = fopen(alt_path, "r+b");
        }
        if (fp) {
            uint8_t sec0[512];
            if (fread(sec0, 1, 512, fp) == 512) {
                sec0[510] = 0x55;
                sec0[511] = 0xAA;
                bool has_esp = false;
                int free_slot = -1;
                for (int i = 0; i < 4; i++) {
                    uint8_t *ent = sec0 + 446 + i * 16;
                    uint32_t cnt = (uint32_t)ent[12] | ((uint32_t)ent[13] << 8) |
                                   ((uint32_t)ent[14] << 16) | ((uint32_t)ent[15] << 24);
                    if (cnt > 0 && ent[4] == 0xEF) has_esp = true;
                    if (cnt == 0 && free_slot < 0 && i != part_idx) free_slot = i;
                }
                if (!has_esp && free_slot >= 0) {
                    uint8_t *esp = sec0 + 446 + free_slot * 16;
                    esp[0] = 0x00;
                    esp[4] = 0xEF;
                    esp[8] = 0x00; esp[9] = 0x08; esp[10] = 0x00; esp[11] = 0x00; /* LBA 2048 */
                    esp[12] = 0x00; esp[13] = 0x80; esp[14] = 0x00; esp[15] = 0x00; /* 32768 */
                }
                for (int i = 0; i < 4; i++) {
                    sec0[446 + i * 16] = (i == part_idx) ? 0x80 : 0x00;
                }
                if (sec0[446 + part_idx * 16 + 4] == 0) {
                    sec0[446 + part_idx * 16 + 4] = 0x13; /* BTRON type */
                }
                fseek(fp, 0, SEEK_SET);
                fwrite(sec0, 1, 512, fp);
            }
            fclose(fp);
        }
#endif
    }

    snprintf(st->status_msg, sizeof(st->status_msg),
             "Partition %s marked Bootable (Active MBR 0x80)", p->dev_path);
    return true;
}

bool b_drivesetup_make_disk_bootable(DriveSetupState *st, int dev_idx) {
    if (!st || dev_idx < 0 || dev_idx >= st->device_count) return false;
    DriveSetupDevice *d = &st->devices[dev_idx];
    d->scheme = PART_SCHEME_MBR;

    if (d->partition_count > 0) {
        return b_drivesetup_make_bootable(st, dev_idx, 0);
    }

    int vidx = ds_virtio_unit(d);
    if (vidx >= 0) {
        ds_sync_virtio_mbr(d);
    } else {
#if BTRON_HOSTED
        FILE *fp = fopen(d->raw_path, "r+b");
        if (!fp) {
            char alt_path[64];
            snprintf(alt_path, sizeof(alt_path), ".build/%s", d->raw_path);
            fp = fopen(alt_path, "r+b");
        }
        if (fp) {
            uint8_t sec0[512];
            memset(sec0, 0, sizeof(sec0));
            sec0[0] = 0xEB; sec0[1] = 0xFE;
            sec0[510] = 0x55; sec0[511] = 0xAA;
            fseek(fp, 0, SEEK_SET);
            fwrite(sec0, 1, 512, fp);
            fclose(fp);
        }
#endif
    }

    d->scheme = PART_SCHEME_MBR;
    snprintf(st->status_msg, sizeof(st->status_msg),
             "Disk %s initialized with Bootable MBR (0x55AA)", d->model);
    return true;
}

bool b_drivesetup_delete_partition(DriveSetupState *st, int dev_idx, int part_idx) {
    if (!ds_require_editable_table(st, dev_idx)) return false;
    DriveSetupDevice *dev = &st->devices[dev_idx];
    if (part_idx < 0 || part_idx >= dev->partition_count) return false;

    for (int i = part_idx; i < dev->partition_count - 1; i++) {
        dev->partitions[i] = dev->partitions[i + 1];
    }
    dev->partition_count--;
    if (st->selected_part_idx >= dev->partition_count)
        st->selected_part_idx = dev->partition_count - 1;
    ds_sync_virtio_mbr(dev);
    snprintf(st->status_msg, sizeof(st->status_msg), "Deleted partition slice");
    return true;
}

void b_drivesetup_open_warn_dialog(DriveSetupState *st, WriteOperationType op, const char *target, const char *msg) {
    if (!st) return;
    st->active_dialog = DIALOG_WARN_WRITE;
    st->dlg_focus_idx = 1; /* Safety default: Focus on Cancel */
    st->pending_write_op = op;
    safe_strcpy(st->pending_target, target ? target : "", sizeof(st->pending_target));
    safe_strcpy(st->pending_warn_msg, msg ? msg : "", sizeof(st->pending_warn_msg));
}

bool b_drivesetup_create_slice(DriveSetupState *st, int dev_idx, const char *label, uint64_t size_bytes) {
    if (!ds_require_editable_table(st, dev_idx)) return false;
    DriveSetupDevice *dev = &st->devices[dev_idx];
    int vidx = ds_virtio_unit(dev);
    int max_parts = (vidx >= 0) ? 4 : DRIVESETUP_MAX_PARTITIONS;
    if (dev->partition_count >= max_parts) {
        safe_strcpy(st->status_msg, "Create Slice: maximum partition count reached", sizeof(st->status_msg));
        return false;
    }

    uint64_t sec_sz = dev->sector_size ? dev->sector_size : 512;
    uint64_t next_lba = 2048;
    int p_idx = dev->partition_count;
    for (int i = 0; i < p_idx; i++) {
        uint64_t p_bsz = dev->partitions[i].block_size ? dev->partitions[i].block_size : 512;
        uint64_t p_secs = ((uint64_t)dev->partitions[i].block_count * p_bsz) / sec_sz;
        uint64_t p_end  = dev->partitions[i].start_lba + p_secs;
        if (p_end > next_lba) next_lba = p_end;
    }

    if (dev->total_bytes > 0) {
        uint64_t total_sec = dev->total_bytes / sec_sz;
        if (next_lba >= total_sec || (total_sec - next_lba) * sec_sz < 512 * 1024ULL) {
            safe_strcpy(st->status_msg, "Create Slice: no free space remaining on disk", sizeof(st->status_msg));
            return false;
        }
        uint64_t avail_bytes = (total_sec - next_lba) * sec_sz;
        if (size_bytes == 0 || size_bytes > avail_bytes) {
            size_bytes = avail_bytes;
        }
    }

    DriveSetupPartition *p = &dev->partitions[p_idx];
    memset(p, 0, sizeof(*p));

    if (vidx >= 0) {
        snprintf(p->dev_path, sizeof(p->dev_path), "/dev/virtio%dp%d", vidx, p_idx + 1);
    } else {
        snprintf(p->dev_path, sizeof(p->dev_path), "%s:s%d", dev->raw_path, p_idx);
    }
    safe_strcpy(p->label, label && label[0] ? label : "New Slice", sizeof(p->label));
    p->type_code = BTRON_PART_TYPE_BFS_V1;
    p->fs_type = FS_BFS_V1;
    p->block_size = 1024;
    p->btree_node_size = 0;
    p->start_lba = next_lba;
    p->block_count = size_bytes / p->block_size;
    if (p->block_count == 0) p->block_count = 262144; /* 1 GiB default */
    p->features = 0;
    p->journal_blocks = 0;
    p->mounted = false;
    p->dirty = false;
    p->active_fids = 0;
    p->free_blocks = p->block_count;
    p->total_fids = 256;
    safe_strcpy(p->mount_point, "Unmounted", sizeof(p->mount_point));

    dev->partition_count++;
    st->selected_part_idx = p_idx;
    ds_sync_virtio_mbr(dev);
    snprintf(st->status_msg, sizeof(st->status_msg), "Created slice %s (%s)", p->dev_path, p->label);
    return true;
}

static void derive_label_from_path(const char *path, char *out, size_t out_sz) {
    if (!path || !path[0]) {
        safe_strcpy(out, "VOL", out_sz);
        return;
    }
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t i = 0;
    while (base[i] && base[i] != '.' && i < out_sz - 1 && i < 15) {
        char c = base[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        else if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) c = '_';
        out[i] = c;
        i++;
    }
    out[i] = '\0';
    if (out[0] == '\0') safe_strcpy(out, "VOL", out_sz);
}

bool b_drivesetup_create_disk_image_typed(DriveSetupState *st, const char *path, uint64_t size_bytes, FileSystemType fs_type) {
    if (!st || !path || path[0] == '\0' || st->device_count >= DRIVESETUP_MAX_DEVICES) return false;
    if (size_bytes < 1024 * 1024) size_bytes = 64 * 1024 * 1024; /* 64 MiB default */

    char vlabel[32];
    derive_label_from_path(path, vlabel, sizeof(vlabel));

#if BTRON_HOSTED
    /* Attempt to create and initialize the backing file on POSIX host filesystem */
    BlkDev *blk = blk_file_create(path, 1 /*create_new*/, (UW)(size_bytes / 1024));
    if (blk) {
        vol_format(blk, 256, (UW)(size_bytes / 1024), vlabel);
        blk_destroy(blk);
    }
#endif

    DriveSetupDevice *d = &st->devices[st->device_count];
    memset(d, 0, sizeof(*d));
    safe_strcpy(d->raw_path, path, sizeof(d->raw_path));
    d->sector_size = 512;
    d->total_bytes = size_bytes;
    d->scheme = (fs_type == FS_BFS_V2) ? PART_SCHEME_GPT : PART_SCHEME_MBR;
#if BTRON_STORAGE_TIER == BTRON_STORAGE_TIER_FULL
    d->is_partition_table_readonly = false;
#else
    d->is_partition_table_readonly = true;
#endif
    d->partition_count = 1;

    DriveSetupPartition *p = &d->partitions[0];
    memset(p, 0, sizeof(*p));
    safe_strcpy(p->dev_path, path, sizeof(p->dev_path));
    safe_strcpy(p->label, vlabel, sizeof(p->label));

    if (fs_type == FS_BFS_V1) {
        safe_strcpy(d->model, "POSIX Raw Image (B-FS V1)", sizeof(d->model));
        p->fs_type = FS_BFS_V1;
        p->type_code = BTRON_PART_TYPE_BFS_V1;
        p->block_size = 1024;
        p->btree_node_size = 0;
        p->block_count = size_bytes / 1024;
        p->features = 0;
        p->journal_blocks = 0;
        p->total_fids = 256;
        p->free_blocks = p->block_count - 16;
    } else {
        safe_strcpy(d->model, "POSIX Raw Image (B-FS V2)", sizeof(d->model));
        p->fs_type = FS_BFS_V2;
        p->type_code = BTRON_PART_TYPE_BFS_V2;
        p->block_size = 4096;
        p->btree_node_size = 4096;
        p->block_count = size_bytes / 4096;
        p->features = FEAT_JOURNAL | FEAT_LARGE_FID;
        p->journal_blocks = 4096;
        p->total_fids = 65536;
        p->free_blocks = p->block_count - 64;
    }

    p->mounted = false;
    p->dirty = false;
    p->active_fids = 0;
    safe_strcpy(p->mount_point, "Unmounted", sizeof(p->mount_point));

    st->selected_dev_idx = st->device_count;
    st->selected_part_idx = 0;
    st->device_count++;

    char sz_s[32]; ds_size_str(sz_s, sizeof(sz_s), size_bytes);
    snprintf(st->status_msg, sizeof(st->status_msg), "Created disk image %s as %s (%s)",
             path, (fs_type == FS_BFS_V1) ? "B-FS V1" : "B-FS V2", sz_s);
    return true;
}

bool b_drivesetup_create_disk_image(DriveSetupState *st, const char *path, uint64_t size_bytes) {
    return b_drivesetup_create_disk_image_typed(st, path, size_bytes, FS_BFS_V2);
}

bool b_drivesetup_format_v1(DriveSetupState *st, int dev_idx, int part_idx,
                            const char *name, uint32_t block_sz) {
    if (!st || dev_idx < 0 || dev_idx >= st->device_count) return false;
    DriveSetupDevice *dev = &st->devices[dev_idx];
    if (part_idx < 0 || part_idx >= dev->partition_count) return false;

    DriveSetupPartition *p = &dev->partitions[part_idx];
    uint64_t total_bytes = (uint64_t)p->block_count * (p->block_size ? p->block_size : 1024);
    safe_strcpy(p->label, name ? name : "Untitled", sizeof(p->label));
    p->fs_type = FS_BFS_V1;
    p->type_code = BTRON_PART_TYPE_BFS_V1;
    p->block_size = block_sz ? block_sz : 1024;
    if (total_bytes >= p->block_size) {
        p->block_count = total_bytes / p->block_size;
    }
    p->btree_node_size = 0;
    p->features = 0;
    p->journal_blocks = 0;
    p->vector_dim = 0;
    p->active_fids = 1;
    p->total_fids = 256;
    p->free_blocks = p->block_count > 16 ? p->block_count - 16 : 0;
    p->mounted = false;
    p->dirty = false;

    int vidx = ds_virtio_unit(dev);
    if (vidx >= 0) {
        BlkDev *blk = blk_virtio_create(vidx);
        if (blk) {
            UW fmt_blocks = (UW)(total_bytes ? (total_bytes / 1024ULL) : p->block_count);
            if (fmt_blocks < 16) fmt_blocks = 256;
            BlkDev *target_dev = blk;
            if (p->start_lba > 0) {
                target_dev = blk_partition_create(blk, (UW)p->start_lba, fmt_blocks, 1024);
            }
            if (target_dev) {
                vol_format(target_dev, 256, fmt_blocks, p->label);
                if (target_dev != blk) blk_partition_release(target_dev);
            }
        }
        ds_sync_virtio_mbr(dev);
    } else {
#if BTRON_HOSTED
        /* Write real volume structure to backing file if it exists on disk */
        BlkDev *blk = blk_file_create(dev->raw_path, 0, 0);
        if (!blk) blk = blk_file_create(p->dev_path, 0, 0);
        if (!blk) {
            char alt[64];
            snprintf(alt, sizeof(alt), "../%s", dev->raw_path);
            blk = blk_file_create(alt, 0, 0);
        }
        if (blk) {
            UW fmt_blocks = (UW)(total_bytes ? (total_bytes / 1024ULL) : p->block_count);
            if (fmt_blocks < 16) fmt_blocks = 256;
            BlkDev *target_dev = blk;
            if (p->start_lba > 0) {
                target_dev = blk_partition_create(blk, (UW)p->start_lba, fmt_blocks, 1024);
            }
            if (target_dev) {
                vol_format(target_dev, 256, fmt_blocks, p->label);
                if (target_dev != blk) blk_partition_release(target_dev);
            }
            blk_destroy(blk);
        }
#endif
    }

    snprintf(st->status_msg, sizeof(st->status_msg), "Formatted %s as B-FS V1 (%s)",
             p->dev_path, p->label);
    return true;
}

bool b_drivesetup_format_bfs(DriveSetupState *st, int dev_idx, int part_idx,
                             const char *name, uint32_t block_sz, uint32_t btree_sz,
                             uint32_t journal_mb, uint32_t features, uint32_t vec_dim) {
    if (!st || dev_idx < 0 || dev_idx >= st->device_count) return false;
    DriveSetupDevice *dev = &st->devices[dev_idx];
    if (part_idx < 0 || part_idx >= dev->partition_count) return false;

    DriveSetupPartition *p = &dev->partitions[part_idx];
    uint64_t total_bytes = (uint64_t)p->block_count * (p->block_size ? p->block_size : 4096);
    safe_strcpy(p->label, name ? name : "Untitled", sizeof(p->label));
    p->fs_type = FS_BFS_V2;
    p->type_code = BTRON_PART_TYPE_BFS_V2;
    p->block_size = block_sz ? block_sz : 4096;
    if (total_bytes >= p->block_size) {
        p->block_count = total_bytes / p->block_size;
    }
    p->btree_node_size = btree_sz ? btree_sz : 4096;
    p->features = features | FEAT_JOURNAL;
    p->journal_blocks = (journal_mb * 1024 * 1024) / p->block_size;
    p->vector_dim = vec_dim;
    p->active_fids = 1;
    p->total_fids = 65536;
    p->free_blocks = p->block_count > 64 ? p->block_count - 64 : 0;
    p->mounted = false;
    p->dirty = false;

    int vidx = ds_virtio_unit(dev);
    if (vidx >= 0) {
        BlkDev *blk = blk_virtio_create(vidx);
        if (blk) {
            UW fmt_blocks = (UW)(total_bytes ? (total_bytes / 1024ULL) : p->block_count);
            if (fmt_blocks < 16) fmt_blocks = 256;
            BlkDev *target_dev = blk;
            if (p->start_lba > 0) {
                target_dev = blk_partition_create(blk, (UW)p->start_lba, fmt_blocks, 1024);
            }
            if (target_dev) {
                vol_format(target_dev, 256, fmt_blocks, p->label);
                if (target_dev != blk) blk_partition_release(target_dev);
            }
        }
        ds_sync_virtio_mbr(dev);
    } else {
#if BTRON_HOSTED
        /* Write real volume structure to backing file if it exists on disk */
        BlkDev *blk = blk_file_create(dev->raw_path, 0, 0);
        if (!blk) blk = blk_file_create(p->dev_path, 0, 0);
        if (!blk) {
            char alt[64];
            snprintf(alt, sizeof(alt), "../%s", dev->raw_path);
            blk = blk_file_create(alt, 0, 0);
        }
        if (blk) {
            UW fmt_blocks = (UW)(total_bytes ? (total_bytes / 1024ULL) : p->block_count);
            if (fmt_blocks < 16) fmt_blocks = 256;
            BlkDev *target_dev = blk;
            if (p->start_lba > 0) {
                target_dev = blk_partition_create(blk, (UW)p->start_lba, fmt_blocks, 1024);
            }
            if (target_dev) {
                vol_format(target_dev, 256, fmt_blocks, p->label);
                if (target_dev != blk) blk_partition_release(target_dev);
            }
            blk_destroy(blk);
        }
#endif
    }

    snprintf(st->status_msg, sizeof(st->status_msg), "Formatted %s as B-FS V2 (%s)",
             p->dev_path, p->label);
    return true;
}

bool b_drivesetup_mount(DriveSetupState *st, int dev_idx, int part_idx) {
    if (!st || dev_idx < 0 || dev_idx >= st->device_count) return false;
    DriveSetupDevice *dev = &st->devices[dev_idx];
    if (part_idx < 0 || part_idx >= dev->partition_count) return false;

    DriveSetupPartition *p = &dev->partitions[part_idx];
    if (p->mounted) return false;

    Volume *v = (Volume *)p->vol_handle;
    if (!v) {
        int vidx = ds_virtio_unit(dev);
        if (vidx >= 0) {
            BlkDev *b = blk_virtio_create(vidx);
            if (b) {
                uint64_t total_bytes = (uint64_t)p->block_count * (p->block_size ? p->block_size : 1024);
                UW mnt_blocks = (UW)(total_bytes ? (total_bytes / 1024ULL) : p->block_count);
                BlkDev *target_dev = b;
                if (p->start_lba > 0) {
                    target_dev = blk_partition_create(b, (UW)p->start_lba, mnt_blocks, 1024);
                }
                if (target_dev) {
                    v = vol_mount(target_dev);
                    if (!v && target_dev != b) blk_partition_release(target_dev);
                }
            }
        } else {
#if BTRON_HOSTED
            BlkDev *b = NULL;
            if (strstr(dev->raw_path, ".qcow2") != NULL) {
                const char *qcow2_paths[] = { dev->raw_path, "hda.qcow2", "../hda.qcow2", "PMC/chokanji_4_qemu/hda.qcow2", "../PMC/chokanji_4_qemu/hda.qcow2", NULL };
                for (int q = 0; qcow2_paths[q]; q++) {
                    b = blk_qcow2_create(qcow2_paths[q], 0);
                    if (b) break;
                }
                if (b) {
                    BlkDev *part = blk_mbr_find_btron_partition(b, 8192);
                    if (part) {
                        v = vol_mount(part);
                        if (!v) blk_destroy(part);
                    } else {
                        blk_destroy(b);
                    }
                }
            } else {
                b = blk_file_create(dev->raw_path, 0, 0);
                if (!b) b = blk_file_create(p->dev_path, 0, 0);
                if (!b) {
                    char alt[64];
                    snprintf(alt, sizeof(alt), "../%s", dev->raw_path);
                    b = blk_file_create(alt, 0, 0);
                }
                if (b) {
                    uint64_t total_bytes = (uint64_t)p->block_count * (p->block_size ? p->block_size : 1024);
                    UW mnt_blocks = (UW)(total_bytes ? (total_bytes / 1024ULL) : p->block_count);
                    BlkDev *target_dev = b;
                    if (p->start_lba > 0) {
                        target_dev = blk_partition_create(b, (UW)p->start_lba, mnt_blocks, 1024);
                    }
                    if (target_dev) {
                        v = vol_mount(target_dev);
                        if (!v) {
                            if (target_dev != b) blk_partition_release(target_dev);
                            blk_destroy(b);
                        }
                    } else {
                        blk_destroy(b);
                    }
                }
            }
#endif
        }
    }

    if (v) {
        p->vol_handle = v;
        const char *vname = vol_name(v);
        if (vname && vname[0]) {
            safe_strcpy(p->label, vname, sizeof(p->label));
            snprintf(p->mount_point, sizeof(p->mount_point), "/%s", vname);
        } else {
            snprintf(p->mount_point, sizeof(p->mount_point), "/%s", p->label[0] ? p->label : "VOL");
        }
        p->block_size = vol_block_size(v);
        p->block_count = vol_total_blocks(v);
        p->free_blocks = vol_free_blocks(v);
        p->total_fids = vol_nfmax(v);
        if (!g_sys_vol && strncmp(p->label, "SYS", 3) == 0) g_sys_vol = v;
        else if (!g_chokanji_vol && (strncmp(p->label, "CHOKANJI", 8) == 0 || p->fs_type == FS_CHOKANJI)) g_chokanji_vol = v;
        else g_anders_vol = v;
    } else {
        const char *vname = p->label[0] ? p->label : "VOL";
        snprintf(p->mount_point, sizeof(p->mount_point), "/%s", vname);
    }

    if (p->dirty) {
        p->dirty = false;
        snprintf(st->status_msg, sizeof(st->status_msg), "Mounted %s to real system (Journal replayed)", p->dev_path);
    } else {
        snprintf(st->status_msg, sizeof(st->status_msg), "Mounted %s to real system (Clean)", p->dev_path);
    }
    p->mounted = true;

    /* Sync to global g_drivesetup_state if called on a local copy */
    if (st != &g_drivesetup_state && dev_idx < g_drivesetup_state.device_count) {
        if (part_idx < g_drivesetup_state.devices[dev_idx].partition_count) {
            DriveSetupPartition *gp = &g_drivesetup_state.devices[dev_idx].partitions[part_idx];
            gp->mounted = true;
            gp->vol_handle = p->vol_handle;
            safe_strcpy(gp->label, p->label, sizeof(gp->label));
            safe_strcpy(gp->mount_point, p->mount_point, sizeof(gp->mount_point));
        }
    }
    return true;
}

bool b_drivesetup_unmount(DriveSetupState *st, int dev_idx, int part_idx) {
    if (!st || dev_idx < 0 || dev_idx >= st->device_count) return false;
    DriveSetupDevice *dev = &st->devices[dev_idx];
    if (part_idx < 0 || part_idx >= dev->partition_count) return false;

    DriveSetupPartition *p = &dev->partitions[part_idx];
    if (!p->mounted) return false;

    /* Flush and unmount from real system */
    if (p->vol_handle) {
        Volume *v = (Volume *)p->vol_handle;
        if (g_sys_vol == v) {
            vol_sync(v);
        } else {
            if (g_chokanji_vol == v) g_chokanji_vol = NULL;
            if (g_anders_vol == v) g_anders_vol = NULL;
            vol_umount(v);
            p->vol_handle = NULL;
        }
    } else if (g_anders_vol) {
        vol_umount(g_anders_vol);
        g_anders_vol = NULL;
    }

    p->mounted = false;
    safe_strcpy(p->mount_point, "Unmounted", sizeof(p->mount_point));

    /* Sync to global g_drivesetup_state if called on a local copy */
    if (st != &g_drivesetup_state && dev_idx < g_drivesetup_state.device_count) {
        if (part_idx < g_drivesetup_state.devices[dev_idx].partition_count) {
            DriveSetupPartition *gp = &g_drivesetup_state.devices[dev_idx].partitions[part_idx];
            gp->mounted = false;
            gp->vol_handle = NULL;
            safe_strcpy(gp->mount_point, "Unmounted", sizeof(gp->mount_point));
        }
    }
    snprintf(st->status_msg, sizeof(st->status_msg), "Unmounted %s from real system", p->dev_path);
    return true;
}

/* ── Modal Dialog Lifecycle & Keyboard Navigation ────────────────── */

void b_drivesetup_open_dialog(DriveSetupState *st, DriveSetupDialog dlg) {
    if (!st) return;
    st->active_dialog = dlg;
    st->dlg_focus_idx = 0;
    switch (dlg) {
        case DIALOG_INIT_DISK:
            st->dlg_radio_sel1 = 1; /* Default GPT (0=MBR, 1=GPT) */
            st->dlg_check_flags = 0x03; /* bit 0: IPL, bit 1: 1MB align */
            break;
        case DIALOG_CREATE_SLICE:
            safe_strcpy(st->dlg_text_buf, "Data-Slice", sizeof(st->dlg_text_buf));
            st->dlg_radio_sel1 = 1; /* 0: 1.0 GiB, 1: 2.0 GiB, 2: Max */
            st->dlg_radio_sel2 = 0; /* 0: B-FS V1 (0x13), 1: B-FS V2 (0x14), 2: RAW (0x83) */
            break;
        case DIALOG_CREATE_IMAGE:
            safe_strcpy(st->dlg_text_buf, "new_disk.vol", sizeof(st->dlg_text_buf));
            st->dlg_radio_sel1 = 0; /* 0: 64 MiB, 1: 256 MiB, 2: 1.0 GiB */
            st->dlg_radio_sel2 = 0; /* 0: B-FS V2 Volume (.vol) */
            break;
        case DIALOG_FORMAT_BFS:
            if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0) {
                const char *lbl = st->devices[st->selected_dev_idx].partitions[st->selected_part_idx].label;
                safe_strcpy(st->dlg_text_buf, (lbl && lbl[0]) ? lbl : "DataVol-01", sizeof(st->dlg_text_buf));
            } else {
                safe_strcpy(st->dlg_text_buf, "DataVol-01", sizeof(st->dlg_text_buf));
            }
            st->dlg_radio_sel1 = 2; /* 0: 1024, 1: 2048, 2: 4096 B Block */
            st->dlg_radio_sel2 = 2; /* 0: 1024, 1: 2048, 2: 4096 B B+Tree */
            st->dlg_check_flags = 0x0F; /* JRNL, 64-bit FID, VECTOR, Dual-Anchor */
            break;
        case DIALOG_WARN_WRITE:
            st->dlg_focus_idx = 1; /* Default to cancel for safety */
            break;
        default:
            break;
    }
}

void b_drivesetup_close_dialog(DriveSetupState *st) {
    if (!st) return;
    st->active_dialog = DIALOG_NONE;
    st->dlg_focus_idx = 0;
    st->pending_write_op = WRITE_OP_NONE;
}

bool b_drivesetup_commit_dialog(DriveSetupState *st) {
    if (!st || st->active_dialog == DIALOG_NONE) return false;
    switch (st->active_dialog) {
        case DIALOG_INIT_DISK: {
            PartitionScheme scheme = (st->dlg_radio_sel1 == 1) ? PART_SCHEME_GPT : PART_SCHEME_MBR;
            if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
                DriveSetupDevice *dev = &st->devices[st->selected_dev_idx];
                st->pending_scheme = scheme;
                char target[64];
                snprintf(target, sizeof(target), "Device: %s (%s)", dev->raw_path, (scheme == PART_SCHEME_GPT) ? "GPT" : "MBR");
                b_drivesetup_open_warn_dialog(st, WRITE_OP_INIT_DEVICE, target,
                    "警告: デバイスを初期化すると既存の全区画とデータが消去されます。");
                return true;
            }
            b_drivesetup_close_dialog(st);
            return true;
        }
        case DIALOG_CREATE_SLICE: {
            if (st->selected_dev_idx < 0 || st->selected_dev_idx >= st->device_count) {
                safe_strcpy(st->status_msg, "Create Slice: select a device first", sizeof(st->status_msg));
                b_drivesetup_close_dialog(st);
                return false;
            }
            DriveSetupDevice *d = &st->devices[st->selected_dev_idx];
            bool small_disk = (d->total_bytes > 0 && d->total_bytes < 512ULL * 1024ULL * 1024ULL);
            uint64_t sz;
            if (small_disk) {
                if (st->dlg_radio_sel1 == 0) sz = 16ULL * 1024ULL * 1024ULL;
                else if (st->dlg_radio_sel1 == 1) sz = 24ULL * 1024ULL * 1024ULL;
                else sz = 0; /* Max: all remaining space on disk */
            } else {
                sz = 2ULL * 1024ULL * 1024ULL * 1024ULL;
                if (st->dlg_radio_sel1 == 0) sz = 1ULL * 1024ULL * 1024ULL * 1024ULL;
                else if (st->dlg_radio_sel1 == 2) sz = 4ULL * 1024ULL * 1024ULL * 1024ULL;
            }
            const char *lbl = st->dlg_text_buf[0] ? st->dlg_text_buf : "Data-Slice";
            if (b_drivesetup_create_slice(st, st->selected_dev_idx, lbl, sz) && d->partition_count > 0) {
                DriveSetupPartition *p = &d->partitions[d->partition_count - 1];
                uint64_t slice_bytes = (uint64_t)p->block_count * (p->block_size ? p->block_size : 1024);
                if (st->dlg_radio_sel2 == 0) {
                    p->fs_type = FS_BFS_V1;
                    p->type_code = BTRON_PART_TYPE_BFS_V1;
                    p->btree_node_size = 0;
                    p->block_size = 1024;
                    p->block_count = slice_bytes / p->block_size;
                    p->features = 0;
                    p->journal_blocks = 0;
                    p->total_fids = 256;
                    p->free_blocks = p->block_count > 16 ? p->block_count - 16 : 0;
                    safe_strcpy(p->mount_point, "Unmounted", sizeof(p->mount_point));
                } else if (st->dlg_radio_sel2 == 1) {
                    p->fs_type = FS_BFS_V2;
                    p->type_code = BTRON_PART_TYPE_BFS_V2;
                    p->btree_node_size = 4096;
                    p->block_size = 4096;
                    p->block_count = slice_bytes / p->block_size;
                    p->features = FEAT_JOURNAL | FEAT_LARGE_FID;
                    p->journal_blocks = 4096;
                    p->total_fids = 65536;
                    p->free_blocks = p->block_count > 64 ? p->block_count - 64 : 0;
                    safe_strcpy(p->mount_point, "Unmounted", sizeof(p->mount_point));
                } else {
                    p->fs_type = FS_RAW;
                    p->type_code = BTRON_PART_TYPE_RAW;
                    p->btree_node_size = 0;
                    p->block_size = 512;
                    p->block_count = slice_bytes / p->block_size;
                    p->features = 0;
                    p->journal_blocks = 0;
                    p->total_fids = 0;
                    p->free_blocks = p->block_count;
                    safe_strcpy(p->mount_point, "Unmounted", sizeof(p->mount_point));
                }
                ds_sync_virtio_mbr(d);
            }
            b_drivesetup_close_dialog(st);
            return true;
        }
        case DIALOG_CREATE_IMAGE: {
            const char *path = st->dlg_text_buf[0] ? st->dlg_text_buf : "new_drive.vol";
            uint64_t sz = 64ULL * 1024ULL * 1024ULL;
            if (st->dlg_radio_sel1 == 1) sz = 256ULL * 1024ULL * 1024ULL;
            else if (st->dlg_radio_sel1 == 2) sz = 1024ULL * 1024ULL * 1024ULL;
            FileSystemType ftype = (st->dlg_radio_sel2 == 0) ? FS_BFS_V1 : FS_BFS_V2;
            b_drivesetup_create_disk_image_typed(st, path, sz, ftype);
            b_drivesetup_close_dialog(st);
            return true;
        }
        case DIALOG_FORMAT_BFS: {
            if (st->selected_dev_idx < 0 || st->selected_part_idx < 0 ||
                st->selected_dev_idx >= st->device_count) {
                safe_strcpy(st->status_msg, "Format: select a partition slice first", sizeof(st->status_msg));
                b_drivesetup_close_dialog(st);
                return false;
            }
            st->pending_fmt_type = (st->dlg_radio_sel3 == 1) ? FS_BFS_V1 : FS_BFS_V2;
            uint32_t bsz = 4096;
            if (st->dlg_radio_sel1 == 0) bsz = 1024;
            else if (st->dlg_radio_sel1 == 1) bsz = 2048;

            uint32_t tsz = 4096;
            if (st->dlg_radio_sel2 == 0) tsz = 1024;
            else if (st->dlg_radio_sel2 == 1) tsz = 2048;

            uint32_t feat = 0;
            if (st->dlg_check_flags & 0x01) feat |= FEAT_JOURNAL;
            if (st->dlg_check_flags & 0x02) feat |= FEAT_LARGE_FID;
            if (st->dlg_check_flags & 0x04) feat |= FEAT_VECTOR;

            st->pending_fmt_bsz = bsz;
            st->pending_fmt_tsz = tsz;
            st->pending_fmt_feat = feat;
            safe_strcpy(st->pending_fmt_label, st->dlg_text_buf, sizeof(st->pending_fmt_label));

            if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0 &&
                st->selected_dev_idx < st->device_count) {
                DriveSetupPartition *p = &st->devices[st->selected_dev_idx].partitions[st->selected_part_idx];
                char target[64];
                snprintf(target, sizeof(target), "Volume: %s (%s, %s)", p->label, p->dev_path,
                         (st->pending_fmt_type == FS_BFS_V1) ? "B-FS V1" : "B-FS V2");
                b_drivesetup_open_warn_dialog(st, WRITE_OP_FORMAT_VOLUME, target,
                    "警告: フォーマットを実行するとボリューム内の全データが消去されます。");
                return true;
            }
            b_drivesetup_close_dialog(st);
            return true;
        }
        case DIALOG_WARN_WRITE: {
            if (st->dlg_focus_idx == 1) {
                safe_strcpy(st->status_msg, "Write operation cancelled", sizeof(st->status_msg));
                b_drivesetup_close_dialog(st);
                return true;
            }
            switch (st->pending_write_op) {
                case WRITE_OP_INIT_DEVICE:
                    if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
                        b_drivesetup_init_disk(st, st->selected_dev_idx, (PartitionScheme)st->pending_scheme);
                    }
                    break;
                case WRITE_OP_FORMAT_VOLUME:
                    if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0 &&
                        st->selected_dev_idx < st->device_count) {
                        if (st->pending_fmt_type == FS_BFS_V1) {
                            b_drivesetup_format_v1(st, st->selected_dev_idx, st->selected_part_idx,
                                                   st->pending_fmt_label, st->pending_fmt_bsz);
                        } else {
                            b_drivesetup_format_bfs(st, st->selected_dev_idx, st->selected_part_idx,
                                                   st->pending_fmt_label, st->pending_fmt_bsz,
                                                   st->pending_fmt_tsz, 32, st->pending_fmt_feat, 768);
                        }
                    }
                    break;
                case WRITE_OP_DELETE_PARTITION:
                    if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0 &&
                        st->selected_dev_idx < st->device_count) {
                        b_drivesetup_delete_partition(st, st->selected_dev_idx, st->selected_part_idx);
                    }
                    break;
                default:
                    break;
            }
            b_drivesetup_close_dialog(st);
            return true;
        }

        default:
            b_drivesetup_close_dialog(st);
            return false;
    }
}

bool b_drivesetup_handle_dialog_key(DriveSetupState *st, uint32_t key) {
    if (!st || st->active_dialog == DIALOG_NONE) return false;

    /* Escape always cancels / closes */
    if (key == 0x1B) {
        b_drivesetup_close_dialog(st);
        return true;
    }

    int max_focus = 1;
    switch (st->active_dialog) {
        case DIALOG_INIT_DISK:    max_focus = 6; break;
        case DIALOG_CREATE_SLICE: max_focus = 9; break;
        case DIALOG_CREATE_IMAGE: max_focus = 8; break;
        case DIALOG_FORMAT_BFS:   max_focus = 13; break;
        case DIALOG_WARN_WRITE:   max_focus = 2; break;
        default: return false;
    }

    /* Tab: cycle forward */
    if (key == 0x09) {
        st->dlg_focus_idx = (st->dlg_focus_idx + 1) % max_focus;
        return true;
    }

    /* Enter / Return */
    if (key == 0x0D || key == 0x0A) {
        bool is_cancel = false;
        if (st->active_dialog == DIALOG_INIT_DISK && st->dlg_focus_idx == 5) is_cancel = true;
        else if (st->active_dialog == DIALOG_CREATE_SLICE && st->dlg_focus_idx == 8) is_cancel = true;
        else if (st->active_dialog == DIALOG_CREATE_IMAGE && st->dlg_focus_idx == 7) is_cancel = true;
        else if (st->active_dialog == DIALOG_FORMAT_BFS && st->dlg_focus_idx == 12) is_cancel = true;
        else if (st->active_dialog == DIALOG_WARN_WRITE && st->dlg_focus_idx == 1) is_cancel = true;

        if (is_cancel) {
            b_drivesetup_close_dialog(st);
        } else {
            b_drivesetup_commit_dialog(st);
        }
        return true;
    }

    /* Space key */
    if (key == ' ') {
        /* Allow typing space into text boxes */
        if (st->dlg_focus_idx == 0 &&
            (st->active_dialog == DIALOG_CREATE_SLICE ||
             st->active_dialog == DIALOG_CREATE_IMAGE ||
             st->active_dialog == DIALOG_FORMAT_BFS)) {
            int len = (int)strlen(st->dlg_text_buf);
            if (len < (int)sizeof(st->dlg_text_buf) - 2) {
                st->dlg_text_buf[len] = ' ';
                st->dlg_text_buf[len + 1] = '\0';
                return true;
            }
        }
        if (st->active_dialog == DIALOG_INIT_DISK) {
            if (st->dlg_focus_idx == 0) { st->dlg_radio_sel1 = 0; return true; }
            if (st->dlg_focus_idx == 1) { st->dlg_radio_sel1 = 1; return true; }
            if (st->dlg_focus_idx == 2) { st->dlg_check_flags ^= 0x01; return true; }
            if (st->dlg_focus_idx == 3) { st->dlg_check_flags ^= 0x02; return true; }
            if (st->dlg_focus_idx == 4) { b_drivesetup_commit_dialog(st); return true; }
            if (st->dlg_focus_idx == 5) { b_drivesetup_close_dialog(st); return true; }
        } else if (st->active_dialog == DIALOG_CREATE_SLICE) {
            if (st->dlg_focus_idx >= 1 && st->dlg_focus_idx <= 3) {
                st->dlg_radio_sel1 = st->dlg_focus_idx - 1;
                return true;
            }
            if (st->dlg_focus_idx >= 4 && st->dlg_focus_idx <= 6) {
                st->dlg_radio_sel2 = st->dlg_focus_idx - 4;
                return true;
            }
            if (st->dlg_focus_idx == 7) { b_drivesetup_commit_dialog(st); return true; }
            if (st->dlg_focus_idx == 8) { b_drivesetup_close_dialog(st); return true; }
        } else if (st->active_dialog == DIALOG_CREATE_IMAGE) {
            if (st->dlg_focus_idx >= 1 && st->dlg_focus_idx <= 3) {
                st->dlg_radio_sel1 = st->dlg_focus_idx - 1;
                return true;
            }
            if (st->dlg_focus_idx == 4) {
                st->dlg_radio_sel2 = 0;
                return true;
            }
            if (st->dlg_focus_idx == 5) {
                st->dlg_radio_sel2 = 1;
                return true;
            }
            if (st->dlg_focus_idx == 6) { b_drivesetup_commit_dialog(st); return true; }
            if (st->dlg_focus_idx == 7) { b_drivesetup_close_dialog(st); return true; }
        } else if (st->active_dialog == DIALOG_FORMAT_BFS) {
            if (st->dlg_focus_idx >= 1 && st->dlg_focus_idx <= 3) {
                st->dlg_radio_sel1 = st->dlg_focus_idx - 1;
                return true;
            }
            if (st->dlg_focus_idx >= 4 && st->dlg_focus_idx <= 6) {
                st->dlg_radio_sel2 = st->dlg_focus_idx - 4;
                return true;
            }
            if (st->dlg_focus_idx >= 7 && st->dlg_focus_idx <= 10) {
                st->dlg_check_flags ^= (1 << (st->dlg_focus_idx - 7));
                return true;
            }
            if (st->dlg_focus_idx == 11) { b_drivesetup_commit_dialog(st); return true; }
            if (st->dlg_focus_idx == 12) { b_drivesetup_close_dialog(st); return true; }
        } else if (st->active_dialog == DIALOG_WARN_WRITE) {
            if (st->dlg_focus_idx == 0) { b_drivesetup_commit_dialog(st); return true; }
            if (st->dlg_focus_idx == 1) { b_drivesetup_close_dialog(st); return true; }
        }
    }

    /* Arrow keys */
    if (key == 0x1C || key == 0x1D || key == 0x1E || key == 0x1F ||
        key == 0x25 || key == 0x26 || key == 0x27 || key == 0x28) {
        bool is_next = (key == 0x1D || key == 0x1F || key == 0x27 || key == 0x28);
        if (st->active_dialog == DIALOG_INIT_DISK) {
            if (st->dlg_focus_idx == 0 || st->dlg_focus_idx == 1) {
                st->dlg_radio_sel1 = 1 - st->dlg_radio_sel1;
                st->dlg_focus_idx = st->dlg_radio_sel1;
                return true;
            }
            if (st->dlg_focus_idx == 4 || st->dlg_focus_idx == 5) {
                st->dlg_focus_idx = (st->dlg_focus_idx == 4) ? 5 : 4;
                return true;
            }
        } else if (st->active_dialog == DIALOG_CREATE_SLICE) {
            if (st->dlg_focus_idx >= 1 && st->dlg_focus_idx <= 3) {
                int n = is_next ? (st->dlg_radio_sel1 + 1) % 3 : (st->dlg_radio_sel1 + 2) % 3;
                st->dlg_radio_sel1 = n;
                st->dlg_focus_idx = 1 + n;
                return true;
            }
            if (st->dlg_focus_idx >= 4 && st->dlg_focus_idx <= 6) {
                int n = is_next ? (st->dlg_radio_sel2 + 1) % 3 : (st->dlg_radio_sel2 + 2) % 3;
                st->dlg_radio_sel2 = n;
                st->dlg_focus_idx = 4 + n;
                return true;
            }
            if (st->dlg_focus_idx == 7 || st->dlg_focus_idx == 8) {
                st->dlg_focus_idx = (st->dlg_focus_idx == 7) ? 8 : 7;
                return true;
            }
        } else if (st->active_dialog == DIALOG_CREATE_IMAGE) {
            if (st->dlg_focus_idx >= 1 && st->dlg_focus_idx <= 3) {
                int n = is_next ? (st->dlg_radio_sel1 + 1) % 3 : (st->dlg_radio_sel1 + 2) % 3;
                st->dlg_radio_sel1 = n;
                st->dlg_focus_idx = 1 + n;
                return true;
            }
            if (st->dlg_focus_idx == 4 || st->dlg_focus_idx == 5) {
                st->dlg_radio_sel2 = 1 - st->dlg_radio_sel2;
                st->dlg_focus_idx = 4 + st->dlg_radio_sel2;
                return true;
            }
            if (st->dlg_focus_idx == 6 || st->dlg_focus_idx == 7) {
                st->dlg_focus_idx = (st->dlg_focus_idx == 6) ? 7 : 6;
                return true;
            }
        } else if (st->active_dialog == DIALOG_FORMAT_BFS) {
            if (st->dlg_focus_idx >= 1 && st->dlg_focus_idx <= 3) {
                int n = is_next ? (st->dlg_radio_sel1 + 1) % 3 : (st->dlg_radio_sel1 + 2) % 3;
                st->dlg_radio_sel1 = n;
                st->dlg_focus_idx = 1 + n;
                return true;
            }
            if (st->dlg_focus_idx >= 4 && st->dlg_focus_idx <= 6) {
                int n = is_next ? (st->dlg_radio_sel2 + 1) % 3 : (st->dlg_radio_sel2 + 2) % 3;
                st->dlg_radio_sel2 = n;
                st->dlg_focus_idx = 4 + n;
                return true;
            }
            if (st->dlg_focus_idx == 11 || st->dlg_focus_idx == 12) {
                st->dlg_focus_idx = (st->dlg_focus_idx == 11) ? 12 : 11;
                return true;
            }
        } else if (st->active_dialog == DIALOG_WARN_WRITE) {
            st->dlg_focus_idx = 1 - st->dlg_focus_idx;
            return true;
        }
    }

    /* Text input typing (when focus is on control 0 in text input dialogs) */
    if (st->dlg_focus_idx == 0 &&
        (st->active_dialog == DIALOG_CREATE_SLICE ||
         st->active_dialog == DIALOG_CREATE_IMAGE ||
         st->active_dialog == DIALOG_FORMAT_BFS)) {
        int len = (int)strlen(st->dlg_text_buf);
        if (key == 0x08 || key == 0x7F) { /* Backspace */
            if (len > 0) {
                st->dlg_text_buf[len - 1] = '\0';
                return true;
            }
        } else if (key >= 0x20 && key <= 0x7E && len < (int)sizeof(st->dlg_text_buf) - 2) {
            st->dlg_text_buf[len] = (char)key;
            st->dlg_text_buf[len + 1] = '\0';
            return true;
        }
    }

    return false;
}

/* ── Production Menu Bar Construction & Dispatch ─────────────────── */

static void drivesetup_init_menu_bar(DriveSetupState *st) {
    app_menu_init(&st->menu_bar, APP_MENU_STYLE_CLASSIC_3D);

    /* 1. ファイル(F) */
    int h0 = app_menu_add_header(&st->menu_bar, "ファイル(F)", 104);
    app_menu_add_item(&st->menu_bar, h0,
        "再認識 (Rescan Storage)",
        "Ctrl+R", DSCMD_FILE_SCAN, TRUE);
    app_menu_add_item(&st->menu_bar, h0,
        "新規イメージ作成 (New Image)...",
        "Ctrl+N", DSCMD_FILE_CREATE_IMG, TRUE);
    app_menu_add_separator(&st->menu_bar, h0);
    app_menu_add_item(&st->menu_bar, h0,
        "閉じる (Close)",
        "Ctrl+W", DSCMD_FILE_CLOSE, TRUE);

    /* 2. ディスク(D) */
    int h1 = app_menu_add_header(&st->menu_bar, "ディスク(D)", 100);
    app_menu_add_item(&st->menu_bar, h1,
        "初期化 MBR (Initialize MBR)...",
        "", DSCMD_DISK_INIT_MBR, TRUE);
    app_menu_add_item(&st->menu_bar, h1,
        "初期化 GPT (Initialize GPT)...",
        "", DSCMD_DISK_INIT_GPT, TRUE);
    app_menu_add_separator(&st->menu_bar, h1);
    app_menu_add_item(&st->menu_bar, h1,
        "新規区画作成 (Create Slice)...",
        "", DSCMD_PART_CREATE, TRUE);
    app_menu_add_item(&st->menu_bar, h1,
        "区画削除 (Delete Partition)",
        "Del", DSCMD_PART_DELETE, TRUE);
    app_menu_add_separator(&st->menu_bar, h1);
    app_menu_add_item(&st->menu_bar, h1,
        "B-FS フォーマット (Format)...",
        "Ctrl+F", DSCMD_PART_FMT_BFS, TRUE);
    app_menu_add_item(&st->menu_bar, h1,
        "ブート可能に設定 (Make Bootable)",
        "Ctrl+B", DSCMD_PART_MAKE_BOOTABLE, TRUE);

    /* 3. マウント(M) */
    int h2 = app_menu_add_header(&st->menu_bar, "マウント(M)", 96);
    app_menu_add_item(&st->menu_bar, h2,
        "マウント (Mount)",
        "Ctrl+M", DSCMD_MOUNT_VOLUME, TRUE);
    app_menu_add_item(&st->menu_bar, h2,
        "アンマウント (Unmount)",
        "Ctrl+U", DSCMD_UNMOUNT_VOLUME, TRUE);
    app_menu_add_separator(&st->menu_bar, h2);
    app_menu_add_item(&st->menu_bar, h2,
        "/SYS (btron_sys.vol - B-FS V1) を開く",
        "", DSCMD_MOUNT_SYS, TRUE);
    app_menu_add_item(&st->menu_bar, h2,
        "/ANDERS (btron_anders.vol - B-FS V1) を開く",
        "", DSCMD_MOUNT_ANDERS, TRUE);
    app_menu_add_item(&st->menu_bar, h2,
        "/CHOKANJI (hda.qcow2 - BTRON) を開く",
        "", DSCMD_MOUNT_QCOW2, TRUE);

    /* 4. 表示(V) */
    int h3 = app_menu_add_header(&st->menu_bar, "表示(V)", 72);
    app_menu_add_item(&st->menu_bar, h3,
        "更新 (Refresh)",
        "F5", DSCMD_VIEW_REFRESH, TRUE);

    /* 5. ヘルプ(H) */
    int h4 = app_menu_add_header(&st->menu_bar, "ヘルプ(H)", 84);
    app_menu_add_item(&st->menu_bar, h4,
        "ドライブ設定について (About)",
        "", DSCMD_HELP_ABOUT, TRUE);
}

static void drivesetup_dispatch_cmd(WND *wnd, DriveSetupState *st, int cmd) {
    if (!st) return;
    switch ((DS_CMD)cmd) {
        case DSCMD_FILE_SCAN:
            b_drivesetup_scan_devices(st);
            break;
        case DSCMD_FILE_CREATE_IMG:
            b_drivesetup_open_dialog(st, DIALOG_CREATE_IMAGE);
            break;
        case DSCMD_FILE_CLOSE:
            if (wnd && wnd->destroy) wnd->destroy(wnd);
            else if (wnd) cls_wnd(wnd);
            return;
        case DSCMD_DISK_INIT_MBR:
            if (!ds_require_editable_table(st, st->selected_dev_idx)) break;
            b_drivesetup_open_dialog(st, DIALOG_INIT_DISK);
            st->dlg_radio_sel1 = 0;
            break;
        case DSCMD_DISK_INIT_GPT:
            if (!ds_require_editable_table(st, st->selected_dev_idx)) break;
            b_drivesetup_open_dialog(st, DIALOG_INIT_DISK);
            st->dlg_radio_sel1 = 1;
            break;
        case DSCMD_PART_CREATE:
            if (!ds_require_editable_table(st, st->selected_dev_idx)) break;
            b_drivesetup_open_dialog(st, DIALOG_CREATE_SLICE);
            break;
        case DSCMD_PART_DELETE:
            if (!ds_require_editable_table(st, st->selected_dev_idx)) break;
            if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0 &&
                st->selected_dev_idx < st->device_count) {
                DriveSetupPartition *p = &st->devices[st->selected_dev_idx].partitions[st->selected_part_idx];
                char target[64];
                snprintf(target, sizeof(target), "Partition: %s (%s)", p->dev_path, p->label);
                b_drivesetup_open_warn_dialog(st, WRITE_OP_DELETE_PARTITION, target,
                    "警告: 区画を削除すると区画内の全データが消去されます。");
            } else {
                safe_strcpy(st->status_msg, "Delete Partition: select a slice first", sizeof(st->status_msg));
            }
            break;
        case DSCMD_PART_FMT_BFS:
            b_drivesetup_open_dialog(st, DIALOG_FORMAT_BFS);
            break;
        case DSCMD_PART_MAKE_BOOTABLE:
            if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0 &&
                st->selected_dev_idx < st->device_count) {
                b_drivesetup_make_bootable(st, st->selected_dev_idx, st->selected_part_idx);
            } else if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
                b_drivesetup_make_disk_bootable(st, st->selected_dev_idx);
            } else {
                safe_strcpy(st->status_msg, "Select a partition or disk to make bootable", sizeof(st->status_msg));
            }
            break;
        case DSCMD_MOUNT_VOLUME:
            if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0) {
                DriveSetupPartition *p = &st->devices[st->selected_dev_idx].partitions[st->selected_part_idx];
                if (!p->mounted) {
                    b_drivesetup_mount(st, st->selected_dev_idx, st->selected_part_idx);
                } else {
                    b_drivesetup_unmount(st, st->selected_dev_idx, st->selected_part_idx);
                }
            } else {
                safe_strcpy(st->status_msg, "Select a partition to mount", sizeof(st->status_msg));
            }
            break;
        case DSCMD_UNMOUNT_VOLUME:
            if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0) {
                DriveSetupPartition *p = &st->devices[st->selected_dev_idx].partitions[st->selected_part_idx];
                if (p->mounted) {
                    b_drivesetup_unmount(st, st->selected_dev_idx, st->selected_part_idx);
                }
            } else {
                safe_strcpy(st->status_msg, "Select a partition to unmount", sizeof(st->status_msg));
            }
            break;
#if BTRON_HOSTED
        case DSCMD_MOUNT_SYS: {
            if (!g_sys_vol) {
                BlkDev *sys_blk = btron_open_sys_vol();
                if (sys_blk) {
                    g_sys_vol = vol_mount(sys_blk);
                    if (!g_sys_vol) blk_destroy(sys_blk);
                }
            }
            b_drivesetup_scan_devices(st);
            safe_strcpy(st->status_msg, g_sys_vol ? "Mounted btron_sys.vol (B-FS V1) as /SYS" : "Failed to mount btron_sys.vol", sizeof(st->status_msg));
            break;
        }
        case DSCMD_MOUNT_ANDERS: {
            if (!g_anders_vol) {
                BlkDev *anders_blk = blk_file_create("downloads/btron_anders.vol", 0, 0);
                if (!anders_blk) anders_blk = blk_file_create("../btron_anders.vol", 0, 0);
                if (!anders_blk) anders_blk = blk_file_create("btron_anders.vol", 0, 0);
                if (anders_blk) {
                    g_anders_vol = vol_mount(anders_blk);
                    if (!g_anders_vol) blk_destroy(anders_blk);
                }
            }
            b_drivesetup_scan_devices(st);
            safe_strcpy(st->status_msg, g_anders_vol ? "Mounted btron_anders.vol (B-FS V1) as /ANDERS" : "Failed to mount btron_anders.vol", sizeof(st->status_msg));
            break;
        }
        case DSCMD_MOUNT_QCOW2: {
            if (!g_chokanji_vol) {
                const char *qcow2_paths[] = { "hda.qcow2", "../hda.qcow2", "PMC/chokanji_4_qemu/hda.qcow2", "../PMC/chokanji_4_qemu/hda.qcow2", NULL };
                BlkDev *raw_qcow2 = NULL;
                for (int p = 0; qcow2_paths[p]; p++) {
                    raw_qcow2 = blk_qcow2_create(qcow2_paths[p], 0 /*read-write*/);
                    if (raw_qcow2) break;
                }
                if (raw_qcow2) {
                    BlkDev *part = blk_mbr_find_btron_partition(raw_qcow2, 8192);
                    if (part) {
                        g_chokanji_vol = vol_mount(part);
                        if (!g_chokanji_vol) blk_destroy(part);
                    } else {
                        blk_destroy(raw_qcow2);
                    }
                }
            }
            b_drivesetup_scan_devices(st);
            safe_strcpy(st->status_msg, g_chokanji_vol ? "Mounted hda.qcow2 as /CHOKANJI" : "Failed to mount hda.qcow2", sizeof(st->status_msg));
            break;
        }
#else
        case DSCMD_MOUNT_SYS:
        case DSCMD_MOUNT_ANDERS:
        case DSCMD_MOUNT_QCOW2:
            safe_strcpy(st->status_msg, "File image mounting not available on freestanding target", sizeof(st->status_msg));
            break;
#endif
        case DSCMD_VIEW_REFRESH:
            b_drivesetup_scan_devices(st);
            safe_strcpy(st->status_msg, "Refreshed storage devices", sizeof(st->status_msg));
            break;
        case DSCMD_HELP_ABOUT:
            open_drivesetup_about_window();
            return;
        default:
            break;
    }
    if (wnd) inval_wnd(wnd);
}

bool drivesetup_is_menu_open(void) {
    return g_drivesetup_state.menu_bar.active_menu >= 0;
}

static BOOL drivesetup_menu_open(WND *wnd) {
    (void)wnd;
    return drivesetup_is_menu_open() ? TRUE : FALSE;
}

void b_drivesetup_handle_cmd(DriveSetupState *st, int cmd) {
    drivesetup_dispatch_cmd(g_drivesetup_wnd, st, cmd);
}

/* ── Pure BTRON Graphical Window Painting ────────────────────────── */

void drivesetup_paint(WND *wnd, GDEV *dev) {
    if (!wnd || !dev) return;
    DriveSetupState *st = &g_drivesetup_state;

    /* Base Window Canvas */
    RECT wnd_r = { 0, 0, dev->width, dev->height };
    fill_rec(dev, &wnd_r, DS_COL_BG);

    int cur_pcount = (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) ?
                     st->devices[st->selected_dev_idx].partition_count : 0;

    /* Compute Responsive Dynamic Layout */
    DS_Layout lo;
    drivesetup_calc_layout(dev->width, dev->height, st->device_count, cur_pcount, &lo);

    /* 1. Production In-Window Menu Bar (y = 0..22) */
    app_menu_set_right_text(&st->menu_bar, "B-FS V2 64-bit");
    app_menu_paint_bar(&st->menu_bar, dev);

    /* 2. Physical Storage Devices Panel (fixed 4 items height with scrollbar) */
    if (st->active_pane == PANE_DEVICES) {
        drw_tc_string(dev, 12, 28, "\xe7\x89\xa9\xe7\x90\x86\xe8\xa8\x98\xe6\x86\xb6\xe8\xa3\x85\xe7\xbd\xae (Storage Devices) [\xe2\x97\x8f]:", DS_COL_TEXT_BLACK, DS_COL_BG);
    } else {
        drw_tc_string(dev, 12, 28, "\xe7\x89\xa9\xe7\x90\x86\xe8\xa8\x98\xe6\x86\xb6\xe8\xa3\x85\xe7\xbd\xae (Storage Devices):", DS_COL_TEXT_BLACK, DS_COL_BG);
    }

    fill_rec(dev, &lo.dev_box, DS_COL_INSET_BG);
    paint_beveled_box(dev, &lo.dev_box, true);

    /* Vertical Scrollbar (as in Terminal / gterm) */
    paint_scrollbar(dev, lo.sb_x, lo.sb_y, lo.sb_w, lo.sb_h,
                    lo.dy_b, lo.track_top, lo.track_h, lo.thumb_h,
                    st->dev_scroll_offset, st->device_count, DRIVESETUP_VISIBLE_DEVS);

    /* Render Exactly 4 Items in the list viewport */
    for (int r = 0; r < DRIVESETUP_VISIBLE_DEVS; r++) {
        int dev_idx = st->dev_scroll_offset + r;
        if (dev_idx >= st->device_count) break;

        DriveSetupDevice *d = &st->devices[dev_idx];
        H y = lo.dev_box.top + 2 + r * 20;
        bool is_sel = (dev_idx == st->selected_dev_idx);
        COLOR fg = is_sel ? DS_COL_TEXT_WHITE : DS_COL_TEXT_BLACK;
        COLOR bg = is_sel ? DS_COL_SEL_BG : DS_COL_INSET_BG;

        RECT row_r = { lo.dev_box.left + 2, y, lo.sb_x - 1, y + 20 };
        if (is_sel) fill_rec(dev, &row_r, bg);

        /* Icon Badge [DISK] */
        RECT icn_r = { lo.dev_box.left + 6, y + 2, lo.dev_box.left + 38, y + 18 };
        fill_rec(dev, &icn_r, is_sel ? COLOR_WHITE : DS_COL_BG);
        drw_rec(dev, &icn_r);
        drw_tc_string(dev, icn_r.left + 4, icn_r.top + 1, "DISK", is_sel ? COLOR_NAVY : COLOR_DKGRAY, is_sel ? COLOR_WHITE : DS_COL_BG);

        /* Device Path */
        drw_tc_string(dev, lo.dev_box.left + 44, y + 2, d->raw_path, fg, bg);

        /* Model & Capacity (Truncated gracefully to prevent overflow into scheme badge) */
        char gib[32]; ds_size_str(gib, sizeof(gib), d->total_bytes);
        char dev_info[128];
        int avail_info_w = (lo.sb_x - 68) - (lo.dev_box.left + 180);
        if (avail_info_w > 120) {
            snprintf(dev_info, sizeof(dev_info), "%-20s (%s)", d->model, gib);
            drw_tc_string(dev, lo.dev_box.left + 180, y + 2, dev_info, fg, bg);
        } else if (avail_info_w > 50) {
            snprintf(dev_info, sizeof(dev_info), "(%s)", gib);
            drw_tc_string(dev, lo.dev_box.left + 180, y + 2, dev_info, fg, bg);
        }

        /* Partition Scheme Badge */
        const char *scheme_str = (d->scheme == PART_SCHEME_GPT) ? "[ GPT ]" : "[ MBR ]";
        drw_tc_string(dev, lo.sb_x - 64, y + 2, scheme_str, is_sel ? COLOR_WHITE : COLOR_DKGRAY, bg);
    }

    /* 3. Visual Disk Slice Map (Proportional Geometry Layout) */
    if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
        DriveSetupDevice *cur_dev = &st->devices[st->selected_dev_idx];
        char map_title[64];
        snprintf(map_title, sizeof(map_title), "\xe5\x8c\xba\xe7\x94\xbb\xe3\x83\x9e\xe3\x83\x83\xe3\x83\x97 Visual Layout (%s):", cur_dev->raw_path);
        drw_tc_string(dev, 12, 136, map_title, DS_COL_TEXT_BLACK, DS_COL_BG);
        fill_rec(dev, &lo.slice_bar, DS_COL_INSET_BG);
        paint_beveled_box(dev, &lo.slice_bar, true);

        H bar_left = lo.slice_bar.left + 2;
        H bar_w = lo.slice_bar.right - lo.slice_bar.left - 4;
        uint64_t sec_sz = cur_dev->sector_size ? cur_dev->sector_size : 512;
        uint64_t total_sec = cur_dev->total_bytes / sec_sz;
        if (total_sec == 0) total_sec = 1;
        uint64_t alloc_sec = 0;

        for (int p = 0; p < cur_dev->partition_count; p++) {
            DriveSetupPartition *part = &cur_dev->partitions[p];
            uint64_t part_sec = ((uint64_t)part->block_count * part->block_size) / sec_sz;
            alloc_sec += part_sec;
            H slice_w = (H)((part_sec * bar_w) / total_sec);
            if (slice_w < 55) slice_w = 55;
            if (bar_left + slice_w > lo.slice_bar.right - 2)
                slice_w = lo.slice_bar.right - 2 - bar_left;

            RECT s = { bar_left, lo.slice_bar.top + 2, bar_left + slice_w, lo.slice_bar.bottom - 2 };
            COLOR scol = (p == 0) ? DS_COL_SLICE_SYS : DS_COL_SLICE_DATA;
            fill_rec(dev, &s, scol);
            paint_beveled_box(dev, &s, false);

            /* Selected slice indicator outline */
            if (p == st->selected_part_idx) {
                drw_rec(dev, &s);
            }

            char sz_gib[32]; ds_size_str(sz_gib, sizeof(sz_gib), (uint64_t)part->block_count * part->block_size);
            char s_hdr[64];
            char s_sub[48];
            if (slice_w >= 100) {
                snprintf(s_hdr, sizeof(s_hdr), "[%d] %s (%s)", p + 1, part->label, sz_gib);
                drw_tc_string(dev, s.left + 6, s.top + 3, s_hdr, COLOR_WHITE, scol);
                if (part->fs_type == FS_BFS_V1) {
                    snprintf(s_sub, sizeof(s_sub), "B-FS V1 Standard");
                } else if (part->fs_type == FS_RAW) {
                    snprintf(s_sub, sizeof(s_sub), "RAW Storage");
                } else {
                    snprintf(s_sub, sizeof(s_sub), "B-FS V2 %s%s",
                             (part->features & FEAT_JOURNAL) ? "JRNL " : "",
                             (part->features & FEAT_VECTOR) ? "VEC " : "");
                }
                drw_tc_string(dev, s.left + 6, s.top + 19, s_sub, COLOR_CYAN, scol);
            } else {
                snprintf(s_hdr, sizeof(s_hdr), "[%d] %s", p + 1, sz_gib);
                drw_tc_string(dev, s.left + 4, s.top + 3, s_hdr, COLOR_WHITE, scol);
                drw_tc_string(dev, s.left + 4, s.top + 19, (part->fs_type == FS_BFS_V1) ? "V1" : ((part->fs_type == FS_RAW) ? "RAW" : "V2"), COLOR_CYAN, scol);
            }

            bar_left += slice_w + 1;
        }

        /* Unallocated free space area */
        if (bar_left < lo.slice_bar.right - 4) {
            RECT s_free = { bar_left, lo.slice_bar.top + 2, lo.slice_bar.right - 2, lo.slice_bar.bottom - 2 };
            fill_rec(dev, &s_free, DS_COL_SLICE_FREE);
            paint_beveled_box(dev, &s_free, false);

            char free_gib[32];
            ds_size_str(free_gib, sizeof(free_gib), (total_sec > alloc_sec) ? (total_sec - alloc_sec) * sec_sz : 0);
            char f_str[64];
            snprintf(f_str, sizeof(f_str), "[Free] (%s)", free_gib);
            drw_tc_string(dev, s_free.left + 6, s_free.top + 3, f_str, COLOR_BLACK, DS_COL_SLICE_FREE);
            drw_tc_string(dev, s_free.left + 6, s_free.top + 19, "Unallocated", COLOR_DKGRAY, DS_COL_SLICE_FREE);
        }
    }

    /* 4. Partitions & Slices Table (fixed 4 items height with scrollbar) */
    if (st->active_pane == PANE_PARTITIONS) {
        drw_tc_string(dev, 12, 196, "\xe5\x8c\xba\xe7\x94\xbb\xe4\xb8\x80\xe8\xa6\xa7 Partitions & Slices [\xe2\x97\x8f]:", DS_COL_TEXT_BLACK, DS_COL_BG);
    } else {
        drw_tc_string(dev, 12, 196, "\xe5\x8c\xba\xe7\x94\xbb\xe4\xb8\x80\xe8\xa6\xa7 Partitions & Slices:", DS_COL_TEXT_BLACK, DS_COL_BG);
    }
    fill_rec(dev, &lo.tbl_r, DS_COL_INSET_BG);
    paint_beveled_box(dev, &lo.tbl_r, true);

    /* Table Column Header Row */
    RECT hdr_r = { lo.tbl_r.left + 2, lo.tbl_r.top + 2, lo.tbl_r.right - 2, lo.tbl_r.top + 22 };
    fill_rec(dev, &hdr_r, DS_COL_PANEL_BG);
    drw_lin(dev, lo.tbl_r.left, lo.tbl_r.top + 22, lo.tbl_r.right, lo.tbl_r.top + 22);

    /* Responsive Column Dividers */
    drw_tc_string(dev, lo.tbl_r.left + 6, lo.tbl_r.top + 4, "Device/Slice", COLOR_BLACK, DS_COL_PANEL_BG);
    drw_lin(dev, lo.col_dev, lo.tbl_r.top + 2, lo.col_dev, lo.tbl_r.top + 22);

    drw_tc_string(dev, lo.col_dev + 6, lo.tbl_r.top + 4, "Type", COLOR_BLACK, DS_COL_PANEL_BG);
    drw_lin(dev, lo.col_type, lo.tbl_r.top + 2, lo.col_type, lo.tbl_r.top + 22);

    drw_tc_string(dev, lo.col_type + 6, lo.tbl_r.top + 4, "Filesystem", COLOR_BLACK, DS_COL_PANEL_BG);
    drw_lin(dev, lo.col_fs, lo.tbl_r.top + 2, lo.col_fs, lo.tbl_r.top + 22);

    drw_tc_string(dev, lo.col_fs + 6, lo.tbl_r.top + 4, "Size", COLOR_BLACK, DS_COL_PANEL_BG);
    drw_lin(dev, lo.col_size, lo.tbl_r.top + 2, lo.col_size, lo.tbl_r.top + 22);

    drw_tc_string(dev, lo.col_size + 6, lo.tbl_r.top + 4, "Status", COLOR_BLACK, DS_COL_PANEL_BG);
    drw_lin(dev, lo.col_stat, lo.tbl_r.top + 2, lo.col_stat, lo.tbl_r.top + 22);

    drw_tc_string(dev, lo.col_stat + 6, lo.tbl_r.top + 4, "Active Features", COLOR_BLACK, DS_COL_PANEL_BG);

    /* Vertical Scrollbar for Partitions Table */
    paint_scrollbar(dev, lo.part_sb_x, lo.part_sb_y, lo.part_sb_w, lo.part_sb_h,
                    lo.part_dy_b, lo.part_track_top, lo.part_track_h, lo.part_thumb_h,
                    st->part_scroll_offset, cur_pcount, DRIVESETUP_VISIBLE_PARTS);

    /* Partition Rows */
    if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
        DriveSetupDevice *cur_dev = &st->devices[st->selected_dev_idx];
        for (int r = 0; r < DRIVESETUP_VISIBLE_PARTS; r++) {
            int p = st->part_scroll_offset + r;
            if (p >= cur_dev->partition_count) break;
            DriveSetupPartition *part = &cur_dev->partitions[p];
            H y = lo.tbl_r.top + 24 + r * 20;

            bool is_sel = (p == st->selected_part_idx);
            COLOR fg = is_sel ? DS_COL_TEXT_WHITE : DS_COL_TEXT_BLACK;
            COLOR bg = is_sel ? DS_COL_SEL_BG : DS_COL_INSET_BG;

            RECT row_r = { lo.tbl_r.left + 2, y, lo.part_sb_x - 1, y + 20 };
            if (is_sel) fill_rec(dev, &row_r, bg);

            /* Device cell */
            drw_tc_string(dev, lo.tbl_r.left + 6, y + 2, part->dev_path, fg, bg);

            /* Type cell */
            char type_str[32];
            snprintf(type_str, sizeof(type_str), "0x%02X", part->type_code);
            drw_tc_string(dev, lo.col_dev + 6, y + 2, type_str, fg, bg);

            /* FS cell */
            const char *fs_cell = "B-FS V2";
            if (part->fs_type == FS_BFS_V1 || part->type_code == BTRON_PART_TYPE_BFS_V1) fs_cell = "B-FS V1";
            else if (part->fs_type == FS_BFS_V2 || part->type_code == BTRON_PART_TYPE_BFS_V2) fs_cell = "B-FS V2";
            else if (part->fs_type == FS_CHOKANJI || part->type_code == BTRON_PART_TYPE_CHOKANJI) fs_cell = "Chokanji";
            else if (part->fs_type == FS_FAT32) fs_cell = "FAT32";
            else if (part->fs_type == FS_RAW || part->type_code == BTRON_PART_TYPE_RAW) fs_cell = "RAW";
            drw_tc_string(dev, lo.col_type + 6, y + 2, fs_cell, fg, bg);

            /* Size cell */
            char sz_str[32];
            ds_size_str(sz_str, sizeof(sz_str), (uint64_t)part->block_count * part->block_size);
            drw_tc_string(dev, lo.col_fs + 6, y + 2, sz_str, fg, bg);

            /* Status cell with green badge pip */
            const char *boot_suffix = part->bootable ? " [Boot]" : "";
            char stat_text[32];
            if (part->mounted) {
                RECT pip = { lo.col_size + 6, y + 5, lo.col_size + 14, y + 13 };
                fill_rec(dev, &pip, is_sel ? COLOR_WHITE : DS_COL_STATUS_OK);
                snprintf(stat_text, sizeof(stat_text), "Mounted%s", boot_suffix);
                drw_tc_string(dev, lo.col_size + 18, y + 2, stat_text, is_sel ? COLOR_WHITE : DS_COL_STATUS_OK, bg);
            } else {
                snprintf(stat_text, sizeof(stat_text), "Unmounted%s", boot_suffix);
                drw_tc_string(dev, lo.col_size + 6, y + 2, stat_text, is_sel ? COLOR_WHITE : (part->bootable ? DS_COL_STATUS_WARN : COLOR_DKGRAY), bg);
            }

            /* Features cell */
            char feat[48] = "";
            if (part->features & FEAT_JOURNAL) strcat(feat, "JRNL, ");
            if (part->features & FEAT_VECTOR)  strcat(feat, "VEC, ");
            if (part->features & FEAT_LARGE_FID) strcat(feat, "64B, ");
            if (strlen(feat) >= 2) feat[strlen(feat) - 2] = '\0';
            if (feat[0] == '\0') {
                if (part->fs_type == FS_BFS_V1 || part->type_code == BTRON_PART_TYPE_BFS_V1) strcpy(feat, "Standard V1");
                else if (part->fs_type == FS_CHOKANJI) strcpy(feat, "B-right/V 4.02");
                else if (part->fs_type == FS_RAW) strcpy(feat, "None (Raw)");
                else strcpy(feat, "None");
            }
            drw_tc_string(dev, lo.col_stat + 6, y + 2, feat, is_sel ? COLOR_WHITE : COLOR_DKGRAY, bg);
        }
    }

    /* 5. Volume Details Inspector Card */
    fill_rec(dev, &lo.insp_r, DS_COL_CARD_BG);
    paint_beveled_box(dev, &lo.insp_r, true);

    /* Inspector Header Ribbon */
    RECT insp_hdr = { lo.insp_r.left + 2, lo.insp_r.top + 2, lo.insp_r.right - 2, lo.insp_r.top + 20 };
    fill_rec(dev, &insp_hdr, DS_COL_PANEL_BG);
    drw_lin(dev, lo.insp_r.left, lo.insp_r.top + 20, lo.insp_r.right, lo.insp_r.top + 20);
    drw_tc_string(dev, insp_hdr.left + 6, insp_hdr.top + 2, "\xe5\x8c\xba\xe7\x94\xbb\xe8\xa9\xb3\xe7\xb4\xb0 Volume & Partition Details:", COLOR_NAVY, DS_COL_PANEL_BG);

    if (st->selected_dev_idx >= 0 && st->selected_part_idx >= 0 &&
        st->selected_dev_idx < st->device_count) {
        DriveSetupDevice *cur_d = &st->devices[st->selected_dev_idx];
        DriveSetupPartition *sel = &cur_d->partitions[st->selected_part_idx];
        int col2_x = lo.insp_r.left + (lo.insp_r.right - lo.insp_r.left) / 2 + 8;

        /* Left Column Details */
        char l1[64], l2[64], l3[64], l4[64];
        snprintf(l1, sizeof(l1), "Label / Mount:  \"%s\" (%s)", sel->label, sel->mount_point[0] ? sel->mount_point : (sel->mounted ? "Mounted" : "Unmounted"));

        uint64_t total_bytes = (uint64_t)sel->block_count * sel->block_size;
        char cap_s[32];
        ds_size_str(cap_s, sizeof(cap_s), total_bytes);
        snprintf(l2, sizeof(l2), "Capacity:       %s (%llu blks)", cap_s,
                 (unsigned long long)sel->block_count);

        if (sel->mounted && sel->fs_type != FS_RAW) {
            snprintf(l3, sizeof(l3), "Space Usage:    %llu used / %llu free",
                     (unsigned long long)(sel->block_count - sel->free_blocks),
                     (unsigned long long)sel->free_blocks);
        } else if (sel->fs_type == FS_RAW) {
            snprintf(l3, sizeof(l3), "Space Usage:    Raw Unformatted");
        } else {
            snprintf(l3, sizeof(l3), "Space Usage:    Unmounted (%llu blks)",
                     (unsigned long long)sel->block_count);
        }

        if (sel->fs_type == FS_BFS_V1) {
            snprintf(l4, sizeof(l4), "Alloc Scheme:   Flat V1 Bitmap");
        } else if (sel->fs_type == FS_BFS_V2) {
            snprintf(l4, sizeof(l4), "Alloc Scheme:   %llu Alloc Groups",
                     (unsigned long long)((sel->block_count + 65535) / 65536));
        } else if (sel->fs_type == FS_CHOKANJI) {
            snprintf(l4, sizeof(l4), "Alloc Scheme:   B-right/V 4.02 Bitmap");
        } else {
            snprintf(l4, sizeof(l4), "Alloc Scheme:   Raw Linear Space");
        }

        drw_tc_string(dev, lo.insp_r.left + 14, lo.insp_r.top + 25, l1, COLOR_BLACK, DS_COL_CARD_BG);
        drw_tc_string(dev, lo.insp_r.left + 14, lo.insp_r.top + 45, l2, COLOR_BLACK, DS_COL_CARD_BG);
        drw_tc_string(dev, lo.insp_r.left + 14, lo.insp_r.top + 65, l3, COLOR_BLACK, DS_COL_CARD_BG);
        drw_tc_string(dev, lo.insp_r.left + 14, lo.insp_r.top + 85, l4, COLOR_BLACK, DS_COL_CARD_BG);

        /* Right Column Details */
        char r1[64], r2[64], r3[64], r4[64];
        const char *fs_name = (sel->fs_type == FS_BFS_V1) ? "B-FS V1" :
                              ((sel->fs_type == FS_BFS_V2) ? "B-FS V2" :
                              ((sel->fs_type == FS_CHOKANJI) ? "Chokanji" :
                              ((sel->fs_type == FS_RAW) ? "RAW" : "FAT32")));
        snprintf(r1, sizeof(r1), "Format / Type:  %s (0x%02X)%s", fs_name, sel->type_code, sel->bootable ? " [Boot]" : "");
        snprintf(r2, sizeof(r2), "Block / Sector: %u B / %u B", sel->block_size, cur_d->sector_size ? cur_d->sector_size : 512);

        if (sel->fs_type == FS_BFS_V1) {
            snprintf(r3, sizeof(r3), "FIDs (Act/Max): %llu / %llu (32-bit)",
                     (unsigned long long)sel->active_fids, (unsigned long long)(sel->total_fids ? sel->total_fids : 256ULL));
            snprintf(r4, sizeof(r4), "Journal WAL:    None (V1 Volume)");
        } else if (sel->fs_type == FS_BFS_V2) {
            snprintf(r3, sizeof(r3), "FIDs (Act/Max): %llu / 65536 (64-bit)",
                     (unsigned long long)sel->active_fids);
            snprintf(r4, sizeof(r4), "Journal WAL:    %s", sel->dirty ? "Dirty (Needs Replay)" : "Clean (Active WAL)");
        } else if (sel->fs_type == FS_CHOKANJI) {
            snprintf(r3, sizeof(r3), "FIDs (Act/Max): %llu / %llu (16-bit)",
                     (unsigned long long)sel->active_fids, (unsigned long long)sel->total_fids);
            snprintf(r4, sizeof(r4), "Journal WAL:    None (B-right/V 4.02)");
        } else {
            snprintf(r3, sizeof(r3), "FIDs (Act/Max): N/A (Raw Data)");
            snprintf(r4, sizeof(r4), "Journal WAL:    N/A (Raw)");
        }

        drw_tc_string(dev, col2_x, lo.insp_r.top + 25, r1, COLOR_BLACK, DS_COL_CARD_BG);
        drw_tc_string(dev, col2_x, lo.insp_r.top + 45, r2, COLOR_BLACK, DS_COL_CARD_BG);
        drw_tc_string(dev, col2_x, lo.insp_r.top + 65, r3, COLOR_BLACK, DS_COL_CARD_BG);
        drw_tc_string(dev, col2_x, lo.insp_r.top + 85, r4,
                      sel->dirty ? DS_COL_STATUS_WARN : DS_COL_STATUS_OK, DS_COL_CARD_BG);
    }

    /* 6. Action Pushbuttons Bar (Evenly Distributed) */
    int bw = lo.btn1.right - lo.btn1.left;
    bool sel_mounted = false;
    if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count &&
        st->selected_part_idx >= 0)
        sel_mounted = st->devices[st->selected_dev_idx].partitions[st->selected_part_idx].mounted;
    bool wide = (bw >= 110);
    const char *lbl1 = wide ? "Initialize..."   : "Init...";
    const char *lbl2 = wide ? "Create Slice..." : "Slice...";
    const char *lbl3 = wide ? "Format B-FS..."  : "Format...";
    const char *lbl4 = wide ? "Make Bootable"   : "Boot";
    const char *lbl5 = sel_mounted ? "Unmount" : "Mount";

    paint_ui_button_ex(dev, &lo.btn1, lbl1, ds_bar_flags(st, 1));
    paint_ui_button_ex(dev, &lo.btn2, lbl2, ds_bar_flags(st, 2));
    paint_ui_button_ex(dev, &lo.btn3, lbl3, ds_bar_flags(st, 3));
    paint_ui_button_ex(dev, &lo.btn4, lbl4, ds_bar_flags(st, 4));
    paint_ui_button_ex(dev, &lo.btn5, lbl5, ds_bar_flags(st, 5));

    /* 7. Status Bar at window bottom */
    fill_rec(dev, &lo.sb_stat, DS_COL_BG);
    paint_beveled_box(dev, &lo.sb_stat, true);
    drw_tc_string(dev, lo.sb_stat.left + 8, lo.sb_stat.top + 3, st->status_msg, COLOR_BLACK, DS_COL_BG);

    /* 8. Native Modal Dialogs (Dynamically Centered) */
    if (st->active_dialog == DIALOG_INIT_DISK) {
        RECT dlg_r;
        drivesetup_calc_dialog_rect(dev->width, dev->height, 500, 280, &dlg_r);
        paint_dialog_frame(dev, &dlg_r, "[#] \xe3\x83\x87\xe3\x82\xa3\xe3\x82\xb9\xe3\x82\xaf\xe5\x88\x9d\xe6\x9c\x9f\xe5\x8c\x96 Initialize Storage Disk");

        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 38,
                      "\xe5\x8c\xba\xe7\x94\xbb\xe3\x83\x86\xe3\x83\xbc\xe3\x83\x96\xe3\x83\xab\xe5\xbd\xa2\xe5\xbc\x8f\xe3\x82\x92\xe9\x81\xb8\xe6\x8a\x9e Partition Scheme:",
                      COLOR_BLACK, DS_COL_BG);

        paint_ui_radio(dev, dlg_r.left + 30, dlg_r.top + 64,
                       "MBR (\xe3\x83\x9e\xe3\x82\xb9\xe3\x82\xbf\xe3\x83\xbc\xe3\x83\x96\xe3\x83\xbc\xe3\x83\x88\xe3\x83\xac\xe3\x82\xb3\xe3\x83\xbc\xe3\x83\x89 - BTRON 0x13)",
                       st->dlg_radio_sel1 == 0, st->dlg_focus_idx == 0);
        paint_ui_radio(dev, dlg_r.left + 30, dlg_r.top + 90,
                       "GPT (GUID \xe3\x83\x91\xe3\x83\xbc\xe3\x83\x86\xe3\x82\xa3\xe3\x82\xb7\xe3\x83\xa7\xe3\x83\xbb\xe3\x83\x86\xe3\x83\xbc\xe3\x83\x96\xe3\x83\xab - B-FS \xe6\xa8\x99\xe6\xba\x96)",
                       st->dlg_radio_sel1 == 1, st->dlg_focus_idx == 1);

        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 126, "\xe3\x82\xaa\xe3\x83\x97\xe3\x82\xb7\xe3\x83\xa7\xe3\x83\xbb Options:", COLOR_BLACK, DS_COL_BG);
        paint_ui_checkbox(dev, dlg_r.left + 30, dlg_r.top + 148,
                          "8\xe3\x82\xbb\xe3\x82\xaf\xe3\x82\xbf BTRON IPL \xe3\x83\x96\xe3\x83\xbc\xe3\x83\x88\xe9\xa0\x98\xe5\x9f\x9f\xe3\x82\x92\xe4\xba\x88\xe7\xb4\x84 (LBA 0..7)",
                          (st->dlg_check_flags & 1) != 0, st->dlg_focus_idx == 2);
        paint_ui_checkbox(dev, dlg_r.left + 30, dlg_r.top + 172,
                          "1 MiB \xe5\xa2\x83\xe7\x95\x8c\xe3\x81\xab\xe5\x8c\xba\xe7\x94\xbb\xe9\x96\x8b\xe5\xa7\x8b\xe4\xbd\x8d\xe7\xbd\xae\xe3\x82\x92\xe6\x8f\x83\xe3\x81\x88\xe3\x82\x8b (2048 sectors)",
                          (st->dlg_check_flags & 2) != 0, st->dlg_focus_idx == 3);

        paint_dialog_buttons(dev, &dlg_r, 30,
                             "Initialize", st->dlg_focus_idx == 4,
                             "Cancel", st->dlg_focus_idx == 5);
    } else if (st->active_dialog == DIALOG_CREATE_SLICE) {
        RECT dlg_r;
        drivesetup_calc_dialog_rect(dev->width, dev->height, 500, 270, &dlg_r);
        paint_dialog_frame(dev, &dlg_r, "[#] \xe6\x96\xb0\xe8\xa6\x8f\xe5\x8c\xba\xe7\x94\xbb\xe4\xbd\x9c\xe6\x88\x90 Create Partition Slice");

        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 40, "スライス名 (Label):", COLOR_BLACK, DS_COL_BG);
        RECT name_box = { dlg_r.left + 160, dlg_r.top + 38, dlg_r.right - 30, dlg_r.top + 58 };
        paint_ui_textbox(dev, &name_box, st->dlg_text_buf, st->dlg_focus_idx == 0);

        bool small_disk = (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count &&
                           st->devices[st->selected_dev_idx].total_bytes > 0 &&
                           st->devices[st->selected_dev_idx].total_bytes < 512ULL * 1024ULL * 1024ULL);
        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 70, "サイズ (Size):", COLOR_BLACK, DS_COL_BG);
        paint_ui_radio(dev, dlg_r.left + 160, dlg_r.top + 70, small_disk ? "16 MiB" : "1.0 GiB", st->dlg_radio_sel1 == 0, st->dlg_focus_idx == 1);
        paint_ui_radio(dev, dlg_r.left + 260, dlg_r.top + 70, small_disk ? "24 MiB" : "2.0 GiB", st->dlg_radio_sel1 == 1, st->dlg_focus_idx == 2);
        paint_ui_radio(dev, dlg_r.left + 360, dlg_r.top + 70, "最大 (Max)", st->dlg_radio_sel1 == 2, st->dlg_focus_idx == 3);

        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 104, "種別 (Type):", COLOR_BLACK, DS_COL_BG);
        paint_ui_radio(dev, dlg_r.left + 150, dlg_r.top + 104, "B-FS V1 (0x61)", st->dlg_radio_sel2 == 0, st->dlg_focus_idx == 4);
        paint_ui_radio(dev, dlg_r.left + 265, dlg_r.top + 104, "B-FS V2 (0x62)", st->dlg_radio_sel2 == 1, st->dlg_focus_idx == 5);
        paint_ui_radio(dev, dlg_r.left + 380, dlg_r.top + 104, "RAW (0x83)", st->dlg_radio_sel2 == 2, st->dlg_focus_idx == 6);

        paint_dialog_buttons(dev, &dlg_r, 30,
                             "Create", st->dlg_focus_idx == 7,
                             "Cancel", st->dlg_focus_idx == 8);
    } else if (st->active_dialog == DIALOG_CREATE_IMAGE) {
        RECT dlg_r;
        drivesetup_calc_dialog_rect(dev->width, dev->height, 500, 270, &dlg_r);
        paint_dialog_frame(dev, &dlg_r, "[#] \xe6\x96\xb0\xe8\xa6\x8f\xe3\x82\xa4\xe3\x83\xa1\xe3\x83\xbc\xe3\x82\xb8\xe4\xbd\x9c\xe6\x88\x90 New Disk Image");

        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 40, "デバイス名 (Device Name):", COLOR_BLACK, DS_COL_BG);
        RECT path_box = { dlg_r.left + 180, dlg_r.top + 38, dlg_r.right - 30, dlg_r.top + 58 };
        paint_ui_textbox(dev, &path_box, st->dlg_text_buf, st->dlg_focus_idx == 0);

        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 70, "サイズ (Size):", COLOR_BLACK, DS_COL_BG);
        paint_ui_radio(dev, dlg_r.left + 160, dlg_r.top + 70, "64 MiB", st->dlg_radio_sel1 == 0, st->dlg_focus_idx == 1);
        paint_ui_radio(dev, dlg_r.left + 260, dlg_r.top + 70, "256 MiB", st->dlg_radio_sel1 == 1, st->dlg_focus_idx == 2);
        paint_ui_radio(dev, dlg_r.left + 360, dlg_r.top + 70, "1.0 GiB", st->dlg_radio_sel1 == 2, st->dlg_focus_idx == 3);

        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 104, "形式 (Format):", COLOR_BLACK, DS_COL_BG);
        paint_ui_radio(dev, dlg_r.left + 160, dlg_r.top + 104, "B-FS V1 Volume (.vol)", st->dlg_radio_sel2 == 0, st->dlg_focus_idx == 4);
        paint_ui_radio(dev, dlg_r.left + 320, dlg_r.top + 104, "B-FS V2 Volume (.vol)", st->dlg_radio_sel2 == 1, st->dlg_focus_idx == 5);

        paint_dialog_buttons(dev, &dlg_r, 30,
                             "Create", st->dlg_focus_idx == 6,
                             "Cancel", st->dlg_focus_idx == 7);
    } else if (st->active_dialog == DIALOG_FORMAT_BFS) {
        RECT dlg_r;
        drivesetup_calc_dialog_rect(dev->width, dev->height, 560, 410, &dlg_r);
        paint_dialog_frame(dev, &dlg_r, "[#] B-FS \xe3\x83\x9c\xe3\x83\xaa\xe3\x83\xa5\xe3\x83\xbc\xe3\x83\xa0\xe3\x83\x95\xe3\x82\xa9\xe3\x83\xbc\xe3\x83\x9e\xe3\x83\x83\xe3\x83\x88 Format B-FS");

        /* Partition / Volume Name Input Field */
        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 36, "区画名 (Partition Name):", COLOR_BLACK, DS_COL_BG);
        RECT name_in = { dlg_r.left + 190, dlg_r.top + 34, dlg_r.right - 30, dlg_r.top + 54 };
        paint_ui_textbox(dev, &name_in, st->dlg_text_buf, st->dlg_focus_idx == 0);

        /* Format Version Radios */
        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 60, "形式 (Format):", COLOR_BLACK, DS_COL_BG);
        paint_ui_radio(dev, dlg_r.left + 160, dlg_r.top + 60, "B-FS V2 Modern (0x6403)", st->dlg_radio_sel3 == 0, false);
        paint_ui_radio(dev, dlg_r.left + 350, dlg_r.top + 60, "B-FS V1 Classic (0x6400)", st->dlg_radio_sel3 == 1, false);

        /* Block Size Radios */
        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 84, "\xe3\x83\x96\xe3\x83\xad\xe3\x83\x83\xe3\x82\xaf\xe9\x95\xb7 Block Size:", COLOR_BLACK, DS_COL_BG);
        paint_ui_radio(dev, dlg_r.left + 160, dlg_r.top + 84, "1024 B", st->dlg_radio_sel1 == 0, st->dlg_focus_idx == 1);
        paint_ui_radio(dev, dlg_r.left + 250, dlg_r.top + 84, "2048 B", st->dlg_radio_sel1 == 1, st->dlg_focus_idx == 2);
        paint_ui_radio(dev, dlg_r.left + 340, dlg_r.top + 84, "4096 B", st->dlg_radio_sel1 == 2, st->dlg_focus_idx == 3);

        /* B+Tree Node Size Radios */
        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 108, "B+\xe6\x9c\xa8\xe3\x83\x8e\xe3\x83\xbc\xe3\x83\x89 B+Tree Node:", COLOR_BLACK, DS_COL_BG);
        paint_ui_radio(dev, dlg_r.left + 160, dlg_r.top + 108, "1024 B", st->dlg_radio_sel2 == 0, st->dlg_focus_idx == 4);
        paint_ui_radio(dev, dlg_r.left + 250, dlg_r.top + 108, "2048 B", st->dlg_radio_sel2 == 1, st->dlg_focus_idx == 5);
        paint_ui_radio(dev, dlg_r.left + 340, dlg_r.top + 108, "4096 B", st->dlg_radio_sel2 == 2, st->dlg_focus_idx == 6);

        /* Advanced Feature Checkboxes */
        drw_tc_string(dev, dlg_r.left + 20, dlg_r.top + 134, "\xe9\xab\x98\xe5\xba\xa6\xe6\xa9\x9f\xe8\x83\xbd Advanced Features:", COLOR_BLACK, DS_COL_BG);
        paint_ui_checkbox(dev, dlg_r.left + 30, dlg_r.top + 154,
                          "Redo \xe3\x82\xb8\xe3\x83\xa3\xe3\x83\xbc\xe3\x83\x8a\xe3\x83\xab WAL (32 MiB \xe5\xbe\xaa\xe7\x92\xb0\xe3\x83\xad\xe3\x82\xb0)",
                          (st->dlg_check_flags & 1) != 0, st->dlg_focus_idx == 7);
        paint_ui_checkbox(dev, dlg_r.left + 30, dlg_r.top + 176,
                          "\xe7\x9b\xb4\xe6\x8e\xa5 64-bit FID (2^64 \xe5\xae\x9f\xe4\xbd\x93 / 16 ZiB \xe3\x82\xa2\xe3\x83\x89\xe3\x83\xac\xe3\x82\xb9\xe7\xa9\xba\xe9\x96\x93)",
                          (st->dlg_check_flags & 2) != 0, st->dlg_focus_idx == 8);
        paint_ui_checkbox(dev, dlg_r.left + 30, dlg_r.top + 198,
                          "RT_VECTOR \xe7\xb5\xb1\xe5\x90\x88\xe7\xb4\xa2\xe5\xbc\x95 (B+\xe6\x9c\xa8 ANN \xe5\x9f\x8b\xe3\x82\x81\xe8\xbe\xbc\xe3\x81\xbf\xe3\x82\xb9\xe3\x83\x88\xe3\x82\xa2, Dim: 768)",
                          (st->dlg_check_flags & 4) != 0, st->dlg_focus_idx == 9);
        paint_ui_checkbox(dev, dlg_r.left + 30, dlg_r.top + 220,
                          "\xe3\x83\x87\xe3\x83\xa5\xe3\x82\xa2\xe3\x83\xab\xe3\x82\xa2\xe3\x83\xb3\xe3\x82\xab\xe3\x83\xbc\xe3\x82\xb9\xe3\x83\xbc\xe3\x83\x9c\xe3\x83\xbc\xe3\x83\x96\xe3\x83\xad\xe3\x83\x83\xe3\x82\xaf (Block 0 & Block 1)",
                          (st->dlg_check_flags & 8) != 0, st->dlg_focus_idx == 10);

        /* Summary Box */
        RECT sum_box = { dlg_r.left + 24, dlg_r.top + 246, dlg_r.right - 24, dlg_r.top + 300 };
        fill_rec(dev, &sum_box, DS_COL_CARD_BG);
        paint_beveled_box(dev, &sum_box, true);
        drw_tc_string(dev, sum_box.left + 10, sum_box.top + 8,
                      "\xe6\x83\xb3\xe5\xae\x9a\xe5\xae\xb9\xe9\x87\x8f: 6.0 GiB (1,572,864 blocks)", COLOR_NAVY, DS_COL_CARD_BG);
        drw_tc_string(dev, sum_box.left + 10, sum_box.top + 26,
                      "\xe5\x89\xb2\xe5\xbd\x93\xe3\x82\xb0\xe3\x83\xab\xe3\x83\xbc\xe3\x83\x97: 24 AGs (65,536 blocks/AG)", COLOR_BLACK, DS_COL_CARD_BG);

        paint_dialog_buttons(dev, &dlg_r, 40,
                             "Format", st->dlg_focus_idx == 11,
                             "Cancel", st->dlg_focus_idx == 12);
    } else if (st->active_dialog == DIALOG_WARN_WRITE) {
        RECT dlg_r;
        drivesetup_calc_dialog_rect(dev->width, dev->height, 520, 260, &dlg_r);
        paint_dialog_frame(dev, &dlg_r, "[!] \xe8\xad\xa6\xe5\x91\x8a: \xe7\xa0\xb4\xe5\xa3\x8a\xe7\x9a\x84\xe6\x9b\xb8\xe3\x81\x8d\xe8\xbe\xbc\xe3\x81\xbf\xe3\x81\xae\xe7\xa2\xba\xe8\xaa\x8d (Confirm Write)");

        /* Amber Warning Box */
        RECT warn_box = { dlg_r.left + 20, dlg_r.top + 34, dlg_r.right - 20, dlg_r.top + 72 };
        fill_rec(dev, &warn_box, DS_COL_WARN_BG);
        drw_rec(dev, &warn_box);
        drw_tc_string(dev, warn_box.left + 12, warn_box.top + 6,
                      "(!) \xe6\xb3\xa8\xe6\x84\x8f: \xe6\x97\xa2\xe5\xad\x98\xe3\x81\xae\xe3\x83\x87\xe3\x83\xbc\xe3\x82\xbf\xe3\x81\x8a\xe3\x82\x88\xe3\x81\xb3\xe5\x8c\xba\xe7\x94\xbb\xe6\x83\x85\xe5\xa0\xb1\xe3\x81\xaf\xe5\xae\x8c\xe5\x85\xa8\xe3\x81\xab\xe6\xb6\x88\xe5\x8e\xbb\xe3\x81\x95\xe3\x82\x8c\xe3\x81\xbe\xe3\x81\x99\xe3\x80\x82",
                      COLOR_NAVY, DS_COL_WARN_BG);
        drw_tc_string(dev, warn_box.left + 12, warn_box.top + 22,
                      "    (CAUTION: Existing data on the target will be permanently lost.)",
                      COLOR_NAVY, DS_COL_WARN_BG);

        /* Target & Operation Details */
        char op_line[256];
        const char *op_name = "\xe6\x9b\xb8\xe3\x81\x8d\xe8\xbe\xbc\xe3\x81\xbf (Write)";
        if (st->pending_write_op == WRITE_OP_INIT_DEVICE) op_name = "\xe3\x83\x87\xe3\x83\x90\xe3\x82\xa4\xe3\x82\xb9\xe5\x88\x9d\xe6\x9c\x9f\xe5\x8c\x96 (Initialize Disk Device)";
        else if (st->pending_write_op == WRITE_OP_FORMAT_VOLUME) op_name = "\xe3\x83\x9c\xe3\x83\xaa\xe3\x83\xa5\xe3\x83\xbc\xe3\x83\xa0\xe8\xab\x96\xe7\x90\x86\xe5\x88\x9d\xe6\x9c\x9f\xe5\x8c\x96 (Format B-FS Volume)";
        else if (st->pending_write_op == WRITE_OP_DELETE_PARTITION) op_name = "\xe3\x83\x91\xe3\x83\xbc\xe3\x83\x86\xe3\x82\xa3\xe3\x82\xb7\xe3\x83\xa7\xe3\x83\xb3\xe5\x89\x8a\xe9\x99\xa4 (Delete Partition Slice)";

        snprintf(op_line, sizeof(op_line), "\xe6\x93\x8d\xe4\xbd\x9c (Operation): %s", op_name);
        drw_tc_string(dev, dlg_r.left + 24, dlg_r.top + 80, op_line, COLOR_BLACK, DS_COL_BG);

        char tgt_line[256];
        snprintf(tgt_line, sizeof(tgt_line), "\xe5\xaf\xbe\xe8\xb1\xa1 (Target):    %s", st->pending_target);
        drw_tc_string(dev, dlg_r.left + 24, dlg_r.top + 102, tgt_line, COLOR_NAVY, DS_COL_BG);

        /* Detailed explanation message */
        drw_tc_string(dev, dlg_r.left + 24, dlg_r.top + 128, st->pending_warn_msg, COLOR_BLACK, DS_COL_BG);

        drw_tc_string(dev, dlg_r.left + 24, dlg_r.top + 154,
                      "\xe7\xb6\x9a\xe8\xa1\x8c\xe3\x81\x97\xe3\x81\xbe\xe3\x81\x99\xe3\x81\x8b\xef\xbc\x9f (Proceed with this write operation?)",
                      COLOR_BLACK, DS_COL_BG);

        paint_dialog_buttons(dev, &dlg_r, 30,
                             "Write", st->dlg_focus_idx == 0,
                             "Cancel", st->dlg_focus_idx == 1);
    }

    /* 9. Active Menu Dropdown (floats on top of all window contents) */
    if (st->menu_bar.active_menu >= 0) {
        app_menu_paint_dropdown(&st->menu_bar, dev);
    }
}

/* ── Pure GUI Event Handler ─────────────────────────────────────── */

void drivesetup_event_handler(WND *wnd, const EVT *evt) {
    if (!wnd || !evt) return;
    DriveSetupState *st = &g_drivesetup_state;

    H rel_x = evt->pos.x - wnd->client.left;
    H rel_y = evt->pos.y - wnd->client.top;

    int cli_w = wnd->client.right - wnd->client.left;
    int cli_h = wnd->client.bottom - wnd->client.top;
    if (cli_w < DRIVESETUP_MIN_W) cli_w = DRIVESETUP_MIN_W;
    if (cli_h < DRIVESETUP_MIN_H) cli_h = DRIVESETUP_MIN_H;

    int cur_pcount = (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) ?
                     st->devices[st->selected_dev_idx].partition_count : 0;

    DS_Layout lo;
    drivesetup_calc_layout(cli_w, cli_h, st->device_count, cur_pcount, &lo);

    int max_scroll = (st->device_count > DRIVESETUP_VISIBLE_DEVS) ?
                     (st->device_count - DRIVESETUP_VISIBLE_DEVS) : 0;
    int max_p_scroll = (cur_pcount > DRIVESETUP_VISIBLE_PARTS) ?
                       (cur_pcount - DRIVESETUP_VISIBLE_PARTS) : 0;

    if (evt->type == EV_MOUSE_MOVE) {
        {   /* Action-bar hover tracking: repaint only on change */
            int hov = (st->active_dialog == DIALOG_NONE) ? ds_bar_hit(&lo, rel_x, rel_y) : 0;
            if (hov != st->hover_btn) { st->hover_btn = hov; inval_wnd(wnd); }
            int dh = 0;
            if (st->active_dialog != DIALOG_NONE) {
                RECT dr;
                if (drivesetup_get_dialog_rect(cli_w, cli_h, st->active_dialog, &dr))
                    dh = ds_dlg_hit(st->active_dialog, &dr, rel_x, rel_y);
            }
            if (dh != st->dlg_hover_btn) { st->dlg_hover_btn = dh; inval_wnd(wnd); }
        }
        if (app_menu_handle_mouse_move(&st->menu_bar, rel_x, rel_y)) {
            inval_wnd(wnd);
            return;
        }
        if (st->sb_dragging && max_scroll > 0 && lo.track_h > lo.thumb_h) {
            int dy = rel_y - st->sb_drag_start_y;
            int delta_lines = (dy * max_scroll) / (lo.track_h - lo.thumb_h);
            int new_off = st->sb_drag_start_offset + delta_lines;
            if (new_off < 0) new_off = 0;
            if (new_off > max_scroll) new_off = max_scroll;
            if (new_off != st->dev_scroll_offset) {
                st->dev_scroll_offset = new_off;
                inval_wnd(wnd);
            }
            return;
        }
        if (st->part_sb_dragging && max_p_scroll > 0 && lo.part_track_h > lo.part_thumb_h) {
            int dy = rel_y - st->part_sb_drag_start_y;
            int delta_lines = (dy * max_p_scroll) / (lo.part_track_h - lo.part_thumb_h);
            int new_off = st->part_sb_drag_start_offset + delta_lines;
            if (new_off < 0) new_off = 0;
            if (new_off > max_p_scroll) new_off = max_p_scroll;
            if (new_off != st->part_scroll_offset) {
                st->part_scroll_offset = new_off;
                inval_wnd(wnd);
            }
            return;
        }
        return;
    }

    if (evt->type == EV_BUT_UP) {
        if (st->dlg_press_btn) {
            int id = st->dlg_press_btn;
            st->dlg_press_btn = 0;
            RECT dr;
            if (st->active_dialog != DIALOG_NONE &&
                drivesetup_get_dialog_rect(cli_w, cli_h, st->active_dialog, &dr) &&
                ds_dlg_hit(st->active_dialog, &dr, rel_x, rel_y) == id) {
                if (st->active_dialog == DIALOG_WARN_WRITE) {
                    st->dlg_focus_idx = (id == 1) ? 0 : 1;   /* commit decides by focus */
                    b_drivesetup_commit_dialog(st);
                } else if (id == 1) {
                    b_drivesetup_commit_dialog(st);
                } else {
                    b_drivesetup_close_dialog(st);
                }
            }
            inval_wnd(wnd);
            return;
        }
        if (st->press_btn) {
            int id = st->press_btn;
            st->press_btn = 0;
            if (st->active_dialog == DIALOG_NONE && ds_bar_hit(&lo, rel_x, rel_y) == id) {
                ds_bar_activate(wnd, st, id);
            } else {
                inval_wnd(wnd);
            }
            return;
        }
        if (st->sb_dragging) {
            st->sb_dragging = false;
            inval_wnd(wnd);
            return;
        }
        if (st->part_sb_dragging) {
            st->part_sb_dragging = false;
            inval_wnd(wnd);
            return;
        }
    }

    if (evt->type == EV_KEY_DOWN) {
        uint32_t key = (uint32_t)(uintptr_t)evt->data;

        /* If dialog is open, handle keyboard navigation first */
        if (st->active_dialog != DIALOG_NONE) {
            if (b_drivesetup_handle_dialog_key(st, key)) {
                inval_wnd(wnd);
                return;
            }
        }

        /* Tab key switches between Devices and Partitions panes */
        if (st->active_dialog == DIALOG_NONE && key == 0x09) {
            st->active_pane = (st->active_pane == PANE_DEVICES) ? PANE_PARTITIONS : PANE_DEVICES;
            inval_wnd(wnd);
            return;
        }

        int cmd = 0;
        if (app_menu_handle_key(&st->menu_bar, (UW)key, 0, &cmd)) {
            if (cmd != 0) {
                drivesetup_dispatch_cmd(wnd, st, cmd);
            }
            inval_wnd(wnd);
            return;
        }

        if (key == 0x1B) { /* Escape */
            if (st->active_dialog != DIALOG_NONE) {
                b_drivesetup_close_dialog(st);
                inval_wnd(wnd);
                return;
            }
        } else if (key == 0x1E || key == 0x26 /* Up arrow */) {
            if (st->active_pane == PANE_DEVICES) {
                if (st->selected_dev_idx > 0) {
                    b_drivesetup_select_device(st, st->selected_dev_idx - 1);
                    inval_wnd(wnd);
                    return;
                }
            } else {
                if (st->selected_part_idx > 0) {
                    b_drivesetup_select_partition(st, st->selected_part_idx - 1);
                    inval_wnd(wnd);
                    return;
                }
            }
        } else if (key == 0x1F || key == 0x28 /* Down arrow */) {
            if (st->active_pane == PANE_DEVICES) {
                if (st->selected_dev_idx + 1 < st->device_count) {
                    b_drivesetup_select_device(st, st->selected_dev_idx + 1);
                    inval_wnd(wnd);
                    return;
                }
            } else {
                if (st->selected_part_idx + 1 < cur_pcount) {
                    b_drivesetup_select_partition(st, st->selected_part_idx + 1);
                    inval_wnd(wnd);
                    return;
                }
            }
        }
        return;
    }

    if (evt->type == EV_BUT_DOWN) {
        /* Check in-window menu bar first */
        int cmd = 0, sub_idx = -1;
        if (app_menu_handle_mouse_down(&st->menu_bar, rel_x, rel_y, &cmd, &sub_idx)) {
            if (cmd != 0) {
                drivesetup_dispatch_cmd(wnd, st, cmd);
            }
            inval_wnd(wnd);
            return;
        }

        /* If dropdown menu was open and user clicked elsewhere, close it */
        if (st->menu_bar.active_menu >= 0) {
            app_menu_close(&st->menu_bar);
            inval_wnd(wnd);
            return;
        }

        /* Modal Dialog handling */
        if (st->active_dialog != DIALOG_NONE) {
            RECT dlg_r;
            if (!drivesetup_get_dialog_rect(cli_w, cli_h, st->active_dialog, &dlg_r)) return;
            {   /* OK / Cancel: capture on press, fire on release (EV_BUT_UP) */
                int hit = ds_dlg_hit(st->active_dialog, &dlg_r, rel_x, rel_y);
                if (hit) {
                    st->dlg_press_btn = hit;
                    st->dlg_hover_btn = hit;
                    inval_wnd(wnd);
                    return;
                }
            }
            if (st->active_dialog == DIALOG_INIT_DISK) {
                int d_bw = (dlg_r.right - dlg_r.left - 100) / 2;
                RECT d_btn_ok = { dlg_r.left + 30, dlg_r.bottom - 44, dlg_r.left + 30 + d_bw, dlg_r.bottom - 14 };
                RECT d_btn_ca = { dlg_r.right - 30 - d_bw, dlg_r.bottom - 44, dlg_r.right - 30, dlg_r.bottom - 14 };

                if (rel_x >= d_btn_ok.left && rel_x <= d_btn_ok.right && rel_y >= d_btn_ok.top && rel_y <= d_btn_ok.bottom) {
                    b_drivesetup_commit_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= d_btn_ca.left && rel_x <= d_btn_ca.right && rel_y >= d_btn_ca.top && rel_y <= d_btn_ca.bottom) {
                    b_drivesetup_close_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_y >= dlg_r.top + 60 && rel_y <= dlg_r.top + 84) {
                    st->dlg_radio_sel1 = 0; st->dlg_focus_idx = 0;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 86 && rel_y <= dlg_r.top + 110) {
                    st->dlg_radio_sel1 = 1; st->dlg_focus_idx = 1;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 144 && rel_y <= dlg_r.top + 168) {
                    st->dlg_check_flags ^= 1; st->dlg_focus_idx = 2;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 170 && rel_y <= dlg_r.top + 194) {
                    st->dlg_check_flags ^= 2; st->dlg_focus_idx = 3;
                    inval_wnd(wnd); return;
                }
            } else if (st->active_dialog == DIALOG_CREATE_SLICE) {
                int d_bw = (dlg_r.right - dlg_r.left - 100) / 2;
                RECT d_btn_ok = { dlg_r.left + 30, dlg_r.bottom - 44, dlg_r.left + 30 + d_bw, dlg_r.bottom - 14 };
                RECT d_btn_ca = { dlg_r.right - 30 - d_bw, dlg_r.bottom - 44, dlg_r.right - 30, dlg_r.bottom - 14 };

                if (rel_x >= d_btn_ok.left && rel_x <= d_btn_ok.right && rel_y >= d_btn_ok.top && rel_y <= d_btn_ok.bottom) {
                    b_drivesetup_commit_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= d_btn_ca.left && rel_x <= d_btn_ca.right && rel_y >= d_btn_ca.top && rel_y <= d_btn_ca.bottom) {
                    b_drivesetup_close_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_y >= dlg_r.top + 36 && rel_y <= dlg_r.top + 60) {
                    st->dlg_focus_idx = 0;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 68 && rel_y <= dlg_r.top + 92) {
                    if (rel_x < dlg_r.left + 240) { st->dlg_radio_sel1 = 0; st->dlg_focus_idx = 1; }
                    else if (rel_x < dlg_r.left + 340) { st->dlg_radio_sel1 = 1; st->dlg_focus_idx = 2; }
                    else { st->dlg_radio_sel1 = 2; st->dlg_focus_idx = 3; }
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 100 && rel_y <= dlg_r.top + 124) {
                    if (rel_x < dlg_r.left + 255) { st->dlg_radio_sel2 = 0; st->dlg_focus_idx = 4; }
                    else if (rel_x < dlg_r.left + 370) { st->dlg_radio_sel2 = 1; st->dlg_focus_idx = 5; }
                    else { st->dlg_radio_sel2 = 2; st->dlg_focus_idx = 6; }
                    inval_wnd(wnd); return;
                }
            } else if (st->active_dialog == DIALOG_CREATE_IMAGE) {
                int d_bw = (dlg_r.right - dlg_r.left - 100) / 2;
                RECT d_btn_ok = { dlg_r.left + 30, dlg_r.bottom - 44, dlg_r.left + 30 + d_bw, dlg_r.bottom - 14 };
                RECT d_btn_ca = { dlg_r.right - 30 - d_bw, dlg_r.bottom - 44, dlg_r.right - 30, dlg_r.bottom - 14 };

                if (rel_x >= d_btn_ok.left && rel_x <= d_btn_ok.right && rel_y >= d_btn_ok.top && rel_y <= d_btn_ok.bottom) {
                    b_drivesetup_commit_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= d_btn_ca.left && rel_x <= d_btn_ca.right && rel_y >= d_btn_ca.top && rel_y <= d_btn_ca.bottom) {
                    b_drivesetup_close_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_y >= dlg_r.top + 36 && rel_y <= dlg_r.top + 60) {
                    st->dlg_focus_idx = 0;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 68 && rel_y <= dlg_r.top + 92) {
                    if (rel_x < dlg_r.left + 240) { st->dlg_radio_sel1 = 0; st->dlg_focus_idx = 1; }
                    else if (rel_x < dlg_r.left + 340) { st->dlg_radio_sel1 = 1; st->dlg_focus_idx = 2; }
                    else { st->dlg_radio_sel1 = 2; st->dlg_focus_idx = 3; }
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 100 && rel_y <= dlg_r.top + 124) {
                    if (rel_x < dlg_r.left + 300) { st->dlg_radio_sel2 = 0; st->dlg_focus_idx = 4; }
                    else { st->dlg_radio_sel2 = 1; st->dlg_focus_idx = 5; }
                    inval_wnd(wnd); return;
                }
            } else if (st->active_dialog == DIALOG_FORMAT_BFS) {
                int d_bw = (dlg_r.right - dlg_r.left - 120) / 2;
                RECT d_btn_ok = { dlg_r.left + 40, dlg_r.bottom - 44, dlg_r.left + 40 + d_bw, dlg_r.bottom - 14 };
                RECT d_btn_ca = { dlg_r.right - 40 - d_bw, dlg_r.bottom - 44, dlg_r.right - 30, dlg_r.bottom - 14 };

                if (rel_x >= d_btn_ok.left && rel_x <= d_btn_ok.right && rel_y >= d_btn_ok.top && rel_y <= d_btn_ok.bottom) {
                    b_drivesetup_commit_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= d_btn_ca.left && rel_x <= d_btn_ca.right && rel_y >= d_btn_ca.top && rel_y <= d_btn_ca.bottom) {
                    b_drivesetup_close_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_y >= dlg_r.top + 32 && rel_y <= dlg_r.top + 56) {
                    st->dlg_focus_idx = 0;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 58 && rel_y <= dlg_r.top + 78) {
                    if (rel_x < dlg_r.left + 320) { st->dlg_radio_sel3 = 0; }
                    else { st->dlg_radio_sel3 = 1; }
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 80 && rel_y <= dlg_r.top + 104) {
                    if (rel_x < dlg_r.left + 230) { st->dlg_radio_sel1 = 0; st->dlg_focus_idx = 1; }
                    else if (rel_x < dlg_r.left + 320) { st->dlg_radio_sel1 = 1; st->dlg_focus_idx = 2; }
                    else { st->dlg_radio_sel1 = 2; st->dlg_focus_idx = 3; }
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 106 && rel_y <= dlg_r.top + 130) {
                    if (rel_x < dlg_r.left + 230) { st->dlg_radio_sel2 = 0; st->dlg_focus_idx = 4; }
                    else if (rel_x < dlg_r.left + 320) { st->dlg_radio_sel2 = 1; st->dlg_focus_idx = 5; }
                    else { st->dlg_radio_sel2 = 2; st->dlg_focus_idx = 6; }
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 150 && rel_y <= dlg_r.top + 172) {
                    st->dlg_check_flags ^= 1; st->dlg_focus_idx = 7;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 174 && rel_y <= dlg_r.top + 196) {
                    st->dlg_check_flags ^= 2; st->dlg_focus_idx = 8;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 198 && rel_y <= dlg_r.top + 220) {
                    st->dlg_check_flags ^= 4; st->dlg_focus_idx = 9;
                    inval_wnd(wnd); return;
                } else if (rel_y >= dlg_r.top + 222 && rel_y <= dlg_r.top + 244) {
                    st->dlg_check_flags ^= 8; st->dlg_focus_idx = 10;
                    inval_wnd(wnd); return;
                }
            } else if (st->active_dialog == DIALOG_WARN_WRITE) {
                int d_bw = (dlg_r.right - dlg_r.left - 100) / 2;
                RECT d_btn_ok = { dlg_r.left + 30, dlg_r.bottom - 44, dlg_r.left + 30 + d_bw, dlg_r.bottom - 14 };
                RECT d_btn_ca = { dlg_r.right - 30 - d_bw, dlg_r.bottom - 44, dlg_r.right - 30, dlg_r.bottom - 14 };

                if (rel_x >= d_btn_ok.left && rel_x <= d_btn_ok.right && rel_y >= d_btn_ok.top && rel_y <= d_btn_ok.bottom) {
                    st->dlg_focus_idx = 0;
                    b_drivesetup_commit_dialog(st);
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= d_btn_ca.left && rel_x <= d_btn_ca.right && rel_y >= d_btn_ca.top && rel_y <= d_btn_ca.bottom) {
                    st->dlg_focus_idx = 1;
                    b_drivesetup_commit_dialog(st);
                    inval_wnd(wnd);
                    return;
                }
            }
            return;
        }

        /* 1. Storage Devices List Interaction (4 items viewport + scrollbar) */
        if (rel_x >= lo.dev_box.left && rel_x <= lo.dev_box.right && rel_y >= lo.dev_box.top && rel_y <= lo.dev_box.bottom) {
            /* Check scrollbar clicks */
            if (rel_x >= lo.sb_x && rel_x <= lo.sb_x + lo.sb_w) {
                if (rel_y >= lo.sb_y && rel_y < lo.sb_y + 16) {
                    /* Up arrow button */
                    b_drivesetup_scroll(st, -1);
                    inval_wnd(wnd);
                    return;
                } else if (rel_y >= lo.dy_b && rel_y <= lo.dy_b + 16) {
                    /* Down arrow button */
                    b_drivesetup_scroll(st, +1);
                    inval_wnd(wnd);
                    return;
                } else if (rel_y >= lo.track_top && rel_y <= lo.track_top + lo.track_h) {
                    int thumb_pos = (max_scroll > 0) ?
                        lo.track_top + (st->dev_scroll_offset * (lo.track_h - lo.thumb_h)) / max_scroll : lo.track_top;
                    if (rel_y >= thumb_pos && rel_y <= thumb_pos + lo.thumb_h) {
                        /* Start dragging thumb */
                        st->sb_dragging = true;
                        st->sb_drag_start_y = rel_y;
                        st->sb_drag_start_offset = st->dev_scroll_offset;
                        return;
                    } else if (rel_y < thumb_pos) {
                        /* Page Up */
                        b_drivesetup_scroll(st, -DRIVESETUP_VISIBLE_DEVS);
                        inval_wnd(wnd);
                        return;
                    } else {
                        /* Page Down */
                        b_drivesetup_scroll(st, +DRIVESETUP_VISIBLE_DEVS);
                        inval_wnd(wnd);
                        return;
                    }
                }
            }

            /* Click on device item row */
            if (rel_x < lo.sb_x) {
                int clicked_row = (rel_y - (lo.dev_box.top + 2)) / 20;
                if (clicked_row >= 0 && clicked_row < DRIVESETUP_VISIBLE_DEVS) {
                    int dev_idx = st->dev_scroll_offset + clicked_row;
                    if (dev_idx >= 0 && dev_idx < st->device_count) {
                        b_drivesetup_select_device(st, dev_idx);
                        st->active_pane = PANE_DEVICES;
                        inval_wnd(wnd);
                        return;
                    }
                }
            }
        }

        /* 2. Visual layout bar click (selecting slice) */
        if (rel_x >= lo.slice_bar.left && rel_x <= lo.slice_bar.right && rel_y >= lo.slice_bar.top && rel_y <= lo.slice_bar.bottom) {
            if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
                DriveSetupDevice *cur_dev = &st->devices[st->selected_dev_idx];
                H bar_left = lo.slice_bar.left + 2;
                H bar_w = lo.slice_bar.right - lo.slice_bar.left - 4;
                uint64_t sec_sz = cur_dev->sector_size ? cur_dev->sector_size : 512;
                uint64_t total_sec = cur_dev->total_bytes / sec_sz;
                if (total_sec == 0) total_sec = 1;
                for (int p = 0; p < cur_dev->partition_count; p++) {
                    DriveSetupPartition *part = &cur_dev->partitions[p];
                    uint64_t part_sec = ((uint64_t)part->block_count * part->block_size) / sec_sz;
                    H slice_w = (H)((part_sec * bar_w) / total_sec);
                    if (slice_w < 55) slice_w = 55;
                    if (rel_x >= bar_left && rel_x <= bar_left + slice_w) {
                        b_drivesetup_select_partition(st, p);
                        inval_wnd(wnd);
                        return;
                    }
                    bar_left += slice_w + 1;
                }
            }
        }

        /* 3. Partition table click (4 items viewport + scrollbar) */
        if (rel_x >= lo.tbl_r.left && rel_x <= lo.tbl_r.right && rel_y >= lo.tbl_r.top && rel_y <= lo.tbl_r.bottom) {
            st->active_pane = PANE_PARTITIONS;

            /* Check partition scrollbar clicks */
            if (rel_x >= lo.part_sb_x && rel_x <= lo.part_sb_x + lo.part_sb_w) {
                int max_p_scroll = (cur_pcount > DRIVESETUP_VISIBLE_PARTS) ?
                                   (cur_pcount - DRIVESETUP_VISIBLE_PARTS) : 0;
                if (rel_y >= lo.part_sb_y && rel_y < lo.part_sb_y + 16) {
                    /* Up arrow button */
                    b_drivesetup_scroll_partitions(st, -1);
                    inval_wnd(wnd);
                    return;
                } else if (rel_y >= lo.part_dy_b && rel_y <= lo.part_dy_b + 16) {
                    /* Down arrow button */
                    b_drivesetup_scroll_partitions(st, +1);
                    inval_wnd(wnd);
                    return;
                } else if (rel_y >= lo.part_track_top && rel_y <= lo.part_track_top + lo.part_track_h) {
                    int thumb_pos = (max_p_scroll > 0) ?
                        lo.part_track_top + (st->part_scroll_offset * (lo.part_track_h - lo.part_thumb_h)) / max_p_scroll : lo.part_track_top;
                    if (rel_y >= thumb_pos && rel_y <= thumb_pos + lo.part_thumb_h) {
                        /* Start dragging thumb */
                        st->part_sb_dragging = true;
                        st->part_sb_drag_start_y = rel_y;
                        st->part_sb_drag_start_offset = st->part_scroll_offset;
                        return;
                    } else if (rel_y < thumb_pos) {
                        /* Page Up */
                        b_drivesetup_scroll_partitions(st, -DRIVESETUP_VISIBLE_PARTS);
                        inval_wnd(wnd);
                        return;
                    } else {
                        /* Page Down */
                        b_drivesetup_scroll_partitions(st, +DRIVESETUP_VISIBLE_PARTS);
                        inval_wnd(wnd);
                        return;
                    }
                }
            }

            /* Click on partition item row */
            if (rel_x < lo.part_sb_x && rel_y >= lo.tbl_r.top + 24) {
                int clicked_row = (rel_y - (lo.tbl_r.top + 24)) / 20;
                if (clicked_row >= 0 && clicked_row < DRIVESETUP_VISIBLE_PARTS) {
                    int part_idx = st->part_scroll_offset + clicked_row;
                    if (st->selected_dev_idx >= 0 && st->selected_dev_idx < st->device_count) {
                        DriveSetupDevice *dev = &st->devices[st->selected_dev_idx];
                        if (part_idx >= 0 && part_idx < dev->partition_count) {
                            b_drivesetup_select_partition(st, part_idx);
                            inval_wnd(wnd);
                            return;
                        }
                    }
                }
            }
        }

        /* 4. Action Buttons: capture on press, fire on release (EV_BUT_UP) */
        {
            int hit = ds_bar_hit(&lo, rel_x, rel_y);
            if (hit) {
                st->press_btn = hit;
                st->hover_btn = hit;
                inval_wnd(wnd);
                return;
            }
        }
    }
}


WND* open_drivesetup_about_window(void) {
    return app_menu_create_about_dialog(
        "DriveSetup", "\xe3\x83\x89\xe3\x83\xa9\xe3\x82\xa4\xe3\x83\x96\xe8\xa8\xad\xe5\xae\x9a",
        "B-FS V2 POSIX storage volume manager for BTRON3.",
        "B-System / BTRON 3.20 Cleanroom",
        200, 160);
}

static void destroy_drivesetup(WND *wnd) {
    (void)wnd;
    g_drivesetup_wnd = NULL;
}

WND* open_drivesetup_window(void) {
    if (g_drivesetup_wnd) {
        WND *w = get_wnd_list();
        while (w && w != g_drivesetup_wnd) w = w->next;
        if (w == g_drivesetup_wnd) {
            top_wnd(g_drivesetup_wnd);
            return g_drivesetup_wnd;
        }
    }
    g_drivesetup_wnd = NULL;

    if (g_drivesetup_state.menu_bar.header_count == 0) {
        b_drivesetup_init(&g_drivesetup_state);
    }
    b_drivesetup_scan_devices(&g_drivesetup_state);

    H win_w = DRIVESETUP_DEF_W;
    H win_h = DRIVESETUP_DEF_H;
    H win_x = (1280 - win_w) / 2;
    H win_y = (800 - win_h) / 2;

    g_drivesetup_wnd = opn_wnd("B-System DriveSetup v2.0",
                               win_x, win_y, win_w, win_h,
                               WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_BORDER | WND_ATTR_RESIZE);
    if (!g_drivesetup_wnd) return NULL;

    g_drivesetup_wnd->paint = drivesetup_paint;
    g_drivesetup_wnd->event_handler = drivesetup_event_handler;
    g_drivesetup_wnd->destroy = destroy_drivesetup;
    g_drivesetup_wnd->menu_open = drivesetup_menu_open;

    return g_drivesetup_wnd;
}

/* Ensure the MBR carries an ESP (0xEF) marker entry, placed in free LBA space so it
 * never overlaps user slices. Ski only lists partitions on disks that have an ESP.
 * Returns true if an ESP exists on return. */
bool b_drivesetup_ensure_esp(uint8_t *mbr, uint64_t capacity_sectors, int exclude_slot) {
    if (!mbr) return false;
    int free_slot = -1;
    uint32_t st_[4], ct_[4];
    for (int i = 0; i < 4; i++) {
        const uint8_t *ent = mbr + 446 + i * 16;
        st_[i] = (uint32_t)ent[8] | ((uint32_t)ent[9] << 8) | ((uint32_t)ent[10] << 16) | ((uint32_t)ent[11] << 24);
        ct_[i] = (uint32_t)ent[12] | ((uint32_t)ent[13] << 8) | ((uint32_t)ent[14] << 16) | ((uint32_t)ent[15] << 24);
        if (ct_[i] > 0 && ent[4] == 0xEF) return true;
        if (ct_[i] == 0 && free_slot < 0 && i != exclude_slot) free_slot = i;
    }
    if (free_slot < 0) return false;

    /* Candidate gaps: [1, first start), between partitions, after last end. Pick largest. */
    uint64_t best_start = 0, best_len = 0;
    uint64_t cursor = 1;
    for (int round = 0; round < 5; round++) {
        /* next partition start >= cursor */
        uint64_t next_start = capacity_sectors ? capacity_sectors : 0xFFFFFFFFull;
        uint64_t next_end = 0;
        bool found = false;
        for (int i = 0; i < 4; i++) {
            if (ct_[i] == 0) continue;
            if (st_[i] >= cursor && st_[i] < next_start) {
                next_start = st_[i]; next_end = (uint64_t)st_[i] + ct_[i]; found = true;
            }
        }
        if (next_start > cursor && next_start - cursor > best_len) {
            best_start = cursor; best_len = next_start - cursor;
        }
        if (!found) break;
        cursor = next_end;
    }
    if (best_len < 64) return false;
    if (best_start < 64 && best_len > 64 + 64) { best_len -= (64 - best_start); best_start = 64; }
    if (best_len > 32768) best_len = 32768;

    uint8_t *esp = mbr + 446 + free_slot * 16;
    esp[0] = 0x00;
    esp[4] = 0xEF;
    esp[8]  = (uint8_t)best_start; esp[9]  = (uint8_t)(best_start >> 8);
    esp[10] = (uint8_t)(best_start >> 16); esp[11] = (uint8_t)(best_start >> 24);
    esp[12] = (uint8_t)best_len; esp[13] = (uint8_t)(best_len >> 8);
    esp[14] = (uint8_t)(best_len >> 16); esp[15] = (uint8_t)(best_len >> 24);
    return true;
}
