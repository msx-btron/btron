#ifndef _BTRON_SEGUI_H_
#define _BTRON_SEGUI_H_

#include <btron/types.h>
#include <btron/error.h>
#include <btron/dp.h>
#include <btron/event.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Fixed capacity: the whole toolkit's footprint is these six numbers ── */
#define SEGUI_LABEL_MAX    32   /* caption / label bytes incl. NUL          */
#define SEGUI_CTRL_MAX     16   /* widgets per tab segment (3x3 / 3x4 pad)  */
#define SEGUI_TAB_MAX       6   /* tabs (the horizontal segment selector)   */
#define SEGUI_BAND_MAX      5   /* segments per profile                     */
#define SEGUI_SOFTKEY_MAX   3   /* soft keys / window caption buttons       */

#ifndef ARGB
#define ARGB(a,r,g,b) (((uint32_t)(a)<<24)|((uint32_t)(r)<<16)|((uint32_t)(g)<<8)|(uint32_t)(b))
#endif

typedef enum {
    SEG_STATUS = 0,   /* clock / radio / battery, or any device telemetry   */
    SEG_TABBAR,       /* horizontal segment selector (tabs)                 */
    SEG_TITLE,        /* application or window title                        */
    SEG_BODY,         /* flexible content segment                           */
    SEG_SOFTKEY,      /* labelled actions pinned to the bottom edge         */
    SEG_ID_COUNT
} SEG_ID;

typedef struct {
    SEG_ID id;
    H      height;    /* nominal band height in px                          */
    BOOL   stretch;   /* TRUE = takes every pixel the others leave over     */
} SEG_BAND;

/* ── Profile flags ── */
#define SEGP_WINDOWED   0x0001u
#define SEGP_TAB_BOX    0x0002u
#define SEGP_DOTTED_FOCUS 0x0004u /* dotted focus rectangle, not a solid ring */
#define SEGP_PORTRAIT   0x0008u
#define SEGP_AUTO_TABBAR 0x0010u
#define SEGP_PALM_CHROME 0x0020u

/* ── Theme: a color table, so a look is data too ── */
typedef struct {
    const char *name;
    COLOR desktop_bg;    /* behind everything (retro teal, handset pattern) */
    COLOR panel_bg;      /* body segment                                   */
    COLOR frame_hi;      /* 3D bevel highlight (top/left)                   */
    COLOR frame_sh;      /* 3D bevel shadow (bottom/right)                  */
    COLOR band_bg;       /* status / title / tab segments                   */
    COLOR band_fg;       /* text on band_bg                                 */
    COLOR accent;        /* selection: tab underline, focus ring, check mark */
    COLOR btn_face;      /* widget face, unselected                         */
    COLOR btn_fg;
    COLOR btn_sel_face;  /* widget face, selected or pressed                */
    COLOR btn_sel_fg;
    COLOR text;          /* body text                                       */
    COLOR text_dim;      /* secondary text, disabled widgets                */
    COLOR field_bg;      /* checkbox well, toggle track background          */
    COLOR toggle_on;     /* active toggle track                             */
} SEGUI_THEME;

extern const SEGUI_THEME segui_theme_handset;
extern const SEGUI_THEME segui_theme_retro;
extern const SEGUI_THEME segui_theme_appliance;
extern const SEGUI_THEME segui_theme_palm;

/* ── Profile: one device class, described entirely as numbers ── */
typedef struct {
    const char *name;
    H form_w, form_h;                 /* the reference form factor          */
    H min_w, min_h, max_w, max_h;     /* eligibility window for auto-match  */
    UW  flags;
    SEG_BAND bands[SEGUI_BAND_MAX];
    int n_bands;
    H margin;                         /* screen edge inset                  */
    H pad;                            /* frame inset to the body content    */
    H btn_h;                          /* preferred widget height            */
    H row_h;                          /* one stacked row (check, toggle)    */
    H min_col_w;                      /* a grid column is never narrower    */
    H max_cols;                       /* widest grid this form factor shows */
    H gap;                            /* spacing between widgets            */
    const SEGUI_THEME *theme;
    const char *softkeys[SEGUI_SOFTKEY_MAX];
} SEGUI_PROFILE;

/* Handset: 480x800 portrait, vertical screen, touch + keypad. */
extern const SEGUI_PROFILE segui_profile_handset;

