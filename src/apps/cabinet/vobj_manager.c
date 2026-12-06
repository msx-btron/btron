/*
 * B-System (BTRON 3.20) BTRON Accessory: Real Body Cabinet & Virtual Body Explorer Window (vobj_manager)
 * Cleanroom implementation of Sakamura BTRON / BTRON3 Architecture & NASA JPL Scope.
 */

#include <btron/wnd.h>
#include <btron/itron.h>
#include <btron/vobj.h>
#include <btron/troncode.h>
#include <btron/dp.h>
#include <btron/event.h>
#include <btron/error.h>
#include <btron/tad_browser.h>
#include <btron/app_menu.h>
#include <btron/settings.h>
#include <btron/settings_icon.h>
#include <btron/dnd.h>
#include <btron/file_copy.h>
#include <btron/libc_shim.h>
#include "../clu/vfs.h"

#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak)) int btron_file_copy_enqueue(const char *src_path, const char *dst_dir,
                                                  const char *display_name, BTRON_COPY_OP op,
                                                  ID src_fid, BOOL is_dir) {
    (void)src_path; (void)dst_dir; (void)display_name; (void)op; (void)src_fid; (void)is_dir; return -1;
}
__attribute__((weak)) int btron_file_copy_enqueue_batch(const BTRON_COPY_BATCH_SRC *srcs, int src_count,
                                                        const char *dst_dir, const char *display_label,
                                                        BTRON_COPY_OP op) {
    (void)srcs; (void)src_count; (void)dst_dir; (void)display_label; (void)op; return -1;
}
__attribute__((weak)) ER get_tim(SYSTIME *p_time) {
    if (p_time) *p_time = 0;
    return E_NOSPT;
}
__attribute__((weak)) void btron_file_copy_set_refresh_cb(BTRON_COPY_REFRESH_CB cb) { (void)cb; }

/* Weak B-System Volume & VFS hooks (overridden when vol.c / vfs.c are linked) */
__attribute__((weak)) int vol_mounted_count(void) { return 0; }
__attribute__((weak)) Volume* vol_get_mounted(int index) { (void)index; return NULL; }
__attribute__((weak)) const char* vol_name(const Volume *v) { (void)v; return ""; }
__attribute__((weak)) Volume* vol_find_by_prefix(const char *path, const char **out_suffix) {
    (void)path; if (out_suffix) *out_suffix = NULL; return NULL;
}
__attribute__((weak)) int vfs_list_dir(const char *path, VfsEntry *entries, int max_entries) {
    (void)path; (void)entries; (void)max_entries; return 0;
}
__attribute__((weak)) void vfs_child_path(char *out, size_t out_max, const char *dir_path,
                                          const char *name, uint32_t fid) {
    (void)dir_path; (void)name; (void)fid;
    if (out && out_max) out[0] = '\0';
}
__attribute__((weak)) void vfs_display_path(const char *path, char *out, size_t out_max) {
    if (!out || out_max == 0) return;
    if (!path) { out[0] = '\0'; return; }
    strncpy(out, path, out_max - 1);
    out[out_max - 1] = '\0';
}
#endif

#if BTRON_HOSTED
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak)) WND* open_t_editor_window(void) {
    return (void*)0;
}
__attribute__((weak)) WND* open_t_editor_window_with_file(const char *filepath) {
    (void)filepath;
    return (void*)0;
}
__attribute__((weak)) WND* open_paint_window(void) {
    return (void*)0;
}
__attribute__((weak)) WND* open_paint_window_with_file(const char *filepath) {
    (void)filepath;
    return (void*)0;
}
#else
extern WND* open_t_editor_window(void);
extern WND* open_t_editor_window_with_file(const char *filepath);
extern WND* open_paint_window(void);
extern WND* open_paint_window_with_file(const char *filepath);
#endif

/* Open a cabinet item in the app suited to its type: GIF/PNG to the Paint
 * viewer, TXT/MD to the text editor, everything else to the TAD browser —
 * the same rule the double-click and menu-open paths already follow. */
static void cab_open_path(const char *path, const char *name) {
    int len = strlen(path);
    BOOL is_image = (len > 4 &&
                     (strcmp(path + len - 4, ".gif") == 0 ||
                      strcmp(path + len - 4, ".png") == 0));
    BOOL is_text  = (len > 3 && strcmp(path + len - 3, ".md") == 0) ||
                    (len > 4 && strcmp(path + len - 4, ".txt") == 0);
    if (is_image) {
        open_paint_window_with_file(path);
    } else if (is_text) {
        open_t_editor_window_with_file(path);
    } else {
        open_tad_browser_window(path, name);
    }
}

typedef struct {
    BOOL        is_sep;
    BOOL        enabled;
    BOOL        bold;
    int         cmd;
    const char *label;
    const char *shortcut;
} CAB_CTX_ENTRY;

#define CAB_CTX_MAX_ENTRIES 12
#define CAB_CTX_ITEM_H      APP_MENU_ROW_HEIGHT
#define CAB_CTX_SEP_H       APP_MENU_ROW_HEIGHT

enum {
    CTX_CMD_NONE = 0,
    CTX_CMD_OPEN,
    CTX_CMD_CUT,
    CTX_CMD_COPY,
    CTX_CMD_PASTE,
    CTX_CMD_DUPLICATE,
    CTX_CMD_DELETE,
    CTX_CMD_NEW_FOLDER,
    CTX_CMD_PROPERTIES,
    CTX_CMD_VIEW_TOGGLE,
    CTX_CMD_SORT_NAME,
    CTX_CMD_SORT_SIZE,
    CTX_CMD_REFRESH
};

typedef struct {
    BOOL                 is_cut;
    int                  count;
    BTRON_COPY_BATCH_SRC items[BTRON_COPY_MAX_BATCH];
} CAB_CLIPBOARD;

static CAB_CLIPBOARD s_cab_clip;

#if BTRON_HOSTED
#define MAX_CABINET_ITEMS 2048
#define CAB_MAX_INSTANCES 8
#else
/* Embedded / bare-metal (ARM64 Pi 400, UEFI, PC-98, PS2) .bss budget */
#define MAX_CABINET_ITEMS 256
#define CAB_MAX_INSTANCES 4
#endif
#define CAB_MAX_HISTORY   64
#define CAB_SEL_MEM_MAX   32

typedef struct {
    char dir[128];
    char sel_path[128];
} CAB_SEL_MEM;

typedef enum {
    CAB_VIEW_LIST = 0,
    CAB_VIEW_GRID = 1
} CAB_VIEW_MODE;

typedef struct {
    ID robj_id;
    VOBJ_TYPE type;
    BOOL is_dir;
    char name[96];
    char path[128];
    UW size_bytes;
    const char *icon_tag;
    const char *category;
} CABINET_ITEM;

typedef struct {
    CABINET_ITEM items[MAX_CABINET_ITEMS];
    int item_count;
    int selected_idx;
    int hovered_idx;
    int scroll_offset;      /* Scroll item row offset (LIST view) */
    int grid_scroll_rows;   /* First visible row index in GRID icon view */
    CAB_VIEW_MODE view_mode;
    char current_dir[128];  /* "" = Cabinet root book folders */
    char current_label[64];
    char history[CAB_MAX_HISTORY][128];
    char history_sel[CAB_MAX_HISTORY][128];
    int history_idx;        /* -1 when uninitialized */
    int history_count;
    CAB_SEL_MEM sel_mem[CAB_SEL_MEM_MAX];
    int sel_mem_count;
    char status_msg[128];

    /* In-Window Application Menu State */
    int active_menu;       /* -1 = closed, 0..4 = active header index */
    int hover_menu;        /* -1 = none, 0..4 = hovered header in closed state */
    int hover_item;        /* -1 = none, 0..N = hovered dropdown item */
    int sort_mode;         /* 0=Name, 1=Date/ID, 2=Size, 3=TOC/Type */
    APP_MENU_BAR menu_bar;

    /* Per-Instance Window, Pointer, Scrollbar, Multiselect & DnD Target State */
    BOOL in_use;
    WND *wnd;
    BOOL mouse_down;
    H    down_x;
    H    down_y;
    BOOL sbar_dragging;    /* vertical scrollbar thumb is held down */
    H    sbar_drag_y;      /* pointer y when the thumb was grabbed */
    int  sbar_drag_off;    /* scroll offset when the thumb was grabbed */
    int  last_click_idx;
    UW   last_click_time;
    BOOL dnd_hover_wnd;
    int  dnd_hover_folder_idx;

    /* Windows 95 Multi-Selection & Rubber-Band Marquee State */
    uint8_t selected_map[(MAX_CABINET_ITEMS + 7) / 8];
    int     anchor_idx;           /* Anchor index for Shift+Arrow / Shift+Click ranges */
    int     pending_collapse_idx; /* Collapse multi-select to this idx on plain mouse-up without drag */
    BOOL    marquee_active;
    BOOL    marquee_additive;
    H       marquee_start_x;
    H       marquee_start_y;
    H       marquee_cur_x;
    H       marquee_cur_y;
    uint8_t marquee_base_map[(MAX_CABINET_ITEMS + 7) / 8];

    /* Windows File Explorer Context Menu State */
    BOOL          ctx_open;
    H             ctx_x;
    H             ctx_y;
    H             ctx_w;
    H             ctx_h;
    int           ctx_hover;
    int           ctx_target_idx; /* >=0 if right-clicked an item, -1 if whitespace */
    int           ctx_count;
    CAB_CTX_ENTRY ctx_items[CAB_CTX_MAX_ENTRIES];
} CABINET_EXPLORER;

static CABINET_EXPLORER s_cab_pool[CAB_MAX_INSTANCES];
static CABINET_EXPLORER *s_cab_default = &s_cab_pool[0];

/* ── Windows 95 Multi-Selection Bitset Primitives ──────────────────────── */

static void cab_sel_clear(CABINET_EXPLORER *cab) {
    if (!cab) return;
    memset(cab->selected_map, 0, sizeof(cab->selected_map));
}

static BOOL cab_sel_is(const CABINET_EXPLORER *cab, int idx) {
    if (!cab || idx < 0 || idx >= cab->item_count || idx >= MAX_CABINET_ITEMS) return FALSE;
    return (cab->selected_map[idx >> 3] & (uint8_t)(1U << (idx & 7))) ? TRUE : FALSE;
}

static void cab_sel_set(CABINET_EXPLORER *cab, int idx, BOOL on) {
    if (!cab || idx < 0 || idx >= cab->item_count || idx >= MAX_CABINET_ITEMS) return;
    if (on) cab->selected_map[idx >> 3] |= (uint8_t)(1U << (idx & 7));
    else    cab->selected_map[idx >> 3] &= (uint8_t)~(1U << (idx & 7));
}

static void cab_sel_toggle(CABINET_EXPLORER *cab, int idx) {
    cab_sel_set(cab, idx, cab_sel_is(cab, idx) ? FALSE : TRUE);
}

static int cab_sel_count(const CABINET_EXPLORER *cab) {
    if (!cab) return 0;
    int n = 0;
    for (int i = 0; i < cab->item_count && i < MAX_CABINET_ITEMS; i++) {
        if (cab_sel_is(cab, i)) n++;
    }
    return n;
}

static void cab_sel_single(CABINET_EXPLORER *cab, int idx) {
    if (!cab) return;
    cab_sel_clear(cab);
    if (idx >= 0 && idx < cab->item_count) {
        cab_sel_set(cab, idx, TRUE);
        cab->selected_idx = idx;
        cab->anchor_idx   = idx;
    } else {
        cab->selected_idx = -1;
        cab->anchor_idx   = -1;
    }
}

static void cab_sel_range(CABINET_EXPLORER *cab, int a, int b) {
    if (!cab || cab->item_count <= 0) return;
    if (a < 0) a = 0;
    if (b < 0) b = 0;
    if (a >= cab->item_count) a = cab->item_count - 1;
    if (b >= cab->item_count) b = cab->item_count - 1;
    int lo = (a < b) ? a : b;
    int hi = (a < b) ? b : a;
    cab_sel_clear(cab);
    for (int i = lo; i <= hi; i++) {
        cab_sel_set(cab, i, TRUE);
    }
}

static void cab_sel_all(CABINET_EXPLORER *cab) {
    if (!cab) return;
    cab_sel_clear(cab);
    int first = -1;
    for (int i = 0; i < cab->item_count; i++) {
        if (strcmp(cab->items[i].name, "..") == 0) continue;
        cab_sel_set(cab, i, TRUE);
        if (first < 0) first = i;
    }
    if (first >= 0) {
        cab->selected_idx = first;
        cab->anchor_idx   = first;
    }
}

static CABINET_EXPLORER* cab_from_wnd(const WND *wnd) {
    if (wnd && wnd->user_data) {
        return (CABINET_EXPLORER *)wnd->user_data;
    }
    return s_cab_default;
}

static CABINET_EXPLORER* cab_alloc_instance(void) {
    for (int i = 0; i < CAB_MAX_INSTANCES; i++) {
        if (!s_cab_pool[i].in_use) {
            memset(&s_cab_pool[i], 0, sizeof(CABINET_EXPLORER));
            s_cab_pool[i].in_use = TRUE;
            s_cab_pool[i].last_click_idx = -1;
            s_cab_pool[i].dnd_hover_folder_idx = -1;
            s_cab_pool[i].anchor_idx = -1;
            s_cab_pool[i].pending_collapse_idx = -1;
            return &s_cab_pool[i];
        }
    }
    return NULL;
}

static int cab_active_instance_count(void) {
    int n = 0;
    for (int i = 0; i < CAB_MAX_INSTANCES; i++) {
        if (s_cab_pool[i].in_use) n++;
    }
    return n;
}

#define CAB_GRID_TOP 26
#define CAB_SBAR_W   16   /* reserved right gutter for the vertical scrollbar */

/* Single source of truth for the icon-grid geometry so the painter, the hit
 * tests and the keyboard caret all agree on column count and cell size.
 * The right gutter is reserved for the scrollbar so column count never changes
 * when the bar appears or disappears (the caret stays under the same column). */
static void cab_grid_metrics(H dev_w, H dev_h, int *out_cols, int *out_col_w, int *out_row_h, int *out_rows_visible) {
    BTRON_ICON_SIZE sz = appearance_get_icon_size();
    int col_w = (sz == BTRON_ICON_SIZE_32) ? 96 : 110;
    int row_h = (sz == BTRON_ICON_SIZE_32) ? 72 : 104;
    int usable = (dev_w - 16 - CAB_SBAR_W);
    if (usable < col_w) usable = col_w;
    int cols = usable / col_w;
    if (cols < 1) cols = 1;
    int content_h = (dev_h > CAB_GRID_TOP + 24) ? (dev_h - CAB_GRID_TOP - 24) : row_h;
    int rows_visible = content_h / row_h;
    if (rows_visible < 1) rows_visible = 1;
    if (out_cols) *out_cols = cols;
    if (out_col_w) *out_col_w = col_w;
    if (out_row_h) *out_row_h = row_h;
    if (out_rows_visible) *out_rows_visible = rows_visible;
}

/* Current scroll extent for whichever view is active, in whole units.
 * LIST scrolls by items (scroll_offset); GRID scrolls by rows (grid_scroll_rows). */
static void cab_scroll_get(const CABINET_EXPLORER *cab, H dev_w, H dev_h, int *total_units, int *vis_units, int *off_units) {
    if (cab->view_mode == CAB_VIEW_GRID) {
        int cols, rows_visible;
        cab_grid_metrics(dev_w, dev_h, &cols, NULL, NULL, &rows_visible);
        int trows = (cab->item_count + cols - 1) / cols;
        if (trows < 1) trows = 1;
        *total_units = trows;
        *vis_units = rows_visible;
        *off_units = cab->grid_scroll_rows;
    } else {
        int content_h = (dev_h > CAB_GRID_TOP + 24) ? (dev_h - CAB_GRID_TOP - 24) : 22;
        int vrows = content_h / 22;
        if (vrows < 1) vrows = 1;
        *total_units = cab->item_count;
        *vis_units = vrows;
        *off_units = cab->scroll_offset;
    }
}

/* ── Windows 95 style vertical scrollbar ────────────────────────────────────
 * A 16px column in the right gutter: up arrow, page track, draggable thumb,
 * down arrow. Interaction follows the Windows 95 model:
 *   • arrow click  -> step one unit
 *   • track click  -> page by one viewport (thumb does NOT jump to the click)
 *   • thumb drag   -> proportional scroll, only when the thumb is grabbed
 *   • mouse wheel  -> scrolls the content plane, never the slider
 * When the content already fits the thumb stretches to fill the track and the
 * arrows render greyed (disabled) rather than the bar being hidden. */
#define CAB_SBAR_BTN 16

typedef struct {
    RECT  bar;         /* full scrollbar column */
    RECT  up_btn;      /* top arrow button */
    RECT  dn_btn;      /* bottom arrow button */
    RECT  thumb;       /* elevator / thumb */
    int   track_top;   /* page area top (below the up arrow) */
    int   track_bot;   /* page area bottom (above the down arrow) */
    BOOL  overflow;    /* content taller than the viewport */
} cab_sbar_t;

static void cab_sbar_layout(const CABINET_EXPLORER *cab, H dev_w, H dev_h, cab_sbar_t *sb) {
    int total, vis, off;
    cab_scroll_get(cab, dev_w, dev_h, &total, &vis, &off);
    int max_off = total - vis;
    if (max_off < 0) max_off = 0;

    sb->bar.left = (int)dev_w - CAB_SBAR_W;
    sb->bar.top = CAB_GRID_TOP;
    sb->bar.right = (int)dev_w;
    sb->bar.bottom = (int)dev_h - 24;

    sb->up_btn.left = sb->bar.left; sb->up_btn.right = sb->bar.right;
    sb->up_btn.top = sb->bar.top;   sb->up_btn.bottom = sb->bar.top + CAB_SBAR_BTN;

    sb->dn_btn.left = sb->bar.left;  sb->dn_btn.right = sb->bar.right;
    sb->dn_btn.top = sb->bar.bottom - CAB_SBAR_BTN; sb->dn_btn.bottom = sb->bar.bottom;

    sb->track_top = sb->bar.top + CAB_SBAR_BTN;
    sb->track_bot = sb->bar.bottom - CAB_SBAR_BTN;
    int track_h = sb->track_bot - sb->track_top;
    if (track_h < 1) track_h = 1;

    sb->overflow = (max_off > 0);
    int th_h, ty;
    if (sb->overflow) {
        th_h = (track_h * vis) / total;
        if (th_h < 14) th_h = 14;
        if (th_h > track_h) th_h = track_h;
        if (off < 0) off = 0;
        if (off > max_off) off = max_off;
        ty = sb->track_top + (off * (track_h - th_h)) / max_off;
    } else {
        th_h = track_h;
        ty = sb->track_top;
    }
    sb->thumb.left = sb->bar.left + 2; sb->thumb.right = sb->bar.right - 2;
    sb->thumb.top = ty; sb->thumb.bottom = ty + th_h;
}

/* Move the active view's scroll offset to an absolute value, clamped to the
 * scrollable range. Never touches the selection caret (Windows behaviour:
 * the scrollbar/wheel scroll the viewport without changing the selection). */
static void cab_set_offset_clamped(CABINET_EXPLORER *cab, int ns, H dev_w, H dev_h) {
    int total, vis, off;
    cab_scroll_get(cab, dev_w, dev_h, &total, &vis, &off);
    int max_off = total - vis;
    if (max_off < 0) max_off = 0;
    if (ns < 0) ns = 0;
    if (ns > max_off) ns = max_off;
    if (cab->view_mode == CAB_VIEW_GRID) cab->grid_scroll_rows = ns;
    else cab->scroll_offset = ns;
}

