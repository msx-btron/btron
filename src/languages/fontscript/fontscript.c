/*
 * B-System BTRON3 — fontscript.c
 * FontScript page picture. P-Script is the name on the title.
 * ps_forth.c lowers the page. This file strokes the path and draws show.
 * One bitmap face. Bold and italic follow the font name.
 */
#include <btron/fontscript.h>
#include <btron/ps_forth.h>
#include <btron/forth_vm.h>
#include <btron/schrift.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define FS_W 612
#define FS_H 792
#define FS_SEG 192
#define FS_FLAT 512

enum { FS_MOVE = 1, FS_LINE = 2, FS_CURVE = 3, FS_CLOSE = 4 };

typedef struct FsSeg {
    uint8_t op;
    float x, y, c1x, c1y, c2x, c2y;
} FsSeg;

typedef struct FsPage {
    uint8_t *px;
    int w, h;
    FsSeg seg[FS_SEG];
    int nseg;
    float subx, suby;
    int have_sub;
    int ink;
    int written;
    int pngs;
    char png[512];
} FsPage;

static void fs_fail(char *err, size_t errn, const char *msg) {
    if (err && errn) snprintf(err, errn, "%s", msg);
}

static int fs_py(const FsPage *p, float y) {
    int v = p->h - 1 - (int)(y + 0.5f);
    return v;
}

static void fs_plot(FsPage *p, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t *px;
    if (x < 0 || y < 0 || x >= p->w || y >= p->h) return;
    px = p->px + ((size_t)y * (size_t)p->w + (size_t)x) * 4u;
    if (px[0] != r || px[1] != g || px[2] != b) p->ink++;
    px[0] = r;
    px[1] = g;
    px[2] = b;
    px[3] = 255;
}

/* Coverage over the page. a is 0..255. Ink counts a pixel that leaves white. */
static void fs_blend(FsPage *p, int x, int y, int r, int g, int b, int a) {
    uint8_t *px;
    int dr, dg, db;
    if (a <= 0 || x < 0 || y < 0 || x >= p->w || y >= p->h) return;
    if (a > 255) a = 255;
    px = p->px + ((size_t)y * (size_t)p->w + (size_t)x) * 4u;
    dr = (r * a + (int)px[0] * (255 - a) + 127) / 255;
    dg = (g * a + (int)px[1] * (255 - a) + 127) / 255;
    db = (b * a + (int)px[2] * (255 - a) + 127) / 255;
    if ((px[0] == 255 && px[1] == 255 && px[2] == 255) &&
        (dr != 255 || dg != 255 || db != 255)) p->ink++;
    px[0] = (uint8_t)dr;
    px[1] = (uint8_t)dg;
    px[2] = (uint8_t)db;
    px[3] = 255;
}

static uint8_t fs_byte(float c) {
    if (c < 0.0f) c = 0.0f;
    if (c > 1.0f) c = 1.0f;
    return (uint8_t)(c * 255.0f + 0.5f);
}

static void fs_clear_path(FsPage *p) {
    p->nseg = 0;
    p->have_sub = 0;
}

static void fs_push(FsPage *p, uint8_t op, float x, float y, float c1x, float c1y, float c2x, float c2y) {
    FsSeg *s;
    if (p->nseg >= FS_SEG) return;
    s = &p->seg[p->nseg++];
    s->op = op;
    s->x = x;
    s->y = y;
    s->c1x = c1x;
    s->c1y = c1y;
    s->c2x = c2x;
    s->c2y = c2y;
}

static void fs_moveto(void *ud, float x, float y) {
    FsPage *p = (FsPage *)ud;
    p->subx = x;
    p->suby = y;
    p->have_sub = 1;
    fs_push(p, FS_MOVE, x, y, 0, 0, 0, 0);
}

static void fs_lineto(void *ud, float x, float y) {
    fs_push((FsPage *)ud, FS_LINE, x, y, 0, 0, 0, 0);
}

static void fs_curveto(void *ud, float x1, float y1, float x2, float y2, float x3, float y3) {
    fs_push((FsPage *)ud, FS_CURVE, x3, y3, x1, y1, x2, y2);
}

