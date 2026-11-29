#ifndef _BTRON_FS_BLOCK_H_
#define _BTRON_FS_BLOCK_H_

#include <fs/fs_types.h>
#include <btron/error.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BlkDev {
    int  (*read )(struct BlkDev *dev, BLK lba, void       *buf, UW count);
    int  (*write)(struct BlkDev *dev, BLK lba, const void *buf, UW count);
    UW   block_size;   /* always 1024 for BTRON                    */
    UW   nblocks;      /* total blocks on device                   */
    void *ctx;         /* backend private data                     */
} BlkDev;

/* ── Backend constructors ──────────────────────────────────────── */

BlkDev *blk_mem_create(void *buf, UW nbytes, int readonly);

BlkDev *blk_file_create(const char *path, int create_new, UW nblocks);

/* 0 = consistent B-FS V1, 1 = corrupt, -1 = unreadable (missing).
 * A level-0 root whose extra records are a pure link tail is consistent:
 * the reader recovers that tail in memory and does not rewrite it. */
int vol_v1_image_corrupt(const char *path);

/* Rebuild path with mkbtronfs as a B-FS V1 /SYS image (512 files, 4096 blocks).
 * The new image is written beside path and replaces it only after the packer
 * exits 0. Returns 0 on success. */
int btron_sys_vol_recreate(const char *path);

/* First existing candidate among downloads/btron_sys.vol, ../btron_sys.vol,
 * and btron_sys.vol. A corrupt file is recreated before it is opened. */
BlkDev *btron_open_sys_vol(void);

void blk_destroy(BlkDev *dev);

void blk_partition_release(BlkDev *dev);

void blk_file_close(BlkDev *dev);

BlkDev *blk_qcow2_create(const char *path, int read_only);
void    blk_qcow2_close(BlkDev *dev);
int     blk_qcow2_create_file(const char *path, uint64_t disk_size);

BlkDev *blk_partition_create(BlkDev *parent, UW start_lba, UW nblocks, UW block_size);

bool blk_is_btron_mbr_type(uint8_t part_type);

BlkDev *blk_mbr_find_btron_partition(BlkDev *dev, UW fs_block_size);
BlkDev *blk_mbr_find_btron_partition_idx(BlkDev *dev, int part_idx, UW fs_block_size);
BlkDev *blk_mbr_find_btron_partition_ex(BlkDev *dev, int part_idx, UW fs_block_size, ER *out_err);
BlkDev *blk_gpt_find_btron_partition_idx(BlkDev *dev, int part_idx, UW fs_block_size);
BlkDev *blk_gpt_find_btron_partition_ex(BlkDev *dev, int part_idx, UW fs_block_size, ER *out_err);
BlkDev *blk_mbr_find_partition_by_slot(BlkDev *dev, int slot_idx, UW fs_block_size);
BlkDev *blk_mbr_find_partition_by_slot_ex(BlkDev *dev, int slot_idx, UW fs_block_size, ER *out_err);

ER blk_probe_partition_label(BlkDev *dev, uint32_t start_lba, uint32_t total_sec,
                             char *out_label, int out_label_sz, uint32_t *out_fs_start_lba);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_FS_BLOCK_H_ */
