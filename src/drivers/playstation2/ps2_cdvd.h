#ifndef PS2_CDVD_H
#define PS2_CDVD_H

#include <stdint.h>
#include "ps2_iso9660.h"

int ps2_cdvd_init(void);

uint8_t ps2_cdvd_disk_type(void);
int     ps2_cdvd_ready(void);

int ps2_cdvd_search(const char *path, uint32_t *out_lsn, uint32_t *out_size);

int ps2_cdvd_read_sectors(uint32_t lba, uint32_t nsectors, void *dst);

int ps2_cdvd_read_bytes(uint32_t start_lba, uint32_t offset,
                        uint32_t len, void *dst);

int ps2_cdvd_iso_read(void *ctx, uint32_t lba, uint32_t nsectors, void *dst);

#endif /* PS2_CDVD_H */