static void fs_closepath(void *ud) {
    FsPage *p = (FsPage *)ud;
    if (!p->have_sub) return;
    fs_push(p, FS_CLOSE, p->subx, p->suby, 0, 0, 0, 0);
}

static void fs_flatten(const FsPage *p, float *xy, int *n, int cap) {
    int i;
    float cx = 0, cy = 0;
    int have = 0;
    *n = 0;
    for (i = 0; i < p->nseg && *n + 8 < cap; i++) {
        const FsSeg *s = &p->seg[i];
        if (s->op == FS_MOVE) {
            cx = s->x;
            cy = s->y;
            have = 1;
            xy[(*n) * 2] = cx;
            xy[(*n) * 2 + 1] = cy;
            (*n)++;
        } else if (s->op == FS_LINE || s->op == FS_CLOSE) {
            if (!have) continue;
            cx = s->x;
            cy = s->y;
            xy[(*n) * 2] = cx;
            xy[(*n) * 2 + 1] = cy;
            (*n)++;
        } else if (s->op == FS_CURVE && have) {
            int k;
            float x0 = cx, y0 = cy;
            for (k = 1; k <= 8 && *n < cap; k++) {
                float t = (float)k / 8.0f;
                float u = 1.0f - t;
                float x = u * u * u * x0 + 3 * u * u * t * s->c1x + 3 * u * t * t * s->c2x + t * t * t * s->x;
                float y = u * u * u * y0 + 3 * u * u * t * s->c1y + 3 * u * t * t * s->c2y + t * t * t * s->y;
                xy[(*n) * 2] = x;
                xy[(*n) * 2 + 1] = y;
                (*n)++;
                cx = x;
                cy = y;
            }
        }
    }
}

static float fs_seg_dist(float px, float py, float x0, float y0, float x1, float y1) {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len2 = dx * dx + dy * dy;
    float t;
    if (len2 < 1.0e-8f) {
        dx = px - x0;
        dy = py - y0;
        return sqrtf(dx * dx + dy * dy);
    }
    t = ((px - x0) * dx + (py - y0) * dy) / len2;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    dx = px - (x0 + t * dx);
    dy = py - (y0 + t * dy);
    return sqrtf(dx * dx + dy * dy);
}

/* Butt-capped stroke. One point is one pixel at 72 dpi, the PostScript default. */
static void fs_stroke_seg(FsPage *p, float x0, float y0, float x1, float y1, float hw,
                          uint8_t r, uint8_t g, uint8_t b) {
    float pad = hw + 1.0f;
    int minx = (int)((x0 < x1 ? x0 : x1) - pad);
    int maxx = (int)((x0 > x1 ? x0 : x1) + pad) + 1;
    int miny = (int)((y0 < y1 ? y0 : y1) - pad);
    int maxy = (int)((y0 > y1 ? y0 : y1) + pad) + 1;
    int x, y;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= p->w) maxx = p->w - 1;
    if (maxy >= p->h) maxy = p->h - 1;
    for (y = miny; y <= maxy; y++) {
        int row = p->h - 1 - y;
        for (x = minx; x <= maxx; x++) {
            float d = fs_seg_dist((float)x, (float)y, x0, y0, x1, y1);
            float cov = hw + 0.5f - d;
            int a;
            if (cov <= 0.0f) continue;
            if (cov > 1.0f) cov = 1.0f;
            a = (int)(cov * 255.0f + 0.5f);
            fs_blend(p, x, row, r, g, b, a);
        }
    }
}

