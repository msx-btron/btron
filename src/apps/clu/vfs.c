/*
 * B-System BTRON3 — vfs.c
 * Virtual File System implementation for CLU applications (sc, tv).
 * Direct cleanroom binding to B-System 2-level Record-Stream File System.
 * Completely self-contained within B-System; NEVER portals to host OS.
 */
#include "vfs.h"
#include <btron/file.h>
#include <btron/tad.h>
#include <fs/vol_api.h>
#include <fs/fs_types.h>
#include <fs/fs_internal.h>

#if CLU_HOSTED
extern BlkDev *blk_file_create(const char *path, int create_new, UW nblocks);
extern BlkDev *btron_open_sys_vol(void);
#endif

extern Volume *g_sys_vol;

int vfs_init(void)
{
#if CLU_HOSTED
    if (vol_mounted_count() == 0) {
        BlkDev *dev = btron_open_sys_vol();
        if (dev != NULL) {
            Volume *v = vol_mount(dev);
            if (v != NULL && g_sys_vol == NULL) {
                g_sys_vol = v;
            }
        }
        BlkDev *adev = blk_file_create("downloads/btron_anders.vol", 0, 0);
        if (adev == NULL) adev = blk_file_create("../btron_anders.vol", 0, 0);
        if (adev == NULL) adev = blk_file_create("btron_anders.vol", 0, 0);
        if (adev != NULL) {
            (void)vol_mount(adev);
        }
    }
#endif
    return (vol_mounted_count() > 0 || g_sys_vol != NULL) ? 0 : -1;
}

void vfs_normalize_path(const char *in_path, char *out_path, size_t out_max)
{
    if (out_path == NULL || out_max < 2) return;
    if (in_path == NULL || in_path[0] == '\0') {
        out_path[0] = '/';
        out_path[1] = '\0';
        return;
    }

    char tmp[VFS_MAX_PATH];
    size_t in_len = strlen(in_path);
    if (in_len >= sizeof(tmp)) in_len = sizeof(tmp) - 1;
    memcpy(tmp, in_path, in_len);
    tmp[in_len] = '\0';

    char *segments[32];
    int seg_count = 0;
    char *p = tmp;

    while (*p != '\0' && seg_count < 32) {
        while (*p == '/') p++;
        if (*p == '\0') break;
        char *seg_start = p;
        while (*p != '\0' && *p != '/') p++;
        if (*p != '\0') {
            *p = '\0';
            p++;
        }
        if (strcmp(seg_start, ".") == 0) {
            continue;
        } else if (strcmp(seg_start, "..") == 0) {
            if (seg_count > 0) seg_count--;
        } else {
            segments[seg_count++] = seg_start;
        }
    }

    size_t out_len = 0;
    out_path[out_len++] = '/';
    out_path[out_len] = '\0';

    for (int i = 0; i < seg_count; i++) {
        size_t slen = strlen(segments[i]);
        if (out_len + slen + 2 < out_max) {
            if (out_len > 1) {
                out_path[out_len++] = '/';
            }
            memcpy(out_path + out_len, segments[i], slen);
            out_len += slen;
            out_path[out_len] = '\0';
        }
    }
}

void vfs_child_path(char *out, size_t out_max, const char *dir_path,
                    const char *name, uint32_t fid)
{
    if (out == NULL || out_max < 2) return;
    if (name == NULL || name[0] == '\0') {
        vfs_normalize_path(dir_path, out, out_max);
        return;
    }

    char raw[VFS_MAX_PATH];
    if (dir_path == NULL || dir_path[0] == '\0' || strcmp(dir_path, "/") == 0) {
        snprintf(raw, sizeof(raw), "/%s", name);
    } else {
        snprintf(raw, sizeof(raw), "%s/%s", dir_path, name);
    }
    if (fid != VFS_NO_FID) {
        size_t n = strlen(raw);
        if (n + 1 < sizeof(raw)) {
            snprintf(raw + n, sizeof(raw) - n, "#%u", (unsigned)fid);
        }
    }
    vfs_normalize_path(raw, out, out_max);
}

