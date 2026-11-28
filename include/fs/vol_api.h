#ifndef _BTRON_FS_VOL_API_H_
#define _BTRON_FS_VOL_API_H_

#include <fs/block.h>
#include <fs/fs_types.h>
#include <btron/error.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declaration of opaque Volume handle is in fs_types.h */

/* ── Global /SYS volume ────────────────────────────────────────── */

extern Volume *g_sys_vol;
extern Volume *g_anders_vol;
extern Volume *g_chokanji_vol;

extern char g_cwd_path[128];

/* ── Volume lifecycle ──────────────────────────────────────────── */

int vol_format(BlkDev *dev, UW nfmax, UW nlb, const char *name);

Volume *vol_mount(BlkDev *dev);

void vol_umount(Volume *v);

int     vol_mounted_count(void);
Volume *vol_get_mounted(int index);
Volume *vol_find_by_name(const char *name);
Volume *vol_find_by_prefix(const char *path, const char **out_suffix);

void vol_sync(Volume *v);

void vol_set_batch_mode(Volume *v, int enable);

ER blk_mount_disk_partitions(BlkDev *disk_512, int preferred_slot);

/* ── Volume statistics ─────────────────────────────────────────── */

UW vol_free_blocks(const Volume *v);

UW vol_total_blocks(const Volume *v);

UW vol_nfmax(const Volume *v);

const char *vol_name(const Volume *v);

UW vol_block_size(const Volume *v);

UH vol_fs_type(const Volume *v);

UW vol_mount_seq(const Volume *v);

int vol_is_le(const Volume *v);

const char *vol_description(const Volume *v);

/* TRON Code <-> UTF-8 transcoding */
void btr_tcode_to_utf8(const UH *tc, int max_tcs, char *utf8, int max_bytes);
void btr_utf8_to_tcode(const char *utf8, UH *tc, int max_tcs);

/* ── Internal helpers (used by file.c; not for application code) ── */
BLK  vol_alloc_block(Volume *v);
BLK  vol_alloc_blocks_contig(Volume *v, UW count);
int  vol_alloc_block_pair(Volume *v, BLK *hdr, BLK *data);
void vol_free_block(Volume *v, BLK blk);
FID  vol_fid_alloc(Volume *v);
void vol_fid_free(Volume *v, FID fid);
BLK  vol_fid_get_blk(const Volume *v, FID fid);
void vol_fid_set(Volume *v, FID fid, BLK blk, UB refcount);
UB   vol_fid_refcount(const Volume *v, FID fid);
void vol_fid_ref_inc(Volume *v, FID fid);
void vol_fid_ref_dec(Volume *v, FID fid);
UW   vol_name_hash(const char *name);
void vol_hash_set(Volume *v, FID fid, UW hash);
UW   vol_hash_get(const Volume *v, FID fid);
int  vol_read_blk(Volume *v, BLK lba, void *buf);
int  vol_write_blk(Volume *v, BLK lba, const void *buf);
ER   vol_read_blks(Volume *v, BLK lba, void *buf, UW count);
ER   vol_write_blks(Volume *v, BLK lba, const void *buf, UW count);
void vol_mark_dirty(Volume *v);

/* ── Production Cross-Volume Real Body Copy & VOBJ Link API ─────── */

ER fs_copy_file_vol(Volume *src_vol, FID src_fid, Volume *dst_vol,
                    const char *dst_name, FID *out_dst_fid, UW *out_bytes_copied);

ER fs_add_vobj_link_vol(Volume *dst_vol, FID parent_fid, FID child_fid, const char *child_name);

ER cpy_fil(const char *src_path, const char *dst_path);

/* ── File-level helpers exposed for host tools ─────────────────────── */

void fil_set_rec_type(ID fd, W rec_idx, UH type);

UW   btron_fs_now_stamp(void);
void btron_fs_set_stamp(UW secs_since_2000);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_FS_VOL_API_H_ */