extern const SEGUI_PROFILE segui_profile_tft272;
/* Retro desktop: 640x480, windowed, no tab or status segment. */
extern const SEGUI_PROFILE segui_profile_retro;
/* ClockworkPi PicoCalc: 320x320 square IPS, Palm OS 5 HiRes form model. */
extern const SEGUI_PROFILE segui_profile_picocalc;

/* ── Widgets ── */
typedef enum {
    SEGUI_W_BUTTON = 0,  /* momentary, or latched when SEGUI_ST_SELECTED    */
    SEGUI_W_CHECK,       /* checkbox: a labelled boolean                  */
    SEGUI_W_TOGGLE,      /* switch: a labelled boolean drawn as a pill    */
    SEGUI_W_LABEL,       /* text only; never focusable, never hit-tested  */
    SEGUI_W_LIST,        /* scrollable row list: the phone screen workhorse */
    SEGUI_W_CHAT,        /* message log with left/right bubbles           */
    SEGUI_W_TEXT,        /* scrollable text/console/editor container      */
    SEGUI_W_CANVAS       /* band-aware custom drawing container (GLGears) */
} SEGUI_WTYPE;

typedef enum {
    SEGUI_ICON_NONE = 0,
    SEGUI_ICON_BOLT,     /* fast                                       */
    SEGUI_ICON_MODULAR,  /* four blocks                                */
    SEGUI_ICON_SCALABLE, /* numeral grid                               */
    SEGUI_ICON_WINDOW,   /* kiosk / app tile                           */
    SEGUI_ICON_INFO,     /* lower case i in a disc                     */
    SEGUI_ICON_TERMINAL, /* CRT bezel with >_ prompt                   */
    SEGUI_ICON_EDITOR,   /* ruled memo page with folded corner         */
    SEGUI_ICON_BROWSER,  /* meridian globe                             */
    SEGUI_ICON_CABINET,  /* classic folder tab                         */
    SEGUI_ICON_GEARS,    /* precision gear wheel                       */
    SEGUI_ICON_CONTACTS, /* Palm address book with side tabs           */
    SEGUI_ICON_PHONE,    /* classic handset receiver                   */
    SEGUI_ICON_CHAT,     /* speech bubble                              */
    SEGUI_ICON_PREFS,    /* industrial control sliders                 */
    SEGUI_ICON_COUNT
} SEGUI_ICON;

#define SEGUI_ST_SELECTED 0x0001u   /* latched / current choice                */
#define SEGUI_ST_PRESSED  0x0002u   /* pointer is currently down on it         */
#define SEGUI_ST_DISABLED 0x0004u
#define SEGUI_ST_LATCHED  0x0008u   /* activate() toggles instead of pulses    */

struct SEGUI_APP;
struct SEGUI_CTRL;

#define SEGUI_ROW_MAX    16   /* rows a single list widget holds            */
#define SEGUI_MSG_MAX    12   /* bubbles a single chat widget holds         */
#define SEGUI_TEXT_MAX   48   /* chat bubble bytes incl. NUL                */

typedef enum {
    SEGUI_ROW_PLAIN = 0,   /* caption only                              */
    SEGUI_ROW_HEADER,      /* section band; not focusable               */
    SEGUI_ROW_VALUE,       /* caption + right-aligned value             */
    SEGUI_ROW_TOGGLE,      /* caption + ON/OFF pill (SEGUI_ST_SELECTED) */
    SEGUI_ROW_ARROW,       /* caption + forward marker into a screen    */
    SEGUI_ROW_PERSON       /* initial disc + caption + value            */
} SEGUI_ROW_TYPE;

typedef struct SEGUI_ROW {
    SEGUI_ROW_TYPE type;
    char caption[SEGUI_LABEL_MAX];
    char value[SEGUI_LABEL_MAX];
    UW   state;                              /* SEGUI_ST_*                */
    void (*on_activate)(struct SEGUI_APP *app, struct SEGUI_CTRL *ctrl, int row);
} SEGUI_ROW;

typedef enum {
    SEGUI_MSG_THEM = 0,    /* from the peer: bubble on the left          */
    SEGUI_MSG_ME,          /* from this device: bubble on the right      */
    SEGUI_MSG_NOTE         /* centred, no bubble: timestamp / delivered  */
} SEGUI_MSG_WHO;

typedef struct SEGUI_MSG {
    SEGUI_MSG_WHO who;
    char text[SEGUI_TEXT_MAX];
} SEGUI_MSG;