void vfs_display_path(const char *path, char *out, size_t out_max)
{
    if (out == NULL || out_max == 0) return;
    if (path == NULL || path[0] == '\0') {
        out[0] = '\0';
        return;
    }
    size_t o = 0;
    const char *p = path;
    while (*p != '\0' && o + 1 < out_max) {
        if (*p == '#') {                 /* Real Body anchor: not part of the name */
            while (*p != '\0' && *p != '/') p++;
            continue;
        }
        out[o++] = *p++;
    }
    out[o] = '\0';
}

int vfs_is_volume_root(const char *path)
{
    if (path == NULL || path[0] == '\0' || strcmp(path, "/") == 0) return 0;
    const char *suffix = NULL;
    Volume *v = vol_find_by_prefix(path, &suffix);
    if (v == NULL) return 0;
    return (suffix == NULL || suffix[0] == '\0' || strcmp(suffix, "/") == 0) ? 1 : 0;
}

int vfs_list_dir(const char *path, VfsEntry *entries, int max_entries)
{
    (void)vfs_init();
    if (entries == NULL || max_entries <= 0) return 0;

    char norm_path[VFS_MAX_PATH];
    vfs_normalize_path(path, norm_path, sizeof(norm_path));
    int count = 0;

    /* ── Root directory "/": list all mounted BTRON volumes ─────────── */
    if (strcmp(norm_path, "/") == 0) {
        int vcount = vol_mounted_count();
        for (int i = 0; i < vcount && count < max_entries; i++) {
            Volume *v = vol_get_mounted(i);
            if (v == NULL) continue;
            const char *vname = vol_name(v);
            if (vname == NULL || vname[0] == '\0') continue;

            VfsEntry *e = &entries[count++];
            memset(e, 0, sizeof(*e));
            size_t nlen = strlen(vname);
            if (nlen >= sizeof(e->name)) nlen = sizeof(e->name) - 1;
            memcpy(e->name, vname, nlen);
            e->name[nlen] = '\0';
            e->size = (uint32_t)(vol_total_blocks(v) * vol_block_size(v));
            e->fid = VFS_NO_FID;      /* a volume is not a Real Body */
            e->mtime = 0;
            e->mode = 0777;
            e->is_dir = 1;
            e->is_link = 0;
        }
        return count;
    }

    /* ── Any directory: the volume root (/SYS) or a drawer inside it ── */
    ID dir = opn_dir(norm_path);
    if (dir < 0) return 0;

    DIR_ENTRY de;
    int guard = 0;
    while (rd_dir(dir, &de) == 0 && count < max_entries && guard++ < 2048) {
        if (de.name[0] == '\0') continue;
        if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0) continue;

        VfsEntry *e = &entries[count++];
        memset(e, 0, sizeof(*e));
        size_t nlen = strlen(de.name);
        if (nlen >= sizeof(e->name)) nlen = sizeof(e->name) - 1;
        memcpy(e->name, de.name, nlen);
        e->name[nlen] = '\0';
        e->size = de.size;
        e->fid = (uint32_t)de.robj_id;   /* which body this very row named */
        e->mtime = 0;
        e->is_dir = (de.attr & OBJ_DIRECTORY) ? 1 : 0;
        e->is_link = 0;
        e->mode = (de.attr & OBJ_EXEC) ? 0755 : 0644;
    }
    (void)cls_dir(dir);
    return count;
}

/*
 * The one body reader.  Byte-exact by construction: it stops at the caller's
 * capacity and at the end of the file, and reports how many bytes it moved, but
 * it never writes a byte the volume did not hold.  That is what a cartridge
 * image, a PNG or any other RT_DATABOX body needs, and what
 * mkbtronfs' own round-trip proof measures against.
 */
