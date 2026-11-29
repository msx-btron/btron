/*
 * B-System BTRON3 Filesystem — blk_file.c
 * POSIX file-backed block device backend.
 *
 * Wraps a flat binary file as a block device.  Used by mkbtronfs and
 * the POSIX hosted build (btron_sys.vol).
 *
 * When create_new != 0, the file is created/truncated and zero-filled
 * to nblocks * BTRON_BLOCK_SIZE bytes.  Otherwise the file is opened
 * for reading+writing and nblocks is derived from the file size.
 *
 * Only available in hosted (POSIX) builds.
 */

#if defined(__STDC_HOSTED__) && __STDC_HOSTED__ == 1

#include <fs/block.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ── Private context ───────────────────────────────────────────── */
typedef struct {
    FILE *fp;
} FileCtx;

/* ── Backend callbacks ─────────────────────────────────────────── */
static int file_read(BlkDev *dev, BLK lba, void *buf, UW count)
{
    FileCtx *ctx = (FileCtx *)dev->ctx;
    long off = (long)lba * (long)dev->block_size;
    if (fseek(ctx->fp, off, SEEK_SET) != 0)
        return -1;
    size_t got = fread(buf, dev->block_size, (size_t)count, ctx->fp);
    return (got == (size_t)count) ? 0 : -1;
}

static int file_write(BlkDev *dev, BLK lba, const void *buf, UW count)
{
    FileCtx *ctx = (FileCtx *)dev->ctx;
    long off = (long)lba * (long)dev->block_size;
    if (fseek(ctx->fp, off, SEEK_SET) != 0)
        return -1;
    size_t written = fwrite(buf, dev->block_size, (size_t)count, ctx->fp);
    if (written != (size_t)count)
        return -1;
    fflush(ctx->fp);
    return 0;
}

static void file_close_ctx(FileCtx *ctx)
{
    if (ctx && ctx->fp) {
        fclose(ctx->fp);
        ctx->fp = NULL;
    }
}

/* ── Constructor / destructor ──────────────────────────────────── */
BlkDev *blk_file_create(const char *path, int create_new, UW nblocks)
{
    if (!path) return NULL;

    FILE *fp = NULL;
    UW derived_nblocks = nblocks;

    if (create_new) {
        /* Create / truncate and zero-fill */
        fp = fopen(path, "w+b");
        if (!fp) return NULL;
        if (nblocks == 0) nblocks = 1024;   /* default 1 MiB */
        unsigned long total = (unsigned long)nblocks * BTRON_BLOCK_SIZE;
        /* Seek to last byte and write a zero to set the file size */
        if (fseek(fp, (long)(total - 1), SEEK_SET) != 0 ||
            fputc(0, fp) == EOF) {
            fclose(fp);
            return NULL;
        }
        /* Zero-fill (fseek+fputc already extends; seek back to fill) */
        if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return NULL; }
        {
            unsigned char zbuf[BTRON_BLOCK_SIZE];
            memset(zbuf, 0, sizeof(zbuf));
            for (UW i = 0; i < nblocks; i++) {
                if (fwrite(zbuf, 1, BTRON_BLOCK_SIZE, fp) != BTRON_BLOCK_SIZE) {
                    fclose(fp);
                    return NULL;
                }
            }
        }
        fflush(fp);
        if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return NULL; }
        derived_nblocks = nblocks;
    } else {
        /* Open existing file */
        fp = fopen(path, "r+b");
        if (!fp) return NULL;
        /* Derive nblocks from file size */
        if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
        long fsize = ftell(fp);
        if (fsize <= 0) { fclose(fp); return NULL; }
        derived_nblocks = (UW)((unsigned long)fsize / BTRON_BLOCK_SIZE);
        if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return NULL; }
    }

    BlkDev  *dev = (BlkDev  *)malloc(sizeof(BlkDev));
    FileCtx *ctx = (FileCtx *)malloc(sizeof(FileCtx));
    if (!dev || !ctx) {
        free(dev); free(ctx); fclose(fp);
        return NULL;
    }

    ctx->fp         = fp;
    dev->read       = file_read;
    dev->write      = file_write;
    dev->block_size = BTRON_BLOCK_SIZE;
    dev->nblocks    = derived_nblocks;
    dev->ctx        = ctx;

    return dev;
}

/* Override the generic blk_destroy defined in blk_mem.c for file backend */
/* (blk_destroy is declared in block.h and defined once in blk_mem.c;
 *  the file backend's ctx is freed there.  We just close the FILE* here
 *  by storing it in the ctx which blk_mem.c's blk_destroy free()s.) */
/* Actually blk_destroy in blk_mem.c calls free(dev->ctx) — the FileCtx
 * must be freed.  We close fp before free by hooking the destroy path.
 * Simplest: provide our own destructor that clients can call explicitly,
 * or just use blk_file_close() as an alias. */
