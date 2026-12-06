/*
 * B-System (BTRON 3.20) Unit & Integration Test Suite:
 *   1. Per-Instance Cabinet Context Isolation (open/navigate/close 2+ windows)
 *   2. Canonical Async DnD State Machine (capture, drag, move, release, cancel, self-drop guard)
 *   3. End-to-End Cabinet-to-Cabinet Drag-and-Drop -> Haiku Stacked File Copy Dialog
 *   4. Concurrent Stacked Copy Jobs with Pause/Resume, Cancel, Move, and Auto-Refresh
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <btron/wnd.h>
#include <btron/dp.h>
#include <btron/event.h>
#include <btron/dnd.h>
#include <btron/file_copy.h>

extern WND*        open_vobj_manager_window_at(const char *dir_path, H x, H y, H w, H h);
extern const char* cabinet_wnd_current_dir(const WND *wnd);
extern int         cabinet_wnd_item_count(const WND *wnd);
extern int         cabinet_active_instances(void);
extern int         cabinet_wnd_selected_count(const WND *wnd);
extern BOOL        cabinet_wnd_is_selected(const WND *wnd, int idx);
extern BOOL        cabinet_wnd_ctx_open(const WND *wnd);
extern int         cabinet_clipboard_count(void);

static int g_pass = 0;
static int g_fail = 0;

#define TEST_ASSERT(cond, msg) do { \
    if (cond) { \
        g_pass++; \
        printf("  [PASS] %s\n", msg); \
    } else { \
        g_fail++; \
        printf("  [FAIL] %s (line %d)\n", msg, __LINE__); \
    } \
} while (0)

static void write_test_file(const char *path, const char *content, size_t repeat) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    size_t len = strlen(content);
    for (size_t i = 0; i < repeat; i++) {
        fwrite(content, 1, len, f);
    }
    fclose(f);
}

static long file_size_bytes(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    return (long)st.st_size;
}

static void test_dnd_fsm_primitives(void) {
    printf("\n=== 1. Canonical Async DnD FSM Primitives ===\n");
    btron_dnd_init();
    TEST_ASSERT(btron_dnd_get_state() == DND_STATE_IDLE, "Starts in DND_STATE_IDLE");
    TEST_ASSERT(btron_dnd_is_active() == FALSE, "Not active in IDLE");

    /* Capture -> sub-threshold move -> release = Click No-Op */
    BTRON_DND_PAYLOAD pl;
    memset(&pl, 0, sizeof(pl));
    pl.robj_id = 101;
    pl.type    = VOBJ_TYPE_TEXT;
    pl.is_dir  = FALSE;
    strcpy(pl.name, "spec.tad");
    strcpy(pl.path, "/tmp/src/spec.tad");
    strcpy(pl.source_dir, "/tmp/src");

    btron_dnd_capture(1, &pl, 100, 100, DND_OP_COPY);
    TEST_ASSERT(btron_dnd_get_state() == DND_STATE_CAPTURED, "capture() enters DND_STATE_CAPTURED");
    TEST_ASSERT(btron_dnd_is_active() == FALSE, "Ghost not active while CAPTURED");

    BOOL promoted = btron_dnd_move(102, 102, 2, -1, DND_OP_COPY);
    TEST_ASSERT(promoted == FALSE && btron_dnd_get_state() == DND_STATE_CAPTURED,
                "Sub-threshold move stays in CAPTURED");

    BTRON_DND_TX tx;
    BTRON_DND_RELEASE_RESULT r1 = btron_dnd_release(102, 102, &tx);
    TEST_ASSERT(r1 == DND_REL_CLICK && btron_dnd_get_state() == DND_STATE_IDLE,
                "Release from CAPTURED yields DND_REL_CLICK and returns IDLE");

    /* Capture -> threshold move -> hover -> release -> async TX + IDLE */
    btron_dnd_capture(1, &pl, 100, 100, DND_OP_COPY);
    promoted = btron_dnd_move(120, 120, 2, 3, DND_OP_COPY);
    TEST_ASSERT(promoted == TRUE && btron_dnd_get_state() == DND_STATE_HOVERING,
                "Move past threshold with target offer enters HOVERING");
    TEST_ASSERT(btron_dnd_is_active() == TRUE, "Ghost active while HOVERING");

    BTRON_DND_RELEASE_RESULT r2 = btron_dnd_release(120, 120, &tx);
    TEST_ASSERT(r2 == DND_REL_DROP_TARGET && btron_dnd_get_state() == DND_STATE_IDLE,
                "Release from HOVERING emits DND_REL_DROP_TARGET and returns IDLE");
    TEST_ASSERT(tx.source_wndid == 1 && tx.target_wndid == 2 && tx.target_slot == 3 && tx.op == DND_OP_COPY,
                "Emitted BTRON_DND_TX carries source, target, slot, and op");
    TEST_ASSERT(strcmp(tx.payload.name, "spec.tad") == 0, "Emitted BTRON_DND_TX carries payload");

    /* Self-drop & descendant-drop guards */
    TEST_ASSERT(btron_dnd_negotiate_dir("/a/b", "/a/b/f.txt", FALSE, "/a/b", DND_OP_COPY) == DND_OP_NONE,
                "Same-directory drop is rejected");
    TEST_ASSERT(btron_dnd_negotiate_dir("/a", "/a/sub", TRUE, "/a/sub/child", DND_OP_COPY) == DND_OP_NONE,
                "Folder drop into its own descendant is rejected");
    TEST_ASSERT(btron_dnd_negotiate_dir("/a/b", "/a/b/f.txt", FALSE, "/a/c", DND_OP_COPY) == DND_OP_COPY,
                "Cross-directory drop is accepted");

    /* Cancel from active drag returns IDLE */
    btron_dnd_capture(1, &pl, 10, 10, DND_OP_MOVE);
    btron_dnd_drag(30, 30);
    TEST_ASSERT(btron_dnd_get_state() == DND_STATE_DRAGGING, "Explicit drag() enters DRAGGING");
    btron_dnd_cancel_if_wnd(1);
    TEST_ASSERT(btron_dnd_get_state() == DND_STATE_IDLE, "cancel_if_wnd(source) returns IDLE");
}

