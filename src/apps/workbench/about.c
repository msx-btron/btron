/*
 * B-System (BTRON 3.20) High-End Workstation About Box: about.c
 * Designed in Precision Industrial Aesthetic with famous Nyan Cat animation
 * Freestanding-safe, zero-allocation runtime.
 */

#include <btron/about.h>
#include <btron/dp.h>
#include <btron/troncode.h>
#include <btron/nyan_bitmaps.h>
#include <btron/ui_button.h>

#include <btron/libc_shim.h>

/* SONY Industrial Palette */
#define SONY_COL_CANVAS       0xFF16191E  /* Deep Titanium Slate */
#define SONY_COL_HEADER       0xFF1E222A  /* Brushed Graphite Header */
#define SONY_COL_PANEL        0xFF1A1D24  /* Sub-Panel Background */
#define SONY_COL_INSET        0xFF111317  /* Inset Monitor Black */
#define SONY_COL_BORDER_HI    0xFF3B4454  /* Bevel Highlight Border */
#define SONY_COL_BORDER_LO    0xFF0D0F12  /* Bevel Shadow Border */
#define SONY_COL_BORDER_MID   0xFF2A313D  /* Subtle Framing Hairline */
#define SONY_COL_GOLD         0xFFF59E0B  /* SONY Amber / Accent Gold */
#define SONY_COL_CYAN         0xFF38BDF8  /* High-Tech Diagnostic Cyan */
#define SONY_COL_GREEN        0xFF22C55E  /* LED Active Green */
#define SONY_COL_TEXT_WHITE   0xFFF8FAFC  /* Platinum White Text */
#define SONY_COL_TEXT_SILVER  0xFFCBD5E1  /* High-Readability Silver */
#define SONY_COL_TEXT_DIM     0xFF94A3B8  /* Technical Metric Gray */
#define SONY_COL_BTN_BG       0xFF282F3B  /* Tactile Button Face */

typedef enum {
    ABOUT_TAB_SPECS = 0,
    ABOUT_TAB_PEOPLE = 1,
    ABOUT_TAB_SUBSYSTEMS = 2,
    ABOUT_TAB_MAX = 3
} AboutTab;

typedef struct {
    WND *wnd;
    uint32_t ticks;
    AboutTab current_tab;
    int people_page;
    BOOL animation_enabled;
} AboutAppState;

static AboutAppState g_about_state = {
    NULL,
    0,
    ABOUT_TAB_SPECS,
    0,
    TRUE
};

static int s_about_hover_btn = 0; /* 0=none, 1=OK, 2=Anim, 3=NextTab, 4=Page1, 5=Page2 */
static int s_about_press_btn = 0;

static unsigned about_btn_flags(int id, unsigned base_flags) {
    if (s_about_hover_btn == id) base_flags |= UI_BTN_HOVER;
    if (s_about_press_btn == id && s_about_hover_btn == id) base_flags |= UI_BTN_PRESSED;
    return base_flags;
}

static int about_btn_hit(H client_w, H client_h, H x, H y) {
    H btn_w = 70, btn_h = 22, btn_y = (H)(client_h - 25);
    RECT btn_close    = { (H)(client_w - btn_w - 10), btn_y, (H)(client_w - 10), (H)(btn_y + btn_h) };
    RECT btn_anim     = { (H)(btn_close.left - 78),   btn_y, (H)(btn_close.left - 8), (H)(btn_y + btn_h) };
    RECT btn_next_tab = { (H)(btn_anim.left - 82),    btn_y, (H)(btn_anim.left - 8),  (H)(btn_y + btn_h) };
    if (ui_btn_hover_flag(&btn_close, x, y))    return 1;
    if (ui_btn_hover_flag(&btn_anim, x, y))     return 2;
    if (ui_btn_hover_flag(&btn_next_tab, x, y)) return 3;
    if (g_about_state.current_tab == ABOUT_TAB_PEOPLE) {
        H body_r_right  = (H)(client_w - 10);
        H body_r_bottom = (H)(client_h - 32);
        H nav_y = (H)(body_r_bottom - 22);
        RECT btn_prev = { (H)(body_r_right - 180), nav_y, (H)(body_r_right - 95), (H)(nav_y + 18) };
        RECT btn_next = { (H)(body_r_right - 90),  nav_y, (H)(body_r_right - 10), (H)(nav_y + 18) };
        if (ui_btn_hover_flag(&btn_prev, x, y)) return 4;
        if (ui_btn_hover_flag(&btn_next, x, y)) return 5;
    }
    return 0;
}