void blk_file_close(BlkDev *dev)
{
    if (!dev) return;
    FileCtx *ctx = (FileCtx *)dev->ctx;
    if (ctx) {
        file_close_ctx(ctx);
        free(ctx);
    }
    free(dev);
}

/* ── B-FS V1 image check and /SYS recreate ─────────────────────── */

static UW be_u16(const unsigned char *p)
{
    return ((UW)p[0] << 8) | (UW)p[1];
}

static UW be_u32(const unsigned char *p)
{
    return ((UW)p[0] << 24) | ((UW)p[1] << 16) | ((UW)p[2] << 8) | (UW)p[3];
}

static int read_block_at(FILE *fp, UW blk, unsigned char *buf)
{
    if (fseek(fp, (long)blk * (long)BTRON_BLOCK_SIZE, SEEK_SET) != 0) return -1;
    return fread(buf, 1, BTRON_BLOCK_SIZE, fp) == BTRON_BLOCK_SIZE ? 0 : -1;
}

static int fid_word_live(FILE *fp, UW fid, UW nfmax)
{
    unsigned char b[4];
    long off;
    if (fid == FID_ROOT) return 1;
    if (fid >= nfmax) return 0;
    off = (long)BTRON_BLOCK_SIZE + (long)fid * 4; /* V1 FID table starts at block 1 */
    if (fseek(fp, off, SEEK_SET) != 0) return 0;
    if (fread(b, 1, 4, fp) != 4) return 0;
    return (be_u32(b) & 0xFFu) != 0;
}

/* Exact consume of link records.  name_len is the big-endian halfword at +14. */
static int span_is_links(FILE *fp, UW nfmax, UW data_blk, UW offset, UW len)
{
    unsigned char *buf;
    UW pos = 0;
    if (len < 16 || len > 65536 || data_blk == 0) return 0;
    buf = (unsigned char *)malloc(len);
    if (!buf) return 0;
    while (pos < len) {
        UW at = offset + pos;
        UW bo = at % BTRON_BLOCK_SIZE;
        UW n = BTRON_BLOCK_SIZE - bo;
        unsigned char block[BTRON_BLOCK_SIZE];
        if (n > len - pos) n = len - pos;
        if (read_block_at(fp, data_blk + at / BTRON_BLOCK_SIZE, block) != 0) {
            free(buf);
            return 0;
        }
        memcpy(buf + pos, block + bo, n);
        pos += n;
    }
    pos = 0;
    while (pos + 16 <= len) {
        UW nlen = be_u16(buf + pos + 14);
        UW tf = be_u32(buf + pos);
        if (nlen == 0 || nlen > BTRON_MAX_NAME_BYTES || pos + 16u + nlen > len) {
            free(buf);
            return 0;
        }
        if (!fid_word_live(fp, tf, nfmax)) {
            free(buf);
            return 0;
        }
        pos += 16u + nlen;
    }
    free(buf);
    return pos == len;
}

