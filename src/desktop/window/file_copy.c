/*
 * B-System (BTRON 3.20) Unified Async File Copy Engine & Haiku-Style Stacked Operations Dialog
 *
 * Implements:
 *  - Static fixed-capacity pool of up to BTRON_COPY_MAX_JOBS concurrent/stacked jobs
 *  - Unified work-weight & Haiku BTRON_PROGRESS_BAR (shared with b_installer.c)
 *  - Preemptive low-priority `file_copy` task (cre_tsk/sta_tsk) with cooperative fallback
 *  - Hosted POSIX incremental 16KB chunked I/O + Native B-System cross-volume fs_copy_file_vol
 *  - Haiku OS Tracker "File Operations — Status" dynamically resizing stacked dialog
 *    with per-row Pause/Resume, Cancel/Dismiss, live throughput, and ETA.
 *
 * NASA/JPL Rule 3: 100% static memory model, zero heap allocations.
 */

#include <btron/file_copy.h>
#include <btron/core.h>
#include <btron/btron.h>
#include <btron/troncode.h>
#include <btron/event.h>
#include <btron/libc_shim.h>
#include "../../apps/clu/vfs.h"

#if BTRON_HOSTED
#include <stdio.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#endif

/* Weak kernel & volume fallbacks: overridden by strong definitions when
 * kernel/vol.c/file.c are linked, allowing headless hosted tests to link cleanly. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak)) ID   cre_tsk(const T_CTSK *pk_ctsk) { (void)pk_ctsk; return 0; }
__attribute__((weak)) ER   sta_tsk(ID tskid, VW exinf)    { (void)tskid; (void)exinf; return E_NOSPT; }
__attribute__((weak)) void dly_tsk(W dlytim)              { (void)dlytim; }
__attribute__((weak)) Volume* vol_find_by_prefix(const char *path, const char **out_suffix) {
    (void)path; if (out_suffix) *out_suffix = NULL; return NULL;
}
__attribute__((weak)) ER fs_copy_file_vol(Volume *src_vol, FID src_fid, Volume *dst_vol,
                                          const char *dst_name, FID *out_dst_fid, UW *out_bytes_copied) {
    (void)src_vol; (void)src_fid; (void)dst_vol; (void)dst_name; (void)out_dst_fid; (void)out_bytes_copied;
    return E_NOSPT;
}
__attribute__((weak)) ER fs_add_vobj_link_vol(Volume *dst_vol, FID parent_fid, FID child_fid, const char *child_name) {
    (void)dst_vol; (void)parent_fid; (void)child_fid; (void)child_name; return E_NOSPT;
}
__attribute__((weak)) FID fs_resolve_dir_fid_vol(Volume *v, const char *path) {
    (void)v; (void)path; return FID_ROOT;
}
__attribute__((weak)) ER fs_create_dir_vol(Volume *dst_vol, FID parent_fid, const char *dir_name, FID *out_dir_fid) {
    (void)dst_vol; (void)parent_fid; (void)dir_name; if (out_dir_fid) *out_dir_fid = FID_INVALID; return E_NOSPT;
}
__attribute__((weak)) ER fs_read_body_range_vol(Volume *v, FID fid, UW offset, void *buf, UW len,
                                                UW *out_read, UW *out_total) {
    (void)v; (void)fid; (void)offset; (void)buf; (void)len;
    if (out_read) *out_read = 0;
    if (out_total) *out_total = 0;
    return E_NOSPT;
}
__attribute__((weak)) int vfs_list_dir(const char *path, VfsEntry *entries, int max_entries) {
    (void)path; (void)entries; (void)max_entries; return 0;
}
__attribute__((weak)) void vol_sync(Volume *v) { (void)v; }
#endif

/* ── Haiku / Meishi Palette (Unified with b_installer.c & progress_bar.h) ── */
#define FC_COL_BG           0xFFE8E5DC
#define FC_COL_CARD         0xFFFBF9F5
#define FC_COL_SHADOW       0xFF8A857A
#define FC_COL_SHADOW_DARK  0xFF504C44
#define FC_COL_HIGHLIGHT    0xFFF4F2EC
#define FC_COL_TEXT_PRIMARY 0xFF141923
#define FC_COL_TEXT_MUTED   0xFF5C6573
#define FC_COL_BLUE         0xFF2B608A
#define FC_COL_AMBER        0xFFC89B3C
#define FC_COL_GREEN        0xFF167C3B
#define FC_COL_RED          0xFFC02424

#define FC_WND_W            448
#define FC_ROW_H            80
#define FC_PAD_Y            8
#define FC_MAX_VIS_ROWS     6
#define FC_DONE_GRACE_TICKS 45

typedef struct {
    BTRON_COPY_JOB        jobs[BTRON_COPY_MAX_JOBS];
    int                   next_job_id;
    ID                    worker_tskid;
    WND                  *wnd;
    BTRON_COPY_REFRESH_CB refresh_cb;
    BOOL                  inited;
    int                   last_vis_rows;
    uint32_t              test_delay_ms;
    uint32_t              last_step_ms;
    BOOL                  verify_md5;
} BTRON_COPY_MGR;

static BTRON_COPY_MGR g_copy_mgr;
static uint8_t        s_copy_chunk_buf[BTRON_COPY_CHUNK_BYTES];

#if BTRON_HOSTED
static pthread_mutex_t s_fc_lock;
static BOOL            s_fc_lock_ready = FALSE;
static void fc_lock_init(void) {
    if (s_fc_lock_ready) return;
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&s_fc_lock, &attr);
    pthread_mutexattr_destroy(&attr);
    s_fc_lock_ready = TRUE;
}
#define FC_LOCK()   do { if (s_fc_lock_ready) pthread_mutex_lock(&s_fc_lock); } while (0)
#define FC_UNLOCK() do { if (s_fc_lock_ready) pthread_mutex_unlock(&s_fc_lock); } while (0)
#else
static void fc_lock_init(void) {}
#define FC_LOCK()   do {} while (0)
#define FC_UNLOCK() do {} while (0)
#endif

/* ── Cleanroom RFC 1321 MD5 Implementation (NASA/JPL Rule 3 Static) ────── */

typedef struct {
    uint32_t state[4];
    uint64_t bit_count;
    uint8_t  buf[64];
    size_t   buf_len;
} fc_md5_ctx;

static const uint32_t s_md5_k[64] = {
    0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
    0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
    0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
    0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
    0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
    0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
    0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
    0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u
};
static const uint8_t s_md5_r[64] = {
    7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
    5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
    4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
    6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
};

static uint32_t fc_rotl32(uint32_t x, uint8_t c) {
    return (x << c) | (x >> (32u - c));
}

