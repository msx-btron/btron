/*
 * B-System BTRON3 / T-FW — forth.c
 * Native B-System Command Line Forth & OpenFirmware Interpreter (clu forth)
 * Pure C99, adheres to NASA/JPL Power of Ten rules.
 */

#include <btron/forth_vm.h>
#include <btron/core.h>
#include <btron/itron.h>
#include <btron/wnd.h>
#include <btron/event.h>
#include <btron/libc_shim.h>
#include <time.h>
#if BTRON_HOSTED || defined(FORTH_STANDALONE)
#include <poll.h>
#endif
#include "vfs.h"

__attribute__((weak)) WND* opn_wnd(const char *title, H x, H y, H w, H h, UW attr) {
    (void)title; (void)x; (void)y; (void)w; (void)h; (void)attr;
    return NULL;
}
__attribute__((weak)) ER cls_wnd(WND *wnd) {
    (void)wnd;
    return E_OK;
}
__attribute__((weak)) ER top_wnd(WND *wnd) {
    (void)wnd;
    return E_OK;
}
__attribute__((weak)) ER inval_wnd(WND *wnd) {
    (void)wnd;
    return E_OK;
}
__attribute__((weak)) ID cre_tsk(const T_CTSK *pk_ctsk) {
    (void)pk_ctsk;
    return -1;
}
__attribute__((weak)) ER sta_tsk(ID tskid, VW exinf) {
    (void)tskid; (void)exinf;
    return -1;
}
__attribute__((weak)) ER wup_tsk(ID tskid) {
    (void)tskid;
    return 0;
}
__attribute__((weak)) void dly_tsk(W dlytim) {
    if (dlytim > 0) {
#if BTRON_HOSTED
        struct timespec ts;
        ts.tv_sec = dlytim / 1000;
        ts.tv_nsec = (dlytim % 1000) * 1000000L;
        nanosleep(&ts, NULL);
#endif
    }
}
__attribute__((weak)) int vfs_read_file(const char *path, char *buf, size_t max_bytes, size_t *out_bytes) {
    (void)path; (void)buf; (void)max_bytes; (void)out_bytes;
    return -1;
}
__attribute__((weak)) int vfs_read_blob(const char *path, void *buf, size_t cap, size_t *out_bytes) {
    (void)path; (void)buf; (void)cap; (void)out_bytes;
    return -1;
}
__attribute__((weak)) BOOL wnd_mgr_contains(const WND *wnd) {
    (void)wnd;
    return FALSE;
}
__attribute__((weak)) void wnd_inval_damage_rect(const RECT *r) {
    (void)r;
}

static ForthVM s_forth_vm;
static ForthVMDefaultBuffers s_forth_bufs;
static int s_vm_initialized = 0;
static ShellOutputFn s_clu_out = NULL;
static void *s_clu_ud = NULL;

static void clu_forth_reset_vm(void);
static char s_emit_buf[256];
static size_t s_emit_idx = 0;
static void clu_forth_flush(void);
static int clu_forth_include_file(ForthVM *vm, const char *path);

/* Keyboard Event Ring Buffer for Interactive Forth */
static int s_forth_key_buf[64];
static int s_forth_key_head = 0;
static int s_forth_key_tail = 0;

static void forth_enqueue_key(int key) {
    int next = (s_forth_key_head + 1) % 64;
    if (next != s_forth_key_tail) {
        s_forth_key_buf[s_forth_key_head] = key;
        s_forth_key_head = next;
    }
}

static bool clu_forth_key_q(void) {
    if (s_forth_key_head != s_forth_key_tail) {
        return true;
    }
#if BTRON_HOSTED || defined(FORTH_STANDALONE)
    struct pollfd pfd = { .fd = 0, .events = POLLIN, .revents = 0 };
    if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
        return true;
    }
#endif
    return false;
}

static int clu_forth_key(void) {
    if (s_forth_key_head != s_forth_key_tail) {
        int k = s_forth_key_buf[s_forth_key_tail];
        s_forth_key_tail = (s_forth_key_tail + 1) % 64;
        return k;
    }
#if BTRON_HOSTED || defined(FORTH_STANDALONE)
    int c = getchar();
    if (c == 27) {
        struct pollfd pfd = { .fd = 0, .events = POLLIN, .revents = 0 };
        if (poll(&pfd, 1, 10) > 0 && (pfd.revents & POLLIN)) {
            int c2 = getchar();
            if (c2 == '[' && poll(&pfd, 1, 10) > 0 && (pfd.revents & POLLIN)) {
                int c3 = getchar();
                if (c3 == 'A') return 30; /* Up */
                if (c3 == 'B') return 31; /* Down */
                if (c3 == 'C') return 29; /* Right */
                if (c3 == 'D') return 28; /* Left */
            }
        }
    }
    return c;
#else
    return 0;
#endif
}

