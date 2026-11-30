#include <stddef.h>
#include <stdint.h>

#include <btron/libc_shim.h>              /* BTRON_HOSTED, FILE, struct stat, the decls */

#if !BTRON_HOSTED

#include <btron/basic.h>
#include <btron/types.h>
#include <btron/error.h>
#include <btron/file.h>
#include <fs/fs_internal.h>
#include <fs/fs_types.h>
#include <fs/vol_api.h>

#define FS_STDIO_SLOTS   8               /* simultaneously open FILEs */
#define FS_STDIO_CHUNK   8192u           /* staged bytes per written record */

typedef struct {
    int      used;
    int      writable;
    ID       fd;                         /* opn_fil/cre_fil slot */
    ID       rec;                        /* cached opn_rec slot, -1 when closed */
    W        rec_idx;                    /* record `rec` refers to */
    UW       rec_left;                   /* bytes still readable in `rec` */
    UW       pos;                        /* byte cursor, from body start */
    UW       size;                       /* body length at open */
    UW       raw_pos;                    /* record-stream byte cursor (buffered reads) */
    UW       rbuf_pos;                   /* read cursor within buf */
    UW       rbuf_len;                   /* valid bytes in buf */
    UW       wpos;                       /* bytes committed to records */
    UW       wrec;                       /* next record index to append at */
    UW       staged;                     /* bytes sitting in buf */
    UW       cap;                        /* sizeof buf */
    unsigned char *buf;
} FsStdio;

static FsStdio s_files[FS_STDIO_SLOTS];

static FsStdio *slot_take(void)
{
    int i;
    for (i = 0; i < FS_STDIO_SLOTS; i++) {
        if (!s_files[i].used) return &s_files[i];
    }
    return 0;
}

static void slot_release(FsStdio *f)
{
    if (!f) return;
    if (f->rec >= 0) { (void)cls_rec(f->rec); }
    Ifree(f->buf);
    memset(f, 0, sizeof *f);
    f->fd  = -1;
    f->rec = -1;
}

/* Close the cached record handle; the file handle stays open. */
static void rec_drop(FsStdio *f)
{
    if (f->rec >= 0) {
        (void)cls_rec(f->rec);
        f->rec = -1;
        f->rec_left = 0u;
    }
}

static int flush_record(FsStdio *f)
{
    ER er;
    if (f->staged == 0u) return 1;
    er = ins_rec(f->fd, (W)f->wrec, f->buf, (W)f->staged);
    if (er != E_OK) return 0;
    f->wpos   = f->wpos + f->staged;
    f->wrec   = f->wrec + 1u;
    f->staged = 0u;
    return 1;
}

int stat(const char *path, struct stat *st)
{
    ID fd;
    OpenFile *of;
    if (path == 0 || st == 0) return -1;
    memset(st, 0, sizeof *st);
    fd = opn_fil(path, F_READ);
    if (fd < 0 && path[0] != '/') {
        char syspath[128];
        snprintf(syspath, sizeof(syspath), "/SYS/%s", path);
        fd = opn_fil(syspath, F_READ);
    }
    if (fd < 0) {
        const char *base = strrchr(path, '/');
        if (base && *(base + 1)) {
            char syspath[128];
            snprintf(syspath, sizeof(syspath), "/SYS/%s", base + 1);
            fd = opn_fil(syspath, F_READ);
        }
    }
    if (fd < 0) return -1;
    of = &g_open_files[(int)fd];
    st->st_size  = (long long)of->hdr.total_size;
    st->st_mode  = S_IFREG;
    {
        unsigned int i;
        for (i = 0; i < of->nrec; i++) {
            if (fil_rec_is_link(fd, (W)i)) {
                st->st_mode = S_IFDIR;
                break;
            }
        }
    }
    st->st_mtime = (long long)of->hdr.mtime;
    (void)cls_fil(fd);
    return 0;
}