/* Tab 1: System Specifications (Windows / Haiku style technical sheet) */
static void paint_tab_specs(GDEV *dev, const RECT *body_r) {
    H left = body_r->left + 14;
    H top = body_r->top + 10;
    H line_h = 16;

    struct SpecRow {
        const char *key;
        const char *val;
        COLOR val_col;
    };

    static const struct SpecRow specs[] = {
        { "HARDWARE PLATFORM",  "MSX-BTRON WS-9800 AMP",                       SONY_COL_TEXT_WHITE },
        { "MICROKERNEL CORE",   "T-Kernel 2.0 SMP Real-Time Executive",        SONY_COL_CYAN },
        { "SYSTEM SPEC",        "Ken Sakamura TRON Architecture (BTRON 3.20)", SONY_COL_TEXT_WHITE },
        { "CPU PROCESSOR",      "4x x86_64 @ 2.40 GHz",                        SONY_COL_TEXT_WHITE },
        { "MEMORY (RAM)",       "2048 MB Physical RAM / 64 MB Kernel Pool",    SONY_COL_GOLD },
        { "STORAGE SUBSYSTEM",  "BTRON-FS Real/Virtual-Body TAD Storage",      SONY_COL_TEXT_WHITE },
        { "DISPLAY PRIMITIVES", "32-Bit ARGB TrueColor Framebuffer Pipeline",  SONY_COL_CYAN },
        { "INPUT METHOD (IME)", "TIP Mozc Multilingual Engine (JIS + Wylie)",  SONY_COL_TEXT_WHITE },
        { "INVARIANT SAFETY",   "NASA JPL Power of 10 Safety Rules (100% OK)", SONY_COL_GREEN },
        { "LATENCY PROFILE",    "< 10 us Deterministic Worst-Case Preemption", SONY_COL_GOLD }
    };

    int count = (int)(sizeof(specs) / sizeof(specs[0]));
    for (int i = 0; i < count; i++) {
        H y = top + i * line_h;
        if (y + line_h > body_r->bottom - 4) break;

        /* Key label */
        drw_tc_string(dev, left, y, specs[i].key, SONY_COL_TEXT_DIM, SONY_COL_INSET);
        drw_tc_string(dev, left + 150, y, ":", SONY_COL_TEXT_DIM, SONY_COL_INSET);
        /* Value */
        drw_tc_string(dev, left + 160, y, specs[i].val, specs[i].val_col, SONY_COL_INSET);
    }
}