#if !defined(FORTH_STANDALONE)
__attribute__((weak)) extern void btron_desktop_step(void);
#endif

static WND *s_forth_active_wnd = NULL;
static ID s_forth_tskid = 0;
static char s_forth_script_path[256];
static volatile bool s_forth_task_running = false;

static void forth_worker_task(VW exinf) {
    (void)exinf;
    s_forth_task_running = true;
    clu_forth_reset_vm();
    clu_forth_include_file(&s_forth_vm, s_forth_script_path);
    clu_forth_flush();
    s_forth_task_running = false;
    s_forth_tskid = 0;
}

static void forth_wnd_destroy(WND *wnd) {
    if (wnd == s_forth_active_wnd) {
        s_forth_active_wnd = NULL;
    }
    s_forth_vm.halted = true;
    if (s_forth_tskid > 0) {
        wup_tsk(s_forth_tskid);
    }
}

#if BTRON_HOSTED
#include <pthread.h>
static pthread_mutex_t s_forth_wnd_mutex = PTHREAD_MUTEX_INITIALIZER;
#define FORTH_LOCK()   pthread_mutex_lock(&s_forth_wnd_mutex)
#define FORTH_UNLOCK() pthread_mutex_unlock(&s_forth_wnd_mutex)
#else
#define FORTH_LOCK()   ((void)0)
#define FORTH_UNLOCK() ((void)0)
#endif

static bool s_forth_mouse_down = false;
static H s_forth_prev_mx = 0;
static H s_forth_prev_my = 0;

static void forth_wnd_event_handler(WND *wnd, const EVT *evt) {
    (void)wnd;
    if (!evt) return;
    if (evt->type == EV_KEY_DOWN) {
        UW k = evt->key;
        uint16_t mod = (uint16_t)(uintptr_t)evt->data;
        BOOL shift = (mod & BTRON_KMOD_SHIFT) != 0;

        if (k == BTRON_KEY_LEFT || k == 28) {
            forth_enqueue_key(shift ? 'a' : 28);
        } else if (k == BTRON_KEY_RIGHT || k == 29) {
            forth_enqueue_key(shift ? 'd' : 29);
        } else if (k == BTRON_KEY_UP || k == 30) {
            forth_enqueue_key(30);
        } else if (k == BTRON_KEY_DOWN || k == 31) {
            forth_enqueue_key(31);
        } else if (k == BTRON_KEY_SPACE || k == ' ') {
            forth_enqueue_key(32);
        } else if (k == BTRON_KEY_ESCAPE || k == 27) {
            forth_enqueue_key(27);
            s_forth_vm.halted = true;
            if (s_forth_tskid > 0) {
                wup_tsk(s_forth_tskid);
            }
            return;
        } else if (k < 128) {
            forth_enqueue_key((int)k);
        }
    } else if (evt->type == EV_BUT_DOWN) {
        s_forth_mouse_down = true;
        s_forth_prev_mx = evt->pos.x;
        s_forth_prev_my = evt->pos.y;
    } else if (evt->type == EV_BUT_UP) {
        s_forth_mouse_down = false;
    } else if (evt->type == EV_MOUSE_MOVE) {
        if (s_forth_mouse_down) {
            H dx = evt->pos.x - s_forth_prev_mx;
            H dy = evt->pos.y - s_forth_prev_my;
            if (dx < -6) { forth_enqueue_key(28); s_forth_prev_mx = evt->pos.x; }
            else if (dx > 6) { forth_enqueue_key(29); s_forth_prev_mx = evt->pos.x; }
            if (dy < -6) { forth_enqueue_key(30); s_forth_prev_my = evt->pos.y; }
            else if (dy > 6) { forth_enqueue_key(31); s_forth_prev_my = evt->pos.y; }
        }
    }
}

#define FORTH_BACKBUFFER_MAX_W 320
#define FORTH_BACKBUFFER_MAX_H 240
#define FORTH_BACKBUFFER_SIZE  (FORTH_BACKBUFFER_MAX_W * FORTH_BACKBUFFER_MAX_H)
static COLOR s_forth_backbuffer_0[FORTH_BACKBUFFER_SIZE];
static COLOR s_forth_backbuffer_1[FORTH_BACKBUFFER_SIZE];
static volatile COLOR *s_forth_draw_target = s_forth_backbuffer_0;
static volatile COLOR *s_forth_disp_target = s_forth_backbuffer_1;
static H s_forth_bb_w = 0;
static H s_forth_bb_h = 0;