FILE *fopen(const char *path, const char *mode)
{
    FsStdio *f;
    ID fd;
    int wr = 0;
    if (path == 0 || mode == 0) return 0;
    if (mode[0] == 'w') wr = 1;
    else if (mode[0] != 'r') return 0;
    if (mode[1] != 0 && (mode[1] != 'b' || mode[2] != 0)) return 0;

    f = slot_take();
    if (!f) return 0;
    memset(f, 0, sizeof *f);
    f->used     = 1;
    f->fd       = -1;
    f->rec      = -1;
    f->rec_idx  = -1;
    f->writable = wr;
    f->cap      = FS_STDIO_CHUNK;
    f->buf = (unsigned char *)Imalloc(f->cap);
    if (!f->buf) { f->used = 0; return 0; }

    if (wr) {

        (void)del_fil(path);
        fd = cre_fil(path, F_WRITE);
    } else {
        fd = opn_fil(path, F_READ);
        if (fd < 0 && path[0] != '/') {
            char syspath[128];
            snprintf(syspath, sizeof(syspath), "/SYS/%s", path);
            fd = opn_fil(syspath, F_READ);
        }
        if (fd < 0) {
            const char *base = strrchr(path, '/');
            if (base && *(base + 1)) {
                char syspath[128];
                snprintf(syspath, sizeof(syspath), "/SYS/%s", base + 1);
                fd = opn_fil(syspath, F_READ);
            }
        }
    }
    if (fd < 0) { Ifree(f->buf); f->used = 0; return 0; }
    f->fd   = fd;
    f->size = (UW)g_open_files[(int)fd].hdr.total_size;
    return (FILE *)f;
}

static int seek_to(FsStdio *f, UW at)
{
    OpenFile *of;
    UW rec_start = 0u;
    UW r;
    of = &g_open_files[(int)f->fd];
    for (r = 0; r < of->nrec; r++) {
        UW rsz = of->ridx[r].size;
        if (at >= rec_start && at - rec_start < rsz) {
            if (f->rec < 0 || f->rec_idx != (W)r) {
                rec_drop(f);
                f->rec = opn_rec(f->fd, (W)r, F_READ);
                f->rec_idx = (W)r;
                if (f->rec < 0) return -1;
            }
            if (at != rec_start) {
                if (pos_rec(f->rec, (W)(at - rec_start), REC_POS_SET) != E_OK) return -1;
            }
            f->rec_left = rsz - (at - rec_start);
            return 0;
        }
        rec_start += rsz;
    }
    return -1;                       /* offset at or past the last record */
}

static UW read_raw(FsStdio *f, unsigned char *dst, UW want)
{
    UW got = 0u;
    while (got < want && f->raw_pos < f->size) {
        UW need = want - got;
        ER er;
        W read_back = 0;
        if (f->rec_left == 0u) {
            if (seek_to(f, f->raw_pos) != 0) break;
            continue;
        }
        if (need > f->rec_left) need = f->rec_left;
        er = rd_rec(f->rec, dst + got, (W)need, &read_back);
        if (er != E_OK || read_back <= 0) break;
        got         += (UW)read_back;
        f->raw_pos  += (UW)read_back;
        f->rec_left -= (UW)read_back;
    }
    rec_drop(f);
    return got;
}

size_t fread(void *ptr, size_t size, size_t count, FILE *stream)
{
    FsStdio *f = (FsStdio *)stream;
    unsigned char *dst = (unsigned char *)ptr;
    UW want, got = 0u;
    UW sz;

    if (!stream || size == 0 || count == 0) return 0;
    sz = (UW)size;
    if (sz == 0u) return 0;
    want = sz * (UW)count;
    if (want / sz != (UW)count) return 0;          /* 32-bit product wrapped */
    if (f->writable) return 0;

    /* 1. Drain buffered read bytes first */
    if (f->rbuf_pos < f->rbuf_len) {
        UW avail = f->rbuf_len - f->rbuf_pos;
        UW take = (want < avail) ? want : avail;
        memcpy(dst, f->buf + f->rbuf_pos, take);
        f->rbuf_pos += take;
        f->pos      += take;
        got         += take;
    }

    /* 2. Read remaining bytes from record stream */
    if (got < want && f->pos < f->size) {
        UW rem = want - got;
        if (rem >= f->cap) {
            UW n = read_raw(f, dst + got, rem);
            f->pos += n;
            got    += n;
        } else {
            f->rbuf_len = read_raw(f, f->buf, f->cap);
            f->rbuf_pos = 0u;
            if (f->rbuf_len > 0u) {
                UW take = (rem < f->rbuf_len) ? rem : f->rbuf_len;
                memcpy(dst + got, f->buf, take);
                f->rbuf_pos = take;
                f->pos     += take;
                got        += take;
            }
        }
    }

    return (size_t)(got / sz);
}

