/*
 * test_volumes_layout.c — production layout audit for Volumes (DriveSetup).
 *
 * Paints the main window and every modal dialog through the REAL paint code
 * with a recording GDEV and fails on:
 *   - main-window panels overlapping or leaving the client area
 *   - any text running outside its window/dialog (8px safety margin)
 *   - text overlapping other text
 *   - dialog content colliding with the OK/Cancel button row
 *   - OK/Cancel too close together
 *   - button labels wider than their button
 * Sizes: minimum, default and large windows.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <btron/types.h>
#include <btron/btron.h>
#include <btron/file.h>
#include <btron/wnd.h>
#include <btron/event.h>
#include <drivers/virtio/virtio_blk.h>
#include <fs/block.h>
#include <fs/volume.h>
#include <fs/vol_api.h>
#include "../../src/apps/volumes/b_drivesetup.c"   /* static layout helpers under test */

void uart_puts_raw(const char *s) { (void)s; }
H tc_calc_string_width(const char *t, int max_bytes) {
    (void)max_bytes; int w = 0;
    for (const unsigned char *p = (const unsigned char *)t; p && *p; p++) {
        if (*p < 0x80) w += 8; else if ((*p & 0xC0) != 0x80) w += 16;   /* CJK = 16px */
    }
    return (H)w;
}

typedef struct { int l, t, r, b; char s[64]; } Item;
static Item items[4096]; static int nitems;
static COLOR vram[1024 * 768];
static GDEV gdev;

static int utf8_w(const char *t) { return tc_calc_string_width(t, 0); }
ER drw_tc_string(GDEV *dev, H x, H y, const char *t, COLOR fg, COLOR bg) {
    (void)dev; (void)fg; (void)bg;
    if (nitems < 4096 && t && t[0]) {
        Item *it = &items[nitems++];
        it->l = x; it->t = y; it->r = x + utf8_w(t); it->b = y + 16;
        strncpy(it->s, t, 63); it->s[63] = 0;
    }
    return 0;
}
static RECT g_want; static int g_dlg_start = -1;
ER fill_rec(GDEV *d, const RECT *r, COLOR c) {
    (void)d; (void)c;
    if (g_dlg_start < 0 && r->left == g_want.left && r->top == g_want.top && r->right == g_want.right && r->bottom == g_want.bottom)
        g_dlg_start = nitems;
    return 0;
}
ER drw_lin(GDEV *d, H a, H b, H c, H e) { (void)d; (void)a; (void)b; (void)c; (void)e; return 0; }
ER drw_rec(GDEV *d, const RECT *r) { (void)d; (void)r; return 0; }
void set_col(GDEV *d, COLOR a, COLOR b) { (void)d; (void)a; (void)b; }
static WND g_wnd;
WND* opn_wnd(const char *t, H x, H y, H w, H h, UW a) { (void)t;(void)x;(void)y;(void)a; memset(&g_wnd,0,sizeof g_wnd); g_wnd.client.right=w; g_wnd.client.bottom=h; return &g_wnd; }
ER top_wnd(WND *w) { (void)w; return 0; }
ER inval_wnd(WND *w) { (void)w; return 0; }
ER cls_wnd(WND *w) { (void)w; return 0; }
WND* get_wnd_list(void) { return NULL; }
void desktop_set_icons_visible(BOOL v) { (void)v; }
BOOL desktop_get_icons_visible(void) { return TRUE; }

static int failures;
#define FAIL(...) do { failures++; printf("  [FAIL] "); printf(__VA_ARGS__); printf("\n"); } while (0)

static bool ov(int al,int at,int ar,int ab,int bl,int bt,int br,int bb) {
    return al < br && bl < ar && at < bb && bt < ab;
}
static void chk_panels(const char *tag, const DS_Layout *lo) {
    const struct { const char *n; RECT r; } p[] = {
        {"dev_box",lo->dev_box},{"slice_bar",lo->slice_bar},{"tbl_r",lo->tbl_r},{"insp_r",lo->insp_r},
        {"btn1",lo->btn1},{"btn2",lo->btn2},{"btn3",lo->btn3},{"btn4",lo->btn4},{"btn5",lo->btn5},{"sb_stat",lo->sb_stat}};
    int n = (int)(sizeof p / sizeof p[0]);
    for (int i = 0; i < n; i++) {
        if (p[i].r.left < 0 || p[i].r.top < 0 || p[i].r.right > lo->w || p[i].r.bottom > lo->h)
            FAIL("%s: %s outside client", tag, p[i].n);
        if (p[i].r.bottom - p[i].r.top < 1) FAIL("%s: %s has no height", tag, p[i].n);
        for (int j = i + 1; j < n; j++)
            if (ov(p[i].r.left,p[i].r.top,p[i].r.right,p[i].r.bottom,p[j].r.left,p[j].r.top,p[j].r.right,p[j].r.bottom))
                FAIL("%s: %s overlaps %s", tag, p[i].n, p[j].n);
    }
    if (lo->h >= 500 && lo->insp_r.bottom - lo->insp_r.top < 100)
        FAIL("%s: inspector card only %dpx tall (needs >=100 for 4 rows)", tag, lo->insp_r.bottom - lo->insp_r.top);
}