int vfs_read_blob(const char *path, void *buf, size_t cap, size_t *out_bytes)
{
    (void)vfs_init();
    if (path == NULL || buf == NULL || cap == 0) return -1;
    if (out_bytes != NULL) *out_bytes = 0;

    ID fd = opn_fil(path, F_READ);
    if (fd < 0) return -1;

    size_t total_read = 0;
    /* BIN bodies from mkbtronfs are one record; a 2 MiB ASCII16 cart is one
     * rd_rec.  The cap is a NASA bound, not a size limit: MegaROMs and disks
     * that were split still read in full. */
    OpenFile *of = &g_open_files[(int)fd];
    int nrec = (of->used && of->nrec > 0) ? (int)of->nrec : 4096;
    if (nrec > 4096) nrec = 4096;

    for (int r = 0; r < nrec && total_read < cap; r++) {
        ID rec = opn_rec(fd, (W)r, F_READ);
        if (rec < 0) break;

        W got = 0;
        W want = (W)(cap - total_read);
        ER err = rd_rec(rec, (char *)buf + total_read, want, &got);
        (void)cls_rec(rec);

        if (err != 0) break;
        if (got <= 0) continue; /* B-right/V RT_LINK records have size 0; keep scanning */
        total_read += (size_t)got;
    }
    (void)cls_fil(fd);

    if (out_bytes != NULL) *out_bytes = total_read;
    return total_read > 0 ? 0 : -1;
}

int vfs_read_tad_record(const char *path, void *buf, size_t cap, size_t *out_bytes,
                        int *link_fids, int max_links, int *out_nlinks)
{
    (void)vfs_init();
    if (path == NULL || buf == NULL || cap == 0) return -1;
    if (out_bytes) *out_bytes = 0;
    if (out_nlinks) *out_nlinks = 0;

    char norm_path[VFS_MAX_PATH];
    vfs_normalize_path(path, norm_path, sizeof(norm_path));

    ID fd = opn_fil(norm_path, F_READ);
    if (fd < 0 && norm_path[0] == '/' && strncmp(norm_path, "/SYS/", 5) == 0) {
        fd = opn_fil(norm_path + 5, F_READ);
    }
    if (fd < 0) return -1;

    OpenFile *of = &g_open_files[(int)fd];
    int nrec = (of->used && of->nrec > 0) ? (int)of->nrec : 0;
    int has_tad = 0;
    int nlinks = 0;

    for (int r = 0; r < nrec && r < REC_IDX_LEVEL0_MAX; r++) {
        if (fil_rec_is_link(fd, (W)r)) {
            FID lfid = FID_INVALID;
            char lname[64];
            lname[0] = '\0';
            if (fil_get_rec_link_info(fd, (W)r, &lfid, lname, sizeof(lname), NULL) == 0) {
                if (link_fids && nlinks < max_links) {
                    link_fids[nlinks] = (int)lfid;
                }
                nlinks++;
            }
        } else if (of->ridx[r].type == (UH)RT_TADDATA) {
            has_tad = 1;
        }
    }

    size_t total_read = 0;
    for (int r = 0; r < nrec && r < REC_IDX_LEVEL0_MAX && total_read < cap; r++) {
        if (fil_rec_is_link(fd, (W)r)) continue;
        if (has_tad && of->ridx[r].type != (UH)RT_TADDATA) continue;

        ID rec = opn_rec(fd, (W)r, F_READ);
        if (rec < 0) continue;

        W got = 0;
        W want = (W)(cap - total_read);
        ER err = rd_rec(rec, (char *)buf + total_read, want, &got);
        (void)cls_rec(rec);

        if (err == 0 && got > 0) {
            total_read += (size_t)got;
        }
    }
    (void)cls_fil(fd);

    if (out_bytes) *out_bytes = total_read;
    if (out_nlinks) *out_nlinks = nlinks;
    return total_read > 0 ? 0 : -1;
}

/*
 * The text reader: the same bytes, then a terminator so a caller can print what
 * it read.  The terminator costs one byte of the caller's buffer, which is why
 * the capacity handed down is max_bytes - 1 -- a body that fills the buffer
 * completely is truncated by that one byte, so a binary body must come through
 * vfs_read_blob() instead, which has no such reservation.
 */
int vfs_read_file(const char *path, char *buf, size_t max_bytes, size_t *out_bytes)
{
    if (buf == NULL || max_bytes == 0) return -1;

    size_t total_read = 0;
    int rc = vfs_read_blob(path, buf, max_bytes - 1, &total_read);
    buf[total_read] = '\0';
    if (out_bytes != NULL) *out_bytes = total_read;
    return rc;
}