/* Scroll the icon grid so the selected cell's row is inside the viewport,
 * like Windows Explorer keeping the caret item visible during arrow navigation. */
static void cab_grid_keep_visible(CABINET_EXPLORER *cab, H dev_w, H dev_h) {
    int cols, rows_visible;
    cab_grid_metrics(dev_w, dev_h, &cols, NULL, NULL, &rows_visible);
    if (cols < 1) return;
    const int row = cab->selected_idx / cols;
    if (row < cab->grid_scroll_rows) {
        cab->grid_scroll_rows = row;
    } else if (row >= cab->grid_scroll_rows + rows_visible) {
        cab->grid_scroll_rows = row - rows_visible + 1;
    }
    int total, vis, off;
    cab_scroll_get(cab, dev_w, dev_h, &total, &vis, &off);
    if (cab->grid_scroll_rows > total - vis) {
        cab->grid_scroll_rows = (total > vis) ? total - vis : 0;
    }
    if (cab->grid_scroll_rows < 0) cab->grid_scroll_rows = 0;
}

/* Windows-style 2D caret movement over the icon grid.
 *  Left/Right step one column within the row.
 *  Up/Down change row keeping the column, clamping into a shorter last row.
 *  Home/End jump to the first/last item; Page Up/Down move a viewport of rows.
 *  Holding Shift keeps anchor_idx fixed and selects the contiguous range. */
static void cab_grid_navigate(CABINET_EXPLORER *cab, UW key, H dev_w, H dev_h, BOOL shift_held) {
    int ncols;
    cab_grid_metrics(dev_w, dev_h, &ncols, NULL, NULL, NULL);
    int sel = cab->selected_idx;

    if (sel < 0) {
        sel = 0;
    } else if (key == BTRON_KEY_LEFT) {
        const int col = sel % ncols;
        sel = (col > 0) ? sel - 1 : sel;
    } else if (key == BTRON_KEY_RIGHT) {
        const int col = sel % ncols;
        if (col < ncols - 1 && sel + 1 < cab->item_count) sel = sel + 1;
    } else if (key == BTRON_KEY_UP || key == 'k') {
        const int row = sel / ncols, col = sel % ncols;
        if (row > 0) {
            const int target = (row - 1) * ncols + col;
            sel = (target < cab->item_count) ? target : cab->item_count - 1;
        }
    } else if (key == BTRON_KEY_DOWN || key == 'j') {
        const int row = sel / ncols;
        const int last_row = (cab->item_count - 1) / ncols;
        if (row < last_row) {
            const int target = (row + 1) * ncols + (sel % ncols);
            sel = (target < cab->item_count) ? target : cab->item_count - 1;
        }
    } else if (key == BTRON_KEY_HOME) {
        sel = 0;
    } else if (key == BTRON_KEY_END) {
        sel = cab->item_count - 1;
    } else if (key == BTRON_KEY_PAGE_UP || key == BTRON_KEY_PAGE_DOWN) {
        int rows_visible;
        cab_grid_metrics(dev_w, dev_h, NULL, NULL, NULL, &rows_visible);
        const int delta = rows_visible * ncols;
        sel = (key == BTRON_KEY_PAGE_UP) ? (sel - delta) : (sel + delta);
    } else {
        return;
    }

    if (sel < 0) sel = 0;
    if (sel > cab->item_count - 1) sel = cab->item_count - 1;
    if (shift_held) {
        if (cab->anchor_idx < 0 || cab->anchor_idx >= cab->item_count) {
            cab->anchor_idx = (cab->selected_idx >= 0) ? cab->selected_idx : 0;
        }
        cab->selected_idx = sel;
        cab_sel_range(cab, cab->anchor_idx, sel);
    } else {
        cab_sel_single(cab, sel);
    }
    cab_grid_keep_visible(cab, dev_w, dev_h);
}

/* Draw the Windows 95 scrollbar: recessed track, raised arrow buttons with
 * triangles (same style as the Terminal), and a raised elevator thumb. When
 * nothing overflows the thumb fills the track and the arrows render greyed. */