static void blit_scaled_backbuffer(COLOR *dst, H dw, H dh, const COLOR *src, H sw, H sh) {
    if (!dst || !src || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    if (dw == sw && dh == sh) {
        memcpy(dst, src, (size_t)dw * (size_t)dh * sizeof(COLOR));
        return;
    }
    /* Fixed-point 16.16 fast streaming scaler (minimal latency, smooth scaling) */
    uint32_t step_x = ((uint32_t)sw << 16) / (uint32_t)dw;
    uint32_t step_y = ((uint32_t)sh << 16) / (uint32_t)dh;

    uint32_t src_y_fp = 0;
    for (H y = 0; y < dh; y++) {
        H sy = (H)(src_y_fp >> 16);
        if (sy >= sh) sy = sh - 1;
        const COLOR *src_row = &src[sy * sw];
        COLOR *dst_row = &dst[y * dw];

        uint32_t src_x_fp = 0;
        for (H x = 0; x < dw; x++) {
            H sx = (H)(src_x_fp >> 16);
            if (sx >= sw) sx = sw - 1;
            dst_row[x] = src_row[sx];
            src_x_fp += step_x;
        }
        src_y_fp += step_y;
    }
}

static void forth_wnd_paint(WND *wnd, GDEV *dev) {
    FORTH_LOCK();
    if (wnd && dev && dev->pixels && s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        blit_scaled_backbuffer(dev->pixels, dev->width, dev->height,
                               (const COLOR *)s_forth_disp_target, s_forth_bb_w, s_forth_bb_h);
        wnd->img_valid = TRUE;
    }
    FORTH_UNLOCK();
}

static void clu_forth_wnd_on_paint(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t xt) {
    (void)vm;
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd) {
        wnd->user_data = (VW)xt;
        wnd->paint = forth_wnd_paint;
    }
}

static void clu_forth_ms(ForthVM *vm, forth_cell_t ms) {
    if (vm && vm->halted) return;
    if (ms > 0) {
        dly_tsk((W)ms);
    }
}

static forth_cell_t clu_forth_wnd_open(ForthVM *vm, forth_cell_t w, forth_cell_t h) {
    (void)vm;
    if (w <= 0 || h <= 0) return 0;
    if (w > 1920) w = 1920;
    if (h > 1080) h = 1080;
    WND *wnd = opn_wnd("B-System Forth Surface", 80, 50, (H)w, (H)h,
                       WND_ATTR_TITLE | WND_ATTR_BORDER | WND_ATTR_CLOSE | WND_ATTR_RESIZE);
    if (!wnd) return 0;
    wnd->paint = forth_wnd_paint;
    wnd->event_handler = forth_wnd_event_handler;
    wnd->destroy = forth_wnd_destroy;
    s_forth_active_wnd = wnd;
    top_wnd(wnd);
    wnd->img_valid = TRUE;

    FORTH_LOCK();
    /* Virtual Forth surface is fixed at requested (w, h) e.g. 320x240 for optimal raymarching speed */
    s_forth_bb_w = (H)w;
    s_forth_bb_h = (H)h;
    if (s_forth_bb_w > FORTH_BACKBUFFER_MAX_W) s_forth_bb_w = FORTH_BACKBUFFER_MAX_W;
    if (s_forth_bb_h > FORTH_BACKBUFFER_MAX_H) s_forth_bb_h = FORTH_BACKBUFFER_MAX_H;
    s_forth_draw_target = s_forth_backbuffer_0;
    s_forth_disp_target = s_forth_backbuffer_1;
    memset(s_forth_backbuffer_0, 0, (size_t)s_forth_bb_w * (size_t)s_forth_bb_h * sizeof(COLOR));
    memset(s_forth_backbuffer_1, 0, (size_t)s_forth_bb_w * (size_t)s_forth_bb_h * sizeof(COLOR));

    if (wnd->dev && wnd->dev->pixels) {
        memset(wnd->dev->pixels, 0, (size_t)wnd->dev->width * (size_t)wnd->dev->height * sizeof(COLOR));
    }
    inval_wnd(wnd);
    FORTH_UNLOCK();
    return (forth_cell_t)(uintptr_t)wnd;
}