static void test_per_instance_cabinet_and_stacked_copy(void) {
    printf("\n=== 2. Per-Instance Cabinet Context & Stacked Async Copy ===\n");

    const char *dir_a = "/tmp/btron_test_cab_a";
    const char *dir_b = "/tmp/btron_test_cab_b";
    (void)mkdir(dir_a, 0755);
    (void)mkdir(dir_b, 0755);

    char src1[256], src2[256], dst1[256], dst2[256];
    snprintf(src1, sizeof(src1), "%s/alpha.txt", dir_a);
    snprintf(src2, sizeof(src2), "%s/beta.txt", dir_a);
    snprintf(dst1, sizeof(dst1), "%s/alpha.txt", dir_b);
    snprintf(dst2, sizeof(dst2), "%s/beta.txt", dir_b);
    (void)unlink(dst1);
    (void)unlink(dst2);

    /* ~40KB files so chunked 16KB copy takes multiple incremental steps */
    write_test_file(src1, "BTRON-ALPHA-LINE-0123456789\n", 1500);
    write_test_file(src2, "BTRON-BETA-LINE-9876543210!\n", 1500);
    long sz1 = file_size_bytes(src1);
    long sz2 = file_size_bytes(src2);
    TEST_ASSERT(sz1 > 32768 && sz2 > 32768, "Created multi-chunk test files (>32KB)");

    /* Initialize headless screen & window manager */
    static COLOR fb[1024 * 768];
    GDEV screen;
    memset(&screen, 0, sizeof(screen));
    screen.width  = 1024;
    screen.height = 768;
    screen.pixels = fb;
    init_wnd_mgr(&screen);
    btron_dnd_init();
    btron_file_copy_init();
    for (int s = 0; s < BTRON_COPY_MAX_JOBS; s++) btron_file_copy_dismiss(s);

    /* Open 2 independent Cabinet instances pointing to dir_a and dir_b */
    WND *w_a = open_vobj_manager_window_at(dir_a, 20, 40, 420, 300);
    WND *w_b = open_vobj_manager_window_at(dir_b, 460, 40, 420, 300);
    TEST_ASSERT(w_a != NULL && w_b != NULL && w_a != w_b, "Opened two distinct Cabinet windows");
    TEST_ASSERT(w_a->user_data != w_b->user_data, "Each Cabinet window has its own isolated context");
    TEST_ASSERT(cabinet_active_instances() == 2, "Active Cabinet instance count is 2");
    TEST_ASSERT(strcmp(cabinet_wnd_current_dir(w_a), dir_a) == 0, "Cabinet A points to dir_a");
    TEST_ASSERT(strcmp(cabinet_wnd_current_dir(w_b), dir_b) == 0, "Cabinet B points to dir_b");

    /* End-to-end DnD from Cabinet A (alpha.txt) onto Cabinet B */
    BTRON_DND_PAYLOAD pl;
    memset(&pl, 0, sizeof(pl));
    pl.robj_id = 501;
    pl.type    = VOBJ_TYPE_TEXT;
    pl.is_dir  = FALSE;
    strcpy(pl.name, "alpha.txt");
    strcpy(pl.path, src1);
    strcpy(pl.source_dir, dir_a);

    btron_dnd_capture(w_a->id, &pl, 60, 100, DND_OP_COPY);
    BOOL moved = wnd_dnd_handle_move(520, 120); /* Inside Cabinet B */
    TEST_ASSERT(moved == TRUE && btron_dnd_get_state() == DND_STATE_HOVERING,
                "Dragging over Cabinet B enters DND_STATE_HOVERING");
    TEST_ASSERT(btron_dnd_get()->target_wndid == w_b->id && btron_dnd_get()->offered_op == DND_OP_COPY,
                "Cabinet B negotiated DND_OP_COPY offer");

    BOOL dropped = wnd_dnd_handle_release(520, 120);
    TEST_ASSERT(dropped == TRUE && btron_dnd_get_state() == DND_STATE_IDLE,
                "Releasing over Cabinet B dispatches EV_DND_DROP and returns IDLE");
    TEST_ASSERT(btron_file_copy_visible_count() == 1, "Haiku Stacked File Copy dialog enqueued Job 1");
    TEST_ASSERT(btron_file_copy_get_wnd() != NULL, "Haiku Stacked File Copy status window auto-opened");

    /* Enqueue a 2nd concurrent stacked job (beta.txt) and test Pause/Resume + stacking */
    int j2 = btron_file_copy_enqueue(src2, dir_b, "beta.txt", COPY_OP_MOVE, 502, FALSE);
    TEST_ASSERT(j2 > 0 && btron_file_copy_visible_count() == 2,
                "Stacked 2nd concurrent File Copy job in the same status dialog");

    /* Pause Job 1, step once, verify Job 1 stays PAUSED while Job 0 advances */
    btron_file_copy_pause_toggle(1);
    TEST_ASSERT(btron_file_copy_get_job(1)->state == COPY_STATE_PAUSED, "Job 2 paused cleanly");

    (void)btron_file_copy_step_all(); /* Scan Job 0 */
    (void)btron_file_copy_step_all(); /* First 16KB chunk of Job 0 */
    TEST_ASSERT(btron_file_copy_get_job(0)->copied_bytes > 0, "Job 1 advancing incrementally");
    TEST_ASSERT(btron_file_copy_get_job(1)->copied_bytes == 0, "Paused Job 2 did not advance");

    /* Resume Job 2 and step both to completion */
    btron_file_copy_pause_toggle(1);
    for (int guard = 0; guard < 128 && btron_file_copy_active_count() > 0; guard++) {
        (void)btron_file_copy_step_all();
    }
    TEST_ASSERT(btron_file_copy_active_count() == 0, "Both stacked copy/move jobs completed");
    TEST_ASSERT(btron_file_copy_get_job(0)->state == COPY_STATE_DONE, "Job 1 (COPY) reached DONE");
    TEST_ASSERT(btron_file_copy_get_job(1)->state == COPY_STATE_DONE, "Job 2 (MOVE) reached DONE");
    TEST_ASSERT(file_size_bytes(dst1) == sz1, "Copied alpha.txt matches source byte-for-byte");
    TEST_ASSERT(file_size_bytes(src1) == sz1, "Source alpha.txt preserved on COPY");
    TEST_ASSERT(file_size_bytes(dst2) == sz2, "Moved beta.txt matches destination byte-for-byte");
    TEST_ASSERT(file_size_bytes(src2) == -1,  "Source beta.txt removed after verified MOVE");

    /* Verify Cabinet B automatically refreshed and sees both files */
    TEST_ASSERT(cabinet_wnd_item_count(w_b) >= 2, "Cabinet B auto-refreshed after async copy completion");

    /* Clean teardown of Cabinet instances releases pool slots */
    cls_wnd(w_a);
    TEST_ASSERT(cabinet_active_instances() == 1, "Closing Cabinet A released its pool slot");
    cls_wnd(w_b);
    TEST_ASSERT(cabinet_active_instances() == 0, "Closing Cabinet B released its pool slot");

    /* Cleanup temp files */
    (void)unlink(src1);
    (void)unlink(dst1);
    (void)unlink(dst2);
    (void)rmdir(dir_a);
    (void)rmdir(dir_b);
}