static void cab_draw_scrollbar(const CABINET_EXPLORER *cab, GDEV *dev, H dev_w, H dev_h) {
    cab_sbar_t sb;
    cab_sbar_layout(cab, dev_w, dev_h, &sb);
    if (sb.bar.bottom <= sb.bar.top + 2 * CAB_SBAR_BTN) return;

    const int sx = sb.bar.left;
    const int sy = sb.bar.top;
    const int sh = sb.bar.bottom - sb.bar.top;
    const COLOR btn_pen = sb.overflow ? COLOR_BLACK : COLOR_DKGRAY;

    /* Recessed face across the whole column. */
    fill_rec(dev, &sb.bar, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_lin(dev, sx, sy + CAB_SBAR_BTN, sx + CAB_SBAR_W - 1, sy + CAB_SBAR_BTN);
    drw_lin(dev, sx, sy + sh - CAB_SBAR_BTN, sx + CAB_SBAR_W - 1, sy + sh - CAB_SBAR_BTN);

    /* Up arrow button. */
    fill_rec(dev, &sb.up_btn, COLOR_LTGRAY);
    drw_rec(dev, &sb.up_btn);
    set_col(dev, btn_pen, COLOR_LTGRAY);
    drw_lin(dev, sx + 8, sy + 4, sx + 4, sy + 11);
    drw_lin(dev, sx + 8, sy + 4, sx + 12, sy + 11);
    drw_lin(dev, sx + 4, sy + 11, sx + 12, sy + 11);

    /* Down arrow button. */
    const int dy_b = sy + sh - CAB_SBAR_BTN;
    fill_rec(dev, &sb.dn_btn, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_rec(dev, &sb.dn_btn);
    set_col(dev, btn_pen, COLOR_LTGRAY);
    drw_lin(dev, sx + 4, dy_b + 5, sx + 12, dy_b + 5);
    drw_lin(dev, sx + 4, dy_b + 5, sx + 8, dy_b + 12);
    drw_lin(dev, sx + 12, dy_b + 5, sx + 8, dy_b + 12);

    /* Elevator thumb with a raised bevel. */
    fill_rec(dev, &sb.thumb, sb.overflow ? COLOR_GRAY : COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_rec(dev, &sb.thumb);
    drw_lin(dev, sb.thumb.left, sb.thumb.top, sb.thumb.right - 1, sb.thumb.top);
    drw_lin(dev, sb.thumb.left, sb.thumb.top, sb.thumb.left, sb.thumb.bottom - 1);
    drw_lin(dev, sb.thumb.left, sb.thumb.bottom - 1, sb.thumb.right - 1, sb.thumb.bottom - 1);
    drw_lin(dev, sb.thumb.right - 1, sb.thumb.top, sb.thumb.right - 1, sb.thumb.bottom - 1);
}




/* ── Natural String Comparison (Case-Insensitive & Numeric Aware) ───────── */
static int natural_compare(const char *s1, const char *s2) {
    if (!s1 || !s2) return 0;
    while (*s1 && *s2) {
        if (*s1 >= '0' && *s1 <= '9' && *s2 >= '0' && *s2 <= '9') {
            long n1 = 0, n2 = 0;
            while (*s1 >= '0' && *s1 <= '9') {
                n1 = n1 * 10 + (*s1 - '0');
                s1++;
            }
            while (*s2 >= '0' && *s2 <= '9') {
                n2 = n2 * 10 + (*s2 - '0');
                s2++;
            }
            if (n1 != n2) return (n1 < n2) ? -1 : 1;
        } else {
            char c1 = *s1;
            char c2 = *s2;
            if (c1 >= 'A' && c1 <= 'Z') c1 += 32;
            if (c2 >= 'A' && c2 <= 'Z') c2 += 32;
            if (c1 != c2) return (c1 < c2) ? -1 : 1;
            s1++;
            s2++;
        }
    }
    return (*s1 == '\0' && *s2 == '\0') ? 0 : (*s1 == '\0' ? -1 : 1);
}

/* ── Canonical Table of Contents (TOC) Sequence Weighting ───────────────── */
static int get_toc_order(const char *path, const char *name) {
    if (!path) return 1000;

    /* 1. Canonical Foundational Books & Main Portals */
    if (strstr(path, "01_btron3_spec")) return 10;
    if (strstr(path, "02_bcore_book")) return 20;
    if (strstr(path, "03_bsystem_book")) return 30;

    /* 2. Top-level portal index */
    if (name && strcmp(name, "index.tad") == 0 && strcmp(path, "tad_bin/index.tad") == 0) return 40;

    /* 3. [doc] Shared Data Specifications (Chapter 1..6) */
    if (strstr(path, "shared_data/data_type")) return 100;
    if (strstr(path, "shared_data/tron_code")) return 110;
    if (strstr(path, "shared_data/tad1"))      return 120;
    if (strstr(path, "shared_data/tad2"))      return 130;
    if (strstr(path, "shared_data/tad3"))      return 140;
    if (strstr(path, "shared_data/fd_format")) return 150;
    if (strstr(path, "shared_data/index.tad")) return 160;
    if (strstr(path, "shared_data/indexfig"))  return 170;

    /* 4. [doc] OS Spec Portals */
    if (strstr(path, "os_spec/index.tad"))     return 200;
    if (strstr(path, "os_spec/indexfig.tad"))  return 205;

    /* 5. [doc] μITRON 3.0 Real-Time Kernel Subsystems */
    if (strstr(path, "os_spec/kernel/kernel"))   return 210;
    if (strstr(path, "os_spec/kernel/proc"))     return 220;
    if (strstr(path, "os_spec/kernel/memory"))   return 230;
    if (strstr(path, "os_spec/kernel/file"))     return 240;
    if (strstr(path, "os_spec/kernel/event"))    return 250;
    if (strstr(path, "os_spec/kernel/clk"))      return 260;
    if (strstr(path, "os_spec/kernel/device"))   return 270;
    if (strstr(path, "os_spec/kernel/message"))  return 280;
    if (strstr(path, "os_spec/kernel/taskcomm")) return 290;
    if (strstr(path, "os_spec/kernel/system"))   return 300;
    if (strstr(path, "os_spec/kernel/gname"))    return 310;

    /* 6. [doc] 2D Display Primitives Graphics */
    if (strstr(path, "os_spec/dp/dp.tad"))           return 400;
    if (strstr(path, "os_spec/dp/basic_concept"))    return 410;
    if (strstr(path, "os_spec/dp/basic_func"))       return 420;
    if (strstr(path, "os_spec/dp/character_func"))   return 430;
    if (strstr(path, "os_spec/dp/figure_func"))      return 440;
    if (strstr(path, "os_spec/dp/pointer_func"))     return 450;
    if (strstr(path, "os_spec/dp/intro"))            return 460;

    /* 7. [doc] BTRON3 Graphical User Interface & Shell */
    if (strstr(path, "os_spec/shell/shell.tad"))     return 500;
    if (strstr(path, "os_spec/shell/window"))        return 510;
    if (strstr(path, "os_spec/shell/menu"))          return 520;
    if (strstr(path, "os_spec/shell/panel"))         return 530;
    if (strstr(path, "os_spec/shell/parts"))         return 540;
    if (strstr(path, "os_spec/shell/font_mgr"))      return 550;
    if (strstr(path, "os_spec/shell/printmgr"))      return 560;
    if (strstr(path, "os_spec/shell/tip"))           return 570;
    if (strstr(path, "os_spec/shell/tray"))          return 580;
    if (strstr(path, "os_spec/shell/tcpip"))         return 590;
    if (strstr(path, "os_spec/shell/omgr"))          return 600;
    if (strstr(path, "os_spec/shell/data"))          return 610;

    /* 8. [b-hmi] TRON HMI Design Guidelines & Parts Book */
    if (strstr(path, "b-hmi/index"))      return 640;
    if (strstr(path, "b-hmi/part1"))      return 650;
    if (strstr(path, "b-hmi/part2"))      return 660;
    if (strstr(path, "b-hmi/part_book"))  return 670;
    if (strstr(path, "b-hmi"))            return 680;

    /* 9. [b-free] B-Free OS Architecture & Manifesto */
    if (strstr(path, "b-free/manifest"))   return 700;
    if (strstr(path, "b-free/kernel"))     return 710;
    if (strstr(path, "b-free/posix"))      return 720;
    if (strstr(path, "b-free/btron"))      return 730;
    if (strstr(path, "b-free/boot_arch"))  return 740;
    if (strstr(path, "b-free/source_tree"))return 750;
    if (strstr(path, "b-free/index"))      return 760;

    /* 10. [b-system] B-System POSIX & VirtIO Specs */
    if (strstr(path, "b-system/virtio"))     return 800;
    if (strstr(path, "b-system/btron_spec")) return 810;
    if (strstr(path, "b-system/kernel"))     return 820;
    if (strstr(path, "b-system/license"))    return 830;
    if (strstr(path, "b-system/index"))      return 840;

    /* 11. [b-media] B-Media book: InterCore nexus + media pipes */
    if (strstr(path, "b-media/theorems"))   return 900;
    if (strstr(path, "b-media/B-Core"))     return 910;

    /* 12. [b-book] B-Book Developer's Manual (12 Subsystems) */
    if (strstr(path, "b-book/B-Book") || strstr(path, "b-book/index")) return 940;
    if (strstr(path, "b-book/kernel"))   return 941;
    if (strstr(path, "b-book/cores"))    return 942;
    if (strstr(path, "b-book/graphics")) return 943;
    if (strstr(path, "b-book/tip"))      return 944;
    if (strstr(path, "b-book/vobject"))  return 945;
    if (strstr(path, "b-book/window"))   return 946;
    if (strstr(path, "b-book/desktop"))  return 947;
    if (strstr(path, "b-book/hmi"))      return 948;
    if (strstr(path, "b-book/font"))     return 949;
    if (strstr(path, "b-book/settings")) return 950;
    if (strstr(path, "b-book/drivers"))  return 951;
    if (strstr(path, "b-book/apps"))     return 952;

    return 1000;
}

/* ── Sort Cabinet Items: Group by First Column (icon_tag) & TOC Order ──── */
static void cabinet_sort_items(CABINET_EXPLORER *cab) {
    if (!cab || cab->item_count <= 1) return;
    for (int i = 0; i < cab->item_count - 1; i++) {
        for (int j = i + 1; j < cab->item_count; j++) {
            /* Keep ".." parent entry pinned at row 0, and folders before files */
            if (strcmp(cab->items[i].name, "..") == 0) continue;
            if (strcmp(cab->items[j].name, "..") == 0) {
                CABINET_ITEM tmp = cab->items[i];
                cab->items[i] = cab->items[j];
                cab->items[j] = tmp;
                continue;
            }
            if (cab->items[i].is_dir != cab->items[j].is_dir) {
                if (!cab->items[i].is_dir && cab->items[j].is_dir) {
                    CABINET_ITEM tmp = cab->items[i];
                    cab->items[i] = cab->items[j];
                    cab->items[j] = tmp;
                }
                continue;
            }
            int swap = 0;
            if (cab->sort_mode == 1) {
                /* Sort by Name */
                if (natural_compare(cab->items[i].name, cab->items[j].name) > 0) swap = 1;
            } else if (cab->sort_mode == 2) {
                /* Sort by ID / Date */
                if (cab->items[i].robj_id > cab->items[j].robj_id) swap = 1;
            } else if (cab->sort_mode == 3) {
                /* Sort by Size */
                if (cab->items[i].size_bytes < cab->items[j].size_bytes) swap = 1;
            } else {
                /* 0 = Default: Group by First Column (icon_tag) & TOC Order */
                int cmp_grp = strcmp(cab->items[i].icon_tag, cab->items[j].icon_tag);
                if (cmp_grp > 0) {
                    swap = 1;
                } else if (cmp_grp == 0) {
                    int order_i = get_toc_order(cab->items[i].path, cab->items[i].name);
                    int order_j = get_toc_order(cab->items[j].path, cab->items[j].name);
                    if (order_i > order_j) swap = 1;
                    else if (order_i == order_j && natural_compare(cab->items[i].name, cab->items[j].name) > 0) swap = 1;
                }
            }
            if (swap) {
                CABINET_ITEM tmp = cab->items[i];
                cab->items[i] = cab->items[j];
                cab->items[j] = tmp;
            }
        }
    }
}

#if BTRON_HOSTED

static ID deduce_robj_id(const char *path) {
    if (strstr(path, "01_btron3_spec")) return 101;
    if (strstr(path, "02_bcore_book")) return 102;
    if (strstr(path, "03_bsystem_book")) return 103;
    if (strstr(path, "b-system/virtualization")) return 107;
    if (strstr(path, "data_type.tad")) return 111;
    if (strstr(path, "tron_code.tad")) return 112;
    if (strstr(path, "tad1.tad")) return 113;
    if (strstr(path, "tad2.tad")) return 114;
    if (strstr(path, "tad3.tad")) return 115;
    if (strstr(path, "fd_format.tad")) return 116;
    if (strstr(path, "kernel/kernel.tad") || strstr(path, "b-book/kernel")) return 121;
    if (strstr(path, "kernel/proc.tad")) return 122;
    if (strstr(path, "kernel/memory.tad")) return 123;
    if (strstr(path, "dp/dp.tad")) return 131;
    if (strstr(path, "shell/shell.tad")) return 141;
    if (strstr(path, "shell/window.tad")) return 142;
    if (strstr(path, "indexfig.tad")) return 161;

    UW h = 5381;
    for (int i = 0; path[i]; i++) {
        h = ((h << 5) + h) + (UB)path[i];
    }
    /* Keep dynamically assigned IDs outside the canonical 101..999 range.
     * The old 900-slot hash space could collide with a reserved Real Body ID. */
    return 1000 + (h % 99000);
}

static const char* deduce_toc_path(const char *path) {
    if (strstr(path, "01_btron3_spec") || strstr(path, "02_bcore_book") ||
        strstr(path, "03_bsystem_book")) {
        return "books/";
    }
    if (strstr(path, "b-book/")) return "b-book/";
    if (strstr(path, "shared_data/")) return "shared_data/";
    if (strstr(path, "os_spec/kernel/")) return "os_spec/kernel/";
    if (strstr(path, "os_spec/dp/")) return "os_spec/dp/";
    if (strstr(path, "os_spec/shell/")) return "os_spec/shell/";
    if (strstr(path, "os_spec/")) return "os_spec/";
    if (strstr(path, "b-hmi/part1")) return "b-hmi/part1/";
    if (strstr(path, "b-hmi/part2")) return "b-hmi/part2/";
    if (strstr(path, "b-hmi/part_book")) return "b-hmi/parts/";
    if (strstr(path, "b-hmi/")) return "b-hmi/";
    if (strstr(path, "b-free/")) return "b-free/";
    if (strstr(path, "b-system/")) return "b-system/";
    if (strstr(path, "b-media/")) return "b-media/";
    if (strstr(path, "osal/")) return "osal/";
    return "root/";
}

static const char* deduce_icon_tag(const char *path) {
    if (strstr(path, "b-book")) return "[b-book]";
    if (strstr(path, "b-media")) return "[b-media]";
    if (strstr(path, "b-spec")) return "[b-spec]";
    if (strstr(path, "b-system")) return "[b-system]";
    if (strstr(path, "osal")) return "[osal]";
    return "[doc]";
}

static const char* cabinet_folder_label(const char *base) {
    if (!base) return "";
    if (strcmp(base, "b-book") == 0) return "B-Book";
    if (strcmp(base, "b-media") == 0) return "B-Media";
    if (strcmp(base, "b-spec") == 0) return "B-Spec";
    if (strcmp(base, "b-system") == 0) return "B-System";
    if (strcmp(base, "osal") == 0) return "Osal Book";
    if (strcmp(base, "os_spec") == 0) return "OS Spec";
    if (strcmp(base, "shared_data") == 0) return "Shared Data";
    if (strcmp(base, "dp") == 0) return "Display Primitives";
    if (strcmp(base, "shell") == 0) return "GUI Shell";
    if (strcmp(base, "kernel") == 0) return "Kernel";
    if (strcmp(base, "apps") == 0) return "Applications";
    if (strcmp(base, "settings") == 0) return "Settings";
    if (strcmp(base, "virtualization") == 0) return "Virtualization";
    if (strcmp(base, "conformance") == 0) return "Conformance";
    if (strcmp(base, "verification") == 0) return "Verification";
    if (strcmp(base, "theorems") == 0) return "Theorems";
    return base;
}

static BOOL cabinet_is_asset_dir(const char *name) {
    return (strcmp(name, "gif") == 0 || strcmp(name, "img") == 0 || strcmp(name, "figures") == 0);
}

/* Read the compiled page title from companion <path>.txt header if present */
static BOOL cabinet_read_tad_title(const char *tad_path, char *out_name, size_t max_len) {
    if (!tad_path || !out_name || max_len < 4) return FALSE;
    char txt_path[264];
    snprintf(txt_path, sizeof(txt_path), "%s.txt", tad_path);
    FILE *f = fopen(txt_path, "r");
    if (!f) return FALSE;
    char line[256];
    BOOL ok = FALSE;
    const char *prefix = "TAD Real Body [実身] : ";
    size_t plen = strlen(prefix);
    for (int ln = 0; ln < 4 && fgets(line, sizeof(line), f); ln++) {
        if (strncmp(line, prefix, plen) == 0) {
            const char *t = line + plen;
            size_t len = strlen(t);
            while (len > 0 && (t[len - 1] == '\n' || t[len - 1] == '\r' || t[len - 1] == ' ')) {
                len--;
            }
            if (len > 0) {
                if (len >= max_len) len = max_len - 1;
                memcpy(out_name, t, len);
                out_name[len] = '\0';
                ok = TRUE;
                break;
            }
        }
    }
    fclose(f);
    return ok;
}

/* Check if directory contains any non-index .tad file */
static int dir_has_titled_tad(const char *dir_path) {
    DIR *d = opendir(dir_path);
    if (!d) return 0;
    struct dirent *de;
    int found = 0;
    while ((de = readdir(d)) != NULL) {
        int len = strlen(de->d_name);
        if (len > 4 && strcmp(de->d_name + len - 4, ".tad") == 0 && strcmp(de->d_name, "index.tad") != 0) {
            found = 1;
            break;
        }
    }
    closedir(d);
    return found;
}

/* Deduce a human-friendly document title for Cabinet Explorer */
static void get_friendly_title(const char *sub_path, const char *filename, char *out_name, size_t max_len) {
    if (!sub_path || !filename || !out_name || max_len == 0) return;

    if (cabinet_read_tad_title(sub_path, out_name, max_len)) {
        return;
    }
    if (strcmp(filename, "osal_shog_dril.tad") == 0) {
        snprintf(out_name, max_len, "Osal Book — Complete Scroll (Shog-dril)");
        return;
    }
    if (strcmp(filename, "index.tad") != 0) {
        strncpy(out_name, filename, max_len - 1);
        out_name[max_len - 1] = '\0';
        return;
    }

    if (strstr(sub_path, "osal/")) snprintf(out_name, max_len, "Osal Book — Table of Contents");
    else if (strstr(sub_path, "b-book")) snprintf(out_name, max_len, "B-Book");
    else if (strstr(sub_path, "b-media")) snprintf(out_name, max_len, "B-Media");
    else if (strstr(sub_path, "b-spec/shared_data")) snprintf(out_name, max_len, "Shared Data");
    else if (strstr(sub_path, "b-spec/os_spec")) snprintf(out_name, max_len, "OS Spec");
    else if (strstr(sub_path, "b-spec")) snprintf(out_name, max_len, "B-Spec");
    else if (strstr(sub_path, "b-system/apps")) snprintf(out_name, max_len, "Applications");
    else if (strstr(sub_path, "b-system/settings")) snprintf(out_name, max_len, "Settings");
    else if (strstr(sub_path, "b-system/kernel")) snprintf(out_name, max_len, "Kernel");
    else if (strstr(sub_path, "b-system/virtualization")) snprintf(out_name, max_len, "Virtualization");
    else if (strstr(sub_path, "b-system/conformance")) snprintf(out_name, max_len, "Conformance");
    else if (strstr(sub_path, "b-system/verification")) snprintf(out_name, max_len, "Verification");
    else if (strstr(sub_path, "b-system")) snprintf(out_name, max_len, "B-System");
    else snprintf(out_name, max_len, "B-System Portal");
}

static void cabinet_add_folder_item(CABINET_EXPLORER *cab, const char *label, const char *path, const char *tag) {
    if (!cab || cab->item_count >= MAX_CABINET_ITEMS) return;
    struct stat st;
    if (path[0] != '\0' && (stat(path, &st) != 0 || !S_ISDIR(st.st_mode))) return;
    CABINET_ITEM *it = &cab->items[cab->item_count++];
    memset(it, 0, sizeof(*it));
    it->robj_id = deduce_robj_id(path);
    it->type = VOBJ_TYPE_TEXT;
    it->is_dir = TRUE;
    strncpy(it->name, label, sizeof(it->name) - 1);
    strncpy(it->path, path, sizeof(it->path) - 1);
    it->size_bytes = 0;
    it->icon_tag = tag;
    it->category = "folder/";
}

static void cabinet_sel_mem_save(CABINET_EXPLORER *cab, const char *dir, const char *sel_path) {
    if (!cab || !sel_path || sel_path[0] == '\0') return;
    const char *norm_dir = dir ? dir : "";
    for (int i = 0; i < cab->sel_mem_count; i++) {
        if (strcmp(cab->sel_mem[i].dir, norm_dir) == 0) {
            strncpy(cab->sel_mem[i].sel_path, sel_path, sizeof(cab->sel_mem[i].sel_path) - 1);
            cab->sel_mem[i].sel_path[sizeof(cab->sel_mem[i].sel_path) - 1] = '\0';
            return;
        }
    }
    if (cab->sel_mem_count >= CAB_SEL_MEM_MAX) {
        for (int i = 1; i < CAB_SEL_MEM_MAX; i++) {
            cab->sel_mem[i - 1] = cab->sel_mem[i];
        }
        cab->sel_mem_count = CAB_SEL_MEM_MAX - 1;
    }
    CAB_SEL_MEM *m = &cab->sel_mem[cab->sel_mem_count++];
    strncpy(m->dir, norm_dir, sizeof(m->dir) - 1);
    m->dir[sizeof(m->dir) - 1] = '\0';
    strncpy(m->sel_path, sel_path, sizeof(m->sel_path) - 1);
    m->sel_path[sizeof(m->sel_path) - 1] = '\0';
}

static const char *cabinet_sel_mem_lookup(const CABINET_EXPLORER *cab, const char *dir) {
    if (!cab) return NULL;
    const char *norm_dir = dir ? dir : "";
    for (int i = 0; i < cab->sel_mem_count; i++) {
        if (strcmp(cab->sel_mem[i].dir, norm_dir) == 0) {
            return cab->sel_mem[i].sel_path[0] ? cab->sel_mem[i].sel_path : NULL;
        }
    }
    return NULL;
}

static void cabinet_save_current_selection(CABINET_EXPLORER *cab) {
    if (!cab || cab->selected_idx < 0 || cab->selected_idx >= cab->item_count) return;
    const CABINET_ITEM *it = &cab->items[cab->selected_idx];
    if (strcmp(it->name, "..") == 0 || it->path[0] == '\0') return;
    cabinet_sel_mem_save(cab, cab->current_dir, it->path);
    if (cab->history_idx >= 0 && cab->history_idx < cab->history_count) {
        strncpy(cab->history_sel[cab->history_idx], it->path, sizeof(cab->history_sel[0]) - 1);
        cab->history_sel[cab->history_idx][sizeof(cab->history_sel[0]) - 1] = '\0';
    }
}

static BOOL cabinet_is_child_of(const char *child_dir, const char *parent_dir) {
    if (!child_dir || child_dir[0] == '\0') return FALSE;
    if (!parent_dir || parent_dir[0] == '\0') return TRUE;
    size_t plen = strlen(parent_dir);
    return (strncmp(child_dir, parent_dir, plen) == 0 && child_dir[plen] == '/') ? TRUE : FALSE;
}

static void cabinet_restore_selection(CABINET_EXPLORER *cab, const char *prefer_path) {
    if (!cab || cab->item_count <= 0) return;
    const char *target = (prefer_path && prefer_path[0] != '\0')
                           ? prefer_path
                           : cabinet_sel_mem_lookup(cab, cab->current_dir);
    if (!target || target[0] == '\0') {
        cab_sel_single(cab, 0);
        return;
    }
    for (int i = 0; i < cab->item_count; i++) {
        if (strcmp(cab->items[i].path, target) == 0) {
            cab_sel_single(cab, i);
            if (cab->view_mode == CAB_VIEW_GRID) {
                cab_grid_keep_visible(cab, 560, 360);
            } else {
                if (i >= 10) cab->scroll_offset = i - 3;
                else cab->scroll_offset = 0;
            }
            return;
        }
    }
    cab_sel_single(cab, 0);
}

static void cabinet_history_record(CABINET_EXPLORER *cab, const char *dir_path) {
    if (!cab) return;
    const char *norm = dir_path ? dir_path : "";
    if (cab->history_idx >= 0 && cab->history_idx < cab->history_count &&
        strcmp(cab->history[cab->history_idx], norm) == 0) {
        return;
    }
    if (cab->history_idx + 1 >= CAB_MAX_HISTORY) {
        for (int i = 1; i < CAB_MAX_HISTORY; i++) {
            memcpy(cab->history[i - 1], cab->history[i], sizeof(cab->history[0]));
            memcpy(cab->history_sel[i - 1], cab->history_sel[i], sizeof(cab->history_sel[0]));
        }
        cab->history_idx = CAB_MAX_HISTORY - 2;
    }
    cab->history_idx++;
    strncpy(cab->history[cab->history_idx], norm, sizeof(cab->history[0]) - 1);
    cab->history[cab->history_idx][sizeof(cab->history[0]) - 1] = '\0';
    cab->history_sel[cab->history_idx][0] = '\0';
    cab->history_count = cab->history_idx + 1;
}

/* Append all currently mounted B-System Volumes (e.g. /SYS, /ANDERS, /MSX) as
 * top-level folder items at the Cabinet root. */
static void cabinet_append_mounted_volumes(CABINET_EXPLORER *cab) {
    if (!cab) return;
    int nvol = vol_mounted_count();
    for (int i = 0; i < nvol && cab->item_count < MAX_CABINET_ITEMS; i++) {
        Volume *v = vol_get_mounted(i);
        if (!v) continue;
        const char *vn = vol_name(v);
        if (!vn || !vn[0]) continue;

        char vpath[128];
        if (vn[0] == '/') {
            strncpy(vpath, vn, sizeof(vpath) - 1);
            vpath[sizeof(vpath) - 1] = '\0';
        } else {
            snprintf(vpath, sizeof(vpath), "/%s", vn);
        }

        /* Avoid duplicates if already listed */
        BOOL dup = FALSE;
        for (int j = 0; j < cab->item_count; j++) {
            if (strcmp(cab->items[j].path, vpath) == 0) { dup = TRUE; break; }
        }
        if (dup) continue;

        CABINET_ITEM *it = &cab->items[cab->item_count++];
        memset(it, 0, sizeof(*it));
        it->robj_id    = 0;
        it->type       = VOBJ_TYPE_TEXT;
        it->is_dir     = TRUE;
        snprintf(it->name, sizeof(it->name), "%s", vpath);
        strncpy(it->path, vpath, sizeof(it->path) - 1);
        it->size_bytes = 0;
        it->icon_tag   = "[vol]";
        it->category   = "Volumes";
    }
}

/* Open a mounted B-System Volume directory via VFS (works on POSIX, UEFI, ARM64/yoko4, PC-98). */
static void cabinet_open_vfs_dir(CABINET_EXPLORER *cab, const char *dir_path) {
    if (!cab || !dir_path || !dir_path[0]) return;

    cab->item_count       = 0;
    cab->selected_idx     = 0;
    cab->hovered_idx      = -1;
    cab->scroll_offset    = 0;
    cab->grid_scroll_rows = 0;
    strncpy(cab->current_dir, dir_path, sizeof(cab->current_dir) - 1);
    cab->current_dir[sizeof(cab->current_dir) - 1] = '\0';
    strncpy(cab->current_label, dir_path, sizeof(cab->current_label) - 1);
    cab->current_label[sizeof(cab->current_label) - 1] = '\0';

    /* Parent ".." item returning to parent folder or Cabinet Mounted Volumes root */
    char parent_dir[128] = "";
    const char *last_sl = strrchr(dir_path, '/');
    if (last_sl && last_sl > dir_path) {
        size_t plen = (size_t)(last_sl - dir_path);
        if (plen >= sizeof(parent_dir)) plen = sizeof(parent_dir) - 1;
        memcpy(parent_dir, dir_path, plen);
        parent_dir[plen] = '\0';
    }
    if (cab->item_count < MAX_CABINET_ITEMS) {
        CABINET_ITEM *up = &cab->items[cab->item_count++];
        memset(up, 0, sizeof(*up));
        up->is_dir   = TRUE;
        up->type     = VOBJ_TYPE_TEXT;
        up->icon_tag = "[dir]";
        up->category = "Volumes";
        strncpy(up->name, "..", sizeof(up->name) - 1);
        strncpy(up->path, parent_dir, sizeof(up->path) - 1);
    }

    VfsEntry entries[64];
    int count = vfs_list_dir(dir_path, entries, 64);
    for (int i = 0; i < count && cab->item_count < MAX_CABINET_ITEMS; i++) {
        if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0) continue;
        char full_path[128];
        vfs_child_path(full_path, sizeof(full_path), dir_path, entries[i].name, entries[i].fid);
        CABINET_ITEM *it = &cab->items[cab->item_count++];
        memset(it, 0, sizeof(*it));
        it->robj_id = (entries[i].fid != VFS_NO_FID) ? (ID)entries[i].fid : (100 + cab->item_count);
        it->is_dir  = entries[i].is_dir ? TRUE : FALSE;
        if (it->is_dir) {
            it->type     = VOBJ_TYPE_TEXT;
            it->icon_tag = "[dir]";
        } else {
            int len = (int)strlen(entries[i].name);
            BOOL is_img = (len > 4 && (strcmp(entries[i].name + len - 4, ".png") == 0 ||
                                       strcmp(entries[i].name + len - 4, ".gif") == 0));
            it->type     = is_img ? VOBJ_TYPE_DRAW : VOBJ_TYPE_TEXT;
            it->icon_tag = is_img ? "[img]" : "[tad]";
        }
        strncpy(it->name, entries[i].name, sizeof(it->name) - 1);
        vfs_display_path(full_path, it->path, sizeof(it->path));
        it->size_bytes = entries[i].size;
        it->category   = dir_path;
    }
    cab_sel_single(cab, 0);
}

/* Open Cabinet root: show mounted B-System Volumes + five canonical books & shelves */
static void cabinet_open_root_ex(CABINET_EXPLORER *cab, BOOL record_history) {
    char prev_dir[128];
    strncpy(prev_dir, cab->current_dir, sizeof(prev_dir) - 1);
    prev_dir[sizeof(prev_dir) - 1] = '\0';
    cabinet_save_current_selection(cab);

    cab->item_count = 0;
    cab->selected_idx = 0;
    cab->hovered_idx = -1;
    cab->scroll_offset = 0;
    cab->grid_scroll_rows = 0;
    cab->current_dir[0] = '\0';
    snprintf(cab->current_label, sizeof(cab->current_label), "Volumes & Books");

    /* 1. Canonical books & shelves */
    cabinet_add_folder_item(cab, "B-Book",        "tad_bin/b-book",   "[b-book]");
    cabinet_add_folder_item(cab, "B-Media",       "tad_bin/b-media",  "[b-media]");
    cabinet_add_folder_item(cab, "B-Spec",        "tad_bin/b-spec",   "[b-spec]");
    cabinet_add_folder_item(cab, "B-System",      "tad_bin/b-system", "[b-system]");
    cabinet_add_folder_item(cab, "Osal Book",     "tad_bin/osal",     "[osal]");
    cabinet_add_folder_item(cab, "Markdown Docs", "doc/md",           "[md]");
    cabinet_add_folder_item(cab, "Texts",         "assets/texts",     "[txt]");
    cabinet_add_folder_item(cab, "Icons",         "assets/icons",     "[img]");
    cabinet_add_folder_item(cab, "Store",         "btron_store",      "[doc]");

    /* 2. Live Mounted B-System Volumes (e.g. /SYS, /ANDERS, /MSX, /BTRON-*) */
    cabinet_append_mounted_volumes(cab);

    if (record_history) {
        cabinet_history_record(cab, "");
    }
    const char *prefer = NULL;
    if (record_history && prev_dir[0] != '\0') {
        prefer = prev_dir;
        cabinet_sel_mem_save(cab, "", prev_dir);
    } else if (!record_history && cab->history_idx >= 0 && cab->history_idx < cab->history_count) {
        prefer = cab->history_sel[cab->history_idx];
    }
    cabinet_restore_selection(cab, prefer);
    cabinet_save_current_selection(cab);
    snprintf(cab->status_msg, sizeof(cab->status_msg),
             "Cabinet Ready. %d book & document folders.", cab->item_count);
}

static void cabinet_open_root(CABINET_EXPLORER *cab) {
    cabinet_open_root_ex(cab, TRUE);
}

/* Open a single folder level (non-recursive) with ".." parent navigation */
static void cabinet_open_dir_ex(CABINET_EXPLORER *cab, const char *dir_path, BOOL record_history) {
    if (!cab) return;
    if (!dir_path || dir_path[0] == '\0') {
        cabinet_open_root_ex(cab, record_history);
        return;
    }

    /* Copy dir_path & prev_dir before modifying cab->items[], since callers pass items[idx].path */
    char target_dir[128];
    strncpy(target_dir, dir_path, sizeof(target_dir) - 1);
    target_dir[sizeof(target_dir) - 1] = '\0';

    /* Mounted B-System Volume path (e.g. /SYS, /ANDERS, /MSX) -> open via VFS */
    if (target_dir[0] == '/') {
        const char *suf = NULL;
        if (vol_find_by_prefix(target_dir, &suf) != NULL) {
            cabinet_save_current_selection(cab);
            cabinet_open_vfs_dir(cab, target_dir);
            if (record_history) {
                cabinet_history_record(cab, target_dir);
            }
            return;
        }
    }

    char prev_dir[128];
    strncpy(prev_dir, cab->current_dir, sizeof(prev_dir) - 1);
    prev_dir[sizeof(prev_dir) - 1] = '\0';
    cabinet_save_current_selection(cab);

    DIR *d = opendir(target_dir);
    if (!d) {
        cabinet_open_root_ex(cab, record_history);
        return;
    }

    cab->item_count = 0;
    cab->selected_idx = 0;
    cab->hovered_idx = -1;
    cab->scroll_offset = 0;
    cab->grid_scroll_rows = 0;
    strncpy(cab->current_dir, target_dir, sizeof(cab->current_dir) - 1);
    cab->current_dir[sizeof(cab->current_dir) - 1] = '\0';

    const char *leaf = strrchr(target_dir, '/');
    leaf = leaf ? (leaf + 1) : target_dir;
    snprintf(cab->current_label, sizeof(cab->current_label), "%s", cabinet_folder_label(leaf));

    /* Compute parent path: top-level book/shelf folders return to Cabinet root ("") */
    char parent_path[128];
    parent_path[0] = '\0';
    if (strcmp(target_dir, "tad_bin/b-book") != 0 &&
        strcmp(target_dir, "tad_bin/b-media") != 0 &&
        strcmp(target_dir, "tad_bin/b-spec") != 0 &&
        strcmp(target_dir, "tad_bin/b-system") != 0 &&
        strcmp(target_dir, "tad_bin/osal") != 0 &&
        strcmp(target_dir, "doc/md") != 0 &&
        strcmp(target_dir, "assets/texts") != 0 &&
        strcmp(target_dir, "assets/icons") != 0 &&
        strcmp(target_dir, "btron_store") != 0) {
        const char *slash = strrchr(target_dir, '/');
        if (slash && slash > target_dir) {
            size_t plen = (size_t)(slash - target_dir);
            if (plen >= sizeof(parent_path)) plen = sizeof(parent_path) - 1;
            memcpy(parent_path, target_dir, plen);
            parent_path[plen] = '\0';
            if (strcmp(parent_path, "tad_bin") == 0) parent_path[0] = '\0';
        }
    }

    /* Row 0: parent directory link ".." */
    if (cab->item_count < MAX_CABINET_ITEMS) {
        CABINET_ITEM *up = &cab->items[cab->item_count++];
        memset(up, 0, sizeof(*up));
        up->robj_id = 0;
        up->type = VOBJ_TYPE_TEXT;
        up->is_dir = TRUE;
        snprintf(up->name, sizeof(up->name), "..");
        strncpy(up->path, parent_path, sizeof(up->path) - 1);
        up->icon_tag = "[dir]";
        up->category = "parent/";
    }

    /* Osal Book uses index.tad as its real Master TOC (not a duplicate of a titled .tad) */
    int skip_index_tad = (strstr(target_dir, "osal") == NULL) && dir_has_titled_tad(target_dir);
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;

        char sub_path[256];
        snprintf(sub_path, sizeof(sub_path), "%s/%s", target_dir, de->d_name);

        struct stat st;
        if (stat(sub_path, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            if (cabinet_is_asset_dir(de->d_name)) continue;
            cabinet_add_folder_item(cab, cabinet_folder_label(de->d_name), sub_path, "[dir]");
        } else if (S_ISREG(st.st_mode)) {
            int len = strlen(de->d_name);
            BOOL is_tad = (len > 4 && strcmp(de->d_name + len - 4, ".tad") == 0);
            BOOL is_md  = (len > 3 && strcmp(de->d_name + len - 3, ".md") == 0);
            BOOL is_txt = (len > 4 && strcmp(de->d_name + len - 4, ".txt") == 0);
            BOOL is_png = (len > 4 && (strcmp(de->d_name + len - 4, ".png") == 0 || strcmp(de->d_name + len - 4, ".PNG") == 0));
            BOOL is_gif = (len > 4 && (strcmp(de->d_name + len - 4, ".gif") == 0 || strcmp(de->d_name + len - 4, ".GIF") == 0));

            if (is_tad || is_md || is_txt || is_png || is_gif) {
                /* Skip .tad.txt companions or duplicate index.tad when a titled .tad exists */
                if (is_tad && strcmp(de->d_name, "index.tad") == 0 && skip_index_tad) {
                    continue;
                }
                if (is_txt && strstr(de->d_name, ".tad.txt")) {
                    continue;
                }

                if (cab->item_count < MAX_CABINET_ITEMS) {
                    CABINET_ITEM *it = &cab->items[cab->item_count++];
                    memset(it, 0, sizeof(*it));
                    it->robj_id = deduce_robj_id(sub_path);
                    it->is_dir = FALSE;
                    if (is_png || is_gif) {
                        it->type = VOBJ_TYPE_DRAW;
                        it->icon_tag = "[img]";
                    } else if (is_md) {
                        it->type = VOBJ_TYPE_TEXT;
                        it->icon_tag = "[md]";
                    } else if (is_txt) {
                        it->type = VOBJ_TYPE_TEXT;
                        it->icon_tag = "[txt]";
                    } else {
                        it->type = VOBJ_TYPE_TEXT;
                        it->icon_tag = deduce_icon_tag(sub_path);
                    }
                    get_friendly_title(sub_path, de->d_name, it->name, sizeof(it->name));
                    strncpy(it->path, sub_path, sizeof(it->path) - 1);
                    it->size_bytes = (UW)st.st_size;
                    it->category = deduce_toc_path(sub_path);
                }
            }
        }
    }
    closedir(d);

    cabinet_sort_items(cab);
    if (record_history) {
        cabinet_history_record(cab, target_dir);
    }
    const char *prefer = NULL;
    if (record_history && cabinet_is_child_of(prev_dir, target_dir)) {
        prefer = prev_dir;
        cabinet_sel_mem_save(cab, target_dir, prev_dir);
    } else if (!record_history && cab->history_idx >= 0 && cab->history_idx < cab->history_count) {
        prefer = cab->history_sel[cab->history_idx];
    }
    cabinet_restore_selection(cab, prefer);
    cabinet_save_current_selection(cab);
    snprintf(cab->status_msg, sizeof(cab->status_msg),
             "[%s] %d items.", cab->current_label, cab->item_count);
}

static void cabinet_open_dir(CABINET_EXPLORER *cab, const char *dir_path) {
    if (!cab) return;
    const char *target = dir_path ? dir_path : "";
    /* Going up via ".." to the previous history entry steps BACK in history
     * (preserving the forward chain) and selects the child folder back-link. */
    if (cabinet_is_child_of(cab->current_dir, target) &&
        cab->history_idx > 0 &&
        strcmp(cab->history[cab->history_idx - 1], target) == 0) {
        char child_dir[128];
        strncpy(child_dir, cab->current_dir, sizeof(child_dir) - 1);
        child_dir[sizeof(child_dir) - 1] = '\0';
        cabinet_save_current_selection(cab);
        cab->history_idx--;
        cabinet_open_dir_ex(cab, cab->history[cab->history_idx], FALSE);
        cabinet_restore_selection(cab, child_dir);
        cabinet_save_current_selection(cab);
        return;
    }
    /* Re-entering the next history entry steps FORWARD (preserving the rest of the forward chain). */
    if (cab->history_idx >= 0 && cab->history_idx + 1 < cab->history_count &&
        strcmp(cab->history[cab->history_idx + 1], target) == 0) {
        cabinet_save_current_selection(cab);
        cab->history_idx++;
        cabinet_open_dir_ex(cab, cab->history[cab->history_idx], FALSE);
        return;
    }
    cabinet_open_dir_ex(cab, target, TRUE);
}

static BOOL cabinet_can_go_back_ex(const CABINET_EXPLORER *cab) {
    return (cab && cab->history_idx > 0);
}

static BOOL cabinet_can_go_forward_ex(const CABINET_EXPLORER *cab) {
    return (cab && cab->history_idx >= 0 && cab->history_idx + 1 < cab->history_count);
}

static void cabinet_go_back_ex(CABINET_EXPLORER *cab) {
    if (!cabinet_can_go_back_ex(cab)) return;
    char prev_dir[128];
    strncpy(prev_dir, cab->current_dir, sizeof(prev_dir) - 1);
    prev_dir[sizeof(prev_dir) - 1] = '\0';
    cabinet_save_current_selection(cab);
    cab->history_idx--;
    cabinet_open_dir_ex(cab, cab->history[cab->history_idx], FALSE);
    if (cabinet_is_child_of(prev_dir, cab->current_dir)) {
        cabinet_restore_selection(cab, prev_dir);
        cabinet_save_current_selection(cab);
    }
}

static void cabinet_go_forward_ex(CABINET_EXPLORER *cab) {
    if (!cabinet_can_go_forward_ex(cab)) return;
    cabinet_save_current_selection(cab);
    cab->history_idx++;
    cabinet_open_dir_ex(cab, cab->history[cab->history_idx], FALSE);
}

static void cabinet_go_home_ex(CABINET_EXPLORER *cab) {
    if (!cab || cab->current_dir[0] == '\0') return;
    cabinet_open_root_ex(cab, TRUE);
}

BOOL cabinet_can_go_back(void)    { return cabinet_can_go_back_ex(s_cab_default); }
BOOL cabinet_can_go_forward(void) { return cabinet_can_go_forward_ex(s_cab_default); }
void cabinet_go_back(void)        { cabinet_go_back_ex(s_cab_default); }
void cabinet_go_forward(void)     { cabinet_go_forward_ex(s_cab_default); }
void cabinet_go_home(void)        { cabinet_go_home_ex(s_cab_default); }

const char *cabinet_current_dir(void) {
    return s_cab_default ? s_cab_default->current_dir : "";
}
#else
static void cabinet_save_current_selection(CABINET_EXPLORER *cab) {
    (void)cab;
}
#endif

static const char* deduce_gif_icon(const CABINET_ITEM *it) {
    if (!it) return "tad_browser";
    if (it->is_dir) return "workbench";
    if (it->type == VOBJ_TYPE_DRAW) return "paint";
    if (strstr(it->path, "shared_data")) return "notebook";
    if (strstr(it->path, "b-hmi")) return "appearance";
    if (strstr(it->path, "B-Core") || strstr(it->path, "kernel")) return "system";
    if (strstr(it->path, "b-free")) return "workbench";
    return "tad_browser";
}

#if !BTRON_HOSTED
static void cabinet_open_baremetal_root(CABINET_EXPLORER *cab) {
    if (!cab) return;
    cab->item_count       = 0;
    cab->selected_idx     = 0;
    cab->hovered_idx      = -1;
    cab->scroll_offset    = 0;
    cab->grid_scroll_rows = 0;
    cab->current_dir[0]   = '\0';
    snprintf(cab->current_label, sizeof(cab->current_label), "Volumes");

    int nvol = vol_mounted_count();
    for (int i = 0; i < nvol && cab->item_count < MAX_CABINET_ITEMS; i++) {
        Volume *v = vol_get_mounted(i);
        if (!v) continue;
        const char *vn = vol_name(v);
        if (!vn || !vn[0]) continue;
        char vpath[128];
        if (vn[0] == '/') {
            strncpy(vpath, vn, sizeof(vpath) - 1);
            vpath[sizeof(vpath) - 1] = '\0';
        } else {
            snprintf(vpath, sizeof(vpath), "/%s", vn);
        }
        CABINET_ITEM *it = &cab->items[cab->item_count++];
        memset(it, 0, sizeof(*it));
        it->robj_id    = 0;
        it->type       = VOBJ_TYPE_TEXT;
        it->is_dir     = TRUE;
        snprintf(it->name, sizeof(it->name), "%s", vpath);
        strncpy(it->path, vpath, sizeof(it->path) - 1);
        it->size_bytes = 0;
        it->icon_tag   = "[vol]";
        it->category   = "Volumes";
    }
    cab_sel_single(cab, 0);
}

static void cabinet_open_dir(CABINET_EXPLORER *cab, const char *dir_path) {
    if (!cab) return;
    if (!dir_path || dir_path[0] == '\0') {
        cabinet_open_baremetal_root(cab);
        return;
    }
    cab->item_count       = 0;
    cab->selected_idx     = 0;
    cab->hovered_idx      = -1;
    cab->scroll_offset    = 0;
    cab->grid_scroll_rows = 0;
    strncpy(cab->current_dir, dir_path, sizeof(cab->current_dir) - 1);
    cab->current_dir[sizeof(cab->current_dir) - 1] = '\0';
    strncpy(cab->current_label, dir_path, sizeof(cab->current_label) - 1);
    cab->current_label[sizeof(cab->current_label) - 1] = '\0';

    char parent_dir[128] = "";
    const char *last_sl = strrchr(dir_path, '/');
    if (last_sl && last_sl > dir_path) {
        size_t plen = (size_t)(last_sl - dir_path);
        if (plen >= sizeof(parent_dir)) plen = sizeof(parent_dir) - 1;
        memcpy(parent_dir, dir_path, plen);
        parent_dir[plen] = '\0';
    }
    CABINET_ITEM *up = &cab->items[cab->item_count++];
    memset(up, 0, sizeof(*up));
    up->is_dir   = TRUE;
    up->type     = VOBJ_TYPE_TEXT;
    up->icon_tag = "[dir]";
    up->category = "Volumes";
    strncpy(up->name, "..", sizeof(up->name) - 1);
    strncpy(up->path, parent_dir, sizeof(up->path) - 1);

    VfsEntry entries[64];
    int count = vfs_list_dir(dir_path, entries, 64);
    for (int i = 0; i < count && cab->item_count < MAX_CABINET_ITEMS; i++) {
        if (strcmp(entries[i].name, ".") == 0 || strcmp(entries[i].name, "..") == 0) continue;
        char full_path[128];
        vfs_child_path(full_path, sizeof(full_path), dir_path, entries[i].name, entries[i].fid);
        CABINET_ITEM *it = &cab->items[cab->item_count++];
        memset(it, 0, sizeof(*it));
        it->robj_id = (entries[i].fid != VFS_NO_FID) ? (ID)entries[i].fid : (100 + cab->item_count);
        it->is_dir  = entries[i].is_dir ? TRUE : FALSE;
        if (it->is_dir) {
            it->type     = VOBJ_TYPE_TEXT;
            it->icon_tag = "[dir]";
        } else {
            int len = (int)strlen(entries[i].name);
            BOOL is_img = (len > 4 && (strcmp(entries[i].name + len - 4, ".png") == 0 ||
                                       strcmp(entries[i].name + len - 4, ".gif") == 0));
            it->type     = is_img ? VOBJ_TYPE_DRAW : VOBJ_TYPE_TEXT;
            it->icon_tag = is_img ? "[img]" : "[tad]";
        }
        strncpy(it->name, entries[i].name, sizeof(it->name) - 1);
        vfs_display_path(full_path, it->path, sizeof(it->path));
        it->size_bytes = entries[i].size;
        it->category   = dir_path;
    }
    cab_sel_single(cab, 0);
}
#endif

static void cabinet_init_defaults(CABINET_EXPLORER *cab) {
    BOOL saved_in_use = cab->in_use;
    WND *saved_wnd    = cab->wnd;
    APP_MENU_BAR saved_menu = cab->menu_bar;
    memset(cab, 0, sizeof(CABINET_EXPLORER));
    cab->in_use = saved_in_use;
    cab->wnd    = saved_wnd;
    cab->menu_bar = saved_menu;
    cab->selected_idx = 0;
    cab->anchor_idx = 0;
    cab->hovered_idx = -1;
    cab->last_click_idx = -1;
    cab->dnd_hover_folder_idx = -1;
    cab->pending_collapse_idx = -1;
    cab->scroll_offset = 0;
    cab->view_mode = CAB_VIEW_LIST;
    cab->history_idx = -1;
    cab->history_count = 0;

#if BTRON_HOSTED
    /* Group canonical books and document shelves into top-level folders */
    cabinet_open_root(cab);
    if (cab->item_count > 0) {
        cab_sel_single(cab, cab->selected_idx);
        return;
    }
#else
    /* Bare-metal root: list all mounted B-System Volumes (/SYS, /ANDERS, /MSX, etc.) */
    cabinet_open_baremetal_root(cab);
    if (cab->item_count > 0) {
        snprintf(cab->status_msg, sizeof(cab->status_msg),
                 "Cabinet Ready. %d Mounted Volume(s).", cab->item_count);
        return;
    }
#endif

    /* Fallback static list for freestanding embedded environments */
    int n = 0;
    cab->items[n++] = (CABINET_ITEM){ 101, VOBJ_TYPE_TEXT, FALSE, "BTRON3 3.20 Specification Book", "tad_bin/b-spec/01_btron3_spec.tad", 3996, "[b-spec]", "b-spec/" };
    cab->items[n++] = (CABINET_ITEM){ 102, VOBJ_TYPE_TEXT, FALSE, "B-Core InterCore Streaming Protocol Book", "tad_bin/b-media/02_bcore_book.tad", 1377, "[b-media]", "b-media/" };
    cab->items[n++] = (CABINET_ITEM){ 103, VOBJ_TYPE_TEXT, FALSE, "B-System Operating System Book", "tad_bin/b-system/03_bsystem_book.tad", 1472, "[b-system]", "b-system/" };
    cab->items[n++] = (CABINET_ITEM){ 111, VOBJ_TYPE_TEXT, FALSE, "Data Types & Error Codes", "tad_bin/b-spec/shared_data/data_type.tad", 10022, "[b-spec]", "shared_data/" };
    cab->item_count = n;
    cabinet_sort_items(cab);
    strncpy(cab->status_msg, "Cabinet Ready (Embedded Static Fallback).", sizeof(cab->status_msg) - 1);
}

#define CMENU_HDR_COUNT     5
#define CMENU_HDR_FILE      0
#define CMENU_HDR_EDIT      1
#define CMENU_HDR_VIEW      2
#define CMENU_HDR_VOBJ      3
#define CMENU_HDR_HELP      4

#define CMENU_DROPDOWN_WIDTH 250
#define CMENU_ROW_HEIGHT    20

enum {
    CCMD_NONE = 0,
    /* File */
    CCMD_FILE_OPEN = 10,
    CCMD_FILE_VIEW_TAD,
    CCMD_FILE_NEW,
    CCMD_FILE_DUPLICATE,
    CCMD_FILE_DELETE,
    CCMD_FILE_CLOSE,
    /* Edit */
    CCMD_EDIT_SELECT_ALL = 20,
    CCMD_EDIT_DESELECT,
    CCMD_EDIT_RENAME,
    CCMD_EDIT_PROPERTIES,
    /* View */
    CCMD_VIEW_LIST = 30,
    CCMD_VIEW_GRID,
    CCMD_VIEW_SORT_NAME,
    CCMD_VIEW_SORT_DATE,
    CCMD_VIEW_SORT_SIZE,
    CCMD_VIEW_SORT_TYPE,
    CCMD_VIEW_REFRESH,
    /* VObj */
    CCMD_VOBJ_CREATE_LINK = 40,
    CCMD_VOBJ_MOVE,
    CCMD_VOBJ_GLOBAL_INDEX,
    /* Help */
    CCMD_HELP_ABOUT = 50,
    CCMD_HELP_GUIDE
};

static void cab_sync_menu_state(CABINET_EXPLORER *cab) {
    cab->active_menu = cab->menu_bar.active_menu;
    cab->hover_menu = cab->menu_bar.hover_menu;
    cab->hover_item = cab->menu_bar.hover_item;
}

static void cab_init_menu_bar(CABINET_EXPLORER *cab) {
    app_menu_init(&cab->menu_bar, APP_MENU_STYLE_CLASSIC_3D);

    int h0 = app_menu_add_header(&cab->menu_bar, "ファイル(F)", 88);
    app_menu_add_item(&cab->menu_bar, h0, "実身を開く (Open)", "Enter", CCMD_FILE_OPEN, TRUE);
    app_menu_add_item(&cab->menu_bar, h0, "実身を閲覧 (View)", "Space", CCMD_FILE_VIEW_TAD, TRUE);
    app_menu_add_item(&cab->menu_bar, h0, "新規実身の作成 (New)", "Ctrl+N", CCMD_FILE_NEW, TRUE);
    app_menu_add_separator(&cab->menu_bar, h0);
    app_menu_add_item(&cab->menu_bar, h0, "実身の複製 (Duplicate)", "Ctrl+D", CCMD_FILE_DUPLICATE, TRUE);
    app_menu_add_separator(&cab->menu_bar, h0);
    app_menu_add_item(&cab->menu_bar, h0, "閉じる (Close)", "Ctrl+W", CCMD_FILE_CLOSE, TRUE);

    int h1 = app_menu_add_header(&cab->menu_bar, "編集(E)", 64);
    app_menu_add_item(&cab->menu_bar, h1, "すべて選択 (Select All)", "Ctrl+A", CCMD_EDIT_SELECT_ALL, TRUE);
    app_menu_add_item(&cab->menu_bar, h1, "選択解除 (Deselect)", "Esc", CCMD_EDIT_DESELECT, TRUE);
    app_menu_add_separator(&cab->menu_bar, h1);
    app_menu_add_item(&cab->menu_bar, h1, "名称変更 (Rename)", "F2", CCMD_EDIT_RENAME, TRUE);
    app_menu_add_item(&cab->menu_bar, h1, "属性 (Properties...)", "Alt+Enter", CCMD_EDIT_PROPERTIES, TRUE);

    int h2 = app_menu_add_header(&cab->menu_bar, "表示(V)", 64);
    app_menu_add_item(&cab->menu_bar, h2, "一覧表示 (List View)", "Ctrl+1", CCMD_VIEW_LIST, TRUE);
    app_menu_add_item(&cab->menu_bar, h2, "アイコン表示 (Icon View)", "Ctrl+2", CCMD_VIEW_GRID, TRUE);
    app_menu_add_separator(&cab->menu_bar, h2);
    app_menu_add_item(&cab->menu_bar, h2, "名前順で整列 (Sort Name)", "F6", CCMD_VIEW_SORT_NAME, TRUE);
    app_menu_add_item(&cab->menu_bar, h2, "日付順で整列 (Sort Date)", "F7", CCMD_VIEW_SORT_DATE, TRUE);
    app_menu_add_item(&cab->menu_bar, h2, "サイズ順で整列 (Sort Size)", "F8", CCMD_VIEW_SORT_SIZE, TRUE);
    app_menu_add_item(&cab->menu_bar, h2, "種類順で整列 (Sort Type)", "F9", CCMD_VIEW_SORT_TYPE, TRUE);
    app_menu_add_item(&cab->menu_bar, h2, "再走査・更新 (Rescan)", "F5", CCMD_VIEW_REFRESH, TRUE);

    int h3 = app_menu_add_header(&cab->menu_bar, "仮身(O)", 64);
    app_menu_add_item(&cab->menu_bar, h3, "仮身リンク作成 (New Link)", "Ctrl+L", CCMD_VOBJ_CREATE_LINK, TRUE);
    app_menu_add_item(&cab->menu_bar, h3, "キャビネット移動 (Move...)", "", CCMD_VOBJ_MOVE, TRUE);
    app_menu_add_item(&cab->menu_bar, h3, "総索引 (Global Index)", "Ctrl+I", CCMD_VOBJ_GLOBAL_INDEX, TRUE);

    int h4 = app_menu_add_header(&cab->menu_bar, "ヘルプ(H)", 72);
    app_menu_add_item(&cab->menu_bar, h4, "キャビネット について (About)", "", CCMD_HELP_ABOUT, TRUE);
    app_menu_add_item(&cab->menu_bar, h4, "実身・仮身モデル解説 (Guide)", "", CCMD_HELP_GUIDE, TRUE);

    cab_sync_menu_state(cab);
}

WND* open_vobj_about_window(void) {
    return app_menu_create_about_dialog("Cabinet", "実身・仮身",
                                        "Cleanroom BTRON Object Manager",
                                        "Brought to B-System by 5HT",
                                        280, 180);
}

static void cab_resolve_drop_dir(const CABINET_EXPLORER *cab, int folder_idx, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!cab) return;
    if (folder_idx >= 0 && folder_idx < cab->item_count &&
        cab->items[folder_idx].is_dir && strcmp(cab->items[folder_idx].name, "..") != 0) {
        strncpy(out, cab->items[folder_idx].path, cap - 1);
        out[cap - 1] = '\0';
        return;
    }
    if (cab->current_dir[0] != '\0') {
        strncpy(out, cab->current_dir, cap - 1);
        out[cap - 1] = '\0';
    }
}

static int cab_hit_test_item(const CABINET_EXPLORER *cab, H dev_w, H dev_h, H rel_x, H rel_y) {
    int start_y = 26;
    if (rel_y < start_y || rel_y >= dev_h - 24) return -1;
    if (cab->view_mode == CAB_VIEW_GRID) {
        int cols, col_w, row_h;
        cab_grid_metrics(dev_w, dev_h, &cols, &col_w, &row_h, NULL);
        if (rel_x >= 12 && rel_x < dev_w - CAB_SBAR_W) {
            int c = (rel_x - 12) / col_w;
            int r = cab->grid_scroll_rows + (rel_y - start_y) / row_h;
            if (c >= 0 && c < cols) {
                int calc = r * cols + c;
                if (calc >= 0 && calc < cab->item_count) return calc;
            }
        }
    } else if (rel_x < dev_w - CAB_SBAR_W) {
        int row = (rel_y - start_y) / 22;
        int calc = cab->scroll_offset + row;
        if (calc >= 0 && calc < cab->item_count) return calc;
    }
    return -1;
}

static BOOL cab_rects_intersect(const RECT *a, const RECT *b) {
    return (a->left < b->right && a->right > b->left &&
            a->top < b->bottom && a->bottom > b->top) ? TRUE : FALSE;
}

static BOOL cab_item_viewport_rect(const CABINET_EXPLORER *cab, int idx, H dev_w, H dev_h, RECT *out) {
    if (!cab || !out || idx < 0 || idx >= cab->item_count) return FALSE;
    int start_y = 26;
    if (cab->view_mode == CAB_VIEW_GRID) {
        int cols, col_w, row_h;
        cab_grid_metrics(dev_w, dev_h, &cols, &col_w, &row_h, NULL);
        int col = idx % cols;
        int row = idx / cols;
        if (row < cab->grid_scroll_rows) return FALSE;
        int x = 12 + col * col_w;
        int y = start_y + (row - cab->grid_scroll_rows) * row_h;
        if (y > dev_h - 24) return FALSE;
        out->left = (H)x; out->top = (H)y;
        out->right = (H)(x + col_w - 8); out->bottom = (H)(y + row_h - 4);
        return TRUE;
    } else {
        int r_idx = idx - cab->scroll_offset;
        if (r_idx < 0) return FALSE;
        int y = start_y + r_idx * 22;
        if (y >= dev_h - 24) return FALSE;
        out->left = 4; out->top = (H)y;
        out->right = (H)(dev_w - 6 - CAB_SBAR_W); out->bottom = (H)(y + 20);
        return TRUE;
    }
}

static void cab_marquee_apply(CABINET_EXPLORER *cab, H dev_w, H dev_h) {
    if (!cab || !cab->marquee_active) return;
    RECT mr;
    mr.left   = (cab->marquee_start_x < cab->marquee_cur_x) ? cab->marquee_start_x : cab->marquee_cur_x;
    mr.right  = (cab->marquee_start_x > cab->marquee_cur_x) ? cab->marquee_start_x : cab->marquee_cur_x;
    mr.top    = (cab->marquee_start_y < cab->marquee_cur_y) ? cab->marquee_start_y : cab->marquee_cur_y;
    mr.bottom = (cab->marquee_start_y > cab->marquee_cur_y) ? cab->marquee_start_y : cab->marquee_cur_y;

    if (cab->marquee_additive) {
        memcpy(cab->selected_map, cab->marquee_base_map, sizeof(cab->selected_map));
    } else {
        cab_sel_clear(cab);
    }

    int last_hit = -1;
    for (int i = 0; i < cab->item_count; i++) {
        if (strcmp(cab->items[i].name, "..") == 0) continue;
        RECT ir;
        if (cab_item_viewport_rect(cab, i, dev_w, dev_h, &ir) && cab_rects_intersect(&mr, &ir)) {
            cab_sel_set(cab, i, TRUE);
            last_hit = i;
        }
    }
    if (last_hit >= 0) {
        cab->selected_idx = last_hit;
    }
}

/* ── Windows File Explorer Context Menu & Shared Clipboard Engine ──────── */

void cabinet_refresh_dir(const char *dir_path);

static int cab_collect_selected_batch(const CABINET_EXPLORER *cab,
                                      BTRON_COPY_BATCH_SRC *out, int max_n) {
    if (!cab || !out || max_n <= 0) return 0;
    int n = 0;
    for (int i = 0; i < cab->item_count && n < max_n; i++) {
        if (!cab_sel_is(cab, i)) continue;
        if (strcmp(cab->items[i].name, "..") == 0 || !cab->items[i].path[0]) continue;
        memset(&out[n], 0, sizeof(out[n]));
        strncpy(out[n].src_path, cab->items[i].path, sizeof(out[n].src_path) - 1);
        strncpy(out[n].name, cab->items[i].name, sizeof(out[n].name) - 1);
        out[n].src_fid = (FID)cab->items[i].robj_id;
        out[n].is_dir  = cab->items[i].is_dir;
        n++;
    }
    return n;
}

static void cab_clip_store_selection(CABINET_EXPLORER *cab, BOOL is_cut) {
    if (!cab) return;
    int n = cab_collect_selected_batch(cab, s_cab_clip.items, BTRON_COPY_MAX_BATCH);
    if (n > 0) {
        s_cab_clip.count  = n;
        s_cab_clip.is_cut = is_cut;
        snprintf(cab->status_msg, sizeof(cab->status_msg),
                 "%s %d item(s) to clipboard", is_cut ? "Cut" : "Copied", n);
    }
}

static void cab_clip_paste_into(CABINET_EXPLORER *cab, const char *dst_dir) {
    if (!cab || !dst_dir || !dst_dir[0] || s_cab_clip.count <= 0) return;
    if (!btron_file_copy_enqueue_batch) return;
    BTRON_COPY_OP op = s_cab_clip.is_cut ? COPY_OP_MOVE : COPY_OP_COPY;
    char lbl[64];
    if (s_cab_clip.count == 1) {
        strncpy(lbl, s_cab_clip.items[0].name, sizeof(lbl) - 1);
        lbl[sizeof(lbl) - 1] = '\0';
    } else {
        snprintf(lbl, sizeof(lbl), "%d items", s_cab_clip.count);
    }
    int jid = btron_file_copy_enqueue_batch(s_cab_clip.items, s_cab_clip.count, dst_dir, lbl, op);
    if (jid > 0 && s_cab_clip.is_cut) {
        s_cab_clip.count  = 0;
        s_cab_clip.is_cut = FALSE;
    }
}

static void cab_duplicate_selection(CABINET_EXPLORER *cab) {
    if (!cab || !cab->current_dir[0] || !btron_file_copy_enqueue_batch) return;
    static BTRON_COPY_BATCH_SRC s_dup[BTRON_COPY_MAX_BATCH];
    int n = cab_collect_selected_batch(cab, s_dup, BTRON_COPY_MAX_BATCH);
    if (n <= 0) return;
    char lbl[64];
    if (n == 1) {
        strncpy(lbl, s_dup[0].name, sizeof(lbl) - 1);
        lbl[sizeof(lbl) - 1] = '\0';
    } else {
        snprintf(lbl, sizeof(lbl), "%d items", n);
    }
    (void)btron_file_copy_enqueue_batch(s_dup, n, cab->current_dir, lbl, COPY_OP_COPY);
}

#if BTRON_HOSTED
static void cab_rm_rf(const char *path, int depth) {
    if (depth > 16 || !path || !path[0]) return;
    struct stat st;
    if (stat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
                char child[256];
                snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
                cab_rm_rf(child, depth + 1);
            }
            closedir(d);
        }
        (void)rmdir(path);
    } else {
        (void)unlink(path);
    }
}
#endif

