/*
 * Eval debug window. In[n]:= / Out[n]= stay here. Plot, Plot3D, and
 * ParametricPlot are posted to the Math Visualizer and drawn there.
 */
#include "notebook_int.h"

#include <btron/notebook.h>
#include <btron/wnd.h>
#include <btron/dp.h>
#include <btron/app_menu.h>
#include <btron/troncode.h>
#include <btron/event.h>

#include <stdio.h>
#include <string.h>

#define HAL_COL_BG      0xFF050609u
#define HAL_COL_PANEL   0xFF0A0D13u
#define HAL_COL_PAPER   0xFFE6E1D6u
#define HAL_COL_AMBER   0xFFE8A454u
#define HAL_COL_CYAN    0xFF7FD4CCu
#define HAL_COL_RED_HI  0xFFFF8877u
#define HAL_COL_DIM     0xFF6B6862u
#define HAL_COL_LINE    0xFF2E2418u
#define HAL_COL_PILL_BG 0xFF0F131Cu

#define CHAT_LOG 22

enum { C_ABOUT = 1, C_CLOSE };

static WND *s_chat;
static APP_MENU_BAR s_menu;
static int s_menu_ok;
static char s_log[CHAT_LOG][NB_EXPR];
static int s_nlog;
static int s_in_no;
static char s_in[NB_EXPR];

static void log_add(const char *s) {
    if (!s) s = "";
    if (s_nlog >= CHAT_LOG) {
        memmove(&s_log[0], &s_log[1], sizeof s_log[0] * (size_t)(CHAT_LOG - 1));
        s_nlog = CHAT_LOG - 1;
    }
    strncpy(s_log[s_nlog], s, NB_EXPR - 1);
    s_log[s_nlog][NB_EXPR - 1] = '\0';
    s_nlog++;
}

static void menu_build(void) {
    int h;
    if (s_menu_ok) return;
    app_menu_init(&s_menu, APP_MENU_STYLE_CLASSIC_3D);
    h = app_menu_add_header(&s_menu, "File(F)", 68);
    (void)app_menu_add_item(&s_menu, h, "About Notebook", "", C_ABOUT, TRUE);
    (void)app_menu_add_separator(&s_menu, h);
    (void)app_menu_add_item(&s_menu, h, "Close", "", C_CLOSE, TRUE);
    s_menu_ok = 1;
}

static void submit(void) {
    NbRepl repl;
    char shown[NB_EXPR];
    s_in_no++;
    snprintf(shown, sizeof shown, "In[%d]:= %s", s_in_no, s_in);
    log_add(shown);
    if (nb_repl_line(s_in, &repl) != 0) {
        snprintf(shown, sizeof shown, "Out[%d]= %s", s_in_no, repl.text[0] ? repl.text : "error");
        log_add(shown);
    } else if (repl.kind == NB_REPL_PICTURE) {
        if (nb_port_post(s_in) != 0) {
            snprintf(shown, sizeof shown, "Out[%d]= %s", s_in_no,
                     nb_last_error()[0] ? nb_last_error() : "not a picture");
        } else {
            snprintf(shown, sizeof shown, "Out[%d]= picture on the visualizer", s_in_no);
            nb_wake_viz();
        }
        log_add(shown);
    } else {
        snprintf(shown, sizeof shown, "Out[%d]= %s", s_in_no, repl.text);
        log_add(shown);
        if (repl.kind == NB_REPL_LOAD) nb_wake_viz();
    }
    s_in[0] = '\0';
}