static void fs_stroke(void *ud, float r, float g, float b, float width) {
    FsPage *p = (FsPage *)ud;
    uint8_t rr = fs_byte(r), gg = fs_byte(g), bb = fs_byte(b);
    float hw = width * 0.5f;
    float cx = 0, cy = 0;
    int have = 0;
    int i;
    if (hw < 0.2f) hw = 0.2f;
    for (i = 0; i < p->nseg; i++) {
        const FsSeg *s = &p->seg[i];
        if (s->op == FS_MOVE) {
            cx = s->x;
            cy = s->y;
            have = 1;
        } else if ((s->op == FS_LINE || s->op == FS_CLOSE) && have) {
            fs_stroke_seg(p, cx, cy, s->x, s->y, hw, rr, gg, bb);
            cx = s->x;
            cy = s->y;
        } else if (s->op == FS_CURVE && have) {
            int k;
            float x0 = cx, y0 = cy, px = cx, py = cy;
            for (k = 1; k <= 16; k++) {
                float t = (float)k / 16.0f;
                float u = 1.0f - t;
                float x = u * u * u * x0 + 3 * u * u * t * s->c1x + 3 * u * t * t * s->c2x + t * t * t * s->x;
                float y = u * u * u * y0 + 3 * u * u * t * s->c1y + 3 * u * t * t * s->c2y + t * t * t * s->y;
                fs_stroke_seg(p, px, py, x, y, hw, rr, gg, bb);
                px = x;
                py = y;
            }
            cx = s->x;
            cy = s->y;
        }
    }
    fs_clear_path(p);
}

static void fs_fill(void *ud, float r, float g, float b, int eofill) {
    FsPage *p = (FsPage *)ud;
    float xy[FS_FLAT * 2];
    int n = 0;
    int y, i, a;
    uint8_t rr = fs_byte(r), gg = fs_byte(g), bb = fs_byte(b);
    (void)eofill;
    fs_flatten(p, xy, &n, FS_FLAT);
    if (n >= 3) {
        for (y = 0; y < p->h; y++) {
            float scan = (float)(p->h - 1 - y) + 0.5f;
            float xs[64];
            int nx = 0;
            for (i = 0; i < n - 1 && nx < 64; i++) {
                float y0 = xy[i * 2 + 1], y1 = xy[(i + 1) * 2 + 1];
                float x0 = xy[i * 2], x1 = xy[(i + 1) * 2];
                if ((y0 <= scan && y1 > scan) || (y1 <= scan && y0 > scan)) {
                    float t = (scan - y0) / (y1 - y0);
                    xs[nx++] = x0 + t * (x1 - x0);
                }
            }
            for (a = 1; a < nx; a++) {
                float v = xs[a];
                int b2 = a;
                while (b2 > 0 && xs[b2 - 1] > v) {
                    xs[b2] = xs[b2 - 1];
                    b2--;
                }
                xs[b2] = v;
            }
            for (a = 0; a + 1 < nx; a += 2) {
                int x0 = (int)xs[a];
                int x1 = (int)xs[a + 1];
                int x;
                if (x0 < 0) x0 = 0;
                if (x1 >= p->w) x1 = p->w - 1;
                for (x = x0; x <= x1; x++) fs_plot(p, x, y, rr, gg, bb);
            }
        }
    }
    fs_clear_path(p);
}

typedef struct FsFace {
    char name[40];
    SFT_Font *font;
    uint8_t *bytes;
} FsFace;

static FsFace g_faces[8];
static int g_nfaces;
static uint8_t g_glyph[16384];

static void fs_faces_free(void) {
    int i;
    for (i = 0; i < g_nfaces; i++) {
        sft_freefont(g_faces[i].font);
        free(g_faces[i].bytes);
        g_faces[i].font = NULL;
        g_faces[i].bytes = NULL;
        g_faces[i].name[0] = '\0';
    }
    g_nfaces = 0;
}