static void cab_delete_selection(CABINET_EXPLORER *cab) {
    if (!cab || !cab->current_dir[0]) return;
#if BTRON_HOSTED
    static BTRON_COPY_BATCH_SRC s_del[BTRON_COPY_MAX_BATCH];
    int n = cab_collect_selected_batch(cab, s_del, BTRON_COPY_MAX_BATCH);
    if (n <= 0) return;
    for (int i = 0; i < n; i++) {
        cab_rm_rf(s_del[i].src_path, 0);
    }
    cabinet_refresh_dir(cab->current_dir);
#endif
}

static void cab_create_new_folder(CABINET_EXPLORER *cab) {
    if (!cab || !cab->current_dir[0]) return;
#if BTRON_HOSTED
    char path[256];
    for (int n = 1; n <= 99; n++) {
        if (n == 1) snprintf(path, sizeof(path), "%s/New Folder", cab->current_dir);
        else        snprintf(path, sizeof(path), "%s/New Folder %d", cab->current_dir, n);
        struct stat st;
        if (stat(path, &st) != 0) {
            if (mkdir(path, 0755) == 0) {
                cabinet_refresh_dir(cab->current_dir);
            }
            return;
        }
    }
#endif
}

static void cab_ctx_add(CABINET_EXPLORER *cab, BOOL is_sep, BOOL enabled, BOOL bold,
                        int cmd, const char *label, const char *shortcut) {
    if (!cab || cab->ctx_count >= CAB_CTX_MAX_ENTRIES) return;
    CAB_CTX_ENTRY *e = &cab->ctx_items[cab->ctx_count++];
    e->is_sep   = is_sep;
    e->enabled  = enabled;
    e->bold     = bold;
    e->cmd      = cmd;
    e->label    = label;
    e->shortcut = shortcut;
}