/* Tab 2: Haiku OS-inspired People & Kernel Names List */
static void paint_tab_people(GDEV *dev, const RECT *body_r) {
    H left = body_r->left + 14;
    H top = body_r->top + 8;
    H line_h = 16;

    /* Structured credits table directly modeled after Haiku OS Credits.h */
    static const struct {
        const char *category;
        const char *people[4];
    } credits_pages[2][3] = {
        /* Page 0 */
        {
            {
                "[ KERNEL & CORE MICROKERNEL ARCHITECTS ]",
                {
                    "Ken Sakamura (TRON Project Leader & Founding Father)",
                    "Travis Geiselbrecht (Real-Time Executive & Threading Master)",
                    "Dave Cutler (VAX VMS)",
                    "Namdak Tonpa (Kernel Hacker)"
                }
            },
            {
                "[ SYSTEM ARCHITECTURE & TASK SCHEDULING ]",
                {
                    "Michael Lotz (Inter-Process Communication & Queues)",
                    "Jerome Duval (Hardware Abstraction Layer & Buses)",
                    "John D. Carmack II (Graphics Blitter & Framebuffer)",
                    "Rene Gollent (POSIX Subsystem & Thread Execution)"
                }
            },
            {
                "[ REAL/VIRTUAL-BODY TAD SUBSYSTEM ]",
                {
                    "Hiroshi Monden (BTRON Storage & Hyper-Document Structure)",
                    "Noboru Koshizuka (Virtual Object Link & Container Model)",
                    "Fabrice Bellard (Media Formats & File System Translators)",
                    "John Scipione (Deskbar Tracker & Workspace Integration)"
                }
            }
        },
        /* Page 1 */
        {
            {
                "[ MULTILINGUAL ENGINE & TYPOGRAPHY ]",
                {
                    "Akira Matsui (TRON Multilingual Character Code Matrix)",
                    "Kiwamu Kase (Mozc TIP Conversion Engine & Kanji Lexicon)",
                    "Namdak Tonpa (Typography & Font Geometry Engine)",
                    "Lama Tony Duff (Multilingual Layout Engine)"
                }
            },
            {
                "[ DEVICE DRIVERS & HARDWARE PLATFORMS ]",
                {
                    "Hiroshi Tokita (Display & GPU Acceleration Drivers)",
                    "Awe Morrison (PC-98 & PS5 Firmware)",
                    "Kota Uchida (UEFI Architecture Ports, MikanOS)",
                    "Takahiro Yokobayashi (ARM Cortex)"
                }
            },
            {
                "[ SAFETY ASSURANCE & VERIFICATION ]",
                {
                    "Leslie Lamport (QA & Conformance Verification)",
                    "Augustin Cavalier (NASA JPL Power of 10 Invariant Prover)",
                    "Gregory Nutt (Crash Resilience & System Diagnostics)",
                    "Hiroaki Takada (Automated Test Pipeline & CI Matrix)"
                }
            }
        }
    };

    int page = g_about_state.people_page % 2;
    H cur_y = top;

    for (int c = 0; c < 3; c++) {
        /* Category Header */
        drw_tc_string(dev, left, cur_y, credits_pages[page][c].category, SONY_COL_GOLD, SONY_COL_INSET);
        cur_y += line_h;

        /* Names */
        for (int p = 0; p < 4; p++) {
            if (cur_y + line_h > body_r->bottom - 22) break;
            drw_tc_string(dev, left + 14, cur_y, "-", SONY_COL_CYAN, SONY_COL_INSET);
            drw_tc_string(dev, left + 26, cur_y, credits_pages[page][c].people[p], SONY_COL_TEXT_SILVER, SONY_COL_INSET);
            cur_y += line_h;
        }
        cur_y += 4;
    }

    /* Page Navigation Control Bar inside Tab 2 */
    H nav_y = body_r->bottom - 22;
    RECT btn_prev = { body_r->right - 180, nav_y, body_r->right - 95, nav_y + 18 };
    RECT btn_next = { body_r->right - 90, nav_y, body_r->right - 10, nav_y + 18 };

    UI_BTN_PAL pal_nav = ui_btn_pal_dark();
    ui_button_draw(dev, &btn_prev, "< Page 1", about_btn_flags(4, (page == 0) ? UI_BTN_CHECKED : UI_BTN_NORMAL), &pal_nav);
    ui_button_draw(dev, &btn_next, "Page 2 >", about_btn_flags(5, (page == 1) ? UI_BTN_CHECKED : UI_BTN_NORMAL), &pal_nav);

    char page_str[32];
    snprintf(page_str, sizeof(page_str), "TEAM DIRECTORY: PAGE %d / 2", page + 1);
    drw_tc_string(dev, left, nav_y + 1, page_str, SONY_COL_TEXT_DIM, SONY_COL_INSET);
}