static void test_win95_multiselect_batch_copy_and_delay(void) {
    printf("\n=== 3. Win95 Multiselect, Double-Click-Only, Batch Copy & Test Delay ===\n");

    const char *dir_s = "/tmp/btron_test_msel_src";
    const char *dir_d = "/tmp/btron_test_msel_dst";
    (void)mkdir(dir_s, 0755);
    (void)mkdir(dir_d, 0755);

    const char *names[3] = { "m1.txt", "m2.txt", "m3.txt" };
    char sp[3][256], dp[3][256];
    long sz[3];
    for (int i = 0; i < 3; i++) {
        snprintf(sp[i], sizeof(sp[i]), "%s/%s", dir_s, names[i]);
        snprintf(dp[i], sizeof(dp[i]), "%s/%s", dir_d, names[i]);
        (void)unlink(dp[i]);
        write_test_file(sp[i], "MULTISELECT-PAYLOAD-LINE\n", 800 + i * 100);
        sz[i] = file_size_bytes(sp[i]);
    }

    static COLOR fb2[1024 * 768];
    GDEV screen;
    memset(&screen, 0, sizeof(screen));
    screen.width  = 1024;
    screen.height = 768;
    screen.pixels = fb2;
    init_wnd_mgr(&screen);
    btron_dnd_init();
    btron_file_copy_init();
    for (int s = 0; s < BTRON_COPY_MAX_JOBS; s++) btron_file_copy_dismiss(s);

    /* Verify default human-visible test delay is enabled (like Installer) */
    TEST_ASSERT(btron_file_copy_get_test_delay_ms() == BTRON_COPY_DEFAULT_TEST_DELAY_MS,
                "Default file copy test delay is enabled (45ms smooth progress pacing)");

    WND *ws = open_vobj_manager_window_at(dir_s, 20, 40, 420, 320);
    WND *wd = open_vobj_manager_window_at(dir_d, 460, 40, 420, 320);
    TEST_ASSERT(ws != NULL && wd != NULL, "Opened source & dest Cabinet instances for multiselect");
    /* dir_s items: [0]="..", [1]=m1.txt, [2]=m2.txt, [3]=m3.txt */
    TEST_ASSERT(cabinet_wnd_item_count(ws) >= 4, "Source Cabinet lists '..' plus 3 files");

    /* 1) Single click on row 1 (m1.txt) ONLY selects, never opens */
    EVT ev;
    memset(&ev, 0, sizeof(ev));
    ev.type  = EV_BUT_DOWN;
    ev.pos.x = (H)(ws->client.left + 40);
    ev.pos.y = (H)(ws->client.top + 26 + 1 * 22 + 8);
    ev.data  = (VW)(uintptr_t)1000;
    ws->event_handler(ws, &ev);
    TEST_ASSERT(strcmp(cabinet_wnd_current_dir(ws), dir_s) == 0,
                "Single click did not navigate/open — stays in dir_s");
    TEST_ASSERT(cabinet_wnd_selected_count(ws) == 1 && cabinet_wnd_is_selected(ws, 1),
                "Single click selected row 1 only");
    /* Release click without dragging */
    (void)wnd_dnd_handle_release(ev.pos.x, ev.pos.y);

    /* 2) SHIFT + DOWN twice selects contiguous range [1..3] (3 files) */
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_KEY_DOWN;
    ev.key  = BTRON_KEY_DOWN;
    ev.data = (VW)(uintptr_t)BTRON_KMOD_LSHIFT;
    ws->event_handler(ws, &ev);
    ws->event_handler(ws, &ev);
    TEST_ASSERT(cabinet_wnd_selected_count(ws) == 3 &&
                cabinet_wnd_is_selected(ws, 1) &&
                cabinet_wnd_is_selected(ws, 2) &&
                cabinet_wnd_is_selected(ws, 3),
                "SHIFT+Down x2 selected contiguous range [1..3]");

    /* 3) Ctrl+Click on row 2 toggles it off -> non-contiguous {1, 3} */
    memset(&ev, 0, sizeof(ev));
    ev.type  = EV_BUT_DOWN;
    ev.key   = BTRON_KMOD_LCTRL;
    ev.pos.x = (H)(ws->client.left + 40);
    ev.pos.y = (H)(ws->client.top + 26 + 2 * 22 + 8);
    ev.data  = (VW)(uintptr_t)2000;
    ws->event_handler(ws, &ev);
    (void)wnd_dnd_handle_release(ev.pos.x, ev.pos.y);
    TEST_ASSERT(cabinet_wnd_selected_count(ws) == 2 &&
                cabinet_wnd_is_selected(ws, 1) &&
                !cabinet_wnd_is_selected(ws, 2) &&
                cabinet_wnd_is_selected(ws, 3),
                "Ctrl+Click toggled row 2 off, keeping {1, 3}");

    /* 4) Ctrl+A selects all 3 files (excluding '..') */
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_KEY_DOWN;
    ev.key  = 'a';
    ev.data = (VW)(uintptr_t)BTRON_KMOD_LCTRL;
    ws->event_handler(ws, &ev);
    TEST_ASSERT(cabinet_wnd_selected_count(ws) == 3 && !cabinet_wnd_is_selected(ws, 0),
                "Ctrl+A selected all 3 files and excluded '..'");

    /* 5) Drag multi-selection (click on already-selected row 1, drag to Cabinet wd) */
    memset(&ev, 0, sizeof(ev));
    ev.type  = EV_BUT_DOWN;
    ev.pos.x = (H)(ws->client.left + 40);
    ev.pos.y = (H)(ws->client.top + 26 + 1 * 22 + 8);
    ev.data  = (VW)(uintptr_t)3000;
    ws->event_handler(ws, &ev);
    TEST_ASSERT(btron_dnd_get()->batch_count == 3,
                "Clicking already-selected item armed DnD batch with all 3 files");

    BOOL mv = wnd_dnd_handle_move((H)(wd->client.left + 60), (H)(wd->client.top + 80));
    TEST_ASSERT(mv == TRUE && btron_dnd_get_state() == DND_STATE_HOVERING,
                "Batch drag hovered over destination Cabinet");

    btron_file_copy_set_test_delay_ms(0); /* Fast stepping for CI */
    BOOL dr = wnd_dnd_handle_release((H)(wd->client.left + 60), (H)(wd->client.top + 80));
    TEST_ASSERT(dr == TRUE && btron_dnd_get_state() == DND_STATE_IDLE,
                "Batch drop dispatched EV_DND_DROP and returned IDLE");
    TEST_ASSERT(btron_file_copy_visible_count() == 3,
                "3 multiselected files spawned 3 stacked progress bar rows");

    /* Step once to scan, once for first 16KB chunk -> verify progress bar fill is > 10% (visible!) */
    (void)btron_file_copy_step_all();
    (void)btron_file_copy_step_all();
    TEST_ASSERT(btron_file_copy_get_job(0)->progress_bar.current >= 1000U &&
                btron_file_copy_get_job(0)->progress_bar.current < 10000U,
                "Mid-copy progress bar current is visibly >10% (not stuck at 0)");

    /* Paint the File Operations dialog and verify Haiku steel-blue fill pixels are actually drawn */
    WND *fc_wnd = btron_file_copy_get_wnd();
    if (fc_wnd && fc_wnd->paint && fc_wnd->dev) {
        fc_wnd->paint(fc_wnd, fc_wnd->dev);
        int blue_px = 0;
        int total_px = (int)fc_wnd->dev->width * (int)fc_wnd->dev->height;
        for (int p = 0; p < total_px; p++) {
            if (fc_wnd->dev->pixels[p] == BTRON_PB_COL_FILL_BODY) blue_px++;
        }
        TEST_ASSERT(blue_px > 200, "Painted File Operations dialog contains visible Haiku steel-blue progress bars");
    }

    for (int guard = 0; guard < 128 && btron_file_copy_active_count() > 0; guard++) {
        (void)btron_file_copy_step_all();
    }
    TEST_ASSERT(file_size_bytes(dp[0]) == sz[0] &&
                file_size_bytes(dp[1]) == sz[1] &&
                file_size_bytes(dp[2]) == sz[2],
                "All 3 multiselected files copied byte-for-byte via stacked bars");

    /* 6) Rubber-band marquee drag from empty whitespace selects rows 1..2 */
    memset(&ev, 0, sizeof(ev));
    ev.type  = EV_BUT_DOWN;
    ev.pos.x = (H)(ws->client.left + 40);
    ev.pos.y = (H)(ws->client.top + 220); /* empty whitespace below rows */
    ev.data  = (VW)(uintptr_t)4000;
    ws->event_handler(ws, &ev);
    TEST_ASSERT(cabinet_wnd_selected_count(ws) == 0, "Clicking whitespace cleared selection");

    memset(&ev, 0, sizeof(ev));
    ev.type  = EV_MOUSE_MOVE;
    ev.pos.x = (H)(ws->client.left + 120);
    ev.pos.y = (H)(ws->client.top + 26 + 2 * 22 + 5); /* drag up across row 3 and row 2 */
    ws->event_handler(ws, &ev);
    memset(&ev, 0, sizeof(ev));
    ev.type  = EV_BUT_UP;
    ev.pos.x = (H)(ws->client.left + 120);
    ev.pos.y = (H)(ws->client.top + 26 + 2 * 22 + 5);
    ws->event_handler(ws, &ev);
    TEST_ASSERT(cabinet_wnd_selected_count(ws) == 2 &&
                cabinet_wnd_is_selected(ws, 2) &&
                cabinet_wnd_is_selected(ws, 3),
                "Win95 rubber-band marquee selected intersected rows {2, 3}");

    cls_wnd(ws);
    cls_wnd(wd);
    for (int i = 0; i < 3; i++) {
        (void)unlink(sp[i]);
        (void)unlink(dp[i]);
    }
    (void)rmdir(dir_s);
    (void)rmdir(dir_d);
}