static void cab_ctx_close(CABINET_EXPLORER *cab) {
    if (!cab) return;
    cab->ctx_open  = FALSE;
    cab->ctx_hover = -1;
    cab->ctx_count = 0;
}

static void cab_ctx_open(CABINET_EXPLORER *cab, H rel_x, H rel_y, H dev_w, H dev_h, int target_idx) {
    if (!cab) return;
    cab->ctx_count      = 0;
    cab->ctx_hover      = -1;
    cab->ctx_target_idx = target_idx;

    BOOL has_dir  = (cab->current_dir[0] != '\0') ? TRUE : FALSE;
    BOOL has_clip = (s_cab_clip.count > 0) ? TRUE : FALSE;

    if (target_idx >= 0 && target_idx < cab->item_count) {
        BOOL target_is_dir = (cab->items[target_idx].is_dir &&
                              strcmp(cab->items[target_idx].name, "..") != 0) ? TRUE : FALSE;
        BOOL is_parent_dot = (strcmp(cab->items[target_idx].name, "..") == 0) ? TRUE : FALSE;
        BOOL can_paste = (has_clip && (target_is_dir || has_dir)) ? TRUE : FALSE;

        cab_ctx_add(cab, FALSE, TRUE, TRUE,  CTX_CMD_OPEN,       "Open (開く)",       "Enter");
        cab_ctx_add(cab, TRUE,  FALSE, FALSE, CTX_CMD_NONE,      NULL,                NULL);
        cab_ctx_add(cab, FALSE, !is_parent_dot, FALSE, CTX_CMD_CUT,  "Cut (切り取り)", "Ctrl+X");
        cab_ctx_add(cab, FALSE, !is_parent_dot, FALSE, CTX_CMD_COPY, "Copy (コピー)",  "Ctrl+C");
        cab_ctx_add(cab, FALSE, can_paste,      FALSE, CTX_CMD_PASTE,"Paste (貼り付け)","Ctrl+V");
        cab_ctx_add(cab, TRUE,  FALSE, FALSE, CTX_CMD_NONE,      NULL,                NULL);
        cab_ctx_add(cab, FALSE, (!is_parent_dot && has_dir), FALSE, CTX_CMD_DUPLICATE, "Duplicate (複製)", "Ctrl+D");
        cab_ctx_add(cab, FALSE, (!is_parent_dot && has_dir), FALSE, CTX_CMD_DELETE,    "Delete (削除)",    "Del");
        cab_ctx_add(cab, TRUE,  FALSE, FALSE, CTX_CMD_NONE,      NULL,                NULL);
        cab_ctx_add(cab, FALSE, TRUE,  FALSE, CTX_CMD_PROPERTIES,"Properties...",     "");
    } else {
        cab_ctx_add(cab, FALSE, TRUE,  FALSE, CTX_CMD_VIEW_TOGGLE, "View: List / Icons", "");
        cab_ctx_add(cab, FALSE, TRUE,  FALSE, CTX_CMD_SORT_NAME,   "Sort by Name",       "F6");
        cab_ctx_add(cab, FALSE, TRUE,  FALSE, CTX_CMD_SORT_SIZE,   "Sort by Size",       "F8");
        cab_ctx_add(cab, TRUE,  FALSE, FALSE, CTX_CMD_NONE,        NULL,                 NULL);
        cab_ctx_add(cab, FALSE, (has_clip && has_dir), FALSE, CTX_CMD_PASTE,      "Paste (貼り付け)", "Ctrl+V");
        cab_ctx_add(cab, FALSE, has_dir,               FALSE, CTX_CMD_NEW_FOLDER, "New Folder",       "");
        cab_ctx_add(cab, TRUE,  FALSE, FALSE, CTX_CMD_NONE,        NULL,                 NULL);
        cab_ctx_add(cab, FALSE, TRUE,  FALSE, CTX_CMD_REFRESH,     "Refresh (更新)",     "F5");
    }

    int h = 6;
    for (int i = 0; i < cab->ctx_count; i++) {
        h += cab->ctx_items[i].is_sep ? CAB_CTX_SEP_H : CAB_CTX_ITEM_H;
    }
    int w = 248;
    int x = (int)rel_x;
    int y = (int)rel_y;
    if (x + w > (int)dev_w - 4) x = (int)dev_w - w - 4;
    if (y + h > (int)dev_h - 4) y = (int)dev_h - h - 4;
    if (x < 2) x = 2;
    if (y < 22) y = 22;

    cab->ctx_x    = (H)x;
    cab->ctx_y    = (H)y;
    cab->ctx_w    = (H)w;
    cab->ctx_h    = (H)h;
    cab->ctx_open = TRUE;
}

static int cab_ctx_hit_test(const CABINET_EXPLORER *cab, H rel_x, H rel_y) {
    if (!cab || !cab->ctx_open) return -1;
    if (rel_x < cab->ctx_x || rel_x >= cab->ctx_x + cab->ctx_w ||
        rel_y < cab->ctx_y || rel_y >= cab->ctx_y + cab->ctx_h) {
        return -1;
    }
    int cy = cab->ctx_y + 3;
    for (int i = 0; i < cab->ctx_count; i++) {
        int ih = cab->ctx_items[i].is_sep ? CAB_CTX_SEP_H : CAB_CTX_ITEM_H;
        if (rel_y >= cy && rel_y < cy + ih) {
            return (!cab->ctx_items[i].is_sep && cab->ctx_items[i].enabled) ? i : -1;
        }
        cy += ih;
    }
    return -1;
}