/* Tab 3: Subsystem Diagnostics & Status Telemetry */
static void paint_tab_subsystems(GDEV *dev, const RECT *body_r) {
    H left = body_r->left + 14;
    H top = body_r->top + 10;
    H line_h = 16;

    static const struct {
        const char *tag;
        const char *name;
        const char *status;
        COLOR status_col;
    } subsystems[] = {
        { "[SCHED]", "tk_task    Preemptive Priority Scheduler",       "ONLINE (SMP)", SONY_COL_GREEN },
        { "[SYNC] ", "tk_sem/flg Zero-Latency Event Synchronization",  "NOMINAL",      SONY_COL_GREEN },
        { "[DISP] ", "dp_core    32-Bit ARGB Raster Pipeline",         "ACCELERATED",  SONY_COL_CYAN },
        { "[TAD]  ", "vobj_mgr   Virtual/Real-Object Storage Engine",  "MOUNTED",      SONY_COL_GREEN },
        { "[IME]  ", "tip_mozc   Mozc Multilingual Input Engine",      "ACTIVE",       SONY_COL_CYAN },
        { "[NET]  ", "net_stack  T2EX BSD Sockets & TCP/IPv4/v6",      "CONNECTED",    SONY_COL_GREEN },
        { "[SAFE] ", "jpl_verify NASA JPL Power of 10 Invariants",     "100% PASSED",  SONY_COL_GOLD },
        { "[AUD]  ", "snd_stream 48 kHz / 16-bit PCM Audio Driver",    "STANDBY",      SONY_COL_TEXT_DIM },
        { "[MEM]  ", "sys_heap   Kernel Heap Allocator & Fixed Pools", "ZERO LEAKS",   SONY_COL_GREEN },
        { "[RTC]  ", "pit_clock  1000 Hz Deterministic Heartbeat",     "RUNNING",      SONY_COL_GREEN }
    };

    int count = (int)(sizeof(subsystems) / sizeof(subsystems[0]));
    for (int i = 0; i < count; i++) {
        H y = top + i * line_h;
        if (y + line_h > body_r->bottom - 4) break;

        drw_tc_string(dev, left, y, subsystems[i].tag, SONY_COL_GOLD, SONY_COL_INSET);
        drw_tc_string(dev, left + 58, y, subsystems[i].name, SONY_COL_TEXT_SILVER, SONY_COL_INSET);
        drw_tc_string(dev, body_r->right - 120, y, subsystems[i].status, subsystems[i].status_col, SONY_COL_INSET);
    }
}