int vol_v1_image_corrupt(const char *path)
{
    FILE *fp;
    long fsize;
    UW nblocks;
    unsigned char hdr[BTRON_BLOCK_SIZE];
    unsigned char root[BTRON_BLOCK_SIZE];
    UW magic, fs_type, nfmax, nlb, fid0, root_blk;
    UW idxlv, nrec, total, data_blk;
    UW room;
    const UW hdr_off = 192; /* FileHeader is 192 bytes; the index follows */

    if (!path) return -1;
    fp = fopen(path, "rb");
    if (!fp) return -1;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return 1; }
    fsize = ftell(fp);
    if (fsize < (long)(8 * BTRON_BLOCK_SIZE) || (fsize % (long)BTRON_BLOCK_SIZE) != 0) {
        fclose(fp);
        return 1;
    }
    nblocks = (UW)(fsize / (long)BTRON_BLOCK_SIZE);
    if (read_block_at(fp, 0, hdr) != 0) { fclose(fp); return 1; }

    magic = be_u16(hdr + 0);
    fs_type = be_u16(hdr + 2);
    nfmax = be_u32(hdr + 4);
    nlb = be_u32(hdr + 8);
    if (magic != VOL_MAGIC_BE || fs_type != FS_TYPE_STD) { fclose(fp); return 1; }
    if (nfmax < 2 || nfmax > 65536 || nlb == 0 || nlb != nblocks) { fclose(fp); return 1; }

    if (read_block_at(fp, 1, hdr) != 0) { fclose(fp); return 1; }
    fid0 = be_u32(hdr);
    root_blk = fid0 >> 8;
    if (root_blk == 0 || root_blk >= nlb) { fclose(fp); return 1; }
    if (read_block_at(fp, root_blk, root) != 0) { fclose(fp); return 1; }

    idxlv = be_u16(root + 22);
    nrec = be_u32(root + 24);
    total = be_u32(root + 28);
    data_blk = be_u32(root + 72);
    room = (BTRON_BLOCK_SIZE - hdr_off) / BTRON_REC_IDX_SIZE;

    if (idxlv > 1 || nrec > REC_IDX_LEVEL0_MAX) { fclose(fp); return 1; }
    if (total > 0) {
        UW nb = (total + BTRON_BLOCK_SIZE - 1) / BTRON_BLOCK_SIZE;
        if (data_blk == 0 || data_blk >= nlb || data_blk == root_blk ||
            data_blk + nb < data_blk || data_blk + nb > nlb) {
            fclose(fp);
            return 1;
        }
    }

    if (idxlv == 1) {
        UW sum = 0;
        UW s;
        UW nslots = (BTRON_BLOCK_SIZE - hdr_off) / 8;
        UW seen[8];
        UW nseen = 0;
        if (nrec == 0) { fclose(fp); return 0; }
        for (s = 0; s < nslots && sum < nrec; s++) {
            UW cnt = be_u32(root + hdr_off + s * 8);
            UW b = be_u32(root + hdr_off + s * 8 + 4);
            UW k;
            UW per = BTRON_BLOCK_SIZE / BTRON_REC_IDX_SIZE;
            if (cnt == 0 || b == 0) break;
            if (cnt > per || b >= nlb || b == root_blk) { fclose(fp); return 1; }
            if (total > 0) {
                UW nb = (total + BTRON_BLOCK_SIZE - 1) / BTRON_BLOCK_SIZE;
                if (b >= data_blk && b < data_blk + nb) { fclose(fp); return 1; }
            }
            for (k = 0; k < nseen; k++) {
                if (seen[k] == b) { fclose(fp); return 1; }
            }
            if (nseen >= 8) { fclose(fp); return 1; }
            seen[nseen++] = b;
            sum += cnt;
        }
        fclose(fp);
        return (sum == nrec) ? 0 : 1;
    }

    /* Level 0.  Rows live in the header.  A declared count past that room is the
     * pack that kept the extra link payloads and dropped the rows: recoverable
     * when the gap is nothing but link records, corrupt otherwise. */
    {
        UW i;
        UW nload = nrec;
        UW covered = 0;
        if (nload > room) nload = room;
        for (i = 0; i < nload; i++) {
            const unsigned char *rp = root + hdr_off + i * BTRON_REC_IDX_SIZE;
            UW size = be_u32(rp + 4);
            UW off = be_u32(rp + 8);
            UW end;
            if (size > total || off > total - size) { fclose(fp); return 1; }
            end = off + size;
            if (end > covered) covered = end;
        }
        if (nrec > room) {
            int ok;
            if (total <= covered) { fclose(fp); return 1; }
            ok = span_is_links(fp, nfmax, data_blk, covered, total - covered);
            fclose(fp);
            return ok ? 0 : 1;
        }
    }
    fclose(fp);
    return 0;
}

int btron_sys_vol_recreate(const char *path)
{
    const char *tool;
    const char *manifest;
    char tmp[512];
    char cmd[768];
    int n;

    if (!path || !path[0] || strchr(path, '\'') || strchr(path, ' ')) return -1;
    if (access("./mkbtronfs", X_OK) == 0 && access("tools/manifest.txt", R_OK) == 0) {
        tool = "./mkbtronfs";
        manifest = "tools/manifest.txt";
    } else if (access("../mkbtronfs", X_OK) == 0 && access("../tools/manifest.txt", R_OK) == 0) {
        tool = "../mkbtronfs";
        manifest = "../tools/manifest.txt";
    } else {
        return -1;
    }

    n = snprintf(tmp, sizeof(tmp), "%s.recreate", path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return -1;
    n = snprintf(cmd, sizeof(cmd), "%s %s -o '%s' -n 512 -b 4096", tool, manifest, tmp);
    if (n < 0 || (size_t)n >= sizeof(cmd)) return -1;

    fprintf(stderr, "[FS] %s is corrupt; recreating B-FS V1 /SYS\n", path);
    if (system(cmd) != 0) {
        remove(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

BlkDev *btron_open_sys_vol(void)
{
    static const char *paths[] = {
        "downloads/btron_sys.vol",
        "../btron_sys.vol",
        "btron_sys.vol",
        NULL
    };
    int i;

    for (i = 0; paths[i] != NULL; i++) {
        int st = vol_v1_image_corrupt(paths[i]);
        if (st < 0) continue;
        if (st > 0 && btron_sys_vol_recreate(paths[i]) != 0) continue;
        return blk_file_create(paths[i], 0, 0);
    }
    return NULL;
}

#else
/* Bare-metal builds don't need the file backend */
#include <fs/block.h>
BlkDev *blk_file_create(const char *path, int create_new, UW nblocks) { (void)path; (void)create_new; (void)nblocks; return NULL; }
void blk_file_close(BlkDev *dev) { (void)dev; }
int vol_v1_image_corrupt(const char *path) { (void)path; return -1; }
int btron_sys_vol_recreate(const char *path) { (void)path; return -1; }
BlkDev *btron_open_sys_vol(void) { return NULL; }
#endif /* __STDC_HOSTED__ */