static bool inside(const Item *it, const RECT *r) {
    return it->l >= r->left && it->r <= r->right && it->t >= r->top && it->b <= r->bottom;
}
static void chk_texts(const char *tag, const RECT *box, int margin, const RECT *btns, int nb, int skip_above) {
    for (int i = 0; i < nitems; i++) {
        Item *a = &items[i];
        bool in_btn = false;
        for (int k = 0; k < nb; k++) if (inside(a, &btns[k])) in_btn = true;
        if (in_btn) {   /* label must fit its button with >=3px each side */
            for (int k = 0; k < nb; k++) if (inside(a, &btns[k]) && (a->l - btns[k].left < 3 || btns[k].right - a->r < 3))
                FAIL("%s: label \"%s\" too tight in button", tag, a->s);
            continue;
        }
        if (a->t < skip_above) continue;           /* title bar region */
        if (a->l < box->left + margin || a->r > box->right - margin || a->b > box->bottom - 2)
            FAIL("%s: text \"%.30s\" [%d..%d x %d..%d] leaves area [%d..%d x %d..%d] (margin %d)", tag, a->s,
                 a->l, a->r, a->t, a->b, box->left, box->right, box->top, box->bottom, margin);
        for (int k = 0; k < nb; k++)
            if (ov(a->l, a->t, a->r, a->b + 4, btns[k].left, btns[k].top, btns[k].right, btns[k].bottom))
                FAIL("%s: text \"%.30s\" collides with button row", tag, a->s);
        for (int j = i + 1; j < nitems; j++) {
            Item *b2 = &items[j]; bool jb = false;
            for (int k = 0; k < nb; k++) if (inside(b2, &btns[k])) jb = true;
            if (jb) continue;
            if (ov(a->l, a->t + 2, a->r, a->b - 2, b2->l, b2->t + 2, b2->r, b2->b - 2))
                FAIL("%s: text \"%.24s\" overlaps \"%.24s\"", tag, a->s, b2->s);
        }
    }
}

int main(void) {
    printf("=== Volumes layout audit ===\n");
    DriveSetupState *st = &g_drivesetup_state;
    b_drivesetup_init(st);
    b_drivesetup_scan_devices(st);

    static const int SZ[][2] = { {520, 420}, {740, 512}, {1000, 700} };
    for (unsigned s = 0; s < 3; s++) {
        int w = SZ[s][0], h = SZ[s][1];
        char tag[64]; snprintf(tag, sizeof tag, "main %dx%d", w, h);
        WND *wnd = opn_wnd("t", 0, 0, (H)w, (H)h, 0);
        DS_Layout lo; int pc = (st->device_count > 0) ? st->devices[0].partition_count : 0;
        drivesetup_calc_layout(w, h, st->device_count, pc, &lo);
        chk_panels(tag, &lo);

        nitems = 0; st->active_dialog = DIALOG_NONE;
        gdev = (GDEV){ (H)w, (H)h, 0, vram, { 0, 0, (H)w, (H)h }, (H)w, (H)h };
        drivesetup_paint(wnd, &gdev);
        RECT client = { 0, 0, (H)lo.w, (H)lo.h };
        RECT bb[5] = { lo.btn1, lo.btn2, lo.btn3, lo.btn4, lo.btn5 };
        chk_texts(tag, &client, 4, bb, 5, 24);

        static const DriveSetupDialog DL[] = { DIALOG_INIT_DISK, DIALOG_CREATE_SLICE, DIALOG_CREATE_IMAGE, DIALOG_FORMAT_BFS, DIALOG_WARN_WRITE };
        static const char *DN[] = { "init", "slice", "image", "format", "warn" };
        for (unsigned d = 0; d < 5; d++) {
            snprintf(tag, sizeof tag, "dialog %s @%dx%d", DN[d], w, h);
            RECT dr; if (!drivesetup_get_dialog_rect(w, h, DL[d], &dr)) { FAIL("%s: no rect", tag); continue; }
            nitems = 0; g_want = dr; g_dlg_start = -1; st->active_dialog = DL[d];
            st->pending_write_op = WRITE_OP_INIT_DEVICE;
            strcpy(st->pending_target, "/dev/disk0 (Virtio Disk 16 MiB)");
            strcpy(st->pending_warn_msg, "All partitions on this disk will be erased.");
            drivesetup_paint(wnd, &gdev);
            RECT ok, ca; ds_dlg_btn_rects(&dr, ds_dlg_margin(DL[d]), &ok, &ca);
            if (ca.left - ok.right < 8) FAIL("%s: OK/Cancel gap %dpx < 8", tag, ca.left - ok.right);
            if (ok.left - dr.left < 8 || dr.right - ca.right < 8) FAIL("%s: buttons too close to dialog edge", tag);
            if (dr.right - dr.left > w - 16 || dr.bottom - dr.top > h - 16) FAIL("%s: dialog bigger than window", tag);
            RECT btns[2] = { ok, ca };
            if (g_dlg_start < 0) { FAIL("%s: dialog frame not painted", tag); continue; }
            /* audit only what the dialog painted (not the window behind it) */
            Item keep[4096]; int kn = 0;
            for (int i = g_dlg_start; i < nitems; i++) if (items[i].t >= dr.top + 26) keep[kn++] = items[i];
            memcpy(items, keep, sizeof(Item) * kn); nitems = kn;
            chk_texts(tag, &dr, 8, btns, 2, dr.top + 26);
        }
        st->active_dialog = DIALOG_NONE;
    }
    if (failures) { printf("=== %d layout problem(s) ===\n", failures); return 1; }
    printf("  [PASS] Panels, dialogs, margins and button rows are clean at 3 window sizes.\n");
    return 0;
}