typedef struct SEGUI_TEXT_DOC {
    char     *lines;        /* flat [max_lines * line_stride] static char array */
    int       line_stride;  /* bytes per line incl. NUL (e.g. 40)               */
    int       max_lines;
    int       n_lines;
    int       top_line;     /* first visible line (scroll position)             */
    int       cursor_line;  /* active cursor line (when editable)               */
    int       cursor_col;   /* active cursor column                             */
    BOOL      editable;
    BOOL      monospace_bg; /* TRUE = dark terminal well, FALSE = paper well    */
    uint32_t  link_mask[2]; /* bitmask of lines 0..63 that are TAD links        */
    int       active_line;  /* focused link line index (-1 if none)             */
} SEGUI_TEXT_DOC;

typedef void (*SEGUI_CANVAS_FN)(struct SEGUI_APP *app, GDEV *dev,
                                const RECT *bounds, void *ctx);

typedef struct SEGUI_CTRL {
    SEGUI_WTYPE type;
    char     label[SEGUI_LABEL_MAX];
    SEGUI_ICON icon;
    RECT     box;          /* filled in by segui_layout(), device coordinates */
    UW       state;
    void   (*on_activate)(struct SEGUI_APP *app, struct SEGUI_CTRL *ctrl);

    /* Container payload: caller-owned static tables, never copied. */
    SEGUI_ROW      *rows;       /* SEGUI_W_LIST                              */
    int             n_row;
    int             row_top;    /* first visible row (scroll position)       */
    int             row_focus;  /* current row within the visible window     */
    SEGUI_MSG      *msgs;       /* SEGUI_W_CHAT                              */
    int             n_msg;
    char            peer[SEGUI_LABEL_MAX]; /* chat header / list footer      */
    SEGUI_TEXT_DOC *doc;        /* SEGUI_W_TEXT                              */
    SEGUI_CANVAS_FN draw_canvas;/* SEGUI_W_CANVAS                            */
    void           *canvas_ctx;
} SEGUI_CTRL;

/* ── A tab is one view of the body segment ── */
typedef struct {
    char        caption[SEGUI_LABEL_MAX];
    SEGUI_CTRL  ctrl[SEGUI_CTRL_MAX];
    int         n_ctrl;
    int         focus;       /* index into ctrl[] of the current item        */
    BOOL        grid;        /* TRUE = buttons tile as a column grid         */
} SEGUI_TAB;

/* ── Computed geometry: the answer to "where does each segment go" ── */
typedef struct {
    RECT outer;                          /* the frame SegUI owns             */
    RECT band[SEG_ID_COUNT];             /* used only where band_used        */
    BOOL band_used[SEG_ID_COUNT];
    RECT body;                           /* inside the body band's padding   */
    H    cols, cell_w;
    H    grid_rows, cell_h;
    RECT grid;                           /* the area the button grid got     */
    int  row_first;
    const SEGUI_PROFILE *prof;
} SEGUI_LAYOUT;

/* ── Application instance: caller-owned, fixed size, no allocator ── */
typedef struct SEGUI_APP {
    const SEGUI_PROFILE *prof;
    const SEGUI_THEME   *theme;        /* NULL = the profile's theme        */
    SEGUI_TAB    tabs[SEGUI_TAB_MAX];
    int          n_tab;
    int          active_tab;
    char         title[SEGUI_LABEL_MAX];   /* window / title segment text   */
    char         clock[8], radio[8];       /* status segment telemetry      */
    int          battery_pct;
    SEGUI_LAYOUT lay;
    /* Transient interaction state */
    int          pressed_ctrl;         /* ctrl index under the pointer, or -1 */
} SEGUI_APP;

/* ── Profile & theme selection (data, never a preprocessor branch) ── */
const SEGUI_PROFILE *segui_profile_for(H screen_w, H screen_h);
const SEGUI_PROFILE *segui_profile_named(const char *name);
const SEGUI_THEME   *segui_theme_named(const char *name);

/* ── Construction ── */
void         segui_app_init(SEGUI_APP *app, const char *title,
                            const SEGUI_PROFILE *prof); /* prof NULL = auto */
int          segui_add_tab(SEGUI_APP *app, const char *caption, BOOL grid);
SEGUI_CTRL  *segui_add_button(SEGUI_APP *app, int tab, const char *caption,
                             SEGUI_ICON icon,
                             void (*cb)(SEGUI_APP *, SEGUI_CTRL *));
SEGUI_CTRL  *segui_add_check(SEGUI_APP *app, int tab, const char *caption,
                             BOOL init,
                             void (*cb)(SEGUI_APP *, SEGUI_CTRL *));