static void cab_ctx_exec(CABINET_EXPLORER *cab, WND *wnd, int entry_idx) {
    if (!cab || entry_idx < 0 || entry_idx >= cab->ctx_count) return;
    const CAB_CTX_ENTRY *e = &cab->ctx_items[entry_idx];
    if (e->is_sep || !e->enabled) return;
    int cmd = e->cmd;
    int tidx = cab->ctx_target_idx;
    cab_ctx_close(cab);

    switch (cmd) {
        case CTX_CMD_OPEN:
            if (tidx >= 0 && tidx < cab->item_count) {
                CABINET_ITEM *it = &cab->items[tidx];
                if (it->is_dir) {
                    cabinet_open_dir(cab, it->path);
                    break;
                }
                cab_open_path(it->path, it->name);
            }
            break;
        case CTX_CMD_CUT:
            cab_clip_store_selection(cab, TRUE);
            break;
        case CTX_CMD_COPY:
            cab_clip_store_selection(cab, FALSE);
            break;
        case CTX_CMD_PASTE: {
            char dst[256];
            cab_resolve_drop_dir(cab, (tidx >= 0 && tidx < cab->item_count && cab->items[tidx].is_dir) ? tidx : -1,
                                 dst, sizeof(dst));
            if (dst[0]) cab_clip_paste_into(cab, dst);
            break;
        }
        case CTX_CMD_DUPLICATE:
            cab_duplicate_selection(cab);
            break;
        case CTX_CMD_DELETE:
            cab_delete_selection(cab);
            break;
        case CTX_CMD_NEW_FOLDER:
            cab_create_new_folder(cab);
            break;
        case CTX_CMD_PROPERTIES: {
            int scnt = cab_sel_count(cab);
            UW total_b = 0;
            for (int i = 0; i < cab->item_count; i++) {
                if (cab_sel_is(cab, i)) total_b += cab->items[i].size_bytes;
            }
            snprintf(cab->status_msg, sizeof(cab->status_msg),
                     "Properties: %d selected, %u bytes", scnt, (unsigned)total_b);
            break;
        }
        case CTX_CMD_VIEW_TOGGLE:
            cab->view_mode = (cab->view_mode == CAB_VIEW_LIST) ? CAB_VIEW_GRID : CAB_VIEW_LIST;
            break;
        case CTX_CMD_SORT_NAME:
            cab->sort_mode = 0;
            cabinet_sort_items(cab);
            break;
        case CTX_CMD_SORT_SIZE:
            cab->sort_mode = 2;
            cabinet_sort_items(cab);
            break;
        case CTX_CMD_REFRESH:
            cabinet_refresh_dir(cab->current_dir);
            break;
        default:
            break;
    }
    if (wnd) inval_wnd(wnd);
}

static void cab_paint_ctx_menu(const CABINET_EXPLORER *cab, GDEV *dev) {
    if (!cab || !dev || !cab->ctx_open || cab->ctx_count <= 0) return;

    APP_MENU_STYLE active_style = cab->menu_bar.use_global_style
                                  ? app_menu_get_global_style()
                                  : cab->menu_bar.style;

    H menu_x = cab->ctx_x;
    H menu_y = cab->ctx_y;
    H menu_w = cab->ctx_w;
    H menu_h = cab->ctx_h;
    RECT menu_box = { menu_x, menu_y, (H)(menu_x + menu_w), (H)(menu_y + menu_h) };

    if (active_style == APP_MENU_STYLE_CLASSIC_3D) {
        /* Exact match to Global / App Menu Classic 3D beveled plate */
        app_menu_draw_3d_bevel_box(dev, &menu_box);
    } else {
        /* Exact match to Global / App Menu Modern Card with drop shadow */
        RECT shadow = { (H)(menu_x + 3), (H)(menu_y + 3),
                        (H)(menu_x + menu_w + 3), (H)(menu_y + menu_h + 3) };
        fill_rec(dev, &shadow, COLOR_DKGRAY);

        fill_rec(dev, &menu_box, COLOR_WHITE);
        set_col(dev, COLOR_BLACK, COLOR_WHITE);
        drw_rec(dev, &menu_box);
        drw_lin(dev, (H)(menu_box.left + 1), (H)(menu_box.top + 1),
                     (H)(menu_box.right - 2), (H)(menu_box.top + 1));
        drw_lin(dev, (H)(menu_box.left + 1), (H)(menu_box.top + 1),
                     (H)(menu_box.left + 1), (H)(menu_box.bottom - 2));
    }

    int cy = menu_y + 3;
    for (int i = 0; i < cab->ctx_count; i++) {
        const CAB_CTX_ENTRY *e = &cab->ctx_items[i];
        int ih = e->is_sep ? CAB_CTX_SEP_H : CAB_CTX_ITEM_H;
        RECT ir = { (H)(menu_x + 3), (H)cy, (H)(menu_x + menu_w - 3), (H)(cy + ih) };

        if (e->is_sep) {
            H sep_y = (H)((ir.top + ir.bottom) / 2);
            set_col(dev, COLOR_BLACK, 0x00000000);
            drw_lin(dev, (H)(ir.left + 4), sep_y, (H)(ir.right - 4), sep_y);
            cy += ih;
            continue;
        }

        BOOL is_hov = (cab->ctx_hover == i && e->enabled) ? TRUE : FALSE;
        if (is_hov) {
            fill_rec(dev, &ir, COLOR_NAVY);
        }

        COLOR txt_col = is_hov ? COLOR_WHITE : (e->enabled ? COLOR_BLACK : COLOR_GRAY);
        COLOR acc_col = is_hov ? COLOR_LTGRAY : (e->enabled ? COLOR_DKGRAY : COLOR_GRAY);

        if (e->label) {
            drw_tc_string(dev, (H)(ir.left + 18), (H)(ir.top + 3), e->label, txt_col, 0x00000000);
            if (e->bold && e->enabled) {
                drw_tc_string(dev, (H)(ir.left + 19), (H)(ir.top + 3), e->label, txt_col, 0x00000000);
            }
        }
        if (e->shortcut && e->shortcut[0]) {
            int acc_w = tc_calc_string_width(e->shortcut, (int)strlen(e->shortcut));
            drw_tc_string(dev, (H)(ir.right - acc_w - 10), (H)(ir.top + 3), e->shortcut, acc_col, 0x00000000);
        }
        cy += ih;
    }
}

/* Dynamic right-aligned toolbar layout so <, >, H, [一覧]/[図] never overlap the Help menu. */
static BOOL cab_toolbar_layout(const CABINET_EXPLORER *cab, H dev_w,
                               RECT *out_back, RECT *out_fwd, RECT *out_home, RECT *out_view) {
    H hdr_right = 0;
    if (cab && cab->menu_bar.header_count > 0) {
        hdr_right = cab->menu_bar.headers[cab->menu_bar.header_count - 1].rect.right;
    }

    RECT view_r = { (H)(dev_w - 72), 1, (H)(dev_w - 4), 20 };
    RECT home_r = { (H)(view_r.left - 24), 1, (H)(view_r.left - 4), 20 };
    RECT fwd_r  = { (H)(home_r.left - 22), 1, (H)(home_r.left - 2), 20 };
    RECT back_r = { (H)(fwd_r.left - 22),  1, (H)(fwd_r.left - 2),  20 };

    if (out_back) *out_back = back_r;
    if (out_fwd)  *out_fwd  = fwd_r;
    if (out_home) *out_home = home_r;
    if (out_view) *out_view = view_r;

#if BTRON_HOSTED
    return (back_r.left >= hdr_right + 8) ? TRUE : FALSE;
#else
    return (view_r.left >= hdr_right + 8) ? TRUE : FALSE;
#endif
}

static BOOL cab_exec_menu_cmd(CABINET_EXPLORER *cab, WND *wnd, int cmd) {
    if (!cab || cmd == 0) return FALSE;
    switch (cmd) {
        case CCMD_FILE_OPEN:
        case CCMD_FILE_VIEW_TAD:
            if (cab->selected_idx >= 0 && cab->selected_idx < cab->item_count) {
                CABINET_ITEM *it = &cab->items[cab->selected_idx];
                if (it->is_dir) {
                    cabinet_open_dir(cab, it->path);
                    break;
                }
                cab_open_path(it->path, it->name);
            }
            break;
        case CCMD_FILE_NEW:
            if (open_t_editor_window) open_t_editor_window();
            break;
        case CCMD_FILE_DUPLICATE:
            cab_duplicate_selection(cab);
            break;
        case CCMD_FILE_CLOSE:
            if (wnd) cls_wnd(wnd);
            return TRUE;
        case CCMD_EDIT_SELECT_ALL:
            cab_sel_all(cab);
            break;
        case CCMD_EDIT_DESELECT:
            cab_sel_clear(cab);
            cab->selected_idx = -1;
            cab->anchor_idx = -1;
            break;
        case CCMD_EDIT_PROPERTIES: {
            int scnt = cab_sel_count(cab);
            UW total_b = 0;
            for (int i = 0; i < cab->item_count; i++) {
                if (cab_sel_is(cab, i)) total_b += cab->items[i].size_bytes;
            }
            snprintf(cab->status_msg, sizeof(cab->status_msg),
                     "Properties: %d selected, %u bytes", scnt, (unsigned)total_b);
            break;
        }
        case CCMD_VIEW_LIST:
            cab->view_mode = CAB_VIEW_LIST;
            break;
        case CCMD_VIEW_GRID:
            cab->view_mode = CAB_VIEW_GRID;
            break;
        case CCMD_VIEW_SORT_NAME:
            cab->sort_mode = 0;
            cabinet_sort_items(cab);
            break;
        case CCMD_VIEW_SORT_DATE:
            cab->sort_mode = 1;
            cabinet_sort_items(cab);
            break;
        case CCMD_VIEW_SORT_SIZE:
            cab->sort_mode = 2;
            cabinet_sort_items(cab);
            break;
        case CCMD_VIEW_SORT_TYPE:
            cab->sort_mode = 3;
            cabinet_sort_items(cab);
            break;
        case CCMD_VIEW_REFRESH:
            cabinet_refresh_dir(cab->current_dir);
            break;
        case CCMD_HELP_ABOUT:
            open_vobj_about_window();
            break;
        default:
            return FALSE;
    }
    if (wnd) inval_wnd(wnd);
    return TRUE;
}

#if BTRON_HOSTED
#include <pthread.h>
static pthread_mutex_t s_cab_lock;
static pthread_once_t  s_cab_lock_once = PTHREAD_ONCE_INIT;
static void cab_lock_init_cb(void) {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&s_cab_lock, &attr);
    pthread_mutexattr_destroy(&attr);
}
static inline void cab_lock(void) {
    pthread_once(&s_cab_lock_once, cab_lock_init_cb);
    pthread_mutex_lock(&s_cab_lock);
}
static inline void cab_unlock(void) {
    pthread_mutex_unlock(&s_cab_lock);
}
#else
static inline void cab_lock(void) {}
static inline void cab_unlock(void) {}
#endif

static void paint_vobj_manager_impl(WND *wnd, GDEV *dev);
static void paint_vobj_manager(WND *wnd, GDEV *dev) {
    cab_lock();
    paint_vobj_manager_impl(wnd, dev);
    cab_unlock();
}

static void paint_vobj_manager_impl(WND *wnd, GDEV *dev) {
    if (!wnd || !dev) return;
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    if (!cab) return;

    /* Background */
    RECT r = { 0, 0, dev->width, dev->height };
    fill_rec(dev, &r, COLOR_WHITE);

    /* ── 1. In-Window Application Menu Bar (y = 0..21) ────────────────────────── */
    if (cab->menu_bar.header_count == 0) cab_init_menu_bar(cab);
    RECT back_btn, fwd_btn, home_btn, view_btn;
    BOOL show_toolbar = cab_toolbar_layout(cab, dev->width, &back_btn, &fwd_btn, &home_btn, &view_btn);
    if (show_toolbar) {
        app_menu_set_right_text(&cab->menu_bar, "");
    } else {
        char count_buf[32];
        snprintf(count_buf, sizeof(count_buf), "%d 実身", cab->item_count);
        app_menu_set_right_text(&cab->menu_bar, count_buf);
    }
    app_menu_paint_bar(&cab->menu_bar, dev);

    /* Quick Walking History ([<] [>] [H]) + View Mode Toggle right-aligned without overlapping Help */
    if (show_toolbar) {
#if BTRON_HOSTED
        fill_rec(dev, &back_btn, COLOR_WHITE); drw_rec(dev, &back_btn);
        fill_rec(dev, &fwd_btn,  COLOR_WHITE); drw_rec(dev, &fwd_btn);
        fill_rec(dev, &home_btn, COLOR_WHITE); drw_rec(dev, &home_btn);
        drw_tc_string(dev, back_btn.left + 5, back_btn.top + 2, "<",
                      cabinet_can_go_back_ex(cab) ? COLOR_BLUE : COLOR_GRAY, 0x00000000);
        drw_tc_string(dev, fwd_btn.left + 5, fwd_btn.top + 2, ">",
                      cabinet_can_go_forward_ex(cab) ? COLOR_BLUE : COLOR_GRAY, 0x00000000);
        drw_tc_string(dev, home_btn.left + 5, home_btn.top + 2, "H",
                      (cab->current_dir[0] != '\0') ? COLOR_BLUE : COLOR_GRAY, 0x00000000);
#endif
        fill_rec(dev, &view_btn, COLOR_WHITE);
        drw_rec(dev, &view_btn);
        const char *v_lbl = (cab->view_mode == CAB_VIEW_LIST) ? "[一覧]" : "[図]";
        drw_tc_string(dev, view_btn.left + 8, view_btn.top + 2, v_lbl, COLOR_BLUE, 0x00000000);
    }

    /* ── 2. Content Viewport (starts at y = 26) ────────────────────────────── */
    int start_y = 26;
    int client_h = dev->height - 48;
    int visible_rows = client_h / 22;
    if (visible_rows < 1) visible_rows = 1;

    if (cab->view_mode == CAB_VIEW_LIST) {
        for (int r_idx = 0; r_idx < visible_rows; r_idx++) {
            int item_idx = cab->scroll_offset + r_idx;
            if (item_idx >= cab->item_count) break;

            CABINET_ITEM *it = &cab->items[item_idx];
            int y = start_y + r_idx * 22;
            RECT row_r = { 4, y, dev->width - 6 - CAB_SBAR_W, y + 20 };

            BOOL is_sel = cab_sel_is(cab, item_idx);
            BOOL is_caret = (cab->selected_idx == item_idx);
            BOOL is_hov = (cab->hovered_idx == item_idx);
            BOOL is_dnd_target = (cab->dnd_hover_folder_idx == item_idx);

            if (is_dnd_target) {
                fill_rec(dev, &row_r, (COLOR)0xFFD6E9FF);
                set_col(dev, (COLOR)0xFF2B608A, COLOR_WHITE);
                drw_rec(dev, &row_r);
            } else if (is_sel) {
                fill_rec(dev, &row_r, COLOR_NAVY);
                if (is_caret) {
                    set_col(dev, (COLOR)0xFF88BBEE, COLOR_NAVY);
                    drw_rec(dev, &row_r);
                }
            } else if (is_hov) {
                fill_rec(dev, &row_r, COLOR_LTGRAY);
            } else if (is_caret) {
                set_col(dev, COLOR_DKGRAY, COLOR_WHITE);
                drw_rec(dev, &row_r);
            }

            COLOR txt_col = (is_sel && !is_dnd_target) ? COLOR_WHITE : COLOR_BLACK;

            /* Icon badge (col 1: x = 8..88) */
            BOOL is_vol = (it->icon_tag && strcmp(it->icon_tag, "[vol]") == 0) ? TRUE : FALSE;
            const char *badge = is_vol ? "[ボリューム]" : (it->is_dir ? "[フォルダ]" : ((it->type == 1) ? "[文書]" : "[画像]"));
            COLOR badge_col = (is_sel && !is_dnd_target) ? COLOR_WHITE : (is_vol ? COLOR_NAVY : (it->is_dir ? COLOR_TEAL : COLOR_BLUE));
            drw_tc_string(dev, 8, y + 2, badge, badge_col, 0x00000000);

            int id_x = dev->width - 150 - CAB_SBAR_W;
            int size_x = dev->width - 80 - CAB_SBAR_W;

            /* Real Object Name / Page Title (col 2: x = 98 .. id_x - 8, clipped) */
            char name_str[100];
            snprintf(name_str, sizeof(name_str), "%s", it->name);
            RECT saved_clip = dev->clip;
            if (id_x - 8 < dev->clip.right) {
                dev->clip.right = (H)(id_x - 8);
            }
            if (dev->clip.right > 98) {
                drw_tc_string(dev, 98, y + 2, name_str, txt_col, 0x00000000);
            }
            dev->clip = saved_clip;

            /* Real Object ID (col 3) */
            char id_str[16];
            if (it->is_dir) {
                snprintf(id_str, sizeof(id_str), "DIR");
            } else {
                snprintf(id_str, sizeof(id_str), "#%d", it->robj_id);
            }
            drw_tc_string(dev, id_x, y + 2, id_str, (is_sel && !is_dnd_target) ? COLOR_WHITE : COLOR_DKGRAY, 0x00000000);

            /* Byte Size (col 4) */
            char size_str[16];
            if (is_vol) {
                snprintf(size_str, sizeof(size_str), "<VOL>");
            } else if (it->is_dir) {
                snprintf(size_str, sizeof(size_str), "<DIR>");
            } else {
                snprintf(size_str, sizeof(size_str), "%u B", it->size_bytes);
            }
            drw_tc_string(dev, size_x, y + 2, size_str, (is_sel && !is_dnd_target) ? COLOR_WHITE : COLOR_DKGRAY, 0x00000000);
        }
    } else {
        /* Grid Icon View */
        BTRON_ICON_SIZE sz = appearance_get_icon_size();
        int icon_dim = (sz == BTRON_ICON_SIZE_32) ? 32 : 64;
        int cols, col_w, row_h;
        cab_grid_metrics(dev->width, dev->height, &cols, &col_w, &row_h, NULL);

        for (int i = 0; i < cab->item_count; i++) {
            CABINET_ITEM *it = &cab->items[i];
            int col = i % cols;
            int r_idx = i / cols;
            if (r_idx < cab->grid_scroll_rows) continue;
            int x = 12 + col * col_w;
            int y = start_y + (r_idx - cab->grid_scroll_rows) * row_h;

            if (y > dev->height - 24) break;

            BOOL is_sel = cab_sel_is(cab, i);
            BOOL is_caret = (cab->selected_idx == i);
            BOOL is_dnd_target = (cab->dnd_hover_folder_idx == i);
            RECT box = { x, y, x + col_w - 8, y + row_h - 4 };

            if (is_dnd_target) {
                fill_rec(dev, &box, (COLOR)0xFFD6E9FF);
                set_col(dev, (COLOR)0xFF2B608A, COLOR_WHITE);
                drw_rec(dev, &box);
            } else if (is_sel) {
                fill_rec(dev, &box, COLOR_NAVY);
                if (is_caret) {
                    set_col(dev, (COLOR)0xFF88BBEE, COLOR_NAVY);
                    drw_rec(dev, &box);
                }
            } else {
                fill_rec(dev, &box, COLOR_WHITE);
                set_col(dev, is_caret ? COLOR_NAVY : COLOR_GRAY, COLOR_WHITE);
                drw_rec(dev, &box);
            }

            COLOR fg = (is_sel && !is_dnd_target) ? COLOR_WHITE : COLOR_BLACK;

            /* Icon box */
            int icn_box_w = icon_dim + 8;
            int icn_box_h = icon_dim + 8;
            RECT icn = { x + (col_w - 8 - icn_box_w) / 2, y + 4,
                         x + (col_w - 8 + icn_box_w) / 2, y + 4 + icn_box_h };
            fill_rec(dev, &icn, (is_sel && !is_dnd_target) ? COLOR_WHITE : COLOR_LTGRAY);
            drw_rec(dev, &icn);

            const char *icon_id = deduce_gif_icon(it);
            int icn_x = icn.left + 4;
            int icn_y = icn.top + 4;
            draw_setting_gif_icon_scaled(dev, icon_id, icn_x, icn_y, icon_dim, icon_dim);

            /* Truncated Name */
            char short_name[14];
            strncpy(short_name, it->name, 12);
            short_name[12] = '\0';
            H text_y = y + icn_box_h + 6;
            drw_tc_string(dev, x + 4, text_y, short_name, fg, 0x00000000);
        }
    }

    /* Windows 95 Rubber-Band Marquee Selection Rectangle */
    if (cab->marquee_active) {
        RECT mr;
        mr.left   = (cab->marquee_start_x < cab->marquee_cur_x) ? cab->marquee_start_x : cab->marquee_cur_x;
        mr.right  = (cab->marquee_start_x > cab->marquee_cur_x) ? cab->marquee_start_x : cab->marquee_cur_x;
        mr.top    = (cab->marquee_start_y < cab->marquee_cur_y) ? cab->marquee_start_y : cab->marquee_cur_y;
        mr.bottom = (cab->marquee_start_y > cab->marquee_cur_y) ? cab->marquee_start_y : cab->marquee_cur_y;
        if (mr.top < CAB_GRID_TOP) mr.top = CAB_GRID_TOP;
        if (mr.bottom > dev->height - 24) mr.bottom = (H)(dev->height - 24);
        if (mr.right > mr.left + 1 && mr.bottom > mr.top + 1) {
            set_col(dev, (COLOR)0xFF2B608A, COLOR_WHITE);
            drw_rec(dev, &mr);
        }
    }

    /* Native B-System DnD Target Highlight Frame around viewport when hovering current dir */
    if (cab->dnd_hover_wnd && cab->dnd_hover_folder_idx < 0) {
        RECT drop_r = { 2, CAB_GRID_TOP, (H)(dev->width - CAB_SBAR_W - 2), (H)(dev->height - 24) };
        RECT drop_r2 = { 3, CAB_GRID_TOP + 1, (H)(dev->width - CAB_SBAR_W - 3), (H)(dev->height - 25) };
        set_col(dev, (COLOR)0xFF2B608A, COLOR_WHITE);
        drw_rec(dev, &drop_r);
        drw_rec(dev, &drop_r2);
    }

    /* ── 3b. Natural vertical scrollbar (right gutter) ─────────────────────── */
    cab_draw_scrollbar(cab, dev, dev->width, dev->height);

    /* ── 4. Status Bar Footer (Bottom: height-22 .. height) ────────────────── */
    RECT status_r = { 0, dev->height - 22, dev->width, dev->height };
    fill_rec(dev, &status_r, COLOR_LTGRAY);
    drw_lin(dev, 0, dev->height - 22, dev->width, dev->height - 22);

    char foot_text[160];
    const char *dir_lbl = cab->current_label[0] ? cab->current_label : "tad_bin";
    const int sidx = cab->selected_idx;
    const int scnt = cab_sel_count(cab);
    if (scnt > 1) {
        snprintf(foot_text, sizeof(foot_text), "キャビネット [%s]: %d 項目 | %d 項目選択中",
                 dir_lbl, cab->item_count, scnt);
    } else if (sidx >= 0 && sidx < cab->item_count) {
        if (cab->items[sidx].is_dir) {
            snprintf(foot_text, sizeof(foot_text), "キャビネット [%s]: %d 項目 | フォルダ: %s",
                     dir_lbl, cab->item_count, cab->items[sidx].name);
        } else {
            snprintf(foot_text, sizeof(foot_text), "キャビネット [%s]: %d 項目 | #%d: %s (%u B)",
                     dir_lbl,
                     cab->item_count,
                     cab->items[sidx].robj_id,
                     cab->items[sidx].name,
                     cab->items[sidx].size_bytes);
        }
    } else {
        snprintf(foot_text, sizeof(foot_text), "キャビネット [%s]: %d 項目 | 選択なし",
                 dir_lbl, cab->item_count);
    }
    drw_tc_string(dev, 10, dev->height - 17, foot_text, COLOR_BLACK, 0x00000000);

    /* ── 5. Dropdown Menu & Context Menu Overlays ──────────────────────────── */
    if (cab->menu_bar.active_menu >= 0) {
        app_menu_paint_dropdown(&cab->menu_bar, dev);
    }
    if (cab->ctx_open) {
        cab_paint_ctx_menu(cab, dev);
    }
}

