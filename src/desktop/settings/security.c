/*
 * B-System (BTRON 3.20) Settings Applet: security (Security / 保全・権限)
 * Conforming to ./b-system/settings/Security.html
 */

#include <btron/settings.h>
#include <btron/dp.h>
#include <btron/troncode.h>
#include <btron/wnd.h>
#include <btron/settings_icon.h>
#include <btron/libc_shim.h>

#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak)) void btron_file_copy_set_verify_md5(BOOL enable) { (void)enable; }
#endif

typedef struct {
    WND *wnd;
    BOOL checks[7];
    BOOL is_dirty;
} AppletState_security;

static AppletState_security g_state_security;
static BOOL g_verify_copy_md5 = FALSE;

BOOL settings_get_verify_copy_md5(void) {
    return g_verify_copy_md5;
}

void settings_set_verify_copy_md5(BOOL enable) {
    g_verify_copy_md5 = enable ? TRUE : FALSE;
    g_state_security.checks[3] = g_verify_copy_md5;
    if (btron_file_copy_set_verify_md5) {
        btron_file_copy_set_verify_md5(g_verify_copy_md5);
    }
}

static void on_security_default(WND *wnd) {
    (void)wnd;
    for (int i = 0; i < 3; i++) g_state_security.checks[i] = TRUE;
    g_state_security.checks[3] = FALSE;
    g_state_security.is_dirty = TRUE;
}

static void on_security_apply(WND *wnd) {
    (void)wnd;
    settings_set_verify_copy_md5(g_state_security.checks[3]);
    g_state_security.is_dirty = FALSE;
}

static SETTINGS_CONTROL s_security_controls[] = {
    { 0, SETTINGS_CTL_CHECKBOX, 0, 0, {0}, "Enforce Owner Read/Write/Execute Permission Policies", &g_state_security.checks[0], NULL, &g_state_security.is_dirty, NULL },
    { 1, SETTINGS_CTL_CHECKBOX, 0, 0, {0}, "Isolate Virtual Body References across Foreign Domains", &g_state_security.checks[1], NULL, &g_state_security.is_dirty, NULL },
    { 2, SETTINGS_CTL_CHECKBOX, 0, 0, {0}, "Enable Ring 0 Kernel / Ring 3 Application Sandbox", &g_state_security.checks[2], NULL, &g_state_security.is_dirty, NULL },
    { 3, SETTINGS_CTL_CHECKBOX, 0, 0, {0}, "Verify Copied Files on Target via MD5 Checksum", &g_state_security.checks[3], NULL, &g_state_security.is_dirty, NULL }
};

static SETTINGS_SECTION s_security_sections[] = {
    { " [1. Access Control Lists & File Integrity] ", 1, 0, 4, 56, 116, {0}, 0, 0, 0 }
};

static void paint_security_settings(WND *wnd, GDEV *dev) {
    if (!wnd || !dev) return;
    settings_draw_dialog(dev, "security", "Security", "保全・権限", "Real-object ACLs & MD5 integrity",
                         s_security_sections, 1, s_security_controls, 4, g_state_security.is_dirty);
}

static void handle_security_event(WND *wnd, const EVT *evt) {
    if (!wnd || !evt) return;
    settings_dispatch_dialog_event(wnd, s_security_sections, 1, s_security_controls, 4, evt,
                                   on_security_default, on_security_apply);
}

WND* open_security_settings_window(void) {
    memset(&g_state_security, 0, sizeof(AppletState_security));
    for (int i = 0; i < 3; i++) g_state_security.checks[i] = TRUE;
    g_state_security.checks[3] = g_verify_copy_md5;

    GDEV *scr = wnd_mgr_get_screen();
    H scr_w = scr ? scr->width : 800;
    H scr_h = scr ? scr->height : 600;
#if defined(BTRON_PS2_TARGET)
    H win_w = 480;
    H win_h = 340;
#else
    H win_w = (scr_w <= 800) ? 500 : 640;
    H win_h = (scr_h <= 600) ? 350 : 430;
#endif
    H win_x = (scr_w - win_w) / 2;
    H win_y = (scr_h - win_h) / 2;
    if (win_x < 10) win_x = 10;
    if (win_y < 30) win_y = 30;

    WND *wnd = opn_wnd("保全・権限 (Security)",
                       win_x, win_y, win_w, win_h,
                       WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_BORDER);
    if (!wnd || !wnd->dev) {
        if (wnd) cls_wnd(wnd);
        return NULL;
    }
    g_state_security.wnd = wnd;
    wnd->user_data = (VW)(uintptr_t)&g_state_security;
    wnd->paint = paint_security_settings;
    wnd->event_handler = handle_security_event;
    inval_wnd(wnd);
    return wnd;
}