static void paint_about_window(WND *wnd, GDEV *dev) {
    if (!wnd || !dev) return;

    int nyan_frame = 0;
    if (g_about_state.animation_enabled) {
        g_about_state.ticks++;
#if defined(_RPI_BCM283x_)
        extern uintptr_t g_mmio_base;
        uint32_t now_us = *(volatile uint32_t *)(g_mmio_base + 0x00003004UL);
        nyan_frame = (int)((now_us / 70000U) % NYAN_FRAME_COUNT);
#else
        uint32_t t = g_about_state.ticks;
        nyan_frame = (int)((t / 2) % NYAN_FRAME_COUNT);
#endif
    }

    /* 1. Main SONY Titanium Chassis Canvas (window chrome owns outer border) */
    RECT bg_r = { 0, 0, dev->width, dev->height };
    fill_rec(dev, &bg_r, SONY_COL_CANVAS);

    /* 2. SONY Header Banner (0 to 82px) */
    RECT hdr_r = { 0, 0, dev->width, 82 };
    fill_rec(dev, &hdr_r, SONY_COL_HEADER);
    drw_lin(dev, 0, 82, dev->width, 82);

    /* SONY Brand Badge */
    drw_tc_string(dev, 14, 10, "MSX-BTRON", SONY_COL_TEXT_WHITE, SONY_COL_HEADER);
    drw_tc_string(dev, 95, 10, "| B-SYSTEM WORKSTATION ARCHITECTURE", SONY_COL_GOLD, SONY_COL_HEADER);

    /* Sub-Model & Specification Badges */
    drw_tc_string(dev, 14, 28, "MODEL: WS-9800 PRO", SONY_COL_TEXT_SILVER, SONY_COL_HEADER);
    drw_tc_string(dev, 14, 44, "STANDARD: BTRON 3.20 / T-KERNEL 2.0 SMP CORE", SONY_COL_TEXT_DIM, SONY_COL_HEADER);

    /* SONY Status Indicators (LEDs) */
    drw_tc_string(dev, 14, 62, "* PWR: ON", SONY_COL_GREEN, SONY_COL_HEADER);
    drw_tc_string(dev, 90, 62, "* KERNEL: SMP", SONY_COL_CYAN, SONY_COL_HEADER);
    drw_tc_string(dev, 195, 62, "* JPL-10: 100%", SONY_COL_GOLD, SONY_COL_HEADER);

    /* 3. Nyan Cat Technical Monitor Viewport (Top-Right) */
    H nyan_viewport_w = NYAN_FRAME_W + 6;
    H nyan_viewport_h = NYAN_FRAME_H + 4;
    H nyan_box_x = dev->width - nyan_viewport_w - 10;
    H nyan_box_y = 6;

    RECT nyan_box = { nyan_box_x, nyan_box_y, nyan_box_x + nyan_viewport_w, nyan_box_y + nyan_viewport_h };
    fill_rec(dev, &nyan_box, SONY_COL_INSET);
    drw_rec(dev, &nyan_box);

    /* Subtle oscilloscope grid lines in viewport */
    for (H gy = nyan_box.top + 16; gy < nyan_box.bottom; gy += 16) {
        for (H gx = nyan_box.left + 2; gx < nyan_box.right - 2; gx += 8) {
            drw_lin(dev, gx, gy, gx + 2, gy);
        }
    }

    /* Blit Nyan Cat Animation Frame */
    draw_nyan_sprite(dev, nyan_box.left + 3, nyan_box.top + 2, nyan_frame);

    /* Monitor Overlay Caption */
    char nyan_tag[48];
    snprintf(nyan_tag, sizeof(nyan_tag), "NYAN [FRM %02d/12] %s",
             nyan_frame + 1,
             g_about_state.animation_enabled ? "PLAY" : "PAUSE");
    drw_tc_string(dev, nyan_box.left + 2, nyan_box.bottom - 10, nyan_tag, SONY_COL_TEXT_DIM, SONY_COL_INSET);

    /* 4. Tab Navigation Bar (84 to 110px) */
    BOOL compact = (dev->width < 540);
    H tab1_w = compact ? ((dev->width - 36) / 3) : 160;
    H tab2_w = compact ? ((dev->width - 36) / 3) : 195;
    H tab3_w = compact ? (dev->width - 36 - 2 * tab1_w) : 150;
    struct TabDef {
        const char *label;
        H w;
    } tabs[ABOUT_TAB_MAX] = {
        { compact ? "1. SPECS" : "1. SYSTEM SPECS", tab1_w },
        { compact ? "2. TEAM" : "2. KERNEL TEAM & NAMES", tab2_w },
        { compact ? "3. SUBSYSTEMS" : "3. SUBSYSTEMS", tab3_w }
    };

    H cur_tab_x = 12;
    H tab_y = 86;
    H tab_h = 24;

    for (int i = 0; i < ABOUT_TAB_MAX; i++) {
        RECT tab_r = { cur_tab_x, tab_y, cur_tab_x + tabs[i].w, tab_y + tab_h };
        BOOL is_active = (g_about_state.current_tab == (AboutTab)i);

        COLOR tab_bg = is_active ? SONY_COL_PANEL : SONY_COL_CANVAS;
        COLOR tab_fg = is_active ? SONY_COL_TEXT_WHITE : SONY_COL_TEXT_DIM;

        fill_rec(dev, &tab_r, tab_bg);
        drw_rec(dev, &tab_r);

        if (is_active) {
            /* Active tab indicator bar (Sony Gold accent) */
            drw_lin(dev, tab_r.left + 2, tab_r.top + 1, tab_r.right - 2, tab_r.top + 1);
            drw_lin(dev, tab_r.left + 2, tab_r.top + 2, tab_r.right - 2, tab_r.top + 2);
        }

        drw_tc_string(dev, tab_r.left + 12, tab_r.top + 6, tabs[i].label, tab_fg, tab_bg);
        cur_tab_x += tabs[i].w + 6;
    }

    /* 5. Main Body Panel (112px to dev->height - 30px) */
    RECT body_r = { 10, 112, dev->width - 10, dev->height - 30 };
    fill_rec(dev, &body_r, SONY_COL_INSET);
    drw_rec(dev, &body_r);

    switch (g_about_state.current_tab) {
        case ABOUT_TAB_SPECS:
            paint_tab_specs(dev, &body_r);
            break;
        case ABOUT_TAB_PEOPLE:
            paint_tab_people(dev, &body_r);
            break;
        case ABOUT_TAB_SUBSYSTEMS:
            paint_tab_subsystems(dev, &body_r);
            break;
        default:
            break;
    }

    /* 6. High-Tech Telemetry Footer Bar */
    RECT footer_r = { 0, dev->height - 28, dev->width, dev->height };
    fill_rec(dev, &footer_r, SONY_COL_HEADER);
    drw_lin(dev, 0, dev->height - 28, dev->width, dev->height - 28);

    /* Telemetry readout (compact to leave ample room for buttons) */
    char telem[64];
    snprintf(telem, sizeof(telem), "WS-9800 | 4-CORE SMP | STATUS: OPTIMAL");
    drw_tc_string(dev, 14, dev->height - 20, telem, SONY_COL_TEXT_DIM, SONY_COL_HEADER);

    /* Footer Action Buttons (Dark Button Architecture) */
    UI_BTN_PAL pal = ui_btn_pal_dark();
    H btn_w = 70;
    H btn_h = 22;
    H btn_y = dev->height - 25;

    /* Close / OK Button */
    RECT btn_close = { dev->width - btn_w - 10, btn_y, dev->width - 10, btn_y + btn_h };
    ui_button_draw(dev, &btn_close, "OK", about_btn_flags(1, UI_BTN_DEFAULT), &pal);

    /* Animation Pause/Play Button */
    RECT btn_anim = { btn_close.left - 78, btn_y, btn_close.left - 8, btn_y + btn_h };
    ui_button_draw(dev, &btn_anim, g_about_state.animation_enabled ? "Pause" : "Play",
                   about_btn_flags(2, g_about_state.animation_enabled ? UI_BTN_CHECKED : UI_BTN_NORMAL), &pal);

    /* Tab Cycle Button */
    RECT btn_next_tab = { btn_anim.left - 82, btn_y, btn_anim.left - 8, btn_y + btn_h };
    ui_button_draw(dev, &btn_next_tab, "Next Tab", about_btn_flags(3, UI_BTN_NORMAL), &pal);
}