static void clu_forth_wnd_close(ForthVM *vm, forth_cell_t wnd_val) {
    (void)vm;
    FORTH_LOCK();
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd_mgr_contains(wnd)) {
        if (wnd == s_forth_active_wnd) {
            s_forth_active_wnd = NULL;
        }
        cls_wnd(wnd);
    }
    FORTH_UNLOCK();
}

static void clu_forth_wnd_pixel(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t x, forth_cell_t y, forth_cell_t col) {
    (void)vm;
    if (s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        if (x >= 0 && x < s_forth_bb_w && y >= 0 && y < s_forth_bb_h) {
            ((COLOR *)s_forth_draw_target)[y * s_forth_bb_w + x] = (COLOR)col;
        }
        return;
    }
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd->dev && wnd->dev->pixels) {
        if (x >= 0 && x < wnd->dev->width && y >= 0 && y < wnd->dev->height) {
            wnd->dev->pixels[y * wnd->dev->width + x] = (COLOR)col;
        }
    }
}

static void clu_forth_wnd_vline(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t x, forth_cell_t y1, forth_cell_t y2, forth_cell_t col) {
    (void)vm;
    if (s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        if (x < 0 || x >= s_forth_bb_w) return;
        if (y1 > y2) { forth_cell_t tmp = y1; y1 = y2; y2 = tmp; }
        if (y1 < 0) y1 = 0;
        if (y2 >= s_forth_bb_h) y2 = s_forth_bb_h - 1;
        if (y1 > y2) return;
        COLOR *px = &((COLOR *)s_forth_draw_target)[y1 * s_forth_bb_w + x];
        H stride = s_forth_bb_w;
        for (forth_cell_t y = y1; y <= y2; y++) {
            *px = (COLOR)col;
            px += stride;
        }
        return;
    }
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd->dev && wnd->dev->pixels) {
        if (x < 0 || x >= wnd->dev->width) return;
        if (y1 > y2) { forth_cell_t tmp = y1; y1 = y2; y2 = tmp; }
        if (y1 < 0) y1 = 0;
        if (y2 >= wnd->dev->height) y2 = wnd->dev->height - 1;
        if (y1 > y2) return;
        COLOR *px = &wnd->dev->pixels[y1 * wnd->dev->width + x];
        H stride = wnd->dev->width;
        for (forth_cell_t y = y1; y <= y2; y++) {
            *px = (COLOR)col;
            px += stride;
        }
    }
}

static void clu_forth_wnd_rect(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t x, forth_cell_t y, forth_cell_t w, forth_cell_t h, forth_cell_t col) {
    (void)vm;
    if (s_forth_bb_w > 0 && s_forth_bb_h > 0 && w > 0 && h > 0) {
        forth_cell_t x2 = x + w - 1;
        forth_cell_t y2 = y + h - 1;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x2 >= s_forth_bb_w) x2 = s_forth_bb_w - 1;
        if (y2 >= s_forth_bb_h) y2 = s_forth_bb_h - 1;
        for (forth_cell_t cy = y; cy <= y2; cy++) {
            COLOR *row = &((COLOR *)s_forth_draw_target)[cy * s_forth_bb_w + x];
            for (forth_cell_t cx = x; cx <= x2; cx++) {
                *row++ = (COLOR)col;
            }
        }
        return;
    }
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd->dev && wnd->dev->pixels && w > 0 && h > 0) {
        forth_cell_t x2 = x + w - 1;
        forth_cell_t y2 = y + h - 1;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x2 >= wnd->dev->width) x2 = wnd->dev->width - 1;
        if (y2 >= wnd->dev->height) y2 = wnd->dev->height - 1;
        for (forth_cell_t cy = y; cy <= y2; cy++) {
            COLOR *row = &wnd->dev->pixels[cy * wnd->dev->width + x];
            for (forth_cell_t cx = x; cx <= x2; cx++) {
                *row++ = (COLOR)col;
            }
        }
    }
}

static void clu_forth_wnd_clear(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t col) {
    (void)vm; (void)wnd_val;
    if (s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        size_t total = (size_t)s_forth_bb_w * (size_t)s_forth_bb_h;
        COLOR c = (COLOR)col;
        COLOR *dst = (COLOR *)s_forth_draw_target;
        for (size_t i = 0; i < total; i++) {
            dst[i] = c;
        }
        return;
    }
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd->dev && wnd->dev->pixels) {
        size_t total = (size_t)wnd->dev->width * (size_t)wnd->dev->height;
        COLOR c = (COLOR)col;
        for (size_t i = 0; i < total; i++) {
            wnd->dev->pixels[i] = c;
        }
    }
}