static void fc_md5_transform(fc_md5_ctx *ctx, const uint8_t block[64]) {
    uint32_t m[16];
    for (int i = 0; i < 16; i++) {
        m[i] = (uint32_t)block[i * 4] |
               ((uint32_t)block[i * 4 + 1] << 8) |
               ((uint32_t)block[i * 4 + 2] << 16) |
               ((uint32_t)block[i * 4 + 3] << 24);
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    for (int i = 0; i < 64; i++) {
        uint32_t f, g;
        if (i < 16)      { f = (b & c) | ((~b) & d); g = (uint32_t)i; }
        else if (i < 32) { f = (d & b) | ((~d) & c); g = (uint32_t)((5 * i + 1) & 15); }
        else if (i < 48) { f = b ^ c ^ d;            g = (uint32_t)((3 * i + 5) & 15); }
        else             { f = c ^ (b | (~d));       g = (uint32_t)((7 * i) & 15); }
        uint32_t tmp = d;
        d = c;
        c = b;
        b = b + fc_rotl32(a + f + s_md5_k[i] + m[g], s_md5_r[i]);
        a = tmp;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
}

static void fc_md5_init(fc_md5_ctx *ctx) {
    ctx->state[0]  = 0x67452301u;
    ctx->state[1]  = 0xefcdab89u;
    ctx->state[2]  = 0x98badcfeu;
    ctx->state[3]  = 0x10325476u;
    ctx->bit_count = 0;
    ctx->buf_len   = 0;
}

static void fc_md5_update(fc_md5_ctx *ctx, const uint8_t *data, size_t len) {
    ctx->bit_count += (uint64_t)len * 8ULL;
    size_t i = 0;
    if (ctx->buf_len > 0) {
        while (i < len && ctx->buf_len < 64) ctx->buf[ctx->buf_len++] = data[i++];
        if (ctx->buf_len == 64) {
            fc_md5_transform(ctx, ctx->buf);
            ctx->buf_len = 0;
        }
    }
    while (i + 64 <= len) {
        fc_md5_transform(ctx, data + i);
        i += 64;
    }
    while (i < len) ctx->buf[ctx->buf_len++] = data[i++];
}

static void fc_md5_final(fc_md5_ctx *ctx, uint8_t digest[16]) {
    uint64_t bits = ctx->bit_count;
    uint8_t pad = 0x80u;
    fc_md5_update(ctx, &pad, 1);
    uint8_t zero = 0;
    while (ctx->buf_len != 56) fc_md5_update(ctx, &zero, 1);
    uint8_t len_le[8];
    for (int i = 0; i < 8; i++) len_le[i] = (uint8_t)((bits >> (i * 8)) & 0xFFu);
    fc_md5_update(ctx, len_le, 8);
    for (int i = 0; i < 4; i++) {
        digest[i * 4 + 0] = (uint8_t)(ctx->state[i] & 0xFFu);
        digest[i * 4 + 1] = (uint8_t)((ctx->state[i] >> 8) & 0xFFu);
        digest[i * 4 + 2] = (uint8_t)((ctx->state[i] >> 16) & 0xFFu);
        digest[i * 4 + 3] = (uint8_t)((ctx->state[i] >> 24) & 0xFFu);
    }
}

static BOOL fc_md5_volume_fid(Volume *v, FID fid, uint8_t out_digest[16], char out_hex[33]) {
    if (!v || fid == FID_INVALID || !fs_read_body_range_vol) return FALSE;
    fc_md5_ctx ctx;
    fc_md5_init(&ctx);
    static uint8_t s_md5_buf[4096];
    UW offset = 0;
    UW total = 0;
    UW got = 0;
    ER er = fs_read_body_range_vol(v, fid, 0, s_md5_buf, sizeof(s_md5_buf), &got, &total);
    if (er != E_OK) return FALSE;
    if (got > 0) {
        fc_md5_update(&ctx, s_md5_buf, got);
        offset += got;
    }
    while (offset < total) {
        got = 0;
        er = fs_read_body_range_vol(v, fid, offset, s_md5_buf, sizeof(s_md5_buf), &got, NULL);
        if (er != E_OK || got == 0) return FALSE;
        fc_md5_update(&ctx, s_md5_buf, got);
        offset += got;
    }
    uint8_t dig[16];
    fc_md5_final(&ctx, dig);
    if (out_digest) memcpy(out_digest, dig, 16);
    if (out_hex) {
        static const char hx[] = "0123456789abcdef";
        for (int i = 0; i < 16; i++) {
            out_hex[i * 2]     = hx[(dig[i] >> 4) & 0xF];
            out_hex[i * 2 + 1] = hx[dig[i] & 0xF];
        }
        out_hex[32] = '\0';
    }
    return TRUE;
}

BOOL btron_file_copy_md5_file(const char *path, uint8_t out_digest[16], char out_hex[33]) {
#if BTRON_HOSTED
    if (!path || !path[0]) return FALSE;
    FILE *f = fopen(path, "rb");
    if (!f) return FALSE;
    fc_md5_ctx ctx;
    fc_md5_init(&ctx);
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        fc_md5_update(&ctx, buf, n);
    }
    fclose(f);
    uint8_t dig[16];
    fc_md5_final(&ctx, dig);
    if (out_digest) memcpy(out_digest, dig, 16);
    if (out_hex) {
        static const char hx[] = "0123456789abcdef";
        for (int i = 0; i < 16; i++) {
            out_hex[i * 2]     = hx[(dig[i] >> 4) & 0xF];
            out_hex[i * 2 + 1] = hx[dig[i] & 0xF];
        }
        out_hex[32] = '\0';
    }
    return TRUE;
#else
    (void)path; (void)out_digest; (void)out_hex;
    return FALSE;
#endif
}

/* ── Utility Helpers ───────────────────────────────────────────────────── */

static void fc_strlcpy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint32_t fc_now_ms(void) {
#if BTRON_HOSTED
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint32_t)((uint64_t)tv.tv_sec * 1000ULL + (uint64_t)(tv.tv_usec / 1000));
#else
    static uint32_t s_mono_ms = 0;
    s_mono_ms += 20;
    return s_mono_ms;
#endif
}

static const char* fc_basename(const char *path) {
    if (!path) return "";
    const char *slash = strrchr(path, '/');
    return slash ? (slash + 1) : path;
}

static void fc_dirname(const char *path, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (!path || !path[0]) { out[0] = '\0'; return; }
    const char *slash = strrchr(path, '/');
    if (!slash) {
        out[0] = '\0';
        return;
    }
    size_t len = (size_t)(slash - path);
    if (len == 0) len = 1; /* "/" */
    if (len >= cap) len = cap - 1;
    memcpy(out, path, len);
    out[len] = '\0';
}

static void fc_join_path(char *out, size_t cap, const char *dir, const char *name) {
    if (!out || cap == 0) return;
    if (!dir || !dir[0]) {
        fc_strlcpy(out, cap, name ? name : "");
        return;
    }
    size_t dlen = strlen(dir);
    if (dir[dlen - 1] == '/') {
        snprintf(out, cap, "%s%s", dir, name ? name : "");
    } else {
        snprintf(out, cap, "%s/%s", dir, name ? name : "");
    }
}

static BOOL fc_is_self_or_descendant(const char *src_path, const char *dst_dir) {
    if (!src_path || !src_path[0] || !dst_dir || !dst_dir[0]) return FALSE;
    size_t slen = strlen(src_path);
    while (slen > 1 && src_path[slen - 1] == '/') slen--;
    if (strncmp(dst_dir, src_path, slen) == 0 &&
        (dst_dir[slen] == '\0' || dst_dir[slen] == '/')) {
        return TRUE;
    }
    return FALSE;
}

#if BTRON_HOSTED
static void fc_resolve_dst_path(const char *src_path, const char *dst_dir,
                                BOOL is_dir, char *out, size_t cap) {
    const char *base = fc_basename(src_path);
    fc_join_path(out, cap, dst_dir, base);
    if (strcmp(out, src_path) != 0) {
        return; /* Distinct directory: keep exact basename */
    }
    /* Same-directory Copy/Paste or Duplicate: generate collision-free " (copy)" name */
    char stem[BTRON_COPY_NAME_MAX];
    char ext[32] = "";
    if (!is_dir) {
        const char *dot = strrchr(base, '.');
        if (dot && dot != base && strlen(dot) < sizeof(ext)) {
            size_t slen = (size_t)(dot - base);
            if (slen >= sizeof(stem)) slen = sizeof(stem) - 1;
            memcpy(stem, base, slen);
            stem[slen] = '\0';
            fc_strlcpy(ext, sizeof(ext), dot);
        } else {
            fc_strlcpy(stem, sizeof(stem), base);
        }
    } else {
        fc_strlcpy(stem, sizeof(stem), base);
    }

    for (int n = 1; n <= 99; n++) {
        char cand_name[BTRON_COPY_NAME_MAX + 32];
        if (n == 1) {
            snprintf(cand_name, sizeof(cand_name), "%s (copy)%s", stem, ext);
        } else {
            snprintf(cand_name, sizeof(cand_name), "%s (copy %d)%s", stem, n, ext);
        }
        fc_join_path(out, cap, dst_dir, cand_name);
        struct stat st;
        if (stat(out, &st) != 0) return;
    }
}
#endif

static void fc_format_rate(uint32_t bps, char *out, size_t cap) {
    if (bps >= 1024U * 1024U) {
        uint32_t mb10 = (uint32_t)(((uint64_t)bps * 10ULL) / (1024ULL * 1024ULL));
        snprintf(out, cap, "%u.%u MB/s", (unsigned)(mb10 / 10U), (unsigned)(mb10 % 10U));
    } else if (bps >= 1024U) {
        snprintf(out, cap, "%u KB/s", (unsigned)(bps / 1024U));
    } else {
        snprintf(out, cap, "%u B/s", (unsigned)bps);
    }
}

static BOOL fc_pt_in_rect(int x, int y, const RECT *r) {
    return (x >= r->left && x <= r->right && y >= r->top && y <= r->bottom) ? TRUE : FALSE;
}

static void fc_close_active_files(BTRON_COPY_JOB *job, BOOL unlink_partial) {
#if BTRON_HOSTED
    if (job->cur_src_fp) {
        fclose((FILE *)job->cur_src_fp);
        job->cur_src_fp = NULL;
    }
    if (job->cur_dst_fp) {
        fclose((FILE *)job->cur_dst_fp);
        job->cur_dst_fp = NULL;
        if (unlink_partial && job->cursor < job->item_count) {
            (void)unlink(job->items[job->cursor].dst_path);
        }
    }
#else
    (void)job;
    (void)unlink_partial;
#endif
}

/* ── Progress Bar Sync Helper ──────────────────────────────────────────── */