int vfs_write_file(const char *path, const char *buf, size_t bytes)
{
    (void)vfs_init();
    if (path == NULL) return -1;

    (void)del_fil(path);

    ID fd = cre_fil(path, F_WRITE);
    if (fd < 0) return -1;

    if (bytes > 0 && buf != NULL) {
        (void)ins_rec(fd, 0, buf, (W)bytes);
    } else {
        (void)ins_rec(fd, 0, "", 0);
    }
    (void)cls_fil(fd);
    return 0;
}

static const char *vfs_base_name(const char *path)
{
    const char *base = path;
    const char *p;
    if (path == NULL) return "";
    for (p = path; *p != '\0'; p++) {
        if (*p == '/') base = p + 1;
    }
    return base;
}

static void vfs_parent_of(const char *path, char *dst, size_t cap)
{
    const char *slash = NULL;
    const char *p;
    size_t n;
    if (dst == NULL || cap < 2) return;
    dst[0] = '\0';
    if (path == NULL) return;
    for (p = path; *p != '\0'; p++) {
        if (*p == '/') slash = p;
    }
    if (slash == NULL || slash == path) {
        dst[0] = '/';
        dst[1] = '\0';
        return;
    }
    n = (size_t)(slash - path);
    if (n >= cap) n = cap - 1;
    memcpy(dst, path, n);
    dst[n] = '\0';
}

static void vfs_set_base_name(OpenFile *of, const char *base)
{
    unsigned int i;
    if (of == NULL || base == NULL) return;
    memset(of->hdr.name, 0, sizeof(of->hdr.name));
    for (i = 0; base[i] != '\0' && i + 1u < sizeof(of->hdr.name); i++) {
        of->hdr.name[i] = (UB)base[i];
    }
    of->dirty = 1;
    if (of->vol != NULL) vol_hash_set(of->vol, of->fid, vol_name_hash(base));
}

/* 1 when this directory already links a child with this basename. */
static int vfs_dir_has_name(ID fd, const char *base)
{
    OpenFile *of;
    unsigned int i;
    if (fd < 0 || base == NULL || base[0] == '\0') return 0;
    of = &g_open_files[(int)fd];
    if (!of->used) return 0;
    for (i = 0; i < of->nrec && i < REC_IDX_LEVEL0_MAX; i++) {
        FID link_fid = FID_INVALID;
        char name[64];
        if (!fil_rec_is_link(fd, (W)i)) continue;
        name[0] = '\0';
        if (fil_get_rec_link_info(fd, (W)i, &link_fid, name, sizeof(name), NULL) != 0) continue;
        if (strcmp(name, base) == 0) return 1;
    }
    return 0;
}

static int vfs_link_child(const char *path, FID child)
{
    char parent[VFS_MAX_PATH];
    const char *base;
    unsigned int nlen;
    unsigned char payload[16 + 40];
    ID fd;
    OpenFile *of;
    Volume *vol;
    int idx;
    int bright;

    base = vfs_base_name(path);
    nlen = 0;
    while (base[nlen] != '\0' && nlen < 39u) nlen++;
    if (nlen == 0 || child == FID_INVALID) return -1;

    vfs_parent_of(path, parent, sizeof(parent));
    fd = opn_fil(parent, F_WRITE);
    if (fd < 0 && parent[0] == '/' && strcmp(parent, "/SYS") == 0) {
        fd = opn_fil("SYS", F_WRITE);
    }
    if (fd < 0) return -1;
    if (vfs_dir_has_name(fd, base)) {
        cls_fil(fd);
        return 0;
    }

    of = &g_open_files[(int)fd];
    if (of->nrec >= REC_IDX_LEVEL0_MAX) {
        cls_fil(fd);
        return -1;
    }
    memset(payload, 0, sizeof(payload));
    payload[0] = (unsigned char)(child >> 24);
    payload[1] = (unsigned char)(child >> 16);
    payload[2] = (unsigned char)(child >> 8);
    payload[3] = (unsigned char)child;
    payload[14] = (unsigned char)(nlen >> 8);
    payload[15] = (unsigned char)nlen;
    memcpy(payload + 16, base, nlen);

    idx = (int)of->nrec;
    bright = (of->vol != NULL && vol_fs_type(of->vol) == FS_TYPE_BRIGHTV);
    if (ins_rec(fd, (W)idx, payload, (W)(16 + nlen)) != 0) {
        cls_fil(fd);
        return -1;
    }
    fil_set_rec_type(fd, (W)idx, (UH)RT_LINK);
    if (bright) {
        of->ridx[idx].kind = 0x8000;
        of->ridx[idx].size = 0;
        of->ridx[idx].offset = (UW)child;
        of->dirty = 1;
    }
    vol = of->vol;
    cls_fil(fd);
    if (vol != NULL) vol_sync(vol);
    return 0;
}