static void clu_forth_wnd_update(ForthVM *vm, forth_cell_t wnd_val) {
    (void)vm;
    FORTH_LOCK();
    /* Double-buffering page flip: swap completed draw target into display target */
    COLOR *completed = (COLOR *)s_forth_draw_target;
    s_forth_draw_target = s_forth_disp_target;
    s_forth_disp_target = completed;

    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd_mgr_contains(wnd) && wnd->dev && wnd->dev->pixels && s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        blit_scaled_backbuffer(wnd->dev->pixels, wnd->dev->width, wnd->dev->height,
                               (const COLOR *)s_forth_disp_target, s_forth_bb_w, s_forth_bb_h);
        wnd->img_valid = TRUE;
        wnd_inval_damage_rect(&wnd->client);
    }
    FORTH_UNLOCK();
}

static void clu_forth_wnd_size(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t *out_w, forth_cell_t *out_h) {
    (void)vm; (void)wnd_val;
    if (out_w) *out_w = (s_forth_bb_w > 0) ? s_forth_bb_w : 320;
    if (out_h) *out_h = (s_forth_bb_h > 0) ? s_forth_bb_h : 240;
}

static int clu_forth_include_file(ForthVM *vm, const char *path) {
    if (!vm || !path || !*path) return -1;

    static char s_inc_buf[65536];
    size_t got_bytes = 0;
    int read_ok = 0;

    /* 1. Try VFS directly or with /SYS/ prefix */
    if (vfs_read_file(path, s_inc_buf, sizeof(s_inc_buf) - 1, &got_bytes) == 0 && got_bytes > 0) {
        read_ok = 1;
    } else {
        char sys_path[128];
        snprintf(sys_path, sizeof(sys_path), "/SYS/%s", path);
        if (vfs_read_file(sys_path, s_inc_buf, sizeof(s_inc_buf) - 1, &got_bytes) == 0 && got_bytes > 0) {
            read_ok = 1;
        }
    }

    /* 2. Try host fopen if VFS was not available or did not find file */
    if (!read_ok) {
#if BTRON_HOSTED
        FILE *f = fopen(path, "rb");
        if (!f) {
            char asset_path[128];
            snprintf(asset_path, sizeof(asset_path), "assets/forth/%s", path);
            f = fopen(asset_path, "rb");
        }
        if (f) {
            got_bytes = fread(s_inc_buf, 1, sizeof(s_inc_buf) - 1, f);
            fclose(f);
            if (got_bytes > 0) read_ok = 1;
        }
#endif
    }

    if (!read_ok) {
        char errmsg[96];
        snprintf(errmsg, sizeof(errmsg), "forth: cannot open '%s'", path);
        forth_abort(vm, errmsg);
        return -1;
    }

    s_inc_buf[got_bytes] = '\0';

    /* Evaluate line by line */
    char *cur = s_inc_buf;
    while (*cur && !vm->halted) {
        char *line_start = cur;
        while (*cur && *cur != '\r' && *cur != '\n') cur++;
        if (*cur == '\r' || *cur == '\n') {
            *cur++ = '\0';
            if (*cur == '\n') cur++;
        }
        if (*line_start) {
            forth_eval(vm, line_start);
        }
    }
    clu_forth_flush();
    return vm->last_error;
}

static forth_cell_t clu_forth_file_read(ForthVM *vm, forth_cell_t dst_addr, forth_cell_t max_bytes, const char *path) {
    if (!vm || !vm->ram || dst_addr < 0 || dst_addr + max_bytes > (forth_cell_t)vm->ram_cap || !path || !*path) return 0;
    size_t got_bytes = 0;
    if (vfs_read_blob(path, &vm->ram[dst_addr], (size_t)max_bytes, &got_bytes) == 0 && got_bytes > 0) {
        return (forth_cell_t)got_bytes;
    }
    char sys_path[128];
    snprintf(sys_path, sizeof(sys_path), "/SYS/%s", path);
    if (vfs_read_blob(sys_path, &vm->ram[dst_addr], (size_t)max_bytes, &got_bytes) == 0 && got_bytes > 0) {
        return (forth_cell_t)got_bytes;
    }
    char lower_sys[128];
    snprintf(lower_sys, sizeof(lower_sys), "/sys/%s", path);
    if (vfs_read_blob(lower_sys, &vm->ram[dst_addr], (size_t)max_bytes, &got_bytes) == 0 && got_bytes > 0) {
        return (forth_cell_t)got_bytes;
    }
#if BTRON_HOSTED
    FILE *f = fopen(path, "rb");
    if (!f) {
        char asset_path[128];
        snprintf(asset_path, sizeof(asset_path), "assets/forth/%s", path);
        f = fopen(asset_path, "rb");
    }
    if (!f) {
        char sys_fpath[128];
        snprintf(sys_fpath, sizeof(sys_fpath), "SYS/%s", path);
        f = fopen(sys_fpath, "rb");
    }
    if (f) {
        got_bytes = fread(&vm->ram[dst_addr], 1, (size_t)max_bytes, f);
        fclose(f);
        return (forth_cell_t)got_bytes;
    }
#endif
    return 0;
}