static void fc_sync_progress_bar(BTRON_COPY_JOB *job) {
    const char *verb = (job->op == COPY_OP_MOVE) ? "Moving"
                     : (job->op == COPY_OP_LINK) ? "Linking" : "Copying";
    const char *dst_short = fc_basename(job->dst_dir);
    if (!dst_short || !dst_short[0]) dst_short = job->dst_dir[0] ? job->dst_dir : "/";

    char short_title[40];
    fc_strlcpy(short_title, sizeof(short_title), job->title_label);
    if (strlen(short_title) > 22) {
        short_title[19] = '.';
        short_title[20] = '.';
        short_title[21] = '.';
        short_title[22] = '\0';
    }
    snprintf(job->progress_bar.label, sizeof(job->progress_bar.label),
             "%s '%s' to %s", verb, short_title, dst_short);

    char trailing[48];
    char detail[96];

    if (job->state == COPY_STATE_SCANNING) {
        job->progress_bar.fill_color = FC_COL_BLUE;
        btron_progress_bar_update(&job->progress_bar, 0, 0, "Scanning...", "Enumerating items...");
        return;
    }

    if (job->state == COPY_STATE_DONE) {
        job->progress_bar.fill_color = FC_COL_GREEN;
        int tot = job->item_count > 0 ? job->item_count : (int)(job->total_files ? job->total_files : 1);
        snprintf(trailing, sizeof(trailing), "%d / %d items", tot, tot);
        if (job->verify_md5 && job->verified_files > 0) {
            snprintf(detail, sizeof(detail), "Done — MD5 OK (%u verified)", (unsigned)job->verified_files);
        } else {
            snprintf(detail, sizeof(detail), "Completed (%d items)", tot);
        }
        btron_progress_bar_update(&job->progress_bar, 10000U, 10000U, trailing, detail);
        return;
    }

    if (job->state == COPY_STATE_CANCELLED) {
        job->progress_bar.fill_color = FC_COL_SHADOW;
        btron_progress_bar_update(&job->progress_bar, job->progress_bar.current,
                                  job->progress_bar.maximum ? job->progress_bar.maximum : 100,
                                  "Cancelled", "Operation cancelled by user.");
        return;
    }

    if (job->state == COPY_STATE_ERROR) {
        job->progress_bar.fill_color = FC_COL_RED;
        btron_progress_bar_update(&job->progress_bar, job->progress_bar.current,
                                  job->progress_bar.maximum ? job->progress_bar.maximum : 100,
                                  "Error", job->error_msg[0] ? job->error_msg : "Copy failed");
        return;
    }

    uint32_t cur_scaled = 0;
    uint32_t max_scaled = 10000U;
    if (job->total_work > 0) {
        uint64_t dw = job->done_work;
        if (dw > job->total_work) dw = job->total_work;
        cur_scaled = (uint32_t)((dw * (uint64_t)max_scaled) / job->total_work);
    }

    int cur_items = job->cursor;
    int tot_items = job->item_count > 0 ? job->item_count : 1;
    snprintf(trailing, sizeof(trailing), "%d / %d items", cur_items, tot_items);

    if (job->state == COPY_STATE_PAUSED) {
        job->progress_bar.fill_color = FC_COL_AMBER;
        snprintf(detail, sizeof(detail), "Paused — %s", job->current_file);
    } else {
        job->progress_bar.fill_color = FC_COL_BLUE;
        if (job->bytes_per_sec > 0) {
            char rate_buf[24];
            fc_format_rate(job->bytes_per_sec, rate_buf, sizeof(rate_buf));
            if (job->eta_sec > 0) {
                snprintf(detail, sizeof(detail), "%s  (%s, %us left)",
                         job->current_file, rate_buf, (unsigned)job->eta_sec);
            } else {
                snprintf(detail, sizeof(detail), "%s  (%s)", job->current_file, rate_buf);
            }
        } else {
            snprintf(detail, sizeof(detail), "%s", job->current_file);
        }
    }

    btron_progress_bar_update(&job->progress_bar, cur_scaled, max_scaled, trailing, detail);
}

/* ── Recursive Plan Builder (Hosted POSIX) ─────────────────────────────── */

#if BTRON_HOSTED
static void fc_scan_hosted_rec(BTRON_COPY_JOB *job, const char *src, const char *dst, int depth) {
    if (depth > 16 || job->item_count >= BTRON_COPY_MAX_ITEMS) return;
    struct stat st;
    if (stat(src, &st) != 0) return;

    if (S_ISDIR(st.st_mode)) {
        BTRON_COPY_ITEM *it = &job->items[job->item_count++];
        memset(it, 0, sizeof(*it));
        fc_strlcpy(it->src_path, sizeof(it->src_path), src);
        fc_strlcpy(it->dst_path, sizeof(it->dst_path), dst);
        fc_strlcpy(it->name, sizeof(it->name), fc_basename(src));
        it->is_dir      = TRUE;
        it->size_bytes  = 0;
        it->work_weight = 64U;
        job->total_work += it->work_weight;

        DIR *d = opendir(src);
        if (!d) return;
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL && job->item_count < BTRON_COPY_MAX_ITEMS) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
            char csrc[BTRON_COPY_PATH_MAX];
            char cdst[BTRON_COPY_PATH_MAX];
            fc_join_path(csrc, sizeof(csrc), src, ent->d_name);
            fc_join_path(cdst, sizeof(cdst), dst, ent->d_name);
            fc_scan_hosted_rec(job, csrc, cdst, depth + 1);
        }
        closedir(d);
    } else if (S_ISREG(st.st_mode)) {
        BTRON_COPY_ITEM *it = &job->items[job->item_count++];
        memset(it, 0, sizeof(*it));
        fc_strlcpy(it->src_path, sizeof(it->src_path), src);
        fc_strlcpy(it->dst_path, sizeof(it->dst_path), dst);
        fc_strlcpy(it->name, sizeof(it->name), fc_basename(src));
        it->is_dir      = FALSE;
        it->size_bytes  = (uint32_t)st.st_size;
        it->work_weight = btron_copy_calc_work_weight(it->size_bytes);
        job->total_files++;
        job->total_bytes += it->size_bytes;
        job->total_work  += it->work_weight;
    }
}

static void fc_remove_hosted_src_rec(const char *path, int depth) {
    if (depth > 16 || !path || !path[0]) return;
    struct stat st;
    if (stat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
                char child[BTRON_COPY_PATH_MAX];
                fc_join_path(child, sizeof(child), path, ent->d_name);
                fc_remove_hosted_src_rec(child, depth + 1);
            }
            closedir(d);
        }
        (void)rmdir(path);
    } else {
        (void)unlink(path);
    }
}
#endif

/* ── Single-Job Incremental Step ───────────────────────────────────────── */

static void fc_notify_complete(BTRON_COPY_JOB *job) {
    BTRON_COPY_REFRESH_CB cb = g_copy_mgr.refresh_cb;
    if (!cb || !job) return;
    char dst_copy[BTRON_COPY_PATH_MAX];
    char src_copy[BTRON_COPY_PATH_MAX];
    BOOL is_move = (job->op == COPY_OP_MOVE);
    fc_strlcpy(dst_copy, sizeof(dst_copy), job->dst_dir);
    fc_strlcpy(src_copy, sizeof(src_copy), job->src_dir);
    FC_UNLOCK();
    if (dst_copy[0]) cb(dst_copy);
    if (is_move && src_copy[0]) cb(src_copy);
    FC_LOCK();
}

static const char* fc_vol_err_str(ER er) {
    switch (er) {
        case ER_NODSK:     return "No space left on target volume";
        case ER_FS_FRAG:   return "Target volume fragmented";
        case ER_RONLY:     return "Target volume is read-only";
        case ER_FS_NOFID:  return "No free file IDs on target volume";
        case E_NOEXS:      return "Source file not found on volume";
        case ER_IO:        return "Volume block I/O error";
        case E_NOSPT:      return "Unsupported volume block size";
        default:           return "Volume copy error";
    }
}

static VfsEntry s_vol_scan_entries[64];

typedef struct {
    char src_path[BTRON_COPY_PATH_MAX];
    char dst_dir[BTRON_COPY_PATH_MAX];
} FC_VOL_DIR_Q;