SEGUI_CTRL  *segui_add_toggle(SEGUI_APP *app, int tab, const char *caption,
                              BOOL init,
                              void (*cb)(SEGUI_APP *, SEGUI_CTRL *));
SEGUI_CTRL  *segui_add_label(SEGUI_APP *app, int tab, const char *caption);

SEGUI_CTRL  *segui_add_list(SEGUI_APP *app, int tab, SEGUI_ROW *rows, int n_row);
SEGUI_CTRL  *segui_add_chat(SEGUI_APP *app, int tab, SEGUI_MSG *msgs, int n_msg,
                            const char *peer);
SEGUI_CTRL  *segui_add_text(SEGUI_APP *app, int tab, SEGUI_TEXT_DOC *doc);
SEGUI_CTRL  *segui_add_canvas(SEGUI_APP *app, int tab, SEGUI_CANVAS_FN fn, void *ctx);
void         segui_list_move(SEGUI_APP *app, int delta);
SEGUI_ROW   *segui_list_focused(SEGUI_APP *app, int *out_index);
SEGUI_CTRL  *segui_list_of(SEGUI_APP *app);        /* active tab's list, or NULL */
void         segui_set_clock(SEGUI_APP *app, const char *clock);
void         segui_set_title(SEGUI_APP *app, const char *title);
void         segui_set_status(SEGUI_APP *app, const char *clock,
                              const char *radio, int battery_pct);
void         segui_set_str(char *dst, int cap, const char *src);
void         segui_set_peer(SEGUI_APP *app, SEGUI_CTRL *chat, const char *peer);

void segui_layout(SEGUI_APP *app, GDEV *dev);

/* ── Painting ── */
void segui_paint(SEGUI_APP *app, GDEV *dev);           /* whole screen        */
void segui_paint_segment(SEGUI_APP *app, GDEV *dev, SEG_ID id);
void segui_paint_tabbar(SEGUI_APP *app, GDEV *dev);
void segui_paint_body(SEGUI_APP *app, GDEV *dev);

void segui_draw_button(GDEV *dev, const RECT *r, const SEGUI_CTRL *c,
                       const SEGUI_THEME *th, BOOL focused);
void segui_draw_check(GDEV *dev, const RECT *r, const SEGUI_CTRL *c,
                      const SEGUI_THEME *th, BOOL focused);
void segui_draw_toggle(GDEV *dev, const RECT *r, const SEGUI_CTRL *c,
                       const SEGUI_THEME *th, BOOL focused);
void segui_draw_label_text(GDEV *dev, const RECT *r, const SEGUI_CTRL *c,
                           const SEGUI_THEME *th);
int  segui_list_rows_visible(const SEGUI_CTRL *c, const SEGUI_APP *app);
void segui_draw_chat(GDEV *dev, const SEGUI_CTRL *c, const SEGUI_THEME *th);
void segui_draw_row(GDEV *dev, const RECT *r, const SEGUI_ROW *row, int row_h,
                    BOOL focused, const SEGUI_THEME *th, UW flags);
H    segui_row_h(const SEGUI_APP *app);   /* list row pitch for this profile */
void segui_draw_focus(GDEV *dev, const RECT *r, const SEGUI_THEME *th, UW flags);
void segui_draw_icon(GDEV *dev, H x, H y, SEGUI_ICON icon, H size, COLOR col);
void segui_draw_bevel(GDEV *dev, const RECT *r, COLOR hi, COLOR sh, int depth);

/* ── Interaction ── */
SEGUI_TAB  *segui_active_tab(SEGUI_APP *app);          /* the tab, or NULL   */
SEGUI_CTRL *segui_focused(SEGUI_APP *app);
SEGUI_CTRL *segui_hit_test(SEGUI_APP *app, H x, H y);
void        segui_move_focus(SEGUI_APP *app, int delta);
void        segui_activate(SEGUI_APP *app, SEGUI_CTRL *c);
int         segui_select_tab(SEGUI_APP *app, int index); /* wraps; -1 = no tab*/
void        segui_softkey(SEGUI_APP *app, int key);    /* 0 left, 1 mid, 2 right */
BOOL        segui_event(SEGUI_APP *app, GDEV *dev, const EVT *ev);

/* ── Introspection for tests and headless capture ── */
const char *segui_segment_name(SEG_ID id);
int         segui_battery_bars(int pct);
const SEGUI_THEME *segui_active_theme(const SEGUI_APP *app);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_SEGUI_H_ */