static void clu_forth_flush(void) {
    if (s_clu_out && s_emit_idx > 0) {
        s_emit_buf[s_emit_idx] = '\0';
        s_clu_out(s_emit_buf, COLOR_LTGRAY, s_clu_ud);
        s_emit_idx = 0;
    }
}

static void clu_forth_emit(char c) {
    if (s_clu_out) {
        if (c == '\n' || s_emit_idx >= sizeof(s_emit_buf) - 2) {
            s_emit_buf[s_emit_idx] = '\0';
            s_clu_out(s_emit_buf, COLOR_LTGRAY, s_clu_ud);
            s_emit_idx = 0;
        } else {
            s_emit_buf[s_emit_idx++] = c;
        }
    } else {
#if BTRON_HOSTED
        putchar(c);
        fflush(stdout);
#else
        (void)c;
#endif
    }
}

static void init_system_devtree(ForthVM *vm) {
    FCodeNode *root = forth_dev_find(vm, "/");
    if (!root) root = forth_dev_create(vm, "/", NULL);
    if (!root) return;
    vm->active_node = root;

    static const char sys_type[] = "boot-firmware";
    static const char sys_model[] = "B-System / Sakamura T-Kernel 2.0 Engine";
    forth_dev_set_prop(root, "device_type", sys_type, (uint16_t)strlen(sys_type));
    forth_dev_set_prop(root, "model", sys_model, (uint16_t)strlen(sys_model));

    FCodeNode *cpus = forth_dev_create(vm, "cpus", root);
    if (cpus) {
#if defined(__aarch64__)
        static const char cpu_model[] = "AArch64 Core (ARMv8-A)";
#elif defined(__x86_64__)
        static const char cpu_model[] = "x86_64 SMP Core (Kota Uchida Engine)";
#elif defined(__arm__)
        static const char cpu_model[] = "ARM32 Core (ARM1136 / Cortex-A7)";
#elif defined(__mips__)
        static const char cpu_model[] = "MIPS R5900 (Emotion Engine)";
#else
        static const char cpu_model[] = "Generic Microprocessor";
#endif
        static const char cpus_type[] = "cpus";
        forth_dev_set_prop(cpus, "device_type", cpus_type, (uint16_t)strlen(cpus_type));
        FCodeNode *cpu0 = forth_dev_create(vm, "cpu@0", cpus);
        if (cpu0) {
            forth_dev_set_prop(cpu0, "model", cpu_model, (uint16_t)strlen(cpu_model));
            static const char cpu_status[] = "running";
            forth_dev_set_prop(cpu0, "status", cpu_status, (uint16_t)strlen(cpu_status));
        }
    }

    FCodeNode *mem = forth_dev_create(vm, "memory@0", root);
    if (mem) {
        static const uint32_t mem_size = (uint32_t)FORTH_ARENA_MAX;
        forth_dev_set_prop(mem, "reg", &mem_size, sizeof(mem_size));
        static const char mem_model[] = "Zero-heap Arena / BTRON Linear Space";
        forth_dev_set_prop(mem, "model", mem_model, (uint16_t)strlen(mem_model));
    }

    FCodeNode *kernel = forth_dev_create(vm, "kernel", root);
    if (kernel) {
        static const char kern_type[] = "microkernel";
        static const char kern_model[] = "Sakamura T-Kernel 2.0 RTOS";
        forth_dev_set_prop(kernel, "device_type", kern_type, (uint16_t)strlen(kern_type));
        forth_dev_set_prop(kernel, "model", kern_model, (uint16_t)strlen(kern_model));

        FCodeNode *tasks = forth_dev_create(vm, "tasks", kernel);
        if (tasks) {
            static const char task_model[] = "ITRON / T-Kernel Task Subsystem";
            forth_dev_set_prop(tasks, "model", task_model, (uint16_t)strlen(task_model));
        }
        FCodeNode *sem = forth_dev_create(vm, "semaphores", kernel);
        if (sem) {
            static const char sem_model[] = "Sync Semaphores & Mutexes";
            forth_dev_set_prop(sem, "model", sem_model, (uint16_t)strlen(sem_model));
        }
        FCodeNode *timer = forth_dev_create(vm, "timer", kernel);
        if (timer) {
            static const char timer_model[] = "System RTC (1000 Hz Tick)";
            forth_dev_set_prop(timer, "model", timer_model, (uint16_t)strlen(timer_model));
        }
    }

    FCodeNode *devices = forth_dev_create(vm, "devices", root);
    if (devices) {
        static const char dev_type[] = "bus";
        static const char dev_model[] = "B-System I/O Bus & Peripherals";
        forth_dev_set_prop(devices, "device_type", dev_type, (uint16_t)strlen(dev_type));
        forth_dev_set_prop(devices, "model", dev_model, (uint16_t)strlen(dev_model));

        FCodeNode *disp = forth_dev_create(vm, "display", devices);
        if (disp) {
            static const char disp_model[] = "VGA 32-bpp Linear Framebuffer";
            forth_dev_set_prop(disp, "model", disp_model, (uint16_t)strlen(disp_model));
        }
        FCodeNode *kbd = forth_dev_create(vm, "keyboard", devices);
        if (kbd) {
            static const char kbd_model[] = "TRON / JIS Keyboard Subsystem";
            forth_dev_set_prop(kbd, "model", kbd_model, (uint16_t)strlen(kbd_model));
        }
        FCodeNode *mouse = forth_dev_create(vm, "mouse", devices);
        if (mouse) {
            static const char mouse_model[] = "2-Button / 3-Button Pointer Device";
            forth_dev_set_prop(mouse, "model", mouse_model, (uint16_t)strlen(mouse_model));
        }
        FCodeNode *storage = forth_dev_create(vm, "storage", devices);
        if (storage) {
            static const char storage_model[] = "HFDS Real Body Storage";
            forth_dev_set_prop(storage, "model", storage_model, (uint16_t)strlen(storage_model));

            FCodeNode *vsys = forth_dev_create(vm, "vol@sys", storage);
            if (vsys) {
                static const char vsys_model[] = "Mounted /SYS (B-FS Volume 1)";
                forth_dev_set_prop(vsys, "model", vsys_model, (uint16_t)strlen(vsys_model));
            }
            FCodeNode *vanders = forth_dev_create(vm, "vol@anders", storage);
            if (vanders) {
                static const char vanders_model[] = "Mounted /ANDERS (B-FS Volume 2)";
                forth_dev_set_prop(vanders, "model", vanders_model, (uint16_t)strlen(vanders_model));
            }
        }
    }
}