static void fc_scan_volume_rec(BTRON_COPY_JOB *job, const char *src_path,
                               const char *dst_parent_dir, const char *name,
                               FID src_fid, BOOL is_dir, int depth) {
    (void)depth;
    if (!job || !src_path || !dst_parent_dir) return;
    if (job->item_count >= BTRON_COPY_MAX_ITEMS) return;

    const char *base = (name && name[0]) ? name : fc_basename(src_path);
    if (!is_dir) {
        UW fsize = 4096U;
        FID resolved_fid = src_fid;
        /* Look up actual size & FID from parent directory listing when available */
        if (vfs_list_dir) {
            char pdir[BTRON_COPY_PATH_MAX];
            fc_dirname(src_path, pdir, sizeof(pdir));
            if (pdir[0]) {
                int n = vfs_list_dir(pdir, s_vol_scan_entries, 64);
                for (int i = 0; i < n; i++) {
                    if ((resolved_fid > 0 && s_vol_scan_entries[i].fid == resolved_fid) ||
                        strcmp(s_vol_scan_entries[i].name, base) == 0) {
                        if (resolved_fid == 0 && s_vol_scan_entries[i].fid != VFS_NO_FID) {
                            resolved_fid = (FID)s_vol_scan_entries[i].fid;
                        }
                        if (s_vol_scan_entries[i].size > 0) fsize = s_vol_scan_entries[i].size;
                        break;
                    }
                }
            }
        }
        if (resolved_fid == 0 || resolved_fid == FID_INVALID) return;
        BTRON_COPY_ITEM *it = &job->items[job->item_count++];
        memset(it, 0, sizeof(*it));
        fc_strlcpy(it->src_path, sizeof(it->src_path), src_path);
        fc_strlcpy(it->dst_path, sizeof(it->dst_path), dst_parent_dir);
        fc_strlcpy(it->name, sizeof(it->name), base);
        it->src_fid     = resolved_fid;
        it->size_bytes  = fsize;
        it->work_weight = btron_copy_calc_work_weight(fsize);
        it->is_dir      = FALSE;
        job->total_files++;
        job->total_bytes += fsize;
        job->total_work  += it->work_weight;
        return;
    }

    /* NASA/JPL Rule 1: iterative BFS folder scan (zero recursion, bounded stack) */
    static FC_VOL_DIR_Q s_dir_q[16];
    int q_head = 0, q_tail = 0;

    BTRON_COPY_ITEM *dit = &job->items[job->item_count++];
    memset(dit, 0, sizeof(*dit));
    fc_strlcpy(dit->src_path, sizeof(dit->src_path), src_path);
    fc_strlcpy(dit->dst_path, sizeof(dit->dst_path), dst_parent_dir);
    fc_strlcpy(dit->name, sizeof(dit->name), base);
    dit->src_fid     = src_fid;
    dit->size_bytes  = 0;
    dit->work_weight = btron_copy_calc_work_weight(0);
    dit->is_dir      = TRUE;
    job->total_work += dit->work_weight;

    fc_strlcpy(s_dir_q[q_tail].src_path, sizeof(s_dir_q[q_tail].src_path), src_path);
    size_t dlen = strlen(dst_parent_dir);
    if (dlen > 0 && dst_parent_dir[dlen - 1] == '/') {
        snprintf(s_dir_q[q_tail].dst_dir, sizeof(s_dir_q[q_tail].dst_dir), "%s%s", dst_parent_dir, base);
    } else {
        snprintf(s_dir_q[q_tail].dst_dir, sizeof(s_dir_q[q_tail].dst_dir), "%s/%s", dst_parent_dir, base);
    }
    q_tail++;

    if (!vfs_list_dir) return;

    while (q_head < q_tail && job->item_count < BTRON_COPY_MAX_ITEMS) {
        const char *cur_src = s_dir_q[q_head].src_path;
        const char *cur_dst = s_dir_q[q_head].dst_dir;
        q_head++;

        int count = vfs_list_dir(cur_src, s_vol_scan_entries, 64);
        for (int i = 0; i < count && job->item_count < BTRON_COPY_MAX_ITEMS; i++) {
            if (strcmp(s_vol_scan_entries[i].name, ".") == 0 ||
                strcmp(s_vol_scan_entries[i].name, "..") == 0) continue;

            char csrc[BTRON_COPY_PATH_MAX];
            size_t slen = strlen(cur_src);
            if (slen > 0 && cur_src[slen - 1] == '/') {
                snprintf(csrc, sizeof(csrc), "%s%s", cur_src, s_vol_scan_entries[i].name);
            } else {
                snprintf(csrc, sizeof(csrc), "%s/%s", cur_src, s_vol_scan_entries[i].name);
            }
            FID cfid = (s_vol_scan_entries[i].fid != VFS_NO_FID) ? (FID)s_vol_scan_entries[i].fid : 0;

            if (s_vol_scan_entries[i].is_dir) {
                BTRON_COPY_ITEM *sdit = &job->items[job->item_count++];
                memset(sdit, 0, sizeof(*sdit));
                fc_strlcpy(sdit->src_path, sizeof(sdit->src_path), csrc);
                fc_strlcpy(sdit->dst_path, sizeof(sdit->dst_path), cur_dst);
                fc_strlcpy(sdit->name, sizeof(sdit->name), s_vol_scan_entries[i].name);
                sdit->src_fid     = cfid;
                sdit->size_bytes  = 0;
                sdit->work_weight = btron_copy_calc_work_weight(0);
                sdit->is_dir      = TRUE;
                job->total_work  += sdit->work_weight;

                if (q_tail < 16) {
                    fc_strlcpy(s_dir_q[q_tail].src_path, sizeof(s_dir_q[q_tail].src_path), csrc);
                    size_t cdlen = strlen(cur_dst);
                    if (cdlen > 0 && cur_dst[cdlen - 1] == '/') {
                        snprintf(s_dir_q[q_tail].dst_dir, sizeof(s_dir_q[q_tail].dst_dir),
                                 "%s%s", cur_dst, s_vol_scan_entries[i].name);
                    } else {
                        snprintf(s_dir_q[q_tail].dst_dir, sizeof(s_dir_q[q_tail].dst_dir),
                                 "%s/%s", cur_dst, s_vol_scan_entries[i].name);
                    }
                    q_tail++;
                }
            } else {
                if (cfid == 0 || cfid == FID_INVALID) continue;
                BTRON_COPY_ITEM *fit = &job->items[job->item_count++];
                memset(fit, 0, sizeof(*fit));
                fc_strlcpy(fit->src_path, sizeof(fit->src_path), csrc);
                fc_strlcpy(fit->dst_path, sizeof(fit->dst_path), cur_dst);
                fc_strlcpy(fit->name, sizeof(fit->name), s_vol_scan_entries[i].name);
                fit->src_fid     = cfid;
                fit->size_bytes  = s_vol_scan_entries[i].size > 0 ? s_vol_scan_entries[i].size : 1024U;
                fit->work_weight = btron_copy_calc_work_weight(fit->size_bytes);
                fit->is_dir      = FALSE;
                job->total_files++;
                job->total_bytes += fit->size_bytes;
                job->total_work  += fit->work_weight;
            }
        }
    }
}