size_t fwrite(const void *ptr, size_t size, size_t count, FILE *stream)
{
    FsStdio *f = (FsStdio *)stream;
    const unsigned char *src = (const unsigned char *)ptr;
    UW want, done = 0u;
    UW sz;

    if (!stream || size == 0 || count == 0) return 0;
    sz = (UW)size;
    if (sz == 0u) return 0;
    want = sz * (UW)count;
    if (want / sz != (UW)count) return 0;          /* 32-bit product wrapped */
    if (!f->writable) return 0;
    if (f->pos != f->wpos + f->staged) return 0;   /* not a sequential append */

    while (done < want) {
        UW room = f->cap - f->staged;
        UW take = want - done;
        UW k;
        if (take > room) take = room;
        for (k = 0; k < take; k++) f->buf[f->staged + k] = src[done + k];
        f->staged += take;
        done      += take;
        if (f->staged >= f->cap && !flush_record(f)) break;
    }
    f->pos = f->wpos + f->staged;
    return (size_t)(done / sz);
}

int fclose(FILE *stream)
{
    FsStdio *f = (FsStdio *)stream;
    int rc = 0;
    if (!f) return -1;
    if (f->writable) {
        if (f->staged > 0u) {
            if (!flush_record(f)) rc = -1;
        } else if (f->wrec == 0u) {
            /* An empty "wb" file still needs one record to exist at all. */
            if (ins_rec(f->fd, 0, "", 0) != E_OK) rc = -1;
        }
        if (rc == 0) {
            OpenFile *of = &g_open_files[(int)f->fd];
            if (of_vol(of)) vol_sync(of_vol(of));
        }
    }
    if (f->fd >= 0) { if (cls_fil(f->fd) != E_OK) rc = -1; }
    slot_release(f);
    return rc;
}

int fseek(FILE *stream, long offset, int whence)
{
    FsStdio *f = (FsStdio *)stream;
    if (!f) return -1;
    long target = 0;
    if (whence == 0 /* SEEK_SET */) target = offset;
    else if (whence == 1 /* SEEK_CUR */) target = (long)f->pos + offset;
    else if (whence == 2 /* SEEK_END */) target = (long)f->size + offset;
    else return -1;
    if (target < 0) return -1;
    f->pos      = (UW)target;
    f->raw_pos  = (UW)target;
    f->rbuf_pos = 0u;
    f->rbuf_len = 0u;
    f->rec_left = 0u;
    rec_drop(f);
    return 0;
}

long ftell(FILE *stream)
{
    FsStdio *f = (FsStdio *)stream;
    if (!f) return -1;
    return (long)f->pos;
}

char *fgets(char *s, int size, FILE *stream)
{
    FsStdio *f = (FsStdio *)stream;
    if (!s || size <= 1 || !f || f->writable) return NULL;
    int idx = 0;
    while (idx < size - 1) {
        if (f->rbuf_pos >= f->rbuf_len) {
            if (f->raw_pos >= f->size) {
                if (idx == 0) return NULL;
                break;
            }
            f->rbuf_len = read_raw(f, f->buf, f->cap);
            f->rbuf_pos = 0u;
            if (f->rbuf_len == 0u) {
                if (idx == 0) return NULL;
                break;
            }
        }
        char ch = (char)f->buf[f->rbuf_pos++];
        f->pos++;
        s[idx++] = ch;
        if (ch == '\n') break;
    }
    s[idx] = '\0';
    return s;
}

#endif /* !BTRON_HOSTED */
