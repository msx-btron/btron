#ifndef _BTRON_WND_H_
#define _BTRON_WND_H_

#include <btron/types.h>
#include <btron/error.h>
#include <btron/dp.h>
#include <btron/event.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WND_ATTR_TITLE       (1 << 0)
#define WND_ATTR_CLOSE       (1 << 1)
#define WND_ATTR_MAX         (1 << 2)
#define WND_ATTR_RESIZE      (1 << 3)
#define WND_ATTR_BORDER      (1 << 4)
#define WND_ATTR_COMPACT_TAB (1 << 5)
#define WND_ATTR_SLIDING_TAB (1 << 6)

#define WND_TITLE_HEIGHT     28

typedef struct WND {
    ID    id;
    char  pad0[12];    /* 12 bytes alignment padding -> title starts at offset 16 (16-byte aligned!) */
    char  title[64];
    RECT  bounds;      /* starts at offset 80 (8-byte aligned!) */
    RECT  client;      /* starts at offset 88 (8-byte aligned!) */
    UW    attr;
    BOOL  visible;
    BOOL  focused;
    H     tab_offset_x;/* Horizontal offset of compact sliding tab from window left */
    H     tab_width;   /* Dynamic compact tab width */
    GDEV  *dev;        /* starts at offset 112 (8-byte aligned!) */
    void (*paint)(struct WND *wnd, GDEV *dev);
    void (*event_handler)(struct WND *wnd, const EVT *evt);
    void (*destroy)(struct WND *wnd);

    BOOL (*menu_open)(struct WND *wnd);
    VW    user_data;
    struct WND *next;
    struct WND *prev;

    BOOL  img_valid;

    BOOL  gl_layer;

    void *gl_surf;
} WND;

typedef void (*WndGLBind)(WND *wnd);
void wnd_set_gl_bind(WndGLBind bind);
uint32_t wnd_gl_nest_refused(void);   /* nested GL paints refused by the scope */
WND *wnd_gl_scope_owner(void);        /* window whose paint currently owns GL, else NULL */

ER   init_wnd_mgr(GDEV *screen_dev);
WND* opn_wnd(const char *title, H x, H y, H w, H h, UW attr);
ER   cls_wnd(WND *wnd);
ER   top_wnd(WND *wnd);
ER   mov_wnd(WND *wnd, H x, H y);
ER   rsz_wnd(WND *wnd, H w, H h);
ER   wrsz_wnd(WND *wnd, const RECT *r);

ER   wnd_resize_chrome(WND *wnd, H w, H h);
ER   inval_wnd(WND *wnd);

ER   wnd_set_title(WND *wnd, const char *title);

void wnd_inval_damage_rect(const RECT *r);
BOOL wnd_take_inval_damage(RECT *out);

#define WND_GL_COVER_MAX 16
typedef struct {
    const RECT *r;       /* the pending rects, in the order they were added */
    int n;               /* how many of them, at most WND_GL_COVER_MAX */
    int dropped;         /* how many did not fit -- a buried overlay with a number on it */
    int merged;          /* how many an earlier entry already covered -- refused, not lost */
} wnd_gl_cover;
WND* wnd_gl_layer(void);
BOOL wnd_gl_layer_rect(RECT *client_out);
BOOL wnd_gl_layer_take(RECT *client_out);

int  wnd_gl_layer_claim(WND *wnd);
void wnd_gl_layer_release(WND *wnd);

void wnd_gl_freeze(int frozen);
int  wnd_gl_is_frozen(void);
void wnd_gl_cover_add(const RECT *r);
int  wnd_gl_cover_take(wnd_gl_cover *out);

ER   wset_tab_offset(WND *wnd, H offset_x);
ER   wget_tab_rect(const WND *wnd, RECT *tab_rect);
BOOL whit_test_tab(const WND *wnd, H x, H y);
BOOL whit_test_close_btn(const WND *wnd, H x, H y);

void redraw_all_windows(void);
void redraw_all_windows_clip(const RECT *damage, BOOL blit_only);
/* Repaint and composite the focused top-level window only. */
void redraw_top_window(void);

BOOL wnd_damage_needs_paint(const RECT *damage);
/* TRUE when any visible window still needs a paint pass. */
BOOL wnd_any_image_invalid(void);

void wnd_get_invalid_image_bounds(RECT *out);
WND* find_wnd_at(H x, H y);
WND* get_top_wnd(void);
BOOL wnd_mgr_contains(const WND *wnd);

int  wnd_gl_count(void);
int  wnd_gl_is_costly(const WND *wnd);
int  wnd_gl_focused_owes(void);        /* focused GL window still needs a raster */

void wnd_gl_set_pass_quota(int n);
void wnd_gl_pass_begin(void);

static inline int wnd_is_focused(const WND *wnd)
{
    return wnd && get_top_wnd() == wnd;
}

#if defined(BTRON_PS2_TARGET)
#include <btron/ps2_tile.h>
static inline int wnd_frame_ms(const WND *wnd)
{
    int live = PS2_TILE_LIVE_MS;
    int rest = PS2_TILE_REST_MS;
    if (live < 1) live = 16;
    if (rest < live) rest = live;
    if (wnd && !wnd_is_focused(wnd)) return rest;
    return live;
}
#else
static inline int wnd_frame_ms(const WND *wnd)
{
    (void)wnd;
    return 16;
}
#endif

/* Union of all visible window bounds; empty rect (0,0,0,0) when none. */
void wnd_get_union_bounds(RECT *out);
WND* get_wnd_list(void);
GDEV* wnd_mgr_get_screen(void);

/* Desktop Window Layout Management */
void wnd_cascade_all(void);
void wnd_tile_all(void);
void wnd_hide_all(void);
void wnd_cycle_focus(void);

/* BTRON 3.20 Window Manager Interaction & Event Dispatcher */
BOOL wnd_mgr_handle_event(const EVT *ev);
BOOL wnd_mgr_is_interacting(void);
WND* wnd_mgr_get_drag_target(void);
BOOL wnd_mgr_flush_resize(void);

/* Canonical Async Drag-and-Drop Window Manager Dispatchers */
BOOL wnd_dnd_handle_move(H x, H y);
BOOL wnd_dnd_handle_release(H x, H y);
BOOL wnd_dnd_handle_cancel(void);

enum {
    WND_INTERACT_NONE = 0,
    WND_INTERACT_DRAG,
    WND_INTERACT_SLIDE,
    WND_INTERACT_RESIZE
};
WND* wnd_mgr_get_interaction(int *kind);

/* ── Common BTRON Word-Wrap & Typography Layout Engine ── */
typedef void (*btron_wrap_line_cb)(const char *line_str, int line_len, H line_w, int line_idx, void *user_data);

BOOL btron_is_cjk_no_break_before(TC code);
int  btron_wrap_text(const char *utf8_text, int max_w, btron_wrap_line_cb cb, void *user_data);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_WND_H_ */