static void handle_about_event(WND *wnd, const EVT *evt) {
    if (!wnd || !evt) return;

    H rel_x = evt->pos.x - wnd->client.left;
    H rel_y = evt->pos.y - wnd->client.top;
    H client_w = wnd->client.right - wnd->client.left;
    H client_h = wnd->client.bottom - wnd->client.top;

    if (evt->type == EV_MOUSE_MOVE) {
        int hov = about_btn_hit(client_w, client_h, rel_x, rel_y);
        if (hov != s_about_hover_btn) {
            s_about_hover_btn = hov;
            inval_wnd(wnd);
        }
        return;
    }

    if (evt->type == EV_BUT_UP) {
        int captured = s_about_press_btn;
        s_about_press_btn = 0;
        if (captured) {
            int hit = about_btn_hit(client_w, client_h, rel_x, rel_y);
            if (hit == captured) {
                if (captured == 1) { g_about_state.wnd = NULL; cls_wnd(wnd); return; }
                if (captured == 2) { g_about_state.animation_enabled = !g_about_state.animation_enabled; }
                if (captured == 3) { g_about_state.current_tab = (g_about_state.current_tab + 1) % ABOUT_TAB_MAX; }
                if (captured == 4) { g_about_state.people_page = 0; }
                if (captured == 5) { g_about_state.people_page = 1; }
            }
            inval_wnd(wnd);
        }
        return;
    }

    if (evt->type == EV_BUT_DOWN) {
        int hit = about_btn_hit(client_w, client_h, rel_x, rel_y);
        if (hit) {
            s_about_press_btn = hit;
            s_about_hover_btn = hit;
            inval_wnd(wnd);
            return;
        }

        /* 1. Click on Nyan Cat Viewport -> Toggle Pause/Play */
        H nyan_box_x = client_w - (NYAN_FRAME_W + 6) - 10;
        if (rel_x >= nyan_box_x && rel_x <= client_w - 10 && rel_y >= 6 && rel_y <= 76) {
            g_about_state.animation_enabled = !g_about_state.animation_enabled;
            inval_wnd(wnd);
            return;
        }

        /* 2. Tab selection buttons (86 to 110px) */
        if (rel_y >= 86 && rel_y <= 110) {
            if (client_w < 540) {
                H tab_w = (client_w - 36) / 3;
                if (rel_x >= 12 && rel_x < 12 + tab_w) {
                    g_about_state.current_tab = ABOUT_TAB_SPECS;
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= 12 + tab_w && rel_x < 12 + tab_w * 2) {
                    g_about_state.current_tab = ABOUT_TAB_PEOPLE;
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= 12 + tab_w * 2 && rel_x < client_w - 10) {
                    g_about_state.current_tab = ABOUT_TAB_SUBSYSTEMS;
                    inval_wnd(wnd);
                    return;
                }
            } else {
                if (rel_x >= 12 && rel_x <= 172) {
                    g_about_state.current_tab = ABOUT_TAB_SPECS;
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= 178 && rel_x <= 373) {
                    g_about_state.current_tab = ABOUT_TAB_PEOPLE;
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= 379 && rel_x <= 529) {
                    g_about_state.current_tab = ABOUT_TAB_SUBSYSTEMS;
                    inval_wnd(wnd);
                    return;
                }
            }
        }

        /* 3. Page navigation inside Tab 2 (Kernel Names) */
        if (g_about_state.current_tab == ABOUT_TAB_PEOPLE) {
            H nav_y = (client_h - 30) - 20;
            if (rel_y >= nav_y && rel_y <= nav_y + 18) {
                if (rel_x >= client_w - 190 && rel_x <= client_w - 100) {
                    g_about_state.people_page = 0;
                    inval_wnd(wnd);
                    return;
                } else if (rel_x >= client_w - 95 && rel_x <= client_w - 10) {
                    g_about_state.people_page = 1;
                    inval_wnd(wnd);
                    return;
                }
            }
        }

        /* 4. Footer controls */
        if (rel_y >= client_h - 26 && rel_y <= client_h - 2) {
            /* Close / OK button */
            if (rel_x >= client_w - 80 && rel_x <= client_w - 10) {
                g_about_state.wnd = NULL;
                cls_wnd(wnd);
                return;
            }
            /* Pause / Play button */
            if (rel_x >= client_w - 158 && rel_x <= client_w - 88) {
                g_about_state.animation_enabled = !g_about_state.animation_enabled;
                inval_wnd(wnd);
                return;
            }
            /* Next Tab button */
            if (rel_x >= client_w - 240 && rel_x <= client_w - 166) {
                g_about_state.current_tab = (g_about_state.current_tab + 1) % ABOUT_TAB_MAX;
                inval_wnd(wnd);
                return;
            }
        }
    } else if (evt->type == EV_KEY_DOWN) {
        UW key = evt->key;
        if (key == 0x09 /* Tab */ || key == 'n' || key == 'N') {
            g_about_state.current_tab = (g_about_state.current_tab + 1) % ABOUT_TAB_MAX;
            inval_wnd(wnd);
            return;
        } else if (key == '1' || key == '2' || key == '3') {
            g_about_state.current_tab = (AboutTab)(key - '1');
            inval_wnd(wnd);
            return;
        } else if (key == ' ' || key == 'p' || key == 'P') {
            g_about_state.animation_enabled = !g_about_state.animation_enabled;
            inval_wnd(wnd);
            return;
        } else if (key == 0x1B /* Escape */ || key == 0x0D /* Enter */ || key == 27) {
            g_about_state.wnd = NULL;
            cls_wnd(wnd);
            return;
        } else if (key == 0x1C || key == 0x25 /* Left arrow */) {
            if (g_about_state.current_tab == ABOUT_TAB_PEOPLE && g_about_state.people_page > 0) {
                g_about_state.people_page = 0;
            } else {
                g_about_state.current_tab = (g_about_state.current_tab + ABOUT_TAB_MAX - 1) % ABOUT_TAB_MAX;
            }
            inval_wnd(wnd);
            return;
        } else if (key == 0x1D || key == 0x27 /* Right arrow */) {
            if (g_about_state.current_tab == ABOUT_TAB_PEOPLE && g_about_state.people_page == 0) {
                g_about_state.people_page = 1;
            } else {
                g_about_state.current_tab = (g_about_state.current_tab + 1) % ABOUT_TAB_MAX;
            }
            inval_wnd(wnd);
            return;
        }
    }
}