static void clu_forth_reset_vm(void) {
    ForthVMConfig cfg = forth_vm_default_config(&s_forth_bufs);
    forth_vm_init_with_config(&s_forth_vm, &cfg);
    s_forth_vm.emit_fn = clu_forth_emit;
    s_forth_vm.key_q_fn = clu_forth_key_q;
    s_forth_vm.key_fn = clu_forth_key;
#if FORTH_ENABLE_WINDOW
    s_forth_vm.include_fn = clu_forth_include_file;
    s_forth_vm.file_read_fn = clu_forth_file_read;
    s_forth_vm.wnd_open_fn = clu_forth_wnd_open;
    s_forth_vm.wnd_close_fn = clu_forth_wnd_close;
    s_forth_vm.wnd_pixel_fn = clu_forth_wnd_pixel;
    s_forth_vm.wnd_vline_fn = clu_forth_wnd_vline;
    s_forth_vm.wnd_rect_fn = clu_forth_wnd_rect;
    s_forth_vm.wnd_clear_fn = clu_forth_wnd_clear;
    s_forth_vm.wnd_update_fn = clu_forth_wnd_update;
    s_forth_vm.wnd_size_fn = clu_forth_wnd_size;
    s_forth_vm.wnd_on_paint_fn = clu_forth_wnd_on_paint;
    s_forth_vm.ms_fn = clu_forth_ms;
#endif
#if FORTH_ENABLE_DEVTREE
    init_system_devtree(&s_forth_vm);
#endif
    s_vm_initialized = 1;
}

static void clu_forth_init_vm(void) {
    if (!s_vm_initialized) {
        clu_forth_reset_vm();
    }
}