static void handle_vobj_manager_event(WND *wnd, const EVT *evt) {
    if (!wnd || !evt) return;
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    if (!cab) return;

    /* Screen events -> window-device pixels (paint origin is wnd->client). */
    H rel_x = evt->pos.x - wnd->client.left;
    H rel_y = evt->pos.y - wnd->client.top;
    H dev_w = wnd->dev ? wnd->dev->width : 560;
    H dev_h = wnd->dev ? wnd->dev->height : 360;

    /* ── Native B-System Async Drag-and-Drop Target Events ─────────────────── */
    if (evt->type == EV_DND_OVER) {
        const BTRON_DND *dnd = btron_dnd_get();
        int hit = cab_hit_test_item(cab, dev_w, dev_h, rel_x, rel_y);
        int folder_idx = -1;
        if (hit >= 0 && hit < cab->item_count && cab->items[hit].is_dir &&
            strcmp(cab->items[hit].name, "..") != 0) {
            folder_idx = hit;
        }

        char dst_dir[256];
        cab_resolve_drop_dir(cab, folder_idx, dst_dir, sizeof(dst_dir));
        BTRON_DND_OP op = DND_OP_NONE;
        if (dst_dir[0] != '\0') {
            op = btron_dnd_negotiate_dir(dnd->source_dir, dnd->path, dnd->is_dir,
                                         dst_dir, dnd->requested_op);
        }
        btron_dnd_set_target_offer(wnd->id, (ID)folder_idx, op);

        BOOL want_hover = (op != DND_OP_NONE) ? TRUE : FALSE;
        int want_fidx = want_hover ? folder_idx : -1;
        if (cab->dnd_hover_wnd != want_hover || cab->dnd_hover_folder_idx != want_fidx) {
            cab->dnd_hover_wnd = want_hover;
            cab->dnd_hover_folder_idx = want_fidx;
            inval_wnd(wnd);
        }
        return;
    }

    if (evt->type == EV_DND_LEAVE) {
        if (cab->dnd_hover_wnd || cab->dnd_hover_folder_idx != -1) {
            cab->dnd_hover_wnd = FALSE;
            cab->dnd_hover_folder_idx = -1;
            inval_wnd(wnd);
        }
        return;
    }

    if (evt->type == EV_DND_DROP) {
        const BTRON_DND_TX *tx = (const BTRON_DND_TX *)evt->data;
        cab->dnd_hover_wnd = FALSE;
        cab->dnd_hover_folder_idx = -1;
        inval_wnd(wnd);

        if (tx && tx->op != DND_OP_NONE && tx->payload.path[0] != '\0') {
            char dst_dir[256];
            cab_resolve_drop_dir(cab, (int)tx->target_slot, dst_dir, sizeof(dst_dir));
            if (dst_dir[0] != '\0') {
                BTRON_COPY_OP cop = (tx->op == DND_OP_MOVE) ? COPY_OP_MOVE
                                  : (tx->op == DND_OP_LINK) ? COPY_OP_LINK
                                  : COPY_OP_COPY;
                if (tx->payload.batch_count > 1 && btron_file_copy_enqueue_batch) {
                    static BTRON_COPY_BATCH_SRC s_batch[BTRON_COPY_MAX_BATCH];
                    int n = 0;
                    for (int i = 0; i < tx->payload.batch_count && n < BTRON_COPY_MAX_BATCH; i++) {
                        const BTRON_DND_BATCH_ITEM *bi = &tx->payload.batch[i];
                        if (!bi->path[0]) continue;
                        if (btron_dnd_negotiate_dir(tx->payload.source_dir, bi->path,
                                                    bi->is_dir, dst_dir, tx->op) == DND_OP_NONE) {
                            continue;
                        }
                        memset(&s_batch[n], 0, sizeof(s_batch[n]));
                        strncpy(s_batch[n].src_path, bi->path, sizeof(s_batch[n].src_path) - 1);
                        strncpy(s_batch[n].name, bi->name, sizeof(s_batch[n].name) - 1);
                        s_batch[n].src_fid = (FID)bi->robj_id;
                        s_batch[n].is_dir  = bi->is_dir;
                        n++;
                    }
                    if (n > 0) {
                        char lbl[64];
                        snprintf(lbl, sizeof(lbl), "%d items", n);
                        (void)btron_file_copy_enqueue_batch(s_batch, n, dst_dir, lbl, cop);
                    }
                } else if (btron_dnd_negotiate_dir(tx->payload.source_dir, tx->payload.path,
                                                   tx->payload.is_dir, dst_dir, tx->op) != DND_OP_NONE) {
                    if (btron_file_copy_enqueue) {
                        (void)btron_file_copy_enqueue(tx->payload.path, dst_dir,
                                                      tx->payload.name, cop,
                                                      tx->payload.robj_id, tx->payload.is_dir);
                    }
                }
            }
        }
        return;
    }

    if (evt->type == EV_MOUSE_MOVE) {
        if (cab->ctx_open) {
            int ch = cab_ctx_hit_test(cab, rel_x, rel_y);
            if (cab->ctx_hover != ch) {
                cab->ctx_hover = ch;
                inval_wnd(wnd);
            }
            return;
        }
        if (app_menu_handle_mouse_move(&cab->menu_bar, rel_x, rel_y)) {
            cab_sync_menu_state(cab);
            inval_wnd(wnd);
            return;
        }
        cab_sync_menu_state(cab);

        /* Windows 95 Rubber-Band Marquee Drag */
        if (cab->marquee_active) {
            cab->marquee_cur_x = rel_x;
            cab->marquee_cur_y = rel_y;
            cab_marquee_apply(cab, dev_w, dev_h);
            inval_wnd(wnd);
            return;
        }

        /* Thumb drag: proportional to pointer travel. Only active when the
         * thumb itself was grabbed (EV_BUT_DOWN inside the thumb rect). */
        if (cab->sbar_dragging) {
            cab_sbar_t sb;
            cab_sbar_layout(cab, dev_w, dev_h, &sb);
            int total, vis, off;
            cab_scroll_get(cab, dev_w, dev_h, &total, &vis, &off);
            int max_off = total - vis;
            if (max_off < 0) max_off = 0;
            int track_h = sb.track_bot - sb.track_top;
            int travel = track_h - (sb.thumb.bottom - sb.thumb.top);
            if (travel > 0 && max_off > 0) {
                int dy = (int)rel_y - (int)cab->sbar_drag_y;
                cab_set_offset_clamped(cab, cab->sbar_drag_off + (dy * max_off) / travel, dev_w, dev_h);
                inval_wnd(wnd);
            }
            return;
        }

        /* Item Hover (starts at y = 26) */
        int idx = cab_hit_test_item(cab, dev_w, dev_h, rel_x, rel_y);
        if (cab->hovered_idx != idx) {
            cab->hovered_idx = idx;
            inval_wnd(wnd);
        }
        return;
    }

    if (evt->type == EV_BUT_DOWN) {
        /* Right-Click is button == 3 on SDL hosted, and button == 2 on UEFI PS/2 & ARM64 USB/RISC OS */
        BOOL is_right_btn = (evt->button == 2 || evt->button == 3);

        /* 0. Handle active Windows File Explorer Context Menu click or dismiss */
        if (cab->ctx_open) {
            int ch = cab_ctx_hit_test(cab, rel_x, rel_y);
            if (ch >= 0 && !is_right_btn) {
                cab_ctx_exec(cab, wnd, ch);
                return;
            }
            cab_ctx_close(cab);
            inval_wnd(wnd);
            if (!is_right_btn) return;
        }

        /* 0b. Right-Click (button == 2 or 3): open Windows File Explorer Context Menu */
        if (is_right_btn && rel_y >= CAB_GRID_TOP && rel_y < dev_h - 24) {
            app_menu_close(&cab->menu_bar);
            cab_sync_menu_state(cab);
            int ridx = cab_hit_test_item(cab, dev_w, dev_h, rel_x, rel_y);
            if (ridx >= 0 && ridx < cab->item_count) {
                if (!cab_sel_is(cab, ridx)) {
                    cab_sel_single(cab, ridx);
                } else {
                    cab->selected_idx = ridx;
                }
            }
            cab_ctx_open(cab, rel_x, rel_y, dev_w, dev_h, ridx);
            inval_wnd(wnd);
            return;
        }

        /* Quick history & view toggle buttons on right of Menu Bar (matches dynamic layout) */
        RECT back_btn, fwd_btn, home_btn, view_btn;
        if (rel_y >= 0 && rel_y <= 21 &&
            cab_toolbar_layout(cab, dev_w, &back_btn, &fwd_btn, &home_btn, &view_btn)) {
#if BTRON_HOSTED
            if (rel_x >= back_btn.left && rel_x <= back_btn.right) {
                cabinet_go_back_ex(cab);
                inval_wnd(wnd);
                return;
            }
            if (rel_x >= fwd_btn.left && rel_x <= fwd_btn.right) {
                cabinet_go_forward_ex(cab);
                inval_wnd(wnd);
                return;
            }
            if (rel_x >= home_btn.left && rel_x <= home_btn.right) {
                cabinet_go_home_ex(cab);
                inval_wnd(wnd);
                return;
            }
#endif
            if (rel_x >= view_btn.left && rel_x <= view_btn.right) {
                cab->view_mode = (cab->view_mode == CAB_VIEW_LIST) ? CAB_VIEW_GRID : CAB_VIEW_LIST;
                inval_wnd(wnd);
                return;
            }
        }

        int cmd = 0, sub_idx = -1;
        if (app_menu_handle_mouse_down(&cab->menu_bar, rel_x, rel_y, &cmd, &sub_idx)) {
            cab_sync_menu_state(cab);
            if (cmd != 0) {
                if (cmd == CCMD_FILE_CLOSE) {
                    cls_wnd(wnd);
                    return;
                }
                (void)cab_exec_menu_cmd(cab, wnd, cmd);
                return;
            }
            inval_wnd(wnd);
            return;
        }
        cab_sync_menu_state(cab);

        /* If dropdown menu was open and user clicked elsewhere, close it */
        if (cab->menu_bar.active_menu >= 0) {
            app_menu_close(&cab->menu_bar);
            cab_sync_menu_state(cab);
            inval_wnd(wnd);
            return;
        }

        /* Windows 95 scrollbar hit-test: arrow steps, track pages, thumb drags. */
        cab_sbar_t sb;
        cab_sbar_layout(cab, dev_w, dev_h, &sb);
        if (rel_x >= sb.bar.left && rel_x < sb.bar.right &&
            rel_y >= sb.bar.top && rel_y < sb.bar.bottom) {
            if (sb.overflow) {
                int cur_off = (cab->view_mode == CAB_VIEW_GRID)
                                ? cab->grid_scroll_rows : cab->scroll_offset;
                if (rel_y >= sb.up_btn.top && rel_y < sb.up_btn.bottom) {
                    cab_set_offset_clamped(cab, cur_off - 1, dev_w, dev_h);
                } else if (rel_y >= sb.dn_btn.top && rel_y < sb.dn_btn.bottom) {
                    cab_set_offset_clamped(cab, cur_off + 1, dev_w, dev_h);
                } else if (rel_y < sb.thumb.top || rel_y >= sb.thumb.bottom) {
                    int total, vis, off;
                    cab_scroll_get(cab, dev_w, dev_h, &total, &vis, &off);
                    int page = (vis > 1) ? (vis - 1) : 1;
                    cab_set_offset_clamped(cab, cur_off + ((rel_y < sb.thumb.top) ? -page : page),
                                           dev_w, dev_h);
                } else {
                    cab->sbar_dragging = TRUE;
                    cab->sbar_drag_y = rel_y;
                    cab->sbar_drag_off = cur_off;
                }
                inval_wnd(wnd);
            }
            return;
        }

        /* Item Selection (Windows 95 Mouse Semantics), Double-Click Open, & Canonical DnD Capture */
        int idx = cab_hit_test_item(cab, dev_w, dev_h, rel_x, rel_y);
        UW mods = evt->key;
        BOOL shift_held = (mods & BTRON_KMOD_SHIFT) ? TRUE : FALSE;
        BOOL ctrl_held  = (mods & (BTRON_KMOD_CTRL | BTRON_KMOD_GUI)) ? TRUE : FALSE;
        cab->pending_collapse_idx = -1;

        if (idx >= 0 && idx < cab->item_count) {
            cab->mouse_down = TRUE;
            cab->down_x = evt->pos.x;
            cab->down_y = evt->pos.y;
            UW cur_time = (UW)(uintptr_t)evt->data;
            if (cur_time == 0) {
#if BTRON_HOSTED
                struct timeval tv;
                gettimeofday(&tv, NULL);
                cur_time = (UW)(tv.tv_sec * 1000 + tv.tv_usec / 1000);
#else
                if (get_tim) {
                    SYSTIME st = 0;
                    if (get_tim(&st) == E_OK) cur_time = (UW)st;
                }
#endif
            }
            /* Strict Double-Click-Only Opening: single click ONLY updates selection! */
            BOOL is_double = (!shift_held && !ctrl_held &&
                              cab->last_click_idx == idx &&
                              cab->last_click_time != 0 &&
                              cur_time > cab->last_click_time &&
                              (cur_time - cab->last_click_time < 500));

            if (shift_held) {
                if (cab->anchor_idx < 0 || cab->anchor_idx >= cab->item_count) {
                    cab->anchor_idx = (cab->selected_idx >= 0) ? cab->selected_idx : idx;
                }
                cab->selected_idx = idx;
                cab_sel_range(cab, cab->anchor_idx, idx);
            } else if (ctrl_held) {
                cab_sel_toggle(cab, idx);
                cab->selected_idx = idx;
                cab->anchor_idx   = idx;
            } else if (cab_sel_is(cab, idx) && cab_sel_count(cab) > 1 && !is_double) {
                /* Win95 rule: clicking an already-selected item inside a multi-selection
                 * preserves the multi-selection so dragging moves/copies ALL selected items;
                 * releasing without dragging collapses selection to this item. */
                cab->selected_idx = idx;
                cab->pending_collapse_idx = idx;
            } else {
                cab_sel_single(cab, idx);
            }

            cab->hovered_idx = idx;
            cabinet_save_current_selection(cab);
            inval_wnd(wnd);

            if (is_double) {
                cab->last_click_idx = -1;
                cab->last_click_time = 0;
                cab->pending_collapse_idx = -1;
                btron_dnd_cancel();
                CABINET_ITEM *it = &cab->items[idx];
                if (it->is_dir) {
                    cabinet_open_dir(cab, it->path);
                    inval_wnd(wnd);
                    return;
                }
                int path_len = strlen(it->path);
                BOOL is_tad = (path_len > 4 &&
                               (strcmp(it->path + path_len - 4, ".tad") == 0 ||
                                strcmp(it->path + path_len - 4, ".TAD") == 0));
                if (is_tad) {
                    open_tad_browser_window(it->path, it->name);
                } else {
                    cab_open_path(it->path, it->name);
                }
            } else {
                cab->last_click_idx = idx;
                cab->last_click_time = cur_time;

                /* Arm canonical B-System DnD CAPTURE (packing multi-selection batch if >1 selected) */
                CABINET_ITEM *it = &cab->items[idx];
                if (strcmp(it->name, "..") != 0 && it->path[0] != '\0' && cab_sel_is(cab, idx)) {
                    static BTRON_DND_PAYLOAD s_pl;
                    memset(&s_pl, 0, sizeof(s_pl));
                    s_pl.robj_id = it->robj_id;
                    s_pl.type    = it->type;
                    s_pl.is_dir  = it->is_dir;
                    strncpy(s_pl.name, it->name, sizeof(s_pl.name) - 1);
                    strncpy(s_pl.path, it->path, sizeof(s_pl.path) - 1);
                    strncpy(s_pl.source_dir, cab->current_dir, sizeof(s_pl.source_dir) - 1);

                    int scnt = cab_sel_count(cab);
                    if (scnt > 1) {
                        int bc = 0;
                        for (int i = 0; i < cab->item_count && bc < BTRON_DND_MAX_BATCH; i++) {
                            if (!cab_sel_is(cab, i)) continue;
                            if (strcmp(cab->items[i].name, "..") == 0 || !cab->items[i].path[0]) continue;
                            s_pl.batch[bc].robj_id = cab->items[i].robj_id;
                            s_pl.batch[bc].is_dir  = cab->items[i].is_dir;
                            strncpy(s_pl.batch[bc].name, cab->items[i].name, sizeof(s_pl.batch[bc].name) - 1);
                            strncpy(s_pl.batch[bc].path, cab->items[i].path, sizeof(s_pl.batch[bc].path) - 1);
                            bc++;
                        }
                        s_pl.batch_count = bc;
                    }
                    btron_dnd_capture(wnd->id, &s_pl, evt->pos.x, evt->pos.y,
                                      shift_held ? DND_OP_MOVE : DND_OP_COPY);
                }
            }
        } else if (rel_y >= CAB_GRID_TOP && rel_y < dev_h - 24 && rel_x < dev_w - CAB_SBAR_W) {
            /* Clicked empty viewport whitespace -> start Windows 95 rubber-band marquee */
            cab->last_click_idx = -1;
            cab->last_click_time = 0;
            cab->marquee_active   = TRUE;
            cab->marquee_additive = (ctrl_held || shift_held) ? TRUE : FALSE;
            cab->marquee_start_x  = rel_x;
            cab->marquee_start_y  = rel_y;
            cab->marquee_cur_x    = rel_x;
            cab->marquee_cur_y    = rel_y;
            if (cab->marquee_additive) {
                memcpy(cab->marquee_base_map, cab->selected_map, sizeof(cab->selected_map));
            } else {
                cab_sel_clear(cab);
                cab->selected_idx = -1;
                cab->anchor_idx   = -1;
            }
            inval_wnd(wnd);
        }
        return;
    }

    if (evt->type == EV_BUT_UP) {
        cab->mouse_down = FALSE;
        cab->sbar_dragging = FALSE;
        if (cab->marquee_active) {
            cab->marquee_active = FALSE;
            inval_wnd(wnd);
        }
        if (cab->pending_collapse_idx >= 0) {
            cab_sel_single(cab, cab->pending_collapse_idx);
            cab->pending_collapse_idx = -1;
            inval_wnd(wnd);
        }
        return;
    }

    if (evt->type == EV_KEY_DOWN) {
        UW key = evt->key;
        UW kmods = (UW)(uintptr_t)evt->data;
        BOOL shift_held = (kmods & BTRON_KMOD_SHIFT) ? TRUE : FALSE;
        BOOL ctrl_held  = (kmods & (BTRON_KMOD_CTRL | BTRON_KMOD_GUI)) ? TRUE : FALSE;

        if (key == BTRON_KEY_ESCAPE || key == 27) {
            if (cab->ctx_open) {
                cab_ctx_close(cab);
                inval_wnd(wnd);
                return;
            }
        }

        /* Route App Menu mnemonics (Alt+F/E/V/O/H), F2, dropdown navigation, and
         * menu accelerators (Ctrl/Cmd+1/2/N/D/W/A, F5..F9, Alt+Enter) first. */
        {
            int mcmd = 0;
            if (app_menu_handle_key(&cab->menu_bar, key, (uint16_t)kmods, &mcmd)) {
                cab_sync_menu_state(cab);
                if (mcmd != 0) {
                    (void)cab_exec_menu_cmd(cab, wnd, mcmd);
                } else {
                    inval_wnd(wnd);
                }
                return;
            }
            cab_sync_menu_state(cab);
        }

        if (ctrl_held && (key == 'c' || key == 'C')) {
            cab_clip_store_selection(cab, FALSE);
            inval_wnd(wnd);
            return;
        }
        if (ctrl_held && (key == 'x' || key == 'X')) {
            cab_clip_store_selection(cab, TRUE);
            inval_wnd(wnd);
            return;
        }
        if (ctrl_held && (key == 'v' || key == 'V')) {
            if (cab->current_dir[0]) cab_clip_paste_into(cab, cab->current_dir);
            inval_wnd(wnd);
            return;
        }
        if (key == BTRON_KEY_DELETE) {
            cab_delete_selection(cab);
            inval_wnd(wnd);
            return;
        }
        if (ctrl_held && key == BTRON_KEY_SPACE) {
            if (cab->selected_idx >= 0 && cab->selected_idx < cab->item_count) {
                cab_sel_toggle(cab, cab->selected_idx);
                inval_wnd(wnd);
            }
            return;
        }
        if (key == BTRON_KEY_ESCAPE || key == 27) {
            if (cab_sel_count(cab) > 1) {
                cab_sel_single(cab, cab->selected_idx);
                inval_wnd(wnd);
            }
        }

        if (key == BTRON_KEY_BACKSPACE) {
            if (cab->current_dir[0] != '\0' && cab->item_count > 0 &&
                cab->items[0].is_dir && strcmp(cab->items[0].name, "..") == 0) {
                cabinet_open_dir(cab, cab->items[0].path);
                inval_wnd(wnd);
            }
            return;
        }
#if BTRON_HOSTED
        if (key == '[') {
            cabinet_go_back_ex(cab);
            inval_wnd(wnd);
            return;
        }
        if (key == ']') {
            cabinet_go_forward_ex(cab);
            inval_wnd(wnd);
            return;
        }
        /* Lynx-like Left / Right motions in LIST view (only when Shift is not held) */
        if (cab->view_mode == CAB_VIEW_LIST && !shift_held && key == BTRON_KEY_LEFT) {
            if (cabinet_can_go_back_ex(cab)) {
                cabinet_go_back_ex(cab);
            } else if (cab->current_dir[0] != '\0' && cab->item_count > 0 &&
                       cab->items[0].is_dir && strcmp(cab->items[0].name, "..") == 0) {
                cabinet_open_dir(cab, cab->items[0].path);
            }
            inval_wnd(wnd);
            return;
        }
        if (cab->view_mode == CAB_VIEW_LIST && !shift_held && key == BTRON_KEY_RIGHT) {
            if (cab->selected_idx >= 0 && cab->selected_idx < cab->item_count) {
                CABINET_ITEM *it = &cab->items[cab->selected_idx];
                if (it->is_dir) {
                    cabinet_open_dir(cab, it->path);
                } else {
                    cab_open_path(it->path, it->name);
                }
            } else if (cabinet_can_go_forward_ex(cab)) {
                cabinet_go_forward_ex(cab);
            }
            inval_wnd(wnd);
            return;
        }
        if (key == 'h' || key == 'H') {
            cabinet_go_home_ex(cab);
            inval_wnd(wnd);
            return;
        }
#endif

        if (key == '\n' || key == '\r' || key == ' ' || key == BTRON_KEY_KP_ENTER) {
            if (cab->selected_idx >= 0 && cab->selected_idx < cab->item_count) {
                CABINET_ITEM *it = &cab->items[cab->selected_idx];
                if (it->is_dir) {
                    cabinet_open_dir(cab, it->path);
                    inval_wnd(wnd);
                    return;
                }
                cab_open_path(it->path, it->name);
            }
            return;
        }

        /* Mouse wheel arrives as EV_KEY_FROM_WHEEL (or PAGE_UP/PAGE_DOWN): move the viewport
         * exactly one unit per notch (no acceleration), without moving the selection. */
        BOOL is_wheel = (evt->button == EV_KEY_FROM_WHEEL ||
                         key == BTRON_KEY_PAGE_UP || key == BTRON_KEY_PAGE_DOWN);
        if (is_wheel) {
            int cur = (cab->view_mode == CAB_VIEW_GRID)
                        ? cab->grid_scroll_rows : cab->scroll_offset;
            int step = (key == BTRON_KEY_PAGE_DOWN || key == BTRON_KEY_DOWN) ? 1 : -1;
            cab_set_offset_clamped(cab, cur + step, dev_w, dev_h);
            inval_wnd(wnd);
            return;
        }

        if (cab->view_mode == CAB_VIEW_GRID) {
            cab_grid_navigate(cab, key, dev_w, dev_h, shift_held);
        } else {
            int visible_rows = (dev_h > CAB_GRID_TOP + 24) ? (dev_h - CAB_GRID_TOP - 24) / 22 : 1;
            if (visible_rows < 1) visible_rows = 1;
            int ns;
            if (cab->selected_idx < 0) {
                ns = 0;
            } else if (key == BTRON_KEY_UP || key == 'k') {
                ns = cab->selected_idx - 1;
            } else if (key == BTRON_KEY_DOWN || key == 'j') {
                ns = cab->selected_idx + 1;
            } else if (key == BTRON_KEY_HOME) {
                ns = 0;
            } else if (key == BTRON_KEY_END) {
                ns = cab->item_count - 1;
            } else if (key == BTRON_KEY_PAGE_UP) {
                ns = cab->selected_idx - visible_rows;
            } else if (key == BTRON_KEY_PAGE_DOWN) {
                ns = cab->selected_idx + visible_rows;
            } else {
                return;
            }
            if (ns < 0) ns = 0;
            if (ns > cab->item_count - 1) ns = cab->item_count - 1;
            if (shift_held) {
                if (cab->anchor_idx < 0 || cab->anchor_idx >= cab->item_count) {
                    cab->anchor_idx = (cab->selected_idx >= 0) ? cab->selected_idx : 0;
                }
                cab->selected_idx = ns;
                cab_sel_range(cab, cab->anchor_idx, ns);
            } else {
                cab_sel_single(cab, ns);
            }
            if (ns < cab->scroll_offset) {
                cab->scroll_offset = ns;
            } else if (ns >= cab->scroll_offset + visible_rows) {
                cab->scroll_offset = ns - visible_rows + 1;
            }
            if (cab->scroll_offset < 0) cab->scroll_offset = 0;
        }
        cabinet_save_current_selection(cab);
        inval_wnd(wnd);
    }
}