static BOOL fc_step_job(BTRON_COPY_JOB *job) {
    if (!job) return FALSE;
    if (job->state != COPY_STATE_SCANNING && job->state != COPY_STATE_RUNNING) {
        return FALSE;
    }

    if (job->cancel_requested) {
        fc_close_active_files(job, TRUE);
        job->cancel_requested = FALSE;
        job->state = COPY_STATE_CANCELLED;
        job->done_ticks = 0;
        fc_sync_progress_bar(job);
        job->ui_dirty = TRUE;
        return TRUE;
    }

    if (job->pause_requested) {
        job->state = COPY_STATE_PAUSED;
        fc_sync_progress_bar(job);
        job->ui_dirty = TRUE;
        return FALSE;
    }

    /* Stage 1: SCANNING -> populate plan */
    if (job->state == COPY_STATE_SCANNING) {
        job->item_count  = 0;
        job->cursor      = 0;
        job->total_files = 0;
        job->copied_files= 0;
        job->total_bytes = 0;
        job->copied_bytes= 0;
        job->total_work  = 0;
        job->done_work   = 0;

        if (job->is_volume_job) {
            if (job->batch_src_count > 0) {
                for (int b = 0; b < job->batch_src_count && job->item_count < BTRON_COPY_MAX_ITEMS; b++) {
                    fc_scan_volume_rec(job, job->batch_srcs[b].src_path, job->dst_dir,
                                       job->batch_srcs[b].name, job->batch_srcs[b].src_fid,
                                       job->batch_srcs[b].is_dir, 0);
                }
            } else {
                fc_scan_volume_rec(job, job->src_root, job->dst_dir,
                                   job->title_label, job->root_src_fid,
                                   job->root_is_dir, 0);
            }
        } else {
#if BTRON_HOSTED
            if (job->batch_src_count > 0) {
                for (int b = 0; b < job->batch_src_count && job->item_count < BTRON_COPY_MAX_ITEMS; b++) {
                    if (job->batch_srcs[b].is_dir &&
                        fc_is_self_or_descendant(job->batch_srcs[b].src_path, job->dst_dir)) {
                        continue;
                    }
                    char dst_full[BTRON_COPY_PATH_MAX];
                    fc_resolve_dst_path(job->batch_srcs[b].src_path, job->dst_dir,
                                        job->batch_srcs[b].is_dir, dst_full, sizeof(dst_full));
                    fc_scan_hosted_rec(job, job->batch_srcs[b].src_path, dst_full, 0);
                }
            } else {
                if (!job->root_is_dir || !fc_is_self_or_descendant(job->src_root, job->dst_dir)) {
                    char dst_full[BTRON_COPY_PATH_MAX];
                    fc_resolve_dst_path(job->src_root, job->dst_dir,
                                        job->root_is_dir, dst_full, sizeof(dst_full));
                    fc_scan_hosted_rec(job, job->src_root, dst_full, 0);
                }
            }
#endif
        }

        if (job->item_count == 0) {
            job->state = COPY_STATE_ERROR;
            job->last_err = E_NOEXS;
            fc_strlcpy(job->error_msg, sizeof(job->error_msg), "Source not found or empty");
            fc_sync_progress_bar(job);
            job->ui_dirty = TRUE;
            return FALSE;
        }

        job->start_ms = fc_now_ms();
        job->state = COPY_STATE_RUNNING;
        fc_strlcpy(job->current_file, sizeof(job->current_file), job->items[0].name);
        fc_sync_progress_bar(job);
        job->ui_dirty = TRUE;
        return TRUE;
    }

    /* Stage 2: RUNNING -> copy one chunk or one item */
    if (job->cursor >= job->item_count) {
        if (job->is_volume_job && job->dst_vol && vol_sync) {
            vol_sync(job->dst_vol);
        }
#if BTRON_HOSTED
        if (!job->is_volume_job && job->op == COPY_OP_MOVE &&
            job->item_count > 0 && job->copied_files == job->total_files) {
            if (job->batch_src_count > 0) {
                for (int b = 0; b < job->batch_src_count; b++) {
                    fc_remove_hosted_src_rec(job->batch_srcs[b].src_path, 0);
                }
            } else {
                fc_remove_hosted_src_rec(job->src_root, 0);
            }
        }
#endif
        job->state = COPY_STATE_DONE;
        job->done_ticks = 0;
        job->last_err = E_OK;
        fc_sync_progress_bar(job);
        job->ui_dirty = TRUE;
        fc_notify_complete(job);
        return TRUE;
    }

    BTRON_COPY_ITEM *it = &job->items[job->cursor];
    fc_strlcpy(job->current_file, sizeof(job->current_file), it->name);

    if (job->is_volume_job) {
        if (fs_copy_file_vol && fs_add_vobj_link_vol && job->src_vol && job->dst_vol) {
            const char *parent_path = it->dst_path[0] ? it->dst_path : job->dst_dir;
            FID parent_fid = FID_ROOT;
            if (fs_resolve_dir_fid_vol) {
                FID rf = fs_resolve_dir_fid_vol(job->dst_vol, parent_path);
                if (rf != FID_INVALID) parent_fid = rf;
            }
            if (it->is_dir) {
                if (fs_create_dir_vol) {
                    FID new_dir_fid = FID_INVALID;
                    ER er = fs_create_dir_vol(job->dst_vol, parent_fid, it->name, &new_dir_fid);
                    if (er != E_OK) {
                        job->state = COPY_STATE_ERROR;
                        job->last_err = er;
                        snprintf(job->error_msg, sizeof(job->error_msg), "%s (%d)",
                                 fc_vol_err_str(er), (int)er);
                        fc_sync_progress_bar(job);
                        job->ui_dirty = TRUE;
                        return FALSE;
                    }
                }
                job->done_work += it->work_weight;
                job->cursor++;
            } else if (job->cur_file_pace_step > 0) {
                /* Smooth human-visible progress glide for volume copies when test_delay_ms > 0 */
                job->cur_file_pace_step--;
                uint64_t rem_w = (it->work_weight > job->cur_file_work_done)
                                 ? (it->work_weight - job->cur_file_work_done) : 0;
                uint64_t step_w = rem_w / (uint64_t)(job->cur_file_pace_step + 1);
                job->cur_file_work_done += step_w;
                job->done_work          += step_w;
                uint32_t rem_b = (job->cur_file_copied > 0)
                                 ? (job->cur_file_copied / (uint32_t)(job->cur_file_pace_step + 1)) : 0;
                job->copied_bytes    += rem_b;
                job->cur_file_copied -= rem_b;
                if (job->cur_file_pace_step == 0) {
                    if (it->work_weight > job->cur_file_work_done) {
                        job->done_work += (it->work_weight - job->cur_file_work_done);
                    }
                    job->copied_bytes       += job->cur_file_copied;
                    job->cur_file_copied     = 0;
                    job->cur_file_work_done  = 0;
                    job->copied_files++;
                    job->cursor++;
                }
            } else {
                FID dst_fid = FID_INVALID;
                UW copied_b = 0;
                ER er = fs_copy_file_vol(job->src_vol, it->src_fid, job->dst_vol,
                                         it->name, &dst_fid, &copied_b);
                if (er != E_OK) {
                    job->state = COPY_STATE_ERROR;
                    job->last_err = er;
                    snprintf(job->error_msg, sizeof(job->error_msg), "%s (%d)",
                             fc_vol_err_str(er), (int)er);
                    fc_sync_progress_bar(job);
                    job->ui_dirty = TRUE;
                    return FALSE;
                }
                ER ler = fs_add_vobj_link_vol(job->dst_vol, parent_fid, dst_fid, it->name);
                if (ler != E_OK) {
                    job->state = COPY_STATE_ERROR;
                    job->last_err = ler;
                    snprintf(job->error_msg, sizeof(job->error_msg), "Link failed: %s (%d)",
                             fc_vol_err_str(ler), (int)ler);
                    fc_sync_progress_bar(job);
                    job->ui_dirty = TRUE;
                    return FALSE;
                }
                if (job->verify_md5) {
                    uint8_t d_src[16], d_dst[16];
                    char hx_dst[33];
                    if (!fc_md5_volume_fid(job->src_vol, it->src_fid, d_src, NULL) ||
                        !fc_md5_volume_fid(job->dst_vol, dst_fid, d_dst, hx_dst) ||
                        memcmp(d_src, d_dst, 16) != 0) {
                        job->md5_failed = TRUE;
                        job->state = COPY_STATE_ERROR;
                        job->last_err = E_SYS;
                        snprintf(job->error_msg, sizeof(job->error_msg), "MD5 mismatch: %s", it->name);
                        fc_sync_progress_bar(job);
                        job->ui_dirty = TRUE;
                        return FALSE;
                    }
                    job->verified_files++;
                    fc_strlcpy(job->last_md5_hex, sizeof(job->last_md5_hex), hx_dst);
                }
                if (g_copy_mgr.test_delay_ms > 0) {
                    /* Proportional visual slices: small=8, medium=16, big=28 */
                    int slices = (copied_b >= 262144U) ? 28
                               : (copied_b >= 32768U)  ? 16 : 8;
                    uint64_t step_w = it->work_weight / (uint64_t)slices;
                    uint32_t step_b = (uint32_t)copied_b / (uint32_t)slices;
                    job->cur_file_work_done = step_w;
                    job->done_work         += step_w;
                    job->copied_bytes      += step_b;
                    job->cur_file_copied    = (uint32_t)copied_b - step_b;
                    job->cur_file_pace_step = slices - 1;
                } else {
                    job->copied_bytes += copied_b;
                    job->done_work    += it->work_weight;
                    job->copied_files++;
                    job->cursor++;
                }
            }
        } else {
            job->done_work += it->work_weight;
            job->copied_files++;
            job->cursor++;
        }
    } else {
#if BTRON_HOSTED
        if (it->is_dir) {
            if (mkdir(it->dst_path, 0755) != 0 && errno != EEXIST) {
                job->state = COPY_STATE_ERROR;
                job->last_err = E_SYS;
                snprintf(job->error_msg, sizeof(job->error_msg), "mkdir failed: %s", it->name);
                fc_sync_progress_bar(job);
                job->ui_dirty = TRUE;
                return FALSE;
            }
            job->done_work += it->work_weight;
            job->cursor++;
        } else {
            /* Smooth human-visible sub-file progress slices for small files when test_delay_ms > 0 */
            if (job->cur_src_fp && job->cur_file_pace_step > 0) {
                job->cur_file_pace_step--;
                uint64_t rem_w = (it->work_weight > job->cur_file_work_done)
                                 ? (it->work_weight - job->cur_file_work_done) : 0;
                uint64_t step_w = rem_w / (uint64_t)(job->cur_file_pace_step + 1);
                job->cur_file_work_done += step_w;
                job->done_work          += step_w;
                if (job->cur_file_pace_step == 0) {
                    fc_close_active_files(job, FALSE);
                    if (job->verify_md5) {
                        uint8_t d_src[16], d_dst[16];
                        char hx_dst[33];
                        if (!btron_file_copy_md5_file(it->src_path, d_src, NULL) ||
                            !btron_file_copy_md5_file(it->dst_path, d_dst, hx_dst) ||
                            memcmp(d_src, d_dst, 16) != 0) {
                            job->md5_failed = TRUE;
                            job->state = COPY_STATE_ERROR;
                            job->last_err = E_SYS;
                            snprintf(job->error_msg, sizeof(job->error_msg), "MD5 mismatch: %s", it->name);
                            fc_sync_progress_bar(job);
                            job->ui_dirty = TRUE;
                            return FALSE;
                        }
                        job->verified_files++;
                        fc_strlcpy(job->last_md5_hex, sizeof(job->last_md5_hex), hx_dst);
                    }
                    if (it->work_weight > job->cur_file_work_done) {
                        job->done_work += (it->work_weight - job->cur_file_work_done);
                    }
                    job->cur_file_work_done = 0;
                    job->copied_files++;
                    job->cursor++;
                }
            } else {
                if (!job->cur_src_fp) {
                    FILE *sf = fopen(it->src_path, "rb");
                    FILE *df = sf ? fopen(it->dst_path, "wb") : NULL;
                    if (!sf || !df) {
                        if (sf) fclose(sf);
                        if (df) fclose(df);
                        job->state = COPY_STATE_ERROR;
                        job->last_err = E_SYS;
                        snprintf(job->error_msg, sizeof(job->error_msg), "Cannot open %s", it->name);
                        fc_sync_progress_bar(job);
                        job->ui_dirty = TRUE;
                        return FALSE;
                    }
                    job->cur_src_fp         = (void *)sf;
                    job->cur_dst_fp         = (void *)df;
                    job->cur_file_copied    = 0;
                    job->cur_file_work_done = 0;
                    job->cur_file_pace_step = 0;
                }

                size_t n = fread(s_copy_chunk_buf, 1, BTRON_COPY_CHUNK_BYTES, (FILE *)job->cur_src_fp);
                if (n > 0) {
                    size_t w = fwrite(s_copy_chunk_buf, 1, n, (FILE *)job->cur_dst_fp);
                    if (w != n) {
                        fc_close_active_files(job, TRUE);
                        job->state = COPY_STATE_ERROR;
                        job->last_err = E_SYS;
                        snprintf(job->error_msg, sizeof(job->error_msg), "Write failed: %s", it->name);
                        fc_sync_progress_bar(job);
                        job->ui_dirty = TRUE;
                        return FALSE;
                    }
                    job->cur_file_copied += (uint32_t)n;
                    job->copied_bytes    += (uint32_t)n;
                }

                if (n < BTRON_COPY_CHUNK_BYTES) {
                    /* Small single-chunk file with test delay: animate 3 smooth visual steps */
                    if (g_copy_mgr.test_delay_ms > 0 && job->cur_file_work_done == 0 && job->item_count <= 4) {
                        uint64_t q = it->work_weight / 4ULL;
                        job->cur_file_work_done = q;
                        job->done_work         += q;
                        job->cur_file_pace_step = 3;
                    } else {
                        fc_close_active_files(job, FALSE);
                        if (job->verify_md5) {
                            uint8_t d_src[16], d_dst[16];
                            char hx_dst[33];
                            if (!btron_file_copy_md5_file(it->src_path, d_src, NULL) ||
                                !btron_file_copy_md5_file(it->dst_path, d_dst, hx_dst) ||
                                memcmp(d_src, d_dst, 16) != 0) {
                                job->md5_failed = TRUE;
                                job->state = COPY_STATE_ERROR;
                                job->last_err = E_SYS;
                                snprintf(job->error_msg, sizeof(job->error_msg), "MD5 mismatch: %s", it->name);
                                fc_sync_progress_bar(job);
                                job->ui_dirty = TRUE;
                                return FALSE;
                            }
                            job->verified_files++;
                            fc_strlcpy(job->last_md5_hex, sizeof(job->last_md5_hex), hx_dst);
                        }
                        if (it->work_weight > job->cur_file_work_done) {
                            job->done_work += (it->work_weight - job->cur_file_work_done);
                        }
                        job->cur_file_work_done = 0;
                        job->copied_files++;
                        job->cursor++;
                    }
                } else if (it->size_bytes > 0) {
                    /* Proportional work-weight update for multi-chunk files */
                    uint64_t target_w = ((uint64_t)job->cur_file_copied * (uint64_t)it->work_weight) / (uint64_t)it->size_bytes;
                    if (target_w > it->work_weight) target_w = it->work_weight;
                    if (target_w > job->cur_file_work_done) {
                        job->done_work         += (target_w - job->cur_file_work_done);
                        job->cur_file_work_done = target_w;
                    }
                }
            }
        }
#else
        job->done_work += it->work_weight;
        job->copied_files++;
        job->cursor++;
#endif
    }

    /* Update live throughput & ETA */
    uint32_t elapsed_ms = fc_now_ms() - job->start_ms;
    if (elapsed_ms > 10 && job->copied_bytes > 0) {
        job->bytes_per_sec = (uint32_t)(((uint64_t)job->copied_bytes * 1000ULL) / (uint64_t)elapsed_ms);
        if (job->bytes_per_sec > 0 && job->total_bytes > job->copied_bytes) {
            job->eta_sec = (job->total_bytes - job->copied_bytes) / job->bytes_per_sec;
        } else {
            job->eta_sec = 0;
        }
    }

    fc_sync_progress_bar(job);
    job->ui_dirty = TRUE;
    return TRUE;
}