static int vfs_put_body(ID fd, const char *buf, size_t bytes)
{
    OpenFile *of = &g_open_files[(int)fd];
    if (!of->used) return -1;
    if (of->nrec > 0) {
        if (del_rec(fd, 0) != 0) return -1;
    }
    if (bytes > 0 && buf != NULL) {
        if (ins_rec(fd, 0, buf, (W)bytes) != 0) return -1;
    } else if (ins_rec(fd, 0, "", 0) != 0) {
        return -1;
    }
    fil_set_rec_type(fd, 0, (UH)RT_DATABOX);
    return 0;
}

int vfs_store_file(const char *path, const char *buf, size_t bytes)
{
    const char *base;
    ID fd;
    FID child;
    Volume *vol;
    int linked;

    (void)vfs_init();
    if (path == NULL || path[0] == '\0') return -1;
    base = vfs_base_name(path);
    if (base[0] == '\0') return -1;

    fd = opn_fil(path, F_WRITE);
    if (fd >= 0) {
        child = g_open_files[(int)fd].fid;
        vol = g_open_files[(int)fd].vol;
        if (vfs_put_body(fd, buf, bytes) != 0) {
            cls_fil(fd);
            return -1;
        }
        cls_fil(fd);
        linked = vfs_link_child(path, child);
        if (vol != NULL) vol_sync(vol);
        return linked;
    }

    fd = cre_fil(path, F_WRITE);
    if (fd < 0) return -1;
    vfs_set_base_name(&g_open_files[(int)fd], base);
    if (vfs_put_body(fd, buf, bytes) != 0) {
        cls_fil(fd);
        return -1;
    }
    child = g_open_files[(int)fd].fid;
    vol = g_open_files[(int)fd].vol;
    cls_fil(fd);
    linked = vfs_link_child(path, child);
    if (vol != NULL) vol_sync(vol);
    return linked;
}

int vfs_exists(const char *path)
{
    (void)vfs_init();
    if (path == NULL || path[0] == '\0') return 0;
    if (strcmp(path, "/") == 0) return 1;

    char norm_path[VFS_MAX_PATH];
    vfs_normalize_path(path, norm_path, sizeof(norm_path));

    /* Check if it is a mounted volume, e.g. /SYS or /ANDERS */
    if (norm_path[0] == '/' && strchr(norm_path + 1, '/') == NULL) {
        int mcount = vol_mounted_count();
        for (int i = 0; i < mcount; i++) {
            Volume *v = vol_get_mounted((UW)i);
            if (v != NULL) {
                const char *lbl = vol_name(v);
                if (lbl != NULL && strcmp(norm_path + 1, lbl) == 0) return 1;
            }
        }
    }

    /* Check if regular file / record exists */
    ID fd = opn_fil(norm_path, F_READ);
    if (fd >= 0) {
        (void)cls_fil(fd);
        return 1;
    }
    return 0;
}


int vfs_delete(const char *path)
{
    (void)vfs_init();
    if (path == NULL) return -1;
    return (del_fil(path) == 0) ? 0 : -1;
}

int vfs_copy(const char *src, const char *dst)
{
    (void)vfs_init();
    if (src == NULL || dst == NULL) return -1;

    char chunk[4096];
    size_t got = 0;
    /* A copy moves bytes, not text: the blob reader is the one that cannot
     * lose the last byte of the body to a terminator. */
    if (vfs_read_blob(src, chunk, sizeof(chunk), &got) != 0) return -1;
    return vfs_write_file(dst, chunk, got);
}
