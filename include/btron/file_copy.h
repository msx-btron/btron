/*
 * B-System (BTRON 3.20) Unified Async File Copy Engine & Haiku-Style Stacked Operations Dialog
 *
 * Unified with b_installer.c (shared BTRON_PROGRESS_BAR, linear work-weight model,
 * and low-priority preemptive copying task with cooperative fallback).
 *
 * NASA/JPL Rule 3: 100% static fixed-capacity pools, zero dynamic heap allocation.
 */

#ifndef _BTRON_FILE_COPY_H_
#define _BTRON_FILE_COPY_H_

#include <btron/types.h>
#include <btron/error.h>
#include <btron/wnd.h>
#include <btron/dp.h>
#include <btron/progress_bar.h>
#include <fs/fs_types.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#if BTRON_HOSTED
#define BTRON_COPY_MAX_JOBS             16
#define BTRON_COPY_MAX_ITEMS            512
#define BTRON_COPY_MAX_BATCH            64
#define BTRON_COPY_PATH_MAX             256
#else
/* Embedded / bare-metal (ARM64 Pi 400, UEFI, PC-98, PS2) .bss budget */
#define BTRON_COPY_MAX_JOBS             6
#define BTRON_COPY_MAX_ITEMS            64
#define BTRON_COPY_MAX_BATCH            16
#define BTRON_COPY_PATH_MAX             128
#endif
#define BTRON_COPY_NAME_MAX             64
#define BTRON_COPY_CHUNK_BYTES          16384
#define BTRON_COPY_DEFAULT_TEST_DELAY_MS 45  /* Smooth human-visible progress bar pacing */

typedef struct {
    char     src_path[BTRON_COPY_PATH_MAX];
    char     name[BTRON_COPY_NAME_MAX];
    FID      src_fid;
    BOOL     is_dir;
} BTRON_COPY_BATCH_SRC;

typedef enum {
    COPY_OP_COPY = 0,
    COPY_OP_MOVE = 1,
    COPY_OP_LINK = 2
} BTRON_COPY_OP;

typedef enum {
    COPY_STATE_FREE = 0,
    COPY_STATE_SCANNING,
    COPY_STATE_RUNNING,
    COPY_STATE_PAUSED,
    COPY_STATE_DONE,
    COPY_STATE_CANCELLED,
    COPY_STATE_ERROR
} BTRON_COPY_STATE;

typedef struct {
    char     src_path[BTRON_COPY_PATH_MAX];
    char     dst_path[BTRON_COPY_PATH_MAX];
    char     name[BTRON_COPY_NAME_MAX];
    FID      src_fid;
    uint32_t size_bytes;
    uint32_t work_weight;
    BOOL     is_dir;
} BTRON_COPY_ITEM;

typedef struct {
    int                job_id;
    BTRON_COPY_OP      op;
    BTRON_COPY_STATE   state;
    BOOL               is_volume_job;

    /* Root transfer metadata (single or multi-select batch) */
    char                 src_root[BTRON_COPY_PATH_MAX];
    char                 dst_dir[BTRON_COPY_PATH_MAX];
    char                 src_dir[BTRON_COPY_PATH_MAX];
    char                 title_label[BTRON_COPY_NAME_MAX];
    BOOL                 root_is_dir;
    int                  batch_src_count;
    BTRON_COPY_BATCH_SRC batch_srcs[BTRON_COPY_MAX_BATCH];

    /* Native B-System volume handles (when is_volume_job == TRUE) */
    Volume            *src_vol;
    Volume            *dst_vol;
    FID                root_src_fid;

    /* Flattened transfer plan */
    BTRON_COPY_ITEM    items[BTRON_COPY_MAX_ITEMS];
    int                item_count;
    int                cursor;

    /* Active chunked file transfer state (hosted incremental I/O) */
    void              *cur_src_fp;
    void              *cur_dst_fp;
    uint32_t           cur_file_copied;
    uint64_t           cur_file_work_done;
    int                cur_file_pace_step; /* Smooth sub-file visual slices for small files */

    /* Optional MD5 Integrity Verification State */
    BOOL               verify_md5;
    uint32_t           verified_files;
    BOOL               md5_failed;
    char               last_md5_hex[36];

    /* Progress & metrics */
    uint32_t           total_files;
    uint32_t           copied_files;
    uint32_t           total_bytes;
    uint32_t           copied_bytes;
    uint64_t           total_work;
    uint64_t           done_work;
    uint32_t           start_ms;
    uint32_t           bytes_per_sec;
    uint32_t           eta_sec;
    uint32_t           done_ticks;
    ER                 last_err;
    char               current_file[96];
    char               error_msg[96];

    /* Cooperative async flags */
    volatile BOOL      pause_requested;
    volatile BOOL      cancel_requested;
    volatile BOOL      ui_dirty;

    /* Unified Haiku-style Progress Bar & per-row inline button rects */
    BTRON_PROGRESS_BAR progress_bar;
    RECT               btn_pause_rect;
    RECT               btn_cancel_rect;
} BTRON_COPY_JOB;