/* ── Preemptive Low-Priority Copy Worker Task ──────────────────────────── */

static void file_copy_worker_task(VW exinf) {
    (void)exinf;
    while (btron_file_copy_active_count() > 0) {
        (void)btron_file_copy_step_all();
        uint32_t dly = (g_copy_mgr.test_delay_ms > 0) ? g_copy_mgr.test_delay_ms : 20U;
        if (&dly_tsk && dly_tsk) {
            dly_tsk((W)dly);
        }
    }
    FC_LOCK();
    g_copy_mgr.worker_tskid = 0;
    FC_UNLOCK();
}

BOOL btron_file_copy_spawn_task(void) {
    if (g_copy_mgr.worker_tskid > 0) return TRUE;
    if (&cre_tsk && cre_tsk && &sta_tsk && sta_tsk) {
        T_CTSK ctsk;
        memset(&ctsk, 0, sizeof(ctsk));
        ctsk.exinf   = 0;
        ctsk.tskatr  = TA_HLNG;
        ctsk.task    = file_copy_worker_task;
        ctsk.itskpri = 24;          /* Low priority — UI & GL preempt cleanly */
        ctsk.stksz   = 16384;
        ctsk.name    = "file_copy";
        ID tid = cre_tsk(&ctsk);
        if (tid > 0) {
            g_copy_mgr.worker_tskid = tid;
            sta_tsk(tid, 0);
            return TRUE;
        }
    }
    g_copy_mgr.worker_tskid = 0;
    return FALSE;
}

BOOL btron_file_copy_step_all(void) {
    FC_LOCK();
    BOOL progressed = FALSE;
    for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
        BTRON_COPY_JOB *j = &g_copy_mgr.jobs[i];
        if (j->state == COPY_STATE_SCANNING || j->state == COPY_STATE_RUNNING) {
            if (fc_step_job(j)) progressed = TRUE;
        }
    }
    FC_UNLOCK();
    return progressed;
}

/* ── Haiku OS Stacked File Copy Operations Dialog Rendering & Events ───── */

static void fc_draw_3d_btn(GDEV *dev, const RECT *r, const char *glyph, COLOR fg, BOOL highlight) {
    COLOR bg = highlight ? 0xFFDFE6F0 : 0xFFDFDAD2;
    fill_rec(dev, r, bg);
    set_col(dev, COLOR_WHITE, bg);
    drw_lin(dev, r->left, r->top, r->right - 1, r->top);
    drw_lin(dev, r->left, r->top, r->left, r->bottom - 1);
    set_col(dev, FC_COL_SHADOW_DARK, bg);
    drw_lin(dev, r->left, r->bottom - 1, r->right - 1, r->bottom - 1);
    drw_lin(dev, r->right - 1, r->top, r->right - 1, r->bottom - 1);
    set_col(dev, FC_COL_SHADOW, bg);
    drw_lin(dev, (H)(r->left + 1), (H)(r->bottom - 2), (H)(r->right - 2), (H)(r->bottom - 2));
    drw_lin(dev, (H)(r->right - 2), (H)(r->top + 1), (H)(r->right - 2), (H)(r->bottom - 2));

    if (glyph) {
        int tw = (int)strlen(glyph) * 8;
        int tx = r->left + (r->right - r->left - tw) / 2;
        int ty = r->top + (r->bottom - r->top - 14) / 2;
        drw_tc_string(dev, (H)tx, (H)ty, glyph, fg, bg);
    }
}