/* ── CLU Shell Command Entry Point ──────────────────────────────── */
void clu_cmd_forth(const char *args, ShellOutputFn out, void *ud) {
    s_clu_out = out;
    s_clu_ud = ud;

    clu_forth_init_vm();

    if (args && *args) {
        /* Skip leading spaces */
        while (*args == ' ' || *args == '\t') args++;
        if (*args) {
            size_t alen = strlen(args);
            if ((alen > 4 && strcmp(args + alen - 4, ".fth") == 0) ||
                (alen > 6 && strcmp(args + alen - 6, ".fcode") == 0)) {
                if (s_forth_task_running) {
                    out("forth: a script task is already running", COLOR_YELLOW, ud);
                    return;
                }

                strncpy(s_forth_script_path, args, sizeof(s_forth_script_path) - 1);
                s_forth_script_path[sizeof(s_forth_script_path) - 1] = '\0';
                s_forth_vm.halted = false;

                T_CTSK ctsk;
                memset(&ctsk, 0, sizeof(ctsk));
                ctsk.exinf = 0;
                ctsk.tskatr = TA_HLNG;
                ctsk.task = forth_worker_task;
                ctsk.itskpri = 10;
                ctsk.stksz = 32768;
                ctsk.name = "forth_task";
                s_forth_tskid = cre_tsk(&ctsk);
                if (s_forth_tskid > 0) {
                    sta_tsk(s_forth_tskid, 0);
                    char msg[280];
                    snprintf(msg, sizeof(msg), "Forth worker task started [task %d]: %s", (int)s_forth_tskid, args);
                    out(msg, COLOR_GREEN, ud);
                } else {
                    /* Fallback to synchronous execution if task creation is unavailable */
                    clu_forth_include_file(&s_forth_vm, args);
                    clu_forth_flush();
                }
            } else {
                forth_eval(&s_forth_vm, args);
                clu_forth_flush();
            }
            return;
        }
    }

    out("T-FW OpenFirmware / ANS Forth Engine (B-System CLU)", COLOR_CYAN, ud);
    char status[80];
    snprintf(status, sizeof(status), "IEEE 1275 Device-Tree (%d-bit Cells, %d KB Arena)",
             (int)(FORTH_CELL_SIZE * 8), (int)(FORTH_ARENA_MAX / 1024));
    out(status, COLOR_LTGRAY, ud);
    out("Type WORDS or DEV-TREE for info.", COLOR_YELLOW, ud);
    out("Type 'bye' or 'exit' to return to shell.", COLOR_LTGRAY, ud);
}

int clu_forth_is_halted(void) {
    return s_forth_vm.halted;
}

void clu_forth_reset_halt(void) {
    s_forth_vm.halted = false;
}

/* ── Interactive CLI REPL ───────────────────────────────────────── */
int forth_repl(ForthVM *vm) {
#if BTRON_HOSTED
    char line[FORTH_TIB_MAX];
    printf("T-FW OpenFirmware / ANS Forth Engine (B-System CLU)\n");
    printf("IEEE 1275 Device-Tree (%d-bit Cells, %d KB Arena)\n",
           (int)(FORTH_CELL_SIZE * 8), (int)(FORTH_ARENA_MAX / 1024));
    printf("Type WORDS or DEV-TREE for info.\n");
    printf("Type 'BYE' or 'exit' to return to shell.\n\n");

    while (!vm->halted) {
        printf("%s", vm->state ? "] " : "ok ");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;

        /* Strip trailing newline */
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
            line[--len] = '\0';
        }

        forth_eval(vm, line);
    }
    return 0;
#else
    (void)vm;
    return 0;
#endif
}

#if defined(FORTH_STANDALONE)
int main(int argc, char **argv) {
    clu_forth_init_vm();

    if (argc > 1) {
        /* Run script or single expression */
        if (strcmp(argv[1], "-e") == 0 && argc > 2) {
            return forth_eval(&s_forth_vm, argv[2]);
        }
        FILE *f = fopen(argv[1], "r");
        if (!f) {
            fprintf(stderr, "forth: cannot open '%s'\n", argv[1]);
            return 1;
        }
        char line[FORTH_TIB_MAX];
        while (fgets(line, sizeof(line), f) && !s_forth_vm.halted) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
                line[--len] = '\0';
            }
            forth_eval(&s_forth_vm, line);
        }
        fclose(f);
        return s_forth_vm.last_error;
    }

    return forth_repl(&s_forth_vm);
}
#endif