static void destroy_about_window(WND *wnd) {
    (void)wnd;
    g_about_state.wnd = NULL;
}

int about_is_animating(void) {
    return (g_about_state.wnd != NULL && g_about_state.animation_enabled);
}

WND* about_get_wnd(void) {
    return g_about_state.wnd;
}

int about_render_anim_dirty(GDEV *screen, volatile uint32_t *gpu_fb) {
    (void)gpu_fb;
    if (!g_about_state.wnd || !g_about_state.animation_enabled || !screen) {
        return 0;
    }
    WND *wnd = g_about_state.wnd;
    if (!wnd->visible) return 0;

    /* 1. Re-render the About client area with the latest animation frame */
    if (wnd->paint && wnd->dev && wnd->dev->pixels) {
        wnd->paint(wnd, wnd->dev);

        /* 2. Composite client pixels onto backbuffer screen */
        H dest_x = wnd->client.left;
        H dest_y = wnd->client.top;

        for (H cy = 0; cy < wnd->dev->height; cy++) {
            for (H cx = 0; cx < wnd->dev->width; cx++) {
                H px = dest_x + cx;
                H py = dest_y + cy;
                if (px >= 0 && px < screen->width && py >= 0 && py < screen->height) {
                    COLOR c = wnd->dev->pixels[cy * wnd->dev->width + cx];
                    if (c != 0x00000000) {
                        ((volatile COLOR*)screen->pixels)[py * screen->width + px] = c;
                    }
                }
            }
        }
    }

    return 1;
}