static void fc_paint_dialog(WND *wnd, GDEV *dev) {
    if (!wnd || !dev) return;
    FC_LOCK();
    H w = dev->width;
    H h = dev->height;

    RECT full = { 0, 0, w, h };
    fill_rec(dev, &full, FC_COL_BG);

    int vis_idx = 0;
    for (int i = 0; i < BTRON_COPY_MAX_JOBS && vis_idx < FC_MAX_VIS_ROWS; i++) {
        BTRON_COPY_JOB *job = &g_copy_mgr.jobs[i];
        if (job->state == COPY_STATE_FREE) continue;

        int row_top = FC_PAD_Y + vis_idx * FC_ROW_H;
        int bar_right = (int)w - 72; /* Leave room for Pause + Cancel buttons */
        if (bar_right < 180) bar_right = 180;

        /* Position unified Haiku BTRON_PROGRESS_BAR inside this stacked row */
        job->progress_bar.rect.left   = 12;
        job->progress_bar.rect.top    = (H)(row_top + 4);
        job->progress_bar.rect.right  = (H)bar_right;
        job->progress_bar.rect.bottom = (H)(row_top + FC_ROW_H - 10);

        btron_progress_bar_paint(dev, &job->progress_bar, FC_COL_BG);

        /* Inline Haiku Pause/Resume & Cancel/Dismiss buttons aligned with bar track */
        int btn_top = row_top + 22;
        int btn_bot = btn_top + 22;

        job->btn_pause_rect.left   = (H)(bar_right + 8);
        job->btn_pause_rect.top    = (H)btn_top;
        job->btn_pause_rect.right  = (H)(bar_right + 32);
        job->btn_pause_rect.bottom = (H)btn_bot;

        job->btn_cancel_rect.left   = (H)(bar_right + 36);
        job->btn_cancel_rect.top    = (H)btn_top;
        job->btn_cancel_rect.right  = (H)(bar_right + 60);
        job->btn_cancel_rect.bottom = (H)btn_bot;

        BOOL is_active = (job->state == COPY_STATE_RUNNING ||
                          job->state == COPY_STATE_PAUSED ||
                          job->state == COPY_STATE_SCANNING);
        if (is_active) {
            const char *p_glyph = (job->state == COPY_STATE_PAUSED) ? ">" : "||";
            fc_draw_3d_btn(dev, &job->btn_pause_rect, p_glyph,
                           (job->state == COPY_STATE_PAUSED) ? FC_COL_GREEN : FC_COL_TEXT_PRIMARY,
                           job->state == COPY_STATE_PAUSED);
            fc_draw_3d_btn(dev, &job->btn_cancel_rect, "X", FC_COL_RED, FALSE);
        } else {
            /* Completed / Cancelled / Error: show single Dismiss 'X' button */
            memset(&job->btn_pause_rect, 0, sizeof(RECT));
            fc_draw_3d_btn(dev, &job->btn_cancel_rect, "X", FC_COL_TEXT_PRIMARY, FALSE);
        }

        /* Haiku-style etched horizontal row divider between stacked operations */
        vis_idx++;
        if (vis_idx < btron_file_copy_visible_count()) {
            H div_y = (H)(row_top + FC_ROW_H - 2);
            set_col(dev, FC_COL_SHADOW, FC_COL_BG);
            drw_lin(dev, 8, div_y, (H)(w - 8), div_y);
            set_col(dev, COLOR_WHITE, FC_COL_BG);
            drw_lin(dev, 8, (H)(div_y + 1), (H)(w - 8), (H)(div_y + 1));
        }
    }

    if (vis_idx == 0) {
        drw_tc_string(dev, 16, 24, "No active file operations.", FC_COL_TEXT_MUTED, FC_COL_BG);
    }
    FC_UNLOCK();
}

static void fc_handle_event(WND *wnd, const EVT *evt) {
    if (!wnd || !evt) return;
    if (evt->type != EV_BUT_DOWN) return;

    int rx = (int)(evt->pos.x - wnd->client.left);
    int ry = (int)(evt->pos.y - wnd->client.top);

    for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
        BTRON_COPY_JOB *job = &g_copy_mgr.jobs[i];
        if (job->state == COPY_STATE_FREE) continue;

        if (job->btn_pause_rect.right > job->btn_pause_rect.left &&
            fc_pt_in_rect(rx, ry, &job->btn_pause_rect)) {
            btron_file_copy_pause_toggle(i);
            inval_wnd(wnd);
            return;
        }
        if (fc_pt_in_rect(rx, ry, &job->btn_cancel_rect)) {
            if (job->state == COPY_STATE_RUNNING ||
                job->state == COPY_STATE_PAUSED ||
                job->state == COPY_STATE_SCANNING) {
                btron_file_copy_cancel(i);
            } else {
                btron_file_copy_dismiss(i);
            }
            inval_wnd(wnd);
            return;
        }
    }
}

static void fc_destroy_dialog(WND *wnd) {
    if (g_copy_mgr.wnd == wnd) {
        g_copy_mgr.wnd = NULL;
        g_copy_mgr.last_vis_rows = 0;
    }
}

static void fc_sync_dialog_height(void) {
    if (!g_copy_mgr.wnd) return;
    int vis = btron_file_copy_visible_count();
    if (vis == 0) {
        WND *w = g_copy_mgr.wnd;
        g_copy_mgr.wnd = NULL;
        g_copy_mgr.last_vis_rows = 0;
        cls_wnd(w);
        return;
    }
    int rows = (vis > FC_MAX_VIS_ROWS) ? FC_MAX_VIS_ROWS : vis;
    if (rows != g_copy_mgr.last_vis_rows) {
        g_copy_mgr.last_vis_rows = rows;
        H target_h = (H)(WND_TITLE_HEIGHT + FC_PAD_Y * 2 + rows * FC_ROW_H + 6);
        rsz_wnd(g_copy_mgr.wnd, FC_WND_W, target_h);
    }
}

/* ── Public API Implementation ─────────────────────────────────────────── */

void btron_file_copy_init(void) {
    if (g_copy_mgr.inited) return;
    fc_lock_init();
    FC_LOCK();
    if (!g_copy_mgr.inited) {
        memset(&g_copy_mgr, 0, sizeof(g_copy_mgr));
        g_copy_mgr.next_job_id   = 1;
        g_copy_mgr.test_delay_ms = BTRON_COPY_DEFAULT_TEST_DELAY_MS;
        g_copy_mgr.verify_md5    = TRUE;
        g_copy_mgr.inited        = TRUE;
    }
    FC_UNLOCK();
}

void btron_file_copy_set_test_delay_ms(uint32_t delay_ms) {
    btron_file_copy_init();
    g_copy_mgr.test_delay_ms = delay_ms;
}

uint32_t btron_file_copy_get_test_delay_ms(void) {
    btron_file_copy_init();
    return g_copy_mgr.test_delay_ms;
}

void btron_file_copy_set_verify_md5(BOOL enable) {
    btron_file_copy_init();
    g_copy_mgr.verify_md5 = enable ? TRUE : FALSE;
}

BOOL btron_file_copy_get_verify_md5(void) {
    btron_file_copy_init();
    return g_copy_mgr.verify_md5;
}

void btron_file_copy_set_refresh_cb(BTRON_COPY_REFRESH_CB cb) {
    btron_file_copy_init();
    g_copy_mgr.refresh_cb = cb;
}

static int fc_alloc_slot(void) {
    btron_file_copy_init();
    for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
        if (g_copy_mgr.jobs[i].state == COPY_STATE_FREE) return i;
    }
    /* Reclaim oldest completed/cancelled slot if full */
    for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
        if (g_copy_mgr.jobs[i].state == COPY_STATE_DONE ||
            g_copy_mgr.jobs[i].state == COPY_STATE_CANCELLED) {
            memset(&g_copy_mgr.jobs[i], 0, sizeof(BTRON_COPY_JOB));
            return i;
        }
    }
    return -1;
}

int btron_file_copy_enqueue(const char *src_path, const char *dst_dir,
                            const char *display_name, BTRON_COPY_OP op,
                            ID src_fid, BOOL is_dir) {
    if (!src_path || !src_path[0] || !dst_dir || !dst_dir[0]) return -1;
    if (is_dir && fc_is_self_or_descendant(src_path, dst_dir)) return -1;
    btron_file_copy_init();
    FC_LOCK();
    int slot = fc_alloc_slot();
    if (slot < 0) { FC_UNLOCK(); return -1; }

    BTRON_COPY_JOB *job = &g_copy_mgr.jobs[slot];
    memset(job, 0, sizeof(*job));
    job->job_id       = g_copy_mgr.next_job_id++;
    job->op           = op;
    job->state        = COPY_STATE_SCANNING;
    job->root_is_dir  = is_dir;
    job->root_src_fid = (FID)src_fid;
    job->verify_md5   = g_copy_mgr.verify_md5;
    fc_strlcpy(job->src_root, sizeof(job->src_root), src_path);
    fc_strlcpy(job->dst_dir, sizeof(job->dst_dir), dst_dir);
    fc_dirname(src_path, job->src_dir, sizeof(job->src_dir));
    fc_strlcpy(job->title_label, sizeof(job->title_label),
               (display_name && display_name[0]) ? display_name : fc_basename(src_path));

    /* Auto-detect native B-System volumes when paths start with mounted volume prefixes */
    if (vol_find_by_prefix) {
        const char *s_suf = NULL, *d_suf = NULL;
        Volume *sv = vol_find_by_prefix(src_path, &s_suf);
        Volume *dv = vol_find_by_prefix(dst_dir, &d_suf);
        if (sv && dv) {
            job->is_volume_job = TRUE;
            job->src_vol = sv;
            job->dst_vol = dv;
        }
    }

    RECT pb_r = { 12, 12, FC_WND_W - 72, 72 };
    btron_progress_bar_init(&job->progress_bar, &pb_r, job->title_label);
    fc_sync_progress_bar(job);
    job->ui_dirty = TRUE;

    int jid = job->job_id;
    (void)btron_file_copy_spawn_task();
    FC_UNLOCK();
    btron_file_copy_open_dialog();
    return jid;
}

