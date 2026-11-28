#ifndef PS2_ISO9660_H
#define PS2_ISO9660_H

#include <stdint.h>

#define PS2_ISO_SECTOR  2048u
#define PS2_ISO_PVD_LBA 16u

typedef int (*ps2_iso_read_fn)(void *ctx, uint32_t lba, uint32_t nsectors,
                               void *dst);

int ps2_iso_find(ps2_iso_read_fn read, void *ctx, const char *path,
                 uint32_t *out_lba, uint32_t *out_size);

int ps2_iso_read_range(ps2_iso_read_fn read, void *ctx,
                       uint32_t file_lba, uint32_t file_off,
                       uint32_t len, void *dst);

#endif /* PS2_ISO9660_H */