typedef void (*BTRON_COPY_REFRESH_CB)(const char *dir_path);

/* ── Shared Work-Weight & Formatting Primitives (Unified with Installer) ── */

static inline uint32_t btron_copy_calc_work_weight(uint32_t size_bytes) {
    /* Unified linear cost weight (shared with b_installer.c):
     * 4000 base metadata/VOBJ overhead + 500 per 1 KiB block */
    uint32_t blks = (size_bytes + 1023U) / 1024U;
    return 4000U + blks * 500U;
}

/* ── Public API ────────────────────────────────────────────────────────── */

void                   btron_file_copy_init(void);
void                   btron_file_copy_set_refresh_cb(BTRON_COPY_REFRESH_CB cb);

/* Enqueue a path-based (or VFS-resolved) async copy/move/link job */
int                    btron_file_copy_enqueue(const char *src_path, const char *dst_dir,
                                               const char *display_name, BTRON_COPY_OP op,
                                               ID src_fid, BOOL is_dir);

/* Enqueue a multi-selected batch of files/folders as one stacked copy/move job */
int                    btron_file_copy_enqueue_batch(const BTRON_COPY_BATCH_SRC *srcs, int src_count,
                                                     const char *dst_dir, const char *display_label,
                                                     BTRON_COPY_OP op);

/* Configurable human-visible test delay (ms per step/slice, like Installer) */
void                   btron_file_copy_set_test_delay_ms(uint32_t delay_ms);
uint32_t               btron_file_copy_get_test_delay_ms(void);

/* Optional MD5 target-file content verification (exposed in Security Settings) */
void                   btron_file_copy_set_verify_md5(BOOL enable);
BOOL                   btron_file_copy_get_verify_md5(void);
BOOL                   btron_file_copy_md5_file(const char *path, uint8_t out_digest[16], char out_hex[33]);

/* Enqueue a native B-System cross-volume Real Body copy job */
int                    btron_file_copy_enqueue_vol(Volume *src_vol, FID src_fid,
                                                   Volume *dst_vol, const char *dst_name,
                                                   BTRON_COPY_OP op);

/* Job control */
void                   btron_file_copy_pause_toggle(int slot_idx);
void                   btron_file_copy_cancel(int slot_idx);
void                   btron_file_copy_dismiss(int slot_idx);

/* Async worker & UI tick */
BOOL                   btron_file_copy_spawn_task(void);
BOOL                   btron_file_copy_step_all(void);
void                   btron_file_copy_ui_tick(void);

/* Haiku OS Stacked File Copy Operations Dialog */
WND*                   btron_file_copy_open_dialog(void);
WND*                   btron_file_copy_get_wnd(void);

/* Inspection (for tests & status bar) */
int                    btron_file_copy_active_count(void);
int                    btron_file_copy_visible_count(void);
const BTRON_COPY_JOB*  btron_file_copy_get_job(int slot_idx);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_FILE_COPY_H_ */