int btron_file_copy_enqueue_batch(const BTRON_COPY_BATCH_SRC *srcs, int src_count,
                                  const char *dst_dir, const char *display_label,
                                  BTRON_COPY_OP op) {
    /* Haiku OS Stacked File Operations:
     * Each selected top-level file OR folder gets its own stacked progress bar row
     * inside the shared "File Operations — Status" window. A folder is treated as
     * one progress bar covering its entire recursive subtree. */
    (void)display_label;
    if (!srcs || src_count <= 0 || !dst_dir || !dst_dir[0]) return -1;
    int first_id = -1;
    for (int i = 0; i < src_count; i++) {
        if (!srcs[i].src_path[0]) continue;
        int jid = btron_file_copy_enqueue(srcs[i].src_path, dst_dir,
                                          srcs[i].name[0] ? srcs[i].name : fc_basename(srcs[i].src_path),
                                          op, srcs[i].src_fid, srcs[i].is_dir);
        if (jid > 0 && first_id < 0) first_id = jid;
    }
    return first_id;
}

int btron_file_copy_enqueue_vol(Volume *src_vol, FID src_fid,
                                Volume *dst_vol, const char *dst_name,
                                BTRON_COPY_OP op) {
    if (!src_vol || !dst_vol || !dst_name || !dst_name[0]) return -1;
    int slot = fc_alloc_slot();
    if (slot < 0) return -1;

    BTRON_COPY_JOB *job = &g_copy_mgr.jobs[slot];
    memset(job, 0, sizeof(*job));
    job->job_id        = g_copy_mgr.next_job_id++;
    job->op            = op;
    job->state         = COPY_STATE_SCANNING;
    job->is_volume_job = TRUE;
    job->src_vol       = src_vol;
    job->dst_vol       = dst_vol;
    job->root_src_fid  = src_fid;
    fc_strlcpy(job->title_label, sizeof(job->title_label), dst_name);
    fc_strlcpy(job->dst_dir, sizeof(job->dst_dir), "/");

    RECT pb_r = { 12, 12, FC_WND_W - 72, 72 };
    btron_progress_bar_init(&job->progress_bar, &pb_r, job->title_label);
    fc_sync_progress_bar(job);
    job->ui_dirty = TRUE;

    int jid = job->job_id;
    (void)btron_file_copy_spawn_task();
    FC_UNLOCK();
    btron_file_copy_open_dialog();
    return jid;
}

void btron_file_copy_pause_toggle(int slot_idx) {
    if (slot_idx < 0 || slot_idx >= BTRON_COPY_MAX_JOBS) return;
    BTRON_COPY_JOB *job = &g_copy_mgr.jobs[slot_idx];
    if (job->state == COPY_STATE_RUNNING || job->state == COPY_STATE_SCANNING) {
        job->pause_requested = TRUE;
        job->state = COPY_STATE_PAUSED;
    } else if (job->state == COPY_STATE_PAUSED) {
        job->pause_requested = FALSE;
        job->state = (job->item_count == 0) ? COPY_STATE_SCANNING : COPY_STATE_RUNNING;
        (void)btron_file_copy_spawn_task();
    }
    fc_sync_progress_bar(job);
    job->ui_dirty = TRUE;
}

void btron_file_copy_cancel(int slot_idx) {
    if (slot_idx < 0 || slot_idx >= BTRON_COPY_MAX_JOBS) return;
    BTRON_COPY_JOB *job = &g_copy_mgr.jobs[slot_idx];
    if (job->state == COPY_STATE_PAUSED) {
        fc_close_active_files(job, TRUE);
        job->pause_requested  = FALSE;
        job->cancel_requested = FALSE;
        job->state            = COPY_STATE_CANCELLED;
        job->done_ticks       = 0;
        fc_sync_progress_bar(job);
        job->ui_dirty         = TRUE;
    } else if (job->state == COPY_STATE_RUNNING || job->state == COPY_STATE_SCANNING) {
        job->cancel_requested = TRUE;
    }
}

void btron_file_copy_dismiss(int slot_idx) {
    if (slot_idx < 0 || slot_idx >= BTRON_COPY_MAX_JOBS) return;
    BTRON_COPY_JOB *job = &g_copy_mgr.jobs[slot_idx];
    fc_close_active_files(job, FALSE);
    memset(job, 0, sizeof(*job));
    fc_sync_dialog_height();
    if (g_copy_mgr.wnd) inval_wnd(g_copy_mgr.wnd);
}

WND* btron_file_copy_open_dialog(void) {
    btron_file_copy_init();
    if (g_copy_mgr.wnd && wnd_mgr_contains(g_copy_mgr.wnd)) {
        fc_sync_dialog_height();
        top_wnd(g_copy_mgr.wnd);
        inval_wnd(g_copy_mgr.wnd);
        return g_copy_mgr.wnd;
    }

    int vis = btron_file_copy_visible_count();
    int rows = (vis < 1) ? 1 : ((vis > FC_MAX_VIS_ROWS) ? FC_MAX_VIS_ROWS : vis);
    H h = (H)(WND_TITLE_HEIGHT + FC_PAD_Y * 2 + rows * FC_ROW_H + 6);

    WND *wnd = opn_wnd("File Operations — Status", 180, 120, FC_WND_W, h,
                       WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_BORDER);
    if (wnd) {
        wnd->paint         = fc_paint_dialog;
        wnd->event_handler = fc_handle_event;
        wnd->destroy       = fc_destroy_dialog;
        g_copy_mgr.wnd     = wnd;
        g_copy_mgr.last_vis_rows = rows;
        inval_wnd(wnd);
    }
    return wnd;
}

WND* btron_file_copy_get_wnd(void) {
    return g_copy_mgr.wnd;
}

void btron_file_copy_ui_tick(void) {
    if (!g_copy_mgr.inited) return;
    FC_LOCK();

    /* Cooperative stepping fallback with non-blocking human-visible test delay pacing */
    if (g_copy_mgr.worker_tskid <= 0 && btron_file_copy_active_count() > 0) {
        uint32_t now = fc_now_ms();
        if (g_copy_mgr.test_delay_ms == 0 ||
            (uint32_t)(now - g_copy_mgr.last_step_ms) >= g_copy_mgr.test_delay_ms) {
            g_copy_mgr.last_step_ms = now;
            (void)btron_file_copy_step_all();
        }
    }

    BOOL any_dirty = FALSE;
    BOOL rows_changed = FALSE;
    for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
        BTRON_COPY_JOB *j = &g_copy_mgr.jobs[i];
        if (j->state == COPY_STATE_FREE) continue;

        if (j->ui_dirty) {
            j->ui_dirty = FALSE;
            any_dirty = TRUE;
        }

        /* Auto-compact cleanly completed/cancelled rows after grace period */
        if (j->state == COPY_STATE_DONE || j->state == COPY_STATE_CANCELLED) {
            j->done_ticks++;
            if (j->done_ticks >= FC_DONE_GRACE_TICKS) {
                memset(j, 0, sizeof(*j));
                rows_changed = TRUE;
                any_dirty = TRUE;
            }
        }
    }

    WND *wnd_to_inval = g_copy_mgr.wnd;
    FC_UNLOCK();
    if (rows_changed) {
        fc_sync_dialog_height();
    }
    if (any_dirty && wnd_to_inval && wnd_mgr_contains(wnd_to_inval)) {
        inval_wnd(wnd_to_inval);
    }
}

int btron_file_copy_active_count(void) {
    int n = 0;
    FC_LOCK();
    for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
        BTRON_COPY_STATE st = g_copy_mgr.jobs[i].state;
        if (st == COPY_STATE_SCANNING || st == COPY_STATE_RUNNING) n++;
    }
    FC_UNLOCK();
    return n;
}

int btron_file_copy_visible_count(void) {
    int n = 0;
    FC_LOCK();
    for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
        if (g_copy_mgr.jobs[i].state != COPY_STATE_FREE) n++;
    }
    FC_UNLOCK();
    return n;
}

const BTRON_COPY_JOB* btron_file_copy_get_job(int slot_idx) {
    if (slot_idx < 0 || slot_idx >= BTRON_COPY_MAX_JOBS) return NULL;
    return &g_copy_mgr.jobs[slot_idx];
}