/* PostScript names in the samples are the file names in assets/ttf/. */
static SFT_Font *fs_face(const char *name) {
    char path[160];
    FILE *f;
    long sz;
    uint8_t *bytes;
    SFT_Font *font;
    int i;
    if (!name || !name[0]) name = "Palatino";
    for (i = 0; i < g_nfaces; i++) {
        if (strcmp(g_faces[i].name, name) == 0) return g_faces[i].font;
    }
    if (g_nfaces >= 8) return NULL;
    snprintf(path, sizeof(path), "assets/ttf/%s.ttf", name);
    f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    sz = ftell(f);
    if (sz < 12 || sz > 2 * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    bytes = (uint8_t *)malloc((size_t)sz);
    if (!bytes || fread(bytes, 1, (size_t)sz, f) != (size_t)sz) {
        free(bytes);
        fclose(f);
        return NULL;
    }
    fclose(f);
    font = sft_loadmem(bytes, (size_t)sz);
    if (!font) {
        free(bytes);
        return NULL;
    }
    snprintf(g_faces[g_nfaces].name, sizeof(g_faces[g_nfaces].name), "%s", name);
    g_faces[g_nfaces].font = font;
    g_faces[g_nfaces].bytes = bytes;
    g_nfaces++;
    return font;
}

static float fs_stringwidth(void *ud, const char *str, int len, float size,
                            const char *font) {
    SFT_Font *face;
    SFT sft;
    float w;
    int i;
    (void)ud;
    if (!str || len <= 0) return 0.0f;
    if (size < 1.0f) size = 1.0f;
    if (size > 96.0f) size = 96.0f;
    face = fs_face(font);
    if (!face) return 0.0f;
    memset(&sft, 0, sizeof(sft));
    sft.font = face;
    sft.xScale = (double)size;
    sft.yScale = (double)size;
    sft.flags = SFT_DOWNWARD_Y;
    w = 0.0f;
    for (i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)str[i];
        SFT_Glyph glyph;
        SFT_GMetrics m;
        if (ch < 32 || ch > 126) ch = '?';
        if (sft_lookup(&sft, (SFT_UChar)ch, &glyph) < 0 ||
            sft_gmetrics(&sft, glyph, &m) < 0) {
            w += size * 0.5f;
            continue;
        }
        w += (float)m.advanceWidth;
    }
    return w;
}

static void fs_show(void *ud, const char *str, int len, float x, float y, float size,
                    const char *font, float r, float g, float b) {
    FsPage *p = (FsPage *)ud;
    SFT_Font *face;
    SFT sft;
    uint8_t rr, gg, bb;
    float pen;
    int i;
    if (!str || len <= 0) return;
    if (size < 1.0f) size = 1.0f;
    if (size > 96.0f) size = 96.0f;
    face = fs_face(font);
    if (!face) return;
    memset(&sft, 0, sizeof(sft));
    sft.font = face;
    sft.xScale = (double)size;
    sft.yScale = (double)size;
    sft.flags = SFT_DOWNWARD_Y;
    rr = fs_byte(r);
    gg = fs_byte(g);
    bb = fs_byte(b);
    pen = x;
    for (i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)str[i];
        SFT_Glyph glyph;
        SFT_GMetrics m;
        int left, top, row, col;
        if (ch < 32 || ch > 126) ch = '?';
        if (sft_lookup(&sft, (SFT_UChar)ch, &glyph) < 0) {
            pen += size * 0.5f;
            continue;
        }
        if (sft_gmetrics(&sft, glyph, &m) < 0) {
            pen += size * 0.5f;
            continue;
        }
        if (m.minWidth > 0 && m.minHeight > 0 &&
            m.minWidth * m.minHeight <= (int)sizeof(g_glyph)) {
            SFT_Image image;
            image.pixels = g_glyph;
            image.width = m.minWidth;
            image.height = m.minHeight;
            if (sft_render(&sft, glyph, image) == 0) {
                left = (int)(pen + m.leftSideBearing);
                top = fs_py(p, y) + m.yOffset;
                for (row = 0; row < m.minHeight; row++) {
                    const uint8_t *src = g_glyph + (size_t)row * (size_t)m.minWidth;
                    for (col = 0; col < m.minWidth; col++) {
                        if (src[col]) fs_blend(p, left + col, top + row, rr, gg, bb, src[col]);
                    }
                }
            }
        }
        pen += (float)m.advanceWidth;
    }
}

static uint32_t fs_crc(const uint8_t *tag, const uint8_t *data, size_t n) {
    uint32_t c = crc32(0, tag, 4);
    if (n) c = crc32(c, data, (uInt)n);
    return c;
}