static void chat_paint(WND *wnd, GDEV *dev) {
    RECT full, bot, field;
    H w, h, y, row_h;
    int i, first;
    char prompt[NB_EXPR + 16];
    w = dev->width;
    h = dev->height;
    full = (RECT){ 0, 0, w, h };
    fill_rec(dev, &full, HAL_COL_BG);
    drw_tc_string(dev, 10, (H)(NB_MENU_H + 4),
                  "Eval. Plot, Plot3D, ParametricPlot post to the visualizer.",
                  HAL_COL_DIM, HAL_COL_BG);
    y = (H)(NB_MENU_H + 22);
    row_h = 16;
    first = 0;
    if (s_nlog * row_h > (int)(h - NB_BOT_H - y))
        first = s_nlog - (int)((h - NB_BOT_H - y) / row_h);
    if (first < 0) first = 0;
    for (i = first; i < s_nlog; i++) {
        COLOR c = HAL_COL_PAPER;
        if (strncmp(s_log[i], "Out[", 4) == 0) c = HAL_COL_CYAN;
        if (strncmp(s_log[i], "In[", 3) == 0) c = HAL_COL_AMBER;
        drw_tc_string(dev, 10, y, s_log[i], c, HAL_COL_BG);
        y = (H)(y + row_h);
        if (y > h - NB_BOT_H - 4) break;
    }
    bot = (RECT){ 0, (H)(h - 40), w, h };
    fill_rec(dev, &bot, HAL_COL_PANEL);
    set_col(dev, HAL_COL_LINE, HAL_COL_PANEL);
    drw_lin(dev, 0, bot.top, w, bot.top);
    field = (RECT){ 8, (H)(bot.top + 8), (H)(w - 8), (H)(bot.top + 30) };
    fill_rec(dev, &field, HAL_COL_PILL_BG);
    drw_rec(dev, &field);
    snprintf(prompt, sizeof prompt, "In[%d]:= %s", s_in_no + 1, s_in);
    drw_tc_string(dev, 14, (H)(bot.top + 12), prompt, HAL_COL_PAPER, HAL_COL_PILL_BG);
    if (wnd->focused) {
        int tw = tc_calc_string_width(prompt, (int)strlen(prompt));
        RECT caret = { (H)(14 + tw), (H)(bot.top + 12), (H)(20 + tw), (H)(bot.top + 24) };
        fill_rec(dev, &caret, HAL_COL_AMBER);
    }
    if (s_menu_ok) {
        app_menu_paint_bar(&s_menu, dev);
        app_menu_paint_dropdown(&s_menu, dev);
    }
}

static BOOL chat_menu_open(WND *wnd) {
    (void)wnd;
    return (s_menu_ok && s_menu.active_menu >= 0) ? TRUE : FALSE;
}

static void chat_event(WND *wnd, const EVT *evt) {
    H rel_x, rel_y;
    int cmd = 0, sub = 0;
    if (!wnd || !evt) return;
    rel_x = (H)(evt->pos.x - wnd->client.left);
    rel_y = (H)(evt->pos.y - wnd->client.top);
    if (evt->type == EV_MOUSE_MOVE) {
        if (s_menu_ok && app_menu_handle_mouse_move(&s_menu, rel_x, rel_y)) inval_wnd(wnd);
        return;
    }
    if (evt->type == EV_KEY_DOWN) {
        UW k = evt->key;
        if (k == BTRON_KEY_LEFT)  { nb_step_station(-1); nb_wake_viz(); return; }
        if (k == BTRON_KEY_RIGHT) { nb_step_station(1);  nb_wake_viz(); return; }
        if (k == BTRON_KEY_UP)    { nb_step_part(-1);    nb_wake_viz(); return; }
        if (k == BTRON_KEY_DOWN)  { nb_step_part(1);     nb_wake_viz(); return; }
        if (k == BTRON_KEY_F5) {
            char err[96];
            (void)nb_reload(err, (int)sizeof err);
            nb_wake_viz();
            return;
        }
        if (k == BTRON_KEY_RETURN || k == BTRON_KEY_KP_ENTER) {
            submit();
            inval_wnd(wnd);
            return;
        }
        if (k == BTRON_KEY_BACKSPACE || k == BTRON_KEY_DELETE) {
            size_t n = strlen(s_in);
            if (n > 0) s_in[n - 1] = '\0';
            inval_wnd(wnd);
            return;
        }
        if (k >= 32 && k < 127) {
            size_t n = strlen(s_in);
            if (n + 1 < sizeof s_in) {
                s_in[n] = (char)k;
                s_in[n + 1] = '\0';
                inval_wnd(wnd);
            }
            return;
        }
        return;
    }
    if (evt->type != EV_BUT_DOWN) return;
    if (s_menu_ok && (rel_y < NB_MENU_H || s_menu.active_menu >= 0)) {
        if (app_menu_handle_mouse_down(&s_menu, rel_x, rel_y, &cmd, &sub)) {
            if (cmd == C_ABOUT) (void)open_notebook_about_window();
            else if (cmd == C_CLOSE) cls_wnd(wnd);
            else inval_wnd(wnd);
        }
    }
}

static void chat_destroy(WND *wnd) {
    (void)wnd;
    s_chat = NULL;
}

WND *open_notebook_chat_window(void) {
    if (s_chat) {
        top_wnd(s_chat);
        return s_chat;
    }
    nb_session_open();
    s_chat = opn_wnd("Notebook — Eval",
                     24, 60, 420, NB_WND_H,
                     WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_BORDER | WND_ATTR_RESIZE);
    if (!s_chat) return NULL;
    menu_build();
    if (s_nlog == 0) {
        log_add("Get[\"assets/math/lib/06_riemann_zeta.bmf\"] loads a station.");
        log_add("Part names are edited in the BMF file, not in this window.");
    }
    s_chat->paint = chat_paint;
    s_chat->event_handler = chat_event;
    s_chat->destroy = chat_destroy;
    s_chat->menu_open = chat_menu_open;
    return s_chat;
}