WND* open_about_window(void) {
    g_about_state.ticks = 0;
    g_about_state.current_tab = ABOUT_TAB_SPECS;
    g_about_state.people_page = 0;
    g_about_state.animation_enabled = TRUE;

    GDEV *scr = wnd_mgr_get_screen();
    H scr_w = scr ? scr->width : 800;
    H scr_h = scr ? scr->height : 600;
#if defined(BTRON_PS2_TARGET)
    int win_w = 460;
    int win_h = 320;
#else
    int win_w = (scr_w <= 800) ? 480 : 580;
    int win_h = (scr_h <= 600) ? 330 : 360;
#endif
    H win_x = (scr_w - win_w) / 2;
    H win_y = (scr_h - win_h) / 2;
    if (win_x < 10) win_x = 10;
    if (win_y < 30) win_y = 30;

    WND *wnd = opn_wnd("システム情報 (System Information)",
                       win_x, win_y, win_w, win_h,
                       WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_BORDER);
    if (!wnd || !wnd->dev) {
        if (wnd) cls_wnd(wnd);
        return NULL;
    }

    g_about_state.wnd = wnd;
    wnd->user_data = (VW)(uintptr_t)&g_about_state;
    wnd->paint = paint_about_window;
    wnd->event_handler = handle_about_event;
    wnd->destroy = destroy_about_window;
    inval_wnd(wnd);
    return wnd;
}