static int fs_png(const char *path, const uint8_t *rgba, int w, int h) {
    size_t stride = (size_t)w * 4u + 1u;
    size_t raw_n = stride * (size_t)h;
    uint8_t *raw = (uint8_t *)malloc(raw_n);
    uLongf bound;
    uint8_t *comp;
    FILE *f;
    int y, x;
    uint8_t ihdr[13];
    uint8_t lenb[4], crcb[4];
    uint32_t c;
    if (!raw) return -1;
    for (y = 0; y < h; y++) {
        uint8_t *row = raw + (size_t)y * stride;
        row[0] = 0;
        for (x = 0; x < w; x++) {
            const uint8_t *s = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4u;
            row[1 + x * 4] = s[0];
            row[2 + x * 4] = s[1];
            row[3 + x * 4] = s[2];
            row[4 + x * 4] = s[3];
        }
    }
    bound = compressBound((uLong)raw_n);
    comp = (uint8_t *)malloc(bound);
    if (!comp) {
        free(raw);
        return -1;
    }
    if (compress2(comp, &bound, raw, (uLong)raw_n, 6) != Z_OK) {
        free(comp);
        free(raw);
        return -1;
    }
    free(raw);
    f = fopen(path, "wb");
    if (!f) {
        free(comp);
        return -1;
    }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    ihdr[0] = (uint8_t)(w >> 24); ihdr[1] = (uint8_t)(w >> 16);
    ihdr[2] = (uint8_t)(w >> 8); ihdr[3] = (uint8_t)w;
    ihdr[4] = (uint8_t)(h >> 24); ihdr[5] = (uint8_t)(h >> 16);
    ihdr[6] = (uint8_t)(h >> 8); ihdr[7] = (uint8_t)h;
    ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
    lenb[0] = 0; lenb[1] = 0; lenb[2] = 0; lenb[3] = 13;
    fwrite(lenb, 1, 4, f);
    fwrite("IHDR", 1, 4, f);
    fwrite(ihdr, 1, 13, f);
    c = fs_crc((const uint8_t *)"IHDR", ihdr, 13);
    crcb[0] = (uint8_t)(c >> 24); crcb[1] = (uint8_t)(c >> 16);
    crcb[2] = (uint8_t)(c >> 8); crcb[3] = (uint8_t)c;
    fwrite(crcb, 1, 4, f);
    lenb[0] = (uint8_t)(bound >> 24); lenb[1] = (uint8_t)(bound >> 16);
    lenb[2] = (uint8_t)(bound >> 8); lenb[3] = (uint8_t)bound;
    fwrite(lenb, 1, 4, f);
    fwrite("IDAT", 1, 4, f);
    fwrite(comp, 1, bound, f);
    c = fs_crc((const uint8_t *)"IDAT", comp, bound);
    crcb[0] = (uint8_t)(c >> 24); crcb[1] = (uint8_t)(c >> 16);
    crcb[2] = (uint8_t)(c >> 8); crcb[3] = (uint8_t)c;
    fwrite(crcb, 1, 4, f);
    lenb[0] = lenb[1] = lenb[2] = lenb[3] = 0;
    fwrite(lenb, 1, 4, f);
    fwrite("IEND", 1, 4, f);
    c = fs_crc((const uint8_t *)"IEND", NULL, 0);
    crcb[0] = (uint8_t)(c >> 24); crcb[1] = (uint8_t)(c >> 16);
    crcb[2] = (uint8_t)(c >> 8); crcb[3] = (uint8_t)c;
    fwrite(crcb, 1, 4, f);
    fclose(f);
    free(comp);
    return 0;
}

static void fs_page_name(const FsPage *p, int index, char *dst, size_t n) {
    const char *dot;
    size_t stem;
    if (index <= 1) {
        snprintf(dst, n, "%s", p->png);
        return;
    }
    dot = strrchr(p->png, '.');
    if (!dot || strchr(dot, '/')) {
        snprintf(dst, n, "%s_%d", p->png, index);
        return;
    }
    stem = (size_t)(dot - p->png);
    if (stem + 16 >= n) stem = n - 16;
    memcpy(dst, p->png, stem);
    snprintf(dst + stem, n - stem, "_%d%s", index, dot);
}