BOOL cabinet_handle_click(int mouse_x, int mouse_y, BOOL is_double_click, ID *out_robj_id, char *out_path) {
    CABINET_EXPLORER *cab = s_cab_default;
    if (!cab) return FALSE;
    if (cab->item_count == 0) {
        cabinet_init_defaults(cab);
    }
    if (mouse_y >= 28 && mouse_y <= 52) {
        /* Toolbar click */
        if (mouse_x >= 275 && mouse_x <= 375) {
            cab->view_mode = (cab->view_mode == CAB_VIEW_LIST) ? CAB_VIEW_GRID : CAB_VIEW_LIST;
            return FALSE;
        } else if (mouse_x >= 380 && mouse_x <= 500) {
            cabinet_init_defaults(cab);
            return FALSE;
        }
    }

    /* Keep this test-facing helper aligned with the native list viewport. */
    int start_y = 26;
    int row = (mouse_y - start_y) / 22;
    int idx = cab->scroll_offset + row;
    if (idx >= 0 && idx < cab->item_count) {
        cab->selected_idx = idx;
        if (out_robj_id) *out_robj_id = cab->items[idx].robj_id;
        if (out_path) strncpy(out_path, cab->items[idx].path, 127);

        if (is_double_click) {
#if BTRON_HOSTED
            if (cab->items[idx].is_dir) {
                cabinet_open_dir(cab, cab->items[idx].path);
                return TRUE;
            }
#endif
            cab_open_path(cab->items[idx].path, cab->items[idx].name);
            return TRUE;
        }
    }
    return FALSE;
}

void cabinet_refresh_dir(const char *dir_path) {
    if (!dir_path) return;
    WND *to_inval[CAB_MAX_INSTANCES];
    int n_inval = 0;
    cab_lock();
    for (int i = 0; i < CAB_MAX_INSTANCES; i++) {
        CABINET_EXPLORER *cab = &s_cab_pool[i];
        if (!cab->in_use) continue;
        if (strcmp(cab->current_dir, dir_path) == 0) {
#if BTRON_HOSTED
            if (dir_path[0] == '\0') cabinet_open_root_ex(cab, FALSE);
            else cabinet_open_dir_ex(cab, dir_path, FALSE);
#else
            cabinet_open_dir(cab, dir_path);
#endif
            if (cab->wnd && n_inval < CAB_MAX_INSTANCES) to_inval[n_inval++] = cab->wnd;
        }
    }
    cab_unlock();
    for (int i = 0; i < n_inval; i++) {
        inval_wnd(to_inval[i]);
    }
}

static BOOL vobj_menu_open(WND *wnd) {
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    return (cab && (cab->menu_bar.active_menu >= 0 || cab->ctx_open)) ? TRUE : FALSE;
}

static void destroy_vobj_manager(WND *wnd) {
    if (!wnd) return;
    CABINET_EXPLORER *cab = (CABINET_EXPLORER *)wnd->user_data;
    btron_dnd_cancel_if_wnd(wnd->id);
    if (cab) {
        cab->in_use = FALSE;
        cab->wnd    = NULL;
        wnd->user_data = (VW)0;
        if (s_cab_default == cab) {
            s_cab_default = &s_cab_pool[0];
            for (int i = 0; i < CAB_MAX_INSTANCES; i++) {
                if (s_cab_pool[i].in_use) {
                    s_cab_default = &s_cab_pool[i];
                    break;
                }
            }
        }
    }
}

WND* open_vobj_manager_window_at(const char *dir_path, H x, H y, H w, H h) {
    if (btron_file_copy_set_refresh_cb) {
        btron_file_copy_set_refresh_cb(cabinet_refresh_dir);
    }

    CABINET_EXPLORER *cab = cab_alloc_instance();
    if (!cab) return NULL;

    cabinet_init_defaults(cab);
    cab_init_menu_bar(cab);
#if BTRON_HOSTED
    if (dir_path && dir_path[0] != '\0') {
        cabinet_open_dir_ex(cab, dir_path, TRUE);
    }
#else
    (void)dir_path;
#endif

    char title[64];
    if (cab->current_label[0] != '\0') {
        snprintf(title, sizeof(title), "実身キャビネット (%s)", cab->current_label);
    } else {
        snprintf(title, sizeof(title), "実身キャビネット (Cabinet Explorer)");
    }

    WND *wnd = opn_wnd(title, x, y, w, h,
                       WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_RESIZE | WND_ATTR_BORDER);
    if (!wnd) {
        cab->in_use = FALSE;
        return NULL;
    }

    cab->wnd           = wnd;
    wnd->user_data     = (VW)cab;
    wnd->paint         = paint_vobj_manager;
    wnd->event_handler = handle_vobj_manager_event;
    wnd->menu_open     = vobj_menu_open;
    wnd->destroy       = destroy_vobj_manager;
    s_cab_default      = cab;
    return wnd;
}

WND* open_vobj_manager_window_rect(H x, H y, H w, H h) {
    return open_vobj_manager_window_at(NULL, x, y, w, h);
}

WND* open_vobj_manager_window(void) {
    int n = cab_active_instance_count();
    H ox = (H)(80 + (n % 5) * 28);
    H oy = (H)(60 + (n % 5) * 24);
#if defined(BTRON_PS2_TARGET)
    return open_vobj_manager_window_rect(ox, oy, 400, 240);
#else
    return open_vobj_manager_window_rect(ox, oy, 560, 360);
#endif
}

const char* cabinet_wnd_current_dir(const WND *wnd) {
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    return cab ? cab->current_dir : "";
}

int cabinet_wnd_item_count(const WND *wnd) {
    cab_lock();
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    int r = cab ? cab->item_count : 0;
    cab_unlock();
    return r;
}

int cabinet_active_instances(void) {
    return cab_active_instance_count();
}

int cabinet_wnd_selected_count(const WND *wnd) {
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    return cab ? cab_sel_count(cab) : 0;
}

BOOL cabinet_wnd_is_selected(const WND *wnd, int idx) {
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    return cab ? cab_sel_is(cab, idx) : FALSE;
}

BOOL cabinet_wnd_ctx_open(const WND *wnd) {
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    return cab ? cab->ctx_open : FALSE;
}

int cabinet_clipboard_count(void) {
    return s_cab_clip.count;
}

int32_t cabinet_wnd_item_size(const WND *wnd, int idx) {
    cab_lock();
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    int32_t r = -1;
    if (cab && idx >= 0 && idx < cab->item_count &&
        !cab->items[idx].is_dir && strcmp(cab->items[idx].name, "..") != 0) {
        r = (int32_t)cab->items[idx].size_bytes;
    }
    cab_unlock();
    return r;
}

void cabinet_wnd_sel_clear(WND *wnd) {
    cab_lock();
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    if (cab) {
        cab_sel_clear(cab);
        cab->selected_idx = -1;
        cab->anchor_idx   = -1;
    }
    cab_unlock();
    if (wnd) inval_wnd(wnd);
}

void cabinet_wnd_sel_add(WND *wnd, int idx) {
    cab_lock();
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    if (cab && idx >= 0 && idx < cab->item_count && strcmp(cab->items[idx].name, "..") != 0) {
        cab_sel_set(cab, idx, TRUE);
        cab->selected_idx = idx;
        if (cab->anchor_idx < 0) cab->anchor_idx = idx;
    }
    cab_unlock();
    if (wnd) inval_wnd(wnd);
}

int cabinet_wnd_copy_sel_to(WND *wnd, const char *dst_dir) {
    if (!dst_dir || !dst_dir[0] || !btron_file_copy_enqueue_batch) return -1;
    BTRON_COPY_BATCH_SRC batch[BTRON_COPY_MAX_BATCH];
    int n = 0;
    cab_lock();
    CABINET_EXPLORER *cab = cab_from_wnd(wnd);
    if (cab) {
        n = cab_collect_selected_batch(cab, batch, BTRON_COPY_MAX_BATCH);
    }
    cab_unlock();
    if (n <= 0) return -1;
    char lbl[64];
    if (n == 1) {
        strncpy(lbl, batch[0].name, sizeof(lbl) - 1);
        lbl[sizeof(lbl) - 1] = '\0';
    } else {
        snprintf(lbl, sizeof(lbl), "%d items", n);
    }
    return btron_file_copy_enqueue_batch(batch, n, dst_dir, lbl, COPY_OP_COPY);
}