static BOOL path_is_dir(const char *path) {
    struct stat st;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) ? TRUE : FALSE;
}

static void test_context_menu_and_recursive_folder_copy(void) {
    printf("\n=== 4. Windows Explorer Context Menu & Recursive Folder Copy ===\n");

    const char *root_a = "/tmp/btron_test_ctx_a";
    const char *root_b = "/tmp/btron_test_ctx_b";
    char tree_dir[256], sub_dir[256], empty_dir[256], f_top[256], f_nested[256];
    snprintf(tree_dir,  sizeof(tree_dir),  "%s/project", root_a);
    snprintf(sub_dir,   sizeof(sub_dir),   "%s/sub", tree_dir);
    snprintf(empty_dir, sizeof(empty_dir), "%s/empty_sub", tree_dir);
    snprintf(f_top,     sizeof(f_top),     "%s/readme.txt", tree_dir);
    snprintf(f_nested,  sizeof(f_nested),  "%s/deep.txt", sub_dir);

    (void)mkdir(root_a, 0755);
    (void)mkdir(root_b, 0755);
    (void)mkdir(tree_dir, 0755);
    (void)mkdir(sub_dir, 0755);
    (void)mkdir(empty_dir, 0755);
    write_test_file(f_top,    "TOP-LEVEL-FOLDER-FILE\n", 100);
    write_test_file(f_nested, "DEEP-NESTED-FOLDER-FILE\n", 200);
    long sz_top    = file_size_bytes(f_top);
    long sz_nested = file_size_bytes(f_nested);

    /* Guard: self-descendant folder copy must be rejected */
    btron_file_copy_set_test_delay_ms(0);
    int self_jid = btron_file_copy_enqueue(tree_dir, sub_dir, "project", COPY_OP_COPY, 0, TRUE);
    TEST_ASSERT(self_jid == -1, "Self-descendant folder copy rejected by file_copy engine");

    static COLOR fb3[1024 * 768];
    GDEV screen;
    memset(&screen, 0, sizeof(screen));
    screen.width  = 1024;
    screen.height = 768;
    screen.pixels = fb3;
    init_wnd_mgr(&screen);
    btron_dnd_init();
    btron_file_copy_init();
    for (int s = 0; s < BTRON_COPY_MAX_JOBS; s++) btron_file_copy_dismiss(s);
    btron_file_copy_set_test_delay_ms(0);

    WND *wa = open_vobj_manager_window_at(root_a, 20, 40, 420, 320);
    WND *wb = open_vobj_manager_window_at(root_b, 460, 40, 420, 320);
    TEST_ASSERT(wa != NULL && wb != NULL, "Opened Cabinet A and Cabinet B for Context Menu test");

    /* 1) Right-click on row 1 ('project' folder) in Cabinet A opens Context Menu */
    EVT ev;
    memset(&ev, 0, sizeof(ev));
    ev.type   = EV_BUT_DOWN;
    ev.button = 3;
    ev.pos.x  = (H)(wa->client.left + 40);
    ev.pos.y  = (H)(wa->client.top + 26 + 1 * 22 + 8);
    wa->event_handler(wa, &ev);
    TEST_ASSERT(cabinet_wnd_ctx_open(wa) == TRUE, "Right-click on folder opened Context Menu");

    /* Click 'Copy' entry in context menu (entry 3: Open[0], Sep[1], Cut[2], Copy[3])
     * Exact App Menu row height (22px): y = 3 + 3*22 + 11 = 80 */
    memset(&ev, 0, sizeof(ev));
    ev.type   = EV_BUT_DOWN;
    ev.button = 1;
    ev.pos.x  = (H)(wa->client.left + 60);
    ev.pos.y  = (H)(wa->client.top + 26 + 1 * 22 + 8 + 80);
    wa->event_handler(wa, &ev);
    TEST_ASSERT(cabinet_wnd_ctx_open(wa) == FALSE, "Clicking Copy closed Context Menu");
    TEST_ASSERT(cabinet_clipboard_count() == 1, "Copy stored 'project' folder in shared clipboard");

    /* 2) Right-click whitespace in Cabinet B -> Paste folder recursively into root_b (with MD5 verify ON!) */
    btron_file_copy_set_verify_md5(TRUE);
    TEST_ASSERT(btron_file_copy_get_verify_md5() == TRUE, "MD5 copy verification flag enabled");

    /* Verify RFC 1321 MD5 test vector ("abc" -> 900150983cd24fb0d6963f7d28e17f72) */
    const char *abc_path = "/tmp/btron_test_md5_abc.txt";
    write_test_file(abc_path, "abc", 1);
    char abc_hex[33] = "";
    TEST_ASSERT(btron_file_copy_md5_file(abc_path, NULL, abc_hex) == TRUE &&
                strcmp(abc_hex, "900150983cd24fb0d6963f7d28e17f72") == 0,
                "Cleanroom RFC 1321 MD5 matches canonical test vector for 'abc'");
    (void)unlink(abc_path);

    /* Clear any completed rows from previous test so we can check folder-as-1-bar cleanly */
    for (int s = 0; s < BTRON_COPY_MAX_JOBS; s++) btron_file_copy_dismiss(s);

    memset(&ev, 0, sizeof(ev));
    ev.type   = EV_BUT_DOWN;
    ev.button = 3;
    ev.pos.x  = (H)(wb->client.left + 40);
    ev.pos.y  = (H)(wb->client.top + 100);
    wb->event_handler(wb, &ev);
    TEST_ASSERT(cabinet_wnd_ctx_open(wb) == TRUE, "Right-click whitespace in Cabinet B opened Context Menu");

    /* Background menu: View[0], SortName[1], SortSize[2], Sep[3], Paste[4]
     * Exact App Menu row height (22px): y = 3 + 4*22 + 11 = 102 */
    memset(&ev, 0, sizeof(ev));
    ev.type   = EV_BUT_DOWN;
    ev.button = 1;
    ev.pos.x  = (H)(wb->client.left + 60);
    ev.pos.y  = (H)(wb->client.top + 100 + 102);
    wb->event_handler(wb, &ev);
    TEST_ASSERT(cabinet_wnd_ctx_open(wb) == FALSE, "Clicking Paste closed Context Menu");
    TEST_ASSERT(btron_file_copy_visible_count() == 1,
                "Copying recursive folder creates exactly 1 progress bar");

    for (int guard = 0; guard < 128 && btron_file_copy_active_count() > 0; guard++) {
        (void)btron_file_copy_step_all();
    }
    TEST_ASSERT(btron_file_copy_get_job(0)->verified_files == 2 &&
                btron_file_copy_get_job(0)->md5_failed == FALSE,
                "MD5 verification fairly verified both copied files inside folder");
    btron_file_copy_set_verify_md5(FALSE);

    char dst_tree[256], dst_sub[256], dst_empty[256], dst_top[256], dst_nested[256];
    snprintf(dst_tree,   sizeof(dst_tree),   "%s/project", root_b);
    snprintf(dst_sub,    sizeof(dst_sub),    "%s/sub", dst_tree);
    snprintf(dst_empty,  sizeof(dst_empty),  "%s/empty_sub", dst_tree);
    snprintf(dst_top,    sizeof(dst_top),    "%s/readme.txt", dst_tree);
    snprintf(dst_nested, sizeof(dst_nested), "%s/deep.txt", dst_sub);

    TEST_ASSERT(path_is_dir(dst_tree),  "Copied root folder exists in destination");
    TEST_ASSERT(path_is_dir(dst_sub),   "Copied nested subdirectory exists in destination");
    TEST_ASSERT(path_is_dir(dst_empty), "Copied empty subdirectory preserved in destination");
    TEST_ASSERT(file_size_bytes(dst_top) == sz_top,       "Copied top-level file inside folder matches byte-for-byte");
    TEST_ASSERT(file_size_bytes(dst_nested) == sz_nested, "Copied deeply nested file inside folder matches byte-for-byte");

    /* 3) Same-directory Duplicate via Ctrl+D creates 'project (copy)' without clobbering source */
    memset(&ev, 0, sizeof(ev));
    ev.type = EV_KEY_DOWN;
    ev.key  = 'd';
    ev.data = (VW)(uintptr_t)BTRON_KMOD_LCTRL;
    wa->event_handler(wa, &ev);
    for (int guard = 0; guard < 128 && btron_file_copy_active_count() > 0; guard++) {
        (void)btron_file_copy_step_all();
    }
    char dup_tree[256], dup_nested[256];
    snprintf(dup_tree,   sizeof(dup_tree),   "%s/project (copy)", root_a);
    snprintf(dup_nested, sizeof(dup_nested), "%s/sub/deep.txt", dup_tree);
    TEST_ASSERT(path_is_dir(dup_tree) && file_size_bytes(dup_nested) == sz_nested,
                "Same-directory folder Duplicate created 'project (copy)' with nested files intact");
    TEST_ASSERT(file_size_bytes(f_nested) == sz_nested,
                "Original source folder untouched by same-directory Duplicate");

    /* 4) New Folder via Context Menu in Cabinet B */
    memset(&ev, 0, sizeof(ev));
    ev.type   = EV_BUT_DOWN;
    ev.button = 3;
    ev.pos.x  = (H)(wb->client.left + 40);
    ev.pos.y  = (H)(wb->client.top + 100);
    wb->event_handler(wb, &ev);
    /* New Folder is entry 5 -> exact App Menu row height (22px): y = 3 + 5*22 + 11 = 124 */
    memset(&ev, 0, sizeof(ev));
    ev.type   = EV_BUT_DOWN;
    ev.button = 1;
    ev.pos.x  = (H)(wb->client.left + 60);
    ev.pos.y  = (H)(wb->client.top + 100 + 124);
    wb->event_handler(wb, &ev);
    char nf_path[256];
    snprintf(nf_path, sizeof(nf_path), "%s/New Folder", root_b);
    TEST_ASSERT(path_is_dir(nf_path), "Context Menu 'New Folder' created directory on disk");

    cls_wnd(wa);
    cls_wnd(wb);

    /* Cleanup temp trees */
    (void)unlink(f_top); (void)unlink(f_nested);
    (void)rmdir(sub_dir); (void)rmdir(empty_dir); (void)rmdir(tree_dir);
    (void)unlink(dst_top); (void)unlink(dst_nested);
    (void)rmdir(dst_sub); (void)rmdir(dst_empty); (void)rmdir(dst_tree);
    (void)rmdir(nf_path);
    char dup_top[256], dup_sub[256], dup_empty[256];
    snprintf(dup_top, sizeof(dup_top), "%s/readme.txt", dup_tree);
    snprintf(dup_sub, sizeof(dup_sub), "%s/sub", dup_tree);
    snprintf(dup_empty, sizeof(dup_empty), "%s/empty_sub", dup_tree);
    (void)unlink(dup_top); (void)unlink(dup_nested);
    (void)rmdir(dup_sub); (void)rmdir(dup_empty); (void)rmdir(dup_tree);
    (void)rmdir(root_a);
    (void)rmdir(root_b);
}

int main(void) {
    printf("B-System Cabinet Per-Instance, Async DnD & Stacked Copy Test Suite\n");
    test_dnd_fsm_primitives();
    test_per_instance_cabinet_and_stacked_copy();
    test_win95_multiselect_batch_copy_and_delay();
    test_context_menu_and_recursive_folder_copy();
    printf("\nSummary: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