static void fs_white(FsPage *p) {
    size_t i, n = (size_t)p->w * (size_t)p->h;
    for (i = 0; i < n; i++) {
        p->px[i * 4] = 255;
        p->px[i * 4 + 1] = 255;
        p->px[i * 4 + 2] = 255;
        p->px[i * 4 + 3] = 255;
    }
    p->ink = 0;
    fs_clear_path(p);
}

static void fs_showpage(void *ud, int page) {
    FsPage *p = (FsPage *)ud;
    char path[512];
    (void)page;
    p->written++;
    if (p->ink > 40) {
        p->pngs++;
        fs_page_name(p, p->pngs, path, sizeof(path));
        if (fs_png(path, p->px, p->w, p->h) == 0) printf("fontscript %s ink %d\n", path, p->ink);
    } else {
        printf("fontscript blank page %d skipped\n", p->written);
    }
    fs_white(p);
}

static void fs_newpath(void *ud) {
    fs_clear_path((FsPage *)ud);
}

int fs_render_ps(const char *ps_path, const char *png_path, char *err, size_t errn) {
    FILE *f;
    long sz;
    char *src;
    FsPage page;
    ForthVM *vm;
    ForthVMDefaultBuffers *buf;
    PsForth *ps;
    ForthVMConfig cfg;
    PsForthSink sink;
    int rc;
    if (!ps_path || !png_path) {
        fs_fail(err, errn, "missing path");
        return -1;
    }
    fs_faces_free();
    f = fopen(ps_path, "rb");
    if (!f) {
        fs_fail(err, errn, "cannot open PostScript");
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        fs_fail(err, errn, "seek failed");
        return -1;
    }
    sz = ftell(f);
    if (sz < 0 || sz > 256 * 1024) {
        fclose(f);
        fs_fail(err, errn, "PostScript too large");
        return -1;
    }
    rewind(f);
    src = (char *)malloc((size_t)sz + 1u);
    vm = (ForthVM *)calloc(1, sizeof(*vm));
    buf = (ForthVMDefaultBuffers *)calloc(1, sizeof(*buf));
    ps = (PsForth *)calloc(1, sizeof(*ps));
    if (!src || !vm || !buf || !ps) {
        free(src);
        free(vm);
        free(buf);
        free(ps);
        fclose(f);
        fs_fail(err, errn, "out of memory");
        return -1;
    }
    if (fread(src, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f);
        free(src);
        free(vm);
        free(buf);
        free(ps);
        fs_fail(err, errn, "short read");
        return -1;
    }
    fclose(f);
    src[sz] = '\0';
    memset(&page, 0, sizeof(page));
    page.px = (uint8_t *)malloc((size_t)FS_W * (size_t)FS_H * 4u);
    if (!page.px) {
        free(src);
        free(vm);
        free(buf);
        free(ps);
        fs_fail(err, errn, "out of memory");
        return -1;
    }
    page.w = FS_W;
    page.h = FS_H;
    snprintf(page.png, sizeof(page.png), "%s", png_path);
    fs_white(&page);
    cfg = forth_vm_default_config(buf);
    memset(&sink, 0, sizeof(sink));
    sink.user_data = &page;
    sink.moveto = fs_moveto;
    sink.lineto = fs_lineto;
    sink.curveto = fs_curveto;
    sink.closepath = fs_closepath;
    sink.stroke = fs_stroke;
    sink.fill = fs_fill;
    sink.show = fs_show;
    sink.stringwidth = fs_stringwidth;
    sink.showpage = fs_showpage;
    sink.newpath = fs_newpath;
    if (ps_forth_init(ps, vm, &cfg, &sink) != 0) {
        fs_fail(err, errn, "ps_forth_init failed");
        rc = -1;
    } else if (ps_forth_compile(ps, src, (size_t)sz) != 0) {
        fs_fail(err, errn, ps->err[0] ? ps->err : "compile failed");
        rc = -1;
    } else {
        rc = page.pngs;
        if (rc < 1) fs_fail(err, errn, "no showpage");
    }
    free(page.px);
    free(src);
    free(vm);
    free(buf);
    free(ps);
    fs_faces_free();
    return rc < 1 ? -1 : rc;
}
