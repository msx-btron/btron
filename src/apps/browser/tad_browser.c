/*
 * B-System (BTRON 3.20) Native TAD Document Browser (tad_browser.c)
 * Cleanroom implementation conforming to BTRON3 SPEC 3.20 & NASA JPL Scope.
 */

#include <btron/tad_browser.h>
#include <btron/troncode.h>
#include <btron/event.h>
#include <btron/error.h>

#include <btron/libc_shim.h>
#include "../clu/vfs.h"

__attribute__((weak)) int vfs_read_blob(const char *path, void *buf, size_t cap, size_t *out_bytes) {
    (void)path; (void)buf; (void)cap; (void)out_bytes;
    return -1;
}
__attribute__((weak)) int vfs_read_tad_record(const char *path, void *buf, size_t cap, size_t *out_bytes,
                                              int *link_fids, int max_links, int *out_nlinks) {
    (void)path; (void)buf; (void)cap; (void)out_bytes;
    (void)link_fids; (void)max_links; (void)out_nlinks;
    return -1;
}
#if BTRON_HOSTED
#include <zlib.h>
#include <dirent.h>
#endif

/* Weak linkage declarations */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak)) WND* open_vobj_manager_window(void);
#else
extern WND* open_vobj_manager_window(void);
#endif

/* Global Browser Instance for standalone window */
static TAD_BROWSER g_active_browser;
static void tad_init_menu_bar(TAD_BROWSER *tb);

static BOOL line_has_monospace_glyphs(const char *line) {
    if (!line) return FALSE;

    if (line[0] == '|' || strncmp(line, "+-", 2) == 0 ||
        strncmp(line, "```", 3) == 0 || strncmp(line, "  ", 2) == 0) {
        return TRUE;
    }

    const unsigned char *p = (const unsigned char *)line;
    while (*p) {
        UW codepoint;
        int step;

        if (*p < 0x80) {
            codepoint = *p;
            step = 1;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            codepoint = ((UW)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
            step = 2;
        } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
            codepoint = ((UW)(p[0] & 0x0F) << 12) |
                        ((UW)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            step = 3;
        } else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
            codepoint = ((UW)(p[0] & 0x07) << 18) |
                        ((UW)(p[1] & 0x3F) << 12) |
                        ((UW)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
            step = 4;
        } else {
            p++;
            continue;
        }

        if ((codepoint >= 0x2500 && codepoint <= 0x25FF) ||
            (codepoint >= 0x2580 && codepoint <= 0x259F)) {
            return TRUE;
        }
        p += step;
    }
    return FALSE;
}

void tad_browser_init(TAD_BROWSER *tb) {
    if (!tb) return;
    memset(tb, 0, sizeof(TAD_BROWSER));
    strncpy(tb->doc_title, "BTRON TAD Document", sizeof(tb->doc_title) - 1);
    tb->hovered_link_idx = -1;
    tb->active_link_idx = -1;
    tb->page_height = 400;
    tb->doc_width = 640;
    tb->history_count = 0;
    tb->history_idx = -1;

    tb->wrap_text = TRUE;
    tb->zoom_percent = 100;
    tb->addr_active = FALSE;
    tb->addr_input[0] = '\0';
    tb->addr_cursor = 0;
    tad_init_menu_bar(tb);
}

static void parse_text_tad_lines(TAD_BROWSER *tb, const char *text, UW len) {
    TAD_STYLE cur_style;
    memset(&cur_style, 0, sizeof(cur_style));
    cur_style.font_id = 0;       /* Mincho */
    cur_style.font_size = 12;
    cur_style.weight = 400;
    cur_style.color = COLOR_BLACK;
    cur_style.line_pitch = 20;
    cur_style.indent = 10;

    UW pos = 0;
    while (pos < len && tb->span_count < TAD_MAX_SPANS) {
        /* Read line */
        char line[2048];
        int l_idx = 0;
        while (pos < len && text[pos] != '\n' && text[pos] != '\r' && l_idx < (int)sizeof(line) - 1) {
            line[l_idx++] = text[pos++];
        }
        line[l_idx] = '\0';
        if (pos < len && text[pos] != '\n' && text[pos] != '\r') {
            int safe_idx = l_idx;
            while (safe_idx > l_idx / 2 && line[safe_idx - 1] != ' ') safe_idx--;
            if (safe_idx > l_idx / 2) {
                pos -= (l_idx - safe_idx);
                l_idx = safe_idx;
                line[l_idx] = '\0';
            } else {
                while (l_idx > 0 && ((unsigned char)text[pos] & 0xC0) == 0x80) {
                    pos--;
                    l_idx--;
                }
                line[l_idx] = '\0';
            }
        }
        if (pos < len && text[pos] == '\r') pos++;
        if (pos < len && text[pos] == '\n') pos++;

        BOOL all_whitespace = TRUE;
        for (int c = 0; c < l_idx; c++) {
            if ((unsigned char)line[c] > ' ') {
                all_whitespace = FALSE;
                break;
            }
        }

        if (l_idx == 0 || all_whitespace) {
            /* Empty line spacing for double newlines (\n\n) / paragraph breaks */
            TAD_SPAN *span = &tb->spans[tb->span_count++];
            memset(span, 0, sizeof(TAD_SPAN));
            span->style = cur_style;
            span->style.line_pitch = (cur_style.line_pitch > 0) ? cur_style.line_pitch : 18;
            span->text[0] = '\0';
            continue;
        }

        /* Check Fusen / Section Markers */
        TAD_SPAN *span = &tb->spans[tb->span_count++];
        memset(span, 0, sizeof(TAD_SPAN));

        if (strncmp(line, "■ ", 4) == 0 || strncmp(line, "【", 3) == 0) {
            span->style = cur_style;
            span->style.font_id = 1;     /* Gothic */
            span->style.font_size = 16;
            span->style.weight = 700;
            span->style.color = COLOR_NAVY;
            span->style.line_pitch = 28;
            span->style.indent = 10;
            strncpy(span->text, line, sizeof(span->text) - 1);
        } else if (strncmp(line, "▶ ", 4) == 0 || strncmp(line, "第", 3) == 0) {
            span->style = cur_style;
            span->style.font_id = 1;
            span->style.font_size = 14;
            span->style.weight = 700;
            span->style.color = COLOR_BLUE;
            span->style.line_pitch = 24;
            span->style.indent = 15;
            strncpy(span->text, line, sizeof(span->text) - 1);
        } else if (strncmp(line, "[仮身]", 8) == 0) {
            /* Virtual Body Hyper-Link */
            span->style = cur_style;
            span->style.font_id = 1;
            span->style.font_size = 12;
            span->style.weight = 700;
            span->style.color = COLOR_BLUE;
            span->style.line_pitch = 22;
            span->style.indent = 25;
            span->style.is_vobj = TRUE;
            span->is_link = TRUE;

            /* Parse ID, label and path */
            span->style.target_robj = 100;
            const char *id_ptr = strstr(line, "#");
            if (id_ptr) span->style.target_robj = (ID)atoi(id_ptr + 1);

            const char *path_ptr = strstr(line, "-> ");
            if (path_ptr) {
                strncpy(span->style.vobj_path, path_ptr + 3, sizeof(span->style.vobj_path) - 1);
            }
            strncpy(span->style.vobj_label, line, sizeof(span->style.vobj_label) - 1);
            strncpy(span->text, line, sizeof(span->text) - 1);
        } else if (strncmp(line, "[付箋: FIGURE", 13) == 0 || strncmp(line, "[画像:", 7) == 0 || strncmp(line, "[図形:", 7) == 0) {
            span->style = cur_style;
            span->style.is_image = TRUE;
            span->style.img_w = 480;
            span->style.img_h = 130;
            span->style.line_pitch = 146;
            span->style.indent = 20;

            const char *cap_ptr = strstr(line, "caption=\"");
            if (cap_ptr) {
                const char *end_cap = strchr(cap_ptr + 9, '"');
                int len = end_cap ? (int)(end_cap - (cap_ptr + 9)) : 60;
                if (len > 120) len = 120;
                memcpy(span->style.img_caption, cap_ptr + 9, len);
                span->style.img_caption[len] = '\0';
            } else {
                strncpy(span->style.img_caption, line, sizeof(span->style.img_caption) - 1);
            }
            strncpy(span->text, line, sizeof(span->text) - 1);
        } else if (strncmp(line, "───", 6) == 0 || strncmp(line, "━━━", 6) == 0 || strncmp(line, "===", 3) == 0) {
            span->style = cur_style;
            span->style.is_hr = TRUE;
            span->style.line_pitch = 12;
            span->text[0] = '\0';
        } else if (line_has_monospace_glyphs(line)) {
            span->style = cur_style;
            span->style.font_id = 2;     /* Monospace */
            span->style.font_size = 10;
            span->style.color = COLOR_DKGRAY;
            span->style.line_pitch = 18;
            span->style.indent = 20;
            strncpy(span->text, line, sizeof(span->text) - 1);
        } else {
            span->style = cur_style;
            strncpy(span->text, line, sizeof(span->text) - 1);
        }
    }
}

/* ── Chokanji / BTRON3 Binary Standard LE TAD Parser & TS_IMAGE Decoder ─────── */

static UH tb_rd_le16(const UB *p) {
    return (UH)((UH)p[0] | ((UH)p[1] << 8));
}

static UW tb_rd_le32(const UB *p) {
    return (UW)p[0] | ((UW)p[1] << 8) | ((UW)p[2] << 16) | ((UW)p[3] << 24);
}

static const UW s_btron_std_cmap[16] = {
    0xFFFFFFu, 0x00009Fu, 0x00EF00u, 0x00EFEFu,
    0xFF0000u, 0xEF00FFu, 0xDFDF00u, 0x7F7F9Fu,
    0xDFDFDFu, 0x7F9FFFu, 0xBFFFAFu, 0xCFFFFFu,
    0xFF6F6Fu, 0xEF8FFFu, 0xEFFF9Fu, 0x000000u
};

static COLOR tb_decode_btron_color(UW raw, const COLOR *pal, int npal) {
    UW mode = (raw >> 28) & 7u;
    if (mode == 1u) {
        return (COLOR)(0xFF000000u | (raw & 0x00FFFFFFu));
    }
    if (mode == 0u) {
        UW idx = raw & 0x0FFFFFFFu;
        if (pal && idx < (UW)npal && pal[idx] != 0) return pal[idx];
        if (idx < 16u) return (COLOR)(0xFF000000u | s_btron_std_cmap[idx]);
    }
    return COLOR_BLACK;
}

/* Inline decoded TS_IMAGE (0xFFE5) pixel store (bounded static, JPL Rule 3) */
#define TAD_INLINE_IMG_MAX_W 512
#define TAD_INLINE_IMG_MAX_H 512
#define TAD_INLINE_IMG_SLOTS 4

typedef struct {
    int   used;
    int   w;
    int   h;
    COLOR pixels[TAD_INLINE_IMG_MAX_W * TAD_INLINE_IMG_MAX_H];
} TAD_INLINE_IMG;

static TAD_INLINE_IMG s_inline_imgs[TAD_INLINE_IMG_SLOTS];

static void tb_clear_inline_imgs(void) {
    for (int i = 0; i < TAD_INLINE_IMG_SLOTS; i++) {
        s_inline_imgs[i].used = 0;
        s_inline_imgs[i].w = 0;
        s_inline_imgs[i].h = 0;
    }
}

/* CCITT T.4 1D MH (Modified Huffman) decoder for BTRON3 TS_IMAGE (compac = 1..3) */
typedef struct {
    UH code;
    UB bits;
    UH run;
} TAD_MH_ENT;

static const TAD_MH_ENT s_mh_white[] = {
    {0x35,8,0},{0x07,6,1},{0x07,4,2},{0x08,4,3},{0x0B,4,4},{0x0C,4,5},{0x0E,4,6},{0x0F,4,7},
    {0x13,5,8},{0x14,5,9},{0x07,5,10},{0x08,5,11},{0x08,6,12},{0x03,6,13},{0x34,6,14},{0x35,6,15},
    {0x2A,6,16},{0x2B,6,17},{0x27,7,18},{0x0C,7,19},{0x08,7,20},{0x17,7,21},{0x03,7,22},{0x04,7,23},
    {0x28,7,24},{0x2B,7,25},{0x13,7,26},{0x24,7,27},{0x18,7,28},{0x02,8,29},{0x03,8,30},{0x1A,8,31},
    {0x1B,8,32},{0x12,8,33},{0x13,8,34},{0x14,8,35},{0x15,8,36},{0x16,8,37},{0x17,8,38},{0x28,8,39},
    {0x29,8,40},{0x2A,8,41},{0x2B,8,42},{0x2C,8,43},{0x2D,8,44},{0x04,8,45},{0x05,8,46},{0x0A,8,47},
    {0x0B,8,48},{0x52,8,49},{0x53,8,50},{0x54,8,51},{0x55,8,52},{0x24,8,53},{0x25,8,54},{0x58,8,55},
    {0x59,8,56},{0x5A,8,57},{0x5B,8,58},{0x4A,8,59},{0x4B,8,60},{0x32,8,61},{0x33,8,62},{0x34,8,63},
    /* Make-up codes */
    {0x1B,5,64},{0x12,5,128},{0x17,6,192},{0x37,7,256},{0x36,8,320},{0x37,8,384},{0x64,8,448},{0x65,8,512},
    {0x68,8,576},{0x67,8,640},{0xCC,9,704},{0xCD,9,768},{0xD2,9,832},{0xD3,9,896},{0xD4,9,960},{0xD5,9,1024},
    {0xD6,9,1088},{0xD7,9,1152},{0xD8,9,1216},{0xD9,9,1280},{0xDA,9,1344},{0xDB,9,1408},{0x98,9,1472},{0x99,9,1536},
    {0x9A,9,1600},{0x18,6,1664},{0x9B,9,1728}
};

static const TAD_MH_ENT s_mh_black[] = {
    {0x37,10,0},{0x02,3,1},{0x03,2,2},{0x02,2,3},{0x03,3,4},{0x03,4,5},{0x02,4,6},{0x03,5,7},
    {0x05,6,8},{0x04,6,9},{0x04,7,10},{0x05,7,11},{0x07,7,12},{0x04,8,13},{0x07,8,14},{0x18,9,15},
    {0x17,10,16},{0x18,10,17},{0x08,10,18},{0x67,11,19},{0x68,11,20},{0x6C,11,21},{0x37,11,22},{0x28,11,23},
    {0x17,11,24},{0x18,11,25},{0xCA,12,26},{0xCB,12,27},{0xCC,12,28},{0xCD,12,29},{0x68,12,30},{0x69,12,31},
    {0x6A,12,32},{0x6B,12,33},{0xD2,12,34},{0xD3,12,35},{0xD4,12,36},{0xD5,12,37},{0xD6,12,38},{0xD7,12,39},
    {0x6C,12,40},{0x6D,12,41},{0xDA,12,42},{0xDB,12,43},{0x54,12,44},{0x55,12,45},{0x56,12,46},{0x57,12,47},
    {0x64,12,48},{0x65,12,49},{0x52,12,50},{0x53,12,51},{0x24,12,52},{0x37,12,53},{0x38,12,54},{0x27,12,55},
    {0x28,12,56},{0x58,12,57},{0x59,12,58},{0x2B,12,59},{0x2C,12,60},{0x5A,12,61},{0x66,12,62},{0x67,12,63},
    /* Make-up codes */
    {0x0F,10,64},{0xC8,12,128},{0xC9,12,192},{0x5B,12,256},{0x33,12,320},{0x34,12,384},{0x35,12,448},{0x6C,13,512},
    {0x6D,13,576},{0x4A,13,640},{0x4B,13,704},{0x4C,13,768},{0x4D,13,832},{0x72,13,896},{0x73,13,960},{0x74,13,1024},
    {0x75,13,1088},{0x76,13,1152},{0x77,13,1216},{0x52,13,1280},{0x53,13,1344},{0x54,13,1408},{0x55,13,1472},{0x5A,13,1536},
    {0x5B,13,1600},{0x64,13,1664},{0x65,13,1728}
};

typedef struct {
    const UB *in;
    UW        inlen;
    UW        bitpos;
} TAD_BITR;

static int tb_get_bit(TAD_BITR *r) {
    UW byte_idx = r->bitpos >> 3;
    if (byte_idx >= r->inlen) return -1;
    int b = (r->in[byte_idx] >> (7u - (r->bitpos & 7u))) & 1;
    r->bitpos++;
    return b;
}

static int tb_mh_run(TAD_BITR *r, int is_black) {
    const TAD_MH_ENT *tbl = is_black ? s_mh_black : s_mh_white;
    int ntbl = is_black ? (int)(sizeof(s_mh_black) / sizeof(s_mh_black[0]))
                        : (int)(sizeof(s_mh_white) / sizeof(s_mh_white[0]));
    int total = 0;
    for (int iter = 0; iter < 16; iter++) {
        UW acc = 0;
        int matched = -1;
        for (int bits = 1; bits <= 13; bits++) {
            int b = tb_get_bit(r);
            if (b < 0) return total;
            acc = (acc << 1) | (UW)b;
            for (int i = 0; i < ntbl; i++) {
                if (tbl[i].bits == bits && tbl[i].code == acc) {
                    matched = (int)tbl[i].run;
                    break;
                }
            }
            if (matched >= 0) break;
        }
        if (matched < 0) return -1;
        total += matched;
        if (matched < 64) return total;
    }
    return total;
}

static void tb_skip_eol(TAD_BITR *r) {
    int zeros = 0;
    for (int guard = 0; guard < 64; guard++) {
        int b = tb_get_bit(r);
        if (b < 0) return;
        if (b == 0) zeros++;
        else {
            if (zeros >= 11) return;
            zeros = 0;
        }
    }
}

/* Decode a BTRON3 TS_IMAGE (0xFFE5) segment into an inline slot. Returns slot index or -1. */
static int tb_decode_ts_image(const UB *seg, UW slen, const COLOR *pal, int npal, int *out_w, int *out_h) {
    /* Standard BTRON3 TS_IMAGE header:
     * +0  RECT bounds (8B: left, top, right, bottom)
     * +8  UH   pixbits (1, 4, 8, 16, 24, 32)
     * +10 UH   rowbytes
     * +12 UH   compac (0=raw, 1=MH, 2=MR2, 3=MR4)
     * +14 UH   planes (usually 1)
     * +16 ...  bitmap data */
    if (slen < 16u) return -1;
    H l = (H)tb_rd_le16(seg + 0);
    H t = (H)tb_rd_le16(seg + 2);
    H r = (H)tb_rd_le16(seg + 4);
    H b = (H)tb_rd_le16(seg + 6);
    int w = (int)(r - l);
    int h = (int)(b - t);
    UH pixbits  = tb_rd_le16(seg + 8);
    UH rowbytes = tb_rd_le16(seg + 10);
    UH compac   = tb_rd_le16(seg + 12);
    if (w <= 0 || h <= 0) return -1;
    if (w > TAD_INLINE_IMG_MAX_W) w = TAD_INLINE_IMG_MAX_W;
    if (h > TAD_INLINE_IMG_MAX_H) h = TAD_INLINE_IMG_MAX_H;
    if (pixbits == 0) pixbits = 1;
    if (rowbytes == 0) rowbytes = (UH)((w * pixbits + 7) / 8);

    int slot = -1;
    for (int i = 0; i < TAD_INLINE_IMG_SLOTS; i++) {
        if (!s_inline_imgs[i].used) { slot = i; break; }
    }
    if (slot < 0) return -1;

    TAD_INLINE_IMG *img = &s_inline_imgs[slot];
    img->used = 1;
    img->w = w;
    img->h = h;
    for (int i = 0; i < w * h; i++) img->pixels[i] = COLOR_WHITE;

    const UB *data = seg + 16;
    UW dlen = slen - 16u;

    if (compac == 0u) {
        /* Raw uncompressed bitmap */
        for (int y = 0; y < h; y++) {
            UW roff = (UW)y * (UW)rowbytes;
            if (roff >= dlen) break;
            for (int x = 0; x < w; x++) {
                COLOR c = COLOR_WHITE;
                if (pixbits == 1u) {
                    UW bo = roff + (UW)(x >> 3);
                    if (bo < dlen) {
                        int bit = (data[bo] >> (7 - (x & 7))) & 1;
                        c = bit ? COLOR_BLACK : COLOR_WHITE;
                    }
                } else if (pixbits == 4u) {
                    UW bo = roff + (UW)(x >> 1);
                    if (bo < dlen) {
                        UB idx = (x & 1) ? (data[bo] & 0x0Fu) : ((data[bo] >> 4) & 0x0Fu);
                        c = tb_decode_btron_color(idx, pal, npal);
                    }
                } else if (pixbits == 8u) {
                    UW bo = roff + (UW)x;
                    if (bo < dlen) {
                        c = tb_decode_btron_color(data[bo], pal, npal);
                    }
                } else if (pixbits == 24u) {
                    UW bo = roff + (UW)(x * 3);
                    if (bo + 2u < dlen) {
                        c = (COLOR)(0xFF000000u | ((UW)data[bo] << 16) | ((UW)data[bo + 1] << 8) | data[bo + 2]);
                    }
                }
                img->pixels[y * w + x] = c;
            }
        }
    } else if (compac == 1u || compac == 2u || compac == 3u) {
        /* CCITT T.4 1D MH (and 1D lines in MR2/MR4) */
        TAD_BITR br = { data, dlen, 0 };
        for (int y = 0; y < h; y++) {
            if (compac >= 2u) {
                /* MR tag bit: 1 = 1D MH line, 0 = 2D (copy previous row fallback) */
                int tag = tb_get_bit(&br);
                if (tag <= 0) {
                    if (y > 0) {
                        memcpy(&img->pixels[y * w], &img->pixels[(y - 1) * w], (size_t)w * sizeof(COLOR));
                    }
                    tb_skip_eol(&br);
                    continue;
                }
            }
            int x = 0;
            int is_black = 0;
            while (x < w) {
                int run = tb_mh_run(&br, is_black);
                if (run < 0) break;
                COLOR c = is_black ? COLOR_BLACK : COLOR_WHITE;
                for (int k = 0; k < run && x < w; k++, x++) {
                    img->pixels[y * w + x] = c;
                }
                is_black ^= 1;
            }
            tb_skip_eol(&br);
        }
    }

    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return slot;
}

/* Locate the LE Binary Standard TAD stream start (0 for pure RT_TADDATA,
 * or after leading BPK EXEC_FUSEN + BPK_LINKREC records). Populates vobj_link_fids[]. */
static int tb_detect_chokanji_tad(TAD_BROWSER *tb, const UB *p, UW len) {
    if (len < 4u) return -1;
    UH w0 = tb_rd_le16(p);
    if (w0 == 0xFFE0u || w0 == 0xFFE1u || w0 == 0xFFE3u) return 0;

    UW at = 0;
    int guard = 0;
    while (at + 96u <= len && guard++ < 16) {
        UH a0 = tb_rd_le16(p + at + 0x18u);
        UH a2 = tb_rd_le16(p + at + 0x1Cu);
        UH dlen = tb_rd_le16(p + at + 0x5Eu);
        if ((a0 & 0x8000u) != 0u && (a2 & 0x8000u) != 0u) {
            UW adv = 96u + (UW)dlen;
            if (adv & 1u) adv++;
            if (at + adv <= len) {
                at += adv;
                continue;
            }
        }
        break;
    }
    if (at == 0u) return -1;

    /* Scan optional 52-byte BPK_LINKREC entries immediately preceding TS_INFO */
    for (UW k = 0; k < TAD_MAX_LINKS && at + k * 52u + 4u <= len; k++) {
        UW probe = at + k * 52u;
        UH w = tb_rd_le16(p + probe);
        if (w == 0xFFE0u || w == 0xFFE1u || w == 0xFFE3u) {
            /* Capture the k link records found between `at` and `probe` */
            for (UW li = 0; li < k && tb->vobj_link_fid_count < TAD_MAX_LINKS; li++) {
                UW loff = at + li * 52u;
                UH fid = tb_rd_le16(p + loff + 40u);
                tb->vobj_link_fids[tb->vobj_link_fid_count++] = (ID)fid;
            }
            return (int)probe;
        }
    }
    return -1;
}

/* Resolve a BPK link FID (000N_*.tad) in the same directory as tb->file_path */
static void tb_resolve_bpk_link_fid(const TAD_BROWSER *tb, ID fid, char *out_path, size_t max_len,
                                    char *out_label, size_t lbl_max) {
    if (!out_path || max_len == 0) return;
    out_path[0] = '\0';
    if (fid < 0) return;

#if BTRON_HOSTED
    const char *slash = strrchr(tb->file_path, '/');
    char dir[256];
    if (slash && (size_t)(slash - tb->file_path) < sizeof(dir) - 1) {
        size_t dlen = (size_t)(slash - tb->file_path);
        memcpy(dir, tb->file_path, dlen);
        dir[dlen] = '\0';
    } else {
        strncpy(dir, "btron_store/extracted", sizeof(dir) - 1);
        dir[sizeof(dir) - 1] = '\0';
    }

    char prefix[16];
    snprintf(prefix, sizeof(prefix), "%04d_", (int)fid);
    DIR *d = opendir(dir);
    if (d) {
        struct dirent *ent;
        char best[256] = {0};
        while ((ent = readdir(d)) != NULL) {
            if (strncmp(ent->d_name, prefix, 5) == 0) {
                /* Prefer 2版 or non-mojibake UTF-8 filename */
                if (!best[0] || strstr(ent->d_name, "2版") != NULL ||
                    strstr(ent->d_name, "SCRIPT") != NULL) {
                    strncpy(best, ent->d_name, sizeof(best) - 1);
                    best[sizeof(best) - 1] = '\0';
                }
            }
        }
        closedir(d);
        if (best[0]) {
            snprintf(out_path, max_len, "%s/%s", dir, best);
            if (out_label && lbl_max > 0 && out_label[0] == '\0') {
                snprintf(out_label, lbl_max, "%s", best);
            }
            return;
        }
    }
#endif
    /* Volume FID fallback */
    snprintf(out_path, max_len, "#%d", (int)fid);
}

static void tb_flush_le_line(TAD_BROWSER *tb, char *lbuf, int *llen, const TAD_STYLE *cur_style,
                             BOOL in_fig, const RECT *text_rect) {
    if (*llen <= 0 && in_fig) return;
    if (tb->span_count >= TAD_MAX_SPANS) {
        *llen = 0;
        lbuf[0] = '\0';
        return;
    }
    int sp_idx = tb->span_count++;
    TAD_SPAN *span = &tb->spans[sp_idx];
    memset(span, 0, sizeof(TAD_SPAN));
    span->style = *cur_style;
    if (*llen > 0) {
        int cp = (*llen < (int)sizeof(span->text) - 1) ? *llen : (int)sizeof(span->text) - 1;
        memcpy(span->text, lbuf, (size_t)cp);
        span->text[cp] = '\0';
    }
    if (in_fig && text_rect && tb->fig_prim_count < TAD_FIG_MAX_PRIMS) {
        TAD_FIG_PRIM *pr = &tb->fig_prims[tb->fig_prim_count++];
        memset(pr, 0, sizeof(*pr));
        pr->kind = TAD_FPRIM_TEXT;
        pr->x1 = text_rect->left;
        pr->y1 = text_rect->top;
        pr->x2 = text_rect->right;
        pr->y2 = text_rect->bottom;
        pr->stroke_col = cur_style->color ? cur_style->color : COLOR_BLACK;
        pr->span_idx = (UH)sp_idx;
    }
    *llen = 0;
    lbuf[0] = '\0';
}

static BOOL tb_show_hsb(const TAD_BROWSER *tb) {
    return (tb && (!tb->wrap_text || tb->is_figure_tad)) ? TRUE : FALSE;
}

static int tb_fig_scale_coord(const TAD_BROWSER *tb, int delta) {
    int base = (tb && tb->fig_scale_pct > 0) ? tb->fig_scale_pct : 100;
    int zoom = (tb && tb->zoom_percent >= 25 && tb->zoom_percent <= 400) ? tb->zoom_percent : 100;
    return (int)(((long long)delta * (long long)base * (long long)zoom) / 10000LL);
}

static void parse_chokanji_tad_le(TAD_BROWSER *tb, const UB *p, UW len, UW start) {
    tb->is_binary_tad = TRUE;
    tb->is_figure_tad = FALSE;
    tb->fig_prim_count = 0;
    tb->fig_pal_count = 16;
    tb->fig_bg = COLOR_WHITE;
    tb->fig_scale_pct = 100;
    memset(&tb->fig_bounds, 0, sizeof(tb->fig_bounds));
    for (int i = 0; i < 16; i++) {
        tb->fig_pal[i] = (COLOR)(0xFF000000u | s_btron_std_cmap[i]);
    }

    TAD_STYLE cur_style;
    memset(&cur_style, 0, sizeof(cur_style));
    cur_style.font_id = 0;
    cur_style.font_size = 12;
    cur_style.weight = 400;
    cur_style.color = COLOR_BLACK;
    cur_style.line_pitch = 20;
    cur_style.indent = 10;

    UW pos = start;
    int plane = 1;
    int vobj_seq = 0;
    BOOL in_fig = FALSE;
    BOOL in_nested_text = FALSE;
    RECT cur_text_rect = { 0, 0, 0, 0 };
    int cur_text_lines = 1;
    long fig_line_h_sum = 0;
    int  fig_line_h_cnt = 0;
    char lbuf[2048];
    int llen = 0;
    lbuf[0] = '\0';

    while (pos + 2u <= len) {
        UH w = tb_rd_le16(p + pos);
        if (w == 0u) break;

        if (w < 0xFF00u) {
            pos += 2u;
            if ((w >= 0xFE21u && w <= 0xFE7Eu) || (w >= 0xFE80u && w <= 0xFEFEu)) {
                plane = (int)(w - 0xFE21u + 1u);
                continue;
            }
            if (w == 0x000Au || w == 0x000Du) {
                if (in_nested_text) {
                    /* Preserve explicit newlines inside figure text frames */
                    cur_text_lines++;
                    if (llen + 1 < (int)sizeof(lbuf) - 1) {
                        lbuf[llen++] = '\n';
                        lbuf[llen] = '\0';
                    }
                } else {
                    tb_flush_le_line(tb, lbuf, &llen, &cur_style, FALSE, NULL);
                }
                continue;
            }
            if (w == 0x0009u) {
                if (llen + 2 < (int)sizeof(lbuf) - 1) {
                    lbuf[llen++] = ' ';
                    lbuf[llen++] = ' ';
                    lbuf[llen] = '\0';
                }
                continue;
            }
            char u8[8];
            int n = btron_tron_plane_to_utf8(w, &plane, u8, (int)sizeof(u8));
            if (n > 0) {
                if (llen + n >= (int)sizeof(lbuf) - 1) {
                    tb_flush_le_line(tb, lbuf, &llen, &cur_style, in_fig, in_nested_text ? &cur_text_rect : NULL);
                }
                memcpy(lbuf + llen, u8, (size_t)n);
                llen += n;
                lbuf[llen] = '\0';
            }
            continue;
        }

        pos += 2u;
        if (w == 0xFFFEu) continue; /* TS_EXT */
        if (pos + 2u > len) break;
        UW slen = (UW)tb_rd_le16(p + pos);
        pos += 2u;
        if (slen == 0xFFFFu) {
            if (pos + 4u > len) break;
            slen = tb_rd_le32(p + pos);
            pos += 4u;
        }
        if (pos + slen > len) break;

        const UB *seg = p + pos;
        UB sub = (slen >= 2u && w >= 0xFFA0u && w <= 0xFFBFu) ? seg[1] : 0u;

        switch (w) {
            case 0xFFE3u: /* TS_FIG: 2D figure canvas start */
                if (slen >= 20u) {
                    tb->is_figure_tad = TRUE;
                    in_fig = TRUE;
                    tb->fig_bounds.left   = (H)tb_rd_le16(seg + 0);
                    tb->fig_bounds.top    = (H)tb_rd_le16(seg + 2);
                    tb->fig_bounds.right  = (H)tb_rd_le16(seg + 4);
                    tb->fig_bounds.bottom = (H)tb_rd_le16(seg + 6);
                }
                break;

            case 0xFFE4u: /* TS_FIGEND */
                in_fig = FALSE;
                break;

            case 0xFFE1u: /* TS_TEXT */
                if (in_fig && slen >= 8u) {
                    in_nested_text = TRUE;
                    cur_text_lines = 1;
                    cur_text_rect.left   = (H)tb_rd_le16(seg + 0);
                    cur_text_rect.top    = (H)tb_rd_le16(seg + 2);
                    cur_text_rect.right  = (H)tb_rd_le16(seg + 4);
                    cur_text_rect.bottom = (H)tb_rd_le16(seg + 6);
                }
                break;

            case 0xFFE2u: /* TS_TEXTEND */
                if (in_nested_text) {
                    int bh = (int)(cur_text_rect.bottom - cur_text_rect.top);
                    if (bh > 0 && cur_text_lines > 0) {
                        int per_line = (bh * 10) / cur_text_lines; /* tenths of a unit */
                        if (per_line >= 30 && per_line <= 300) {
                            fig_line_h_sum += per_line;
                            fig_line_h_cnt++;
                        }
                    }
                }
                if (llen > 0) {
                    tb_flush_le_line(tb, lbuf, &llen, &cur_style, in_fig, in_nested_text ? &cur_text_rect : NULL);
                }
                in_nested_text = FALSE;
                break;

            case 0xFFA2u: /* TS_TFONT */
                if (sub == 2u && slen >= 4u) {
                    UH chsz = tb_rd_le16(seg + 2);
                    int pt = (chsz & 0x8000u) ? (int)((chsz & 0x7FFFu) / 12u) : (int)chsz;
                    if (pt >= 8 && pt <= 32) {
                        cur_style.font_size = (UH)pt;
                        cur_style.line_pitch = (UH)(pt + 8);
                    }
                } else if (sub == 3u && slen >= 6u) {
                    UH val = tb_rd_le16(seg + 4);
                    cur_style.weight = (val & 0x0100u) ? 700 : 400;
                } else if (sub == 6u && slen >= 6u) {
                    UW raw_col = tb_rd_le32(seg + 2);
                    cur_style.color = tb_decode_btron_color(raw_col, tb->fig_pal, tb->fig_pal_count);
                }
                break;

            case 0xFFE6u: /* TS_VOBJ: Virtual Body Link */
                if (llen > 0) {
                    tb_flush_le_line(tb, lbuf, &llen, &cur_style, in_fig, in_nested_text ? &cur_text_rect : NULL);
                }
                if (tb->span_count < TAD_MAX_SPANS) {
                    int sp_idx = tb->span_count++;
                    TAD_SPAN *span = &tb->spans[sp_idx];
                    memset(span, 0, sizeof(TAD_SPAN));
                    span->style = cur_style;
                    span->style.is_vobj = TRUE;
                    span->is_link = TRUE;
                    span->style.line_pitch = 22;
                    span->style.indent = 20;

                    ID target_fid = (vobj_seq < tb->vobj_link_fid_count) ? tb->vobj_link_fids[vobj_seq] : (ID)(vobj_seq + 1);
                    span->style.target_robj = target_fid;
                    vobj_seq++;

                    /* Try resolving sibling file / label from BPK link FID */
                    tb_resolve_bpk_link_fid(tb, target_fid,
                                            span->style.vobj_path, sizeof(span->style.vobj_path),
                                            span->style.vobj_label, sizeof(span->style.vobj_label));
                    if (!span->style.vobj_label[0]) {
                        snprintf(span->style.vobj_label, sizeof(span->style.vobj_label),
                                 "実身 #%d", (int)target_fid);
                    }
                    snprintf(span->text, sizeof(span->text), "[仮身] %s", span->style.vobj_label);

                    if (in_fig && slen >= 8u && tb->fig_prim_count < TAD_FIG_MAX_PRIMS) {
                        TAD_FIG_PRIM *pr = &tb->fig_prims[tb->fig_prim_count++];
                        memset(pr, 0, sizeof(*pr));
                        pr->kind = TAD_FPRIM_VOBJ;
                        pr->has_fill = 1;
                        pr->has_stroke = 1;
                        pr->x1 = (H)tb_rd_le16(seg + 0);
                        pr->y1 = (H)tb_rd_le16(seg + 2);
                        pr->x2 = (H)tb_rd_le16(seg + 4);
                        pr->y2 = (H)tb_rd_le16(seg + 6);
                        pr->stroke_col = COLOR_NAVY;
                        pr->fill_col = (slen >= 28u) ? tb_decode_btron_color(tb_rd_le32(seg + 24), tb->fig_pal, tb->fig_pal_count) : COLOR_WHITE;
                        pr->span_idx = (UH)sp_idx;
                    }
                }
                break;

            case 0xFFB1u: /* TS_FDEF: Pattern / Color Definition */
                if (sub == 2u && slen >= 14u) {
                    UH pat_id = tb_rd_le16(seg + 2);
                    UW raw_col = tb_rd_le32(seg + 10);
                    if (pat_id < TAD_FIG_MAX_PAL) {
                        tb->fig_pal[pat_id] = tb_decode_btron_color(raw_col, tb->fig_pal, tb->fig_pal_count);
                        if ((int)pat_id + 1 > tb->fig_pal_count) tb->fig_pal_count = (int)pat_id + 1;
                    }
                }
                break;

            case 0xFFB0u: /* TS_FPRIM: BTRON3 Figure Primitives */
                if (!in_fig || tb->fig_prim_count >= TAD_FIG_MAX_PRIMS) break;
                if ((sub == 0u || sub == 2u) && slen >= 18u) {
                    /* Rectangle (sub 0) or Oval (sub 2) */
                    UH l_pat = tb_rd_le16(seg + 4);
                    UH f_pat = tb_rd_le16(seg + 6);
                    TAD_FIG_PRIM *pr = &tb->fig_prims[tb->fig_prim_count++];
                    memset(pr, 0, sizeof(*pr));
                    pr->kind = (sub == 2u) ? TAD_FPRIM_OVAL : TAD_FPRIM_RECT;
                    pr->has_stroke = (l_pat != 0u) ? 1 : 0;
                    pr->has_fill   = (f_pat != 0u) ? 1 : 0;
                    pr->stroke_col = (l_pat < TAD_FIG_MAX_PAL && tb->fig_pal[l_pat]) ? tb->fig_pal[l_pat] : COLOR_BLACK;
                    pr->fill_col   = (f_pat < TAD_FIG_MAX_PAL && tb->fig_pal[f_pat]) ? tb->fig_pal[f_pat] : COLOR_WHITE;
                    pr->x1 = (H)tb_rd_le16(seg + 10);
                    pr->y1 = (H)tb_rd_le16(seg + 12);
                    pr->x2 = (H)tb_rd_le16(seg + 14);
                    pr->y2 = (H)tb_rd_le16(seg + 16);
                } else if (sub == 1u && slen >= 22u) {
                    /* Rounded Rectangle */
                    UH l_pat = tb_rd_le16(seg + 4);
                    UH f_pat = tb_rd_le16(seg + 6);
                    TAD_FIG_PRIM *pr = &tb->fig_prims[tb->fig_prim_count++];
                    memset(pr, 0, sizeof(*pr));
                    pr->kind = TAD_FPRIM_RRECT;
                    pr->has_stroke = (l_pat != 0u) ? 1 : 0;
                    pr->has_fill   = (f_pat != 0u) ? 1 : 0;
                    pr->stroke_col = (l_pat < TAD_FIG_MAX_PAL && tb->fig_pal[l_pat]) ? tb->fig_pal[l_pat] : COLOR_BLACK;
                    pr->fill_col   = (f_pat < TAD_FIG_MAX_PAL && tb->fig_pal[f_pat]) ? tb->fig_pal[f_pat] : COLOR_WHITE;
                    pr->x1 = (H)tb_rd_le16(seg + 14);
                    pr->y1 = (H)tb_rd_le16(seg + 16);
                    pr->x2 = (H)tb_rd_le16(seg + 18);
                    pr->y2 = (H)tb_rd_le16(seg + 20);
                } else if (sub == 6u && slen >= 14u) {
                    /* Line */
                    UH l_pat = tb_rd_le16(seg + 4);
                    TAD_FIG_PRIM *pr = &tb->fig_prims[tb->fig_prim_count++];
                    memset(pr, 0, sizeof(*pr));
                    pr->kind = TAD_FPRIM_LINE;
                    pr->has_stroke = 1;
                    pr->stroke_col = (l_pat < TAD_FIG_MAX_PAL && tb->fig_pal[l_pat]) ? tb->fig_pal[l_pat] : COLOR_BLACK;
                    pr->x1 = (H)tb_rd_le16(seg + 6);
                    pr->y1 = (H)tb_rd_le16(seg + 8);
                    pr->x2 = (H)tb_rd_le16(seg + 10);
                    pr->y2 = (H)tb_rd_le16(seg + 12);
                } else if (sub == 5u && slen >= 16u) {
                    /* Polygon: compute bounding box (most Chokanji handbook polygons are filled boxes) */
                    UH l_pat = tb_rd_le16(seg + 4);
                    UH f_pat = tb_rd_le16(seg + 6);
                    UH npts  = tb_rd_le16(seg + 10);
                    if (npts >= 2u && 12u + (UW)npts * 4u <= slen) {
                        H minx = 32767, miny = 32767, maxx = -32768, maxy = -32768;
                        for (UH pi = 0; pi < npts; pi++) {
                            H px = (H)tb_rd_le16(seg + 12u + pi * 4u);
                            H py = (H)tb_rd_le16(seg + 14u + pi * 4u);
                            if (px < minx) minx = px;
                            if (py < miny) miny = py;
                            if (px > maxx) maxx = px;
                            if (py > maxy) maxy = py;
                        }
                        TAD_FIG_PRIM *pr = &tb->fig_prims[tb->fig_prim_count++];
                        memset(pr, 0, sizeof(*pr));
                        pr->kind = TAD_FPRIM_RECT;
                        pr->has_stroke = (l_pat != 0u) ? 1 : 0;
                        pr->has_fill   = (f_pat != 0u) ? 1 : 0;
                        pr->stroke_col = (l_pat < TAD_FIG_MAX_PAL && tb->fig_pal[l_pat]) ? tb->fig_pal[l_pat] : COLOR_BLACK;
                        pr->fill_col   = (f_pat < TAD_FIG_MAX_PAL && tb->fig_pal[f_pat]) ? tb->fig_pal[f_pat] : COLOR_WHITE;
                        pr->x1 = minx; pr->y1 = miny; pr->x2 = maxx; pr->y2 = maxy;
                    }
                } else if (sub == 8u && slen >= 14u) {
                    /* Polyline */
                    UH l_pat = tb_rd_le16(seg + 4);
                    UH npts  = tb_rd_le16(seg + 8);
                    COLOR scol = (l_pat < TAD_FIG_MAX_PAL && tb->fig_pal[l_pat]) ? tb->fig_pal[l_pat] : COLOR_BLACK;
                    if (npts >= 2u && 10u + (UW)npts * 4u <= slen) {
                        for (UH pi = 0; pi + 1u < npts && tb->fig_prim_count < TAD_FIG_MAX_PRIMS; pi++) {
                            TAD_FIG_PRIM *pr = &tb->fig_prims[tb->fig_prim_count++];
                            memset(pr, 0, sizeof(*pr));
                            pr->kind = TAD_FPRIM_LINE;
                            pr->has_stroke = 1;
                            pr->stroke_col = scol;
                            pr->x1 = (H)tb_rd_le16(seg + 10u + pi * 4u);
                            pr->y1 = (H)tb_rd_le16(seg + 12u + pi * 4u);
                            pr->x2 = (H)tb_rd_le16(seg + 14u + pi * 4u);
                            pr->y2 = (H)tb_rd_le16(seg + 16u + pi * 4u);
                        }
                    }
                }
                break;

            case 0xFFE5u: /* TS_IMAGE: Embedded raster bitmap (raw or CCITT MH/MR) */
                {
                    int iw = 0, ih = 0;
                    int slot = tb_decode_ts_image(seg, slen, tb->fig_pal, tb->fig_pal_count, &iw, &ih);
                    if (slot >= 0 && tb->span_count < TAD_MAX_SPANS) {
                        int sp_idx = tb->span_count++;
                        TAD_SPAN *span = &tb->spans[sp_idx];
                        memset(span, 0, sizeof(TAD_SPAN));
                        span->style = cur_style;
                        span->style.is_image = TRUE;
                        span->style.img_w = (H)iw;
                        span->style.img_h = (H)ih;
                        snprintf(span->style.img_src, sizeof(span->style.img_src), "@inline:%d", slot);
                        snprintf(span->style.img_caption, sizeof(span->style.img_caption), "BTRON3 Image (%dx%d)", iw, ih);
                        snprintf(span->text, sizeof(span->text), "[画像] %dx%d", iw, ih);
                        if (in_fig && slen >= 8u && tb->fig_prim_count < TAD_FIG_MAX_PRIMS) {
                            TAD_FIG_PRIM *pr = &tb->fig_prims[tb->fig_prim_count++];
                            memset(pr, 0, sizeof(*pr));
                            pr->kind = TAD_FPRIM_IMAGE;
                            pr->x1 = (H)tb_rd_le16(seg + 0);
                            pr->y1 = (H)tb_rd_le16(seg + 2);
                            pr->x2 = (H)tb_rd_le16(seg + 4);
                            pr->y2 = (H)tb_rd_le16(seg + 6);
                            pr->span_idx = (UH)sp_idx;
                        }
                    }
                }
                break;

            default:
                break;
        }
        pos += slen;
    }

    if (llen > 0) {
        tb_flush_le_line(tb, lbuf, &llen, &cur_style, in_fig, in_nested_text ? &cur_text_rect : NULL);
    }

    /* Auto-calibrate 2D Figure Canvas base scale so typical text lines match our 16px bitmap font */
    if (tb->is_figure_tad) {
        if (fig_line_h_cnt > 0) {
            int avg_tenths = (int)(fig_line_h_sum / fig_line_h_cnt); /* e.g. 50 = 5.0 units */
            int pct = (17000) / (avg_tenths > 10 ? avg_tenths : 50); /* 17px / avg_line_h */
            if (pct < 80) pct = 80;
            if (pct > 360) pct = 360;
            tb->fig_scale_pct = pct;
        } else {
            tb->fig_scale_pct = 100;
        }
    }
}

ER tad_browser_load_buffer(TAD_BROWSER *tb, const void *buf, UW len, const char *doc_title) {
    if (!tb || !buf || len == 0) return E_PAR;
    tb->span_count = 0;
    tb->hovered_link_idx = -1;
    tb->active_link_idx = -1;
    tb->is_figure_tad = FALSE;
    tb->fig_prim_count = 0;
    tb->vobj_link_fid_count = 0;
    tb_clear_inline_imgs();
    if (doc_title) strncpy(tb->doc_title, doc_title, sizeof(tb->doc_title) - 1);
    tb->total_bytes = len;

    const unsigned char *p = (const unsigned char*)buf;

    /* Check if compiled B-System binary TAD (starts with Record Type 1: 0x00 0x01) */
    if (len >= 6 && p[0] == 0x00 && p[1] == 0x01) {
        tb->is_binary_tad = TRUE;
        UW offset = 6; /* Skip record header and length */

        TAD_STYLE cur_style;
        memset(&cur_style, 0, sizeof(cur_style));
        cur_style.font_id = 0;
        cur_style.font_size = 12;
        cur_style.weight = 400;
        cur_style.color = COLOR_BLACK;
        cur_style.line_pitch = 20;
        cur_style.indent = 10;

        while (offset < len && tb->span_count < TAD_MAX_SPANS) {
            if (p[offset] == 0xFF) {
                if (offset + 6 > len) break;
                UB tag_sub = p[offset + 1];
                UW seg_len = (p[offset + 2] << 24) | (p[offset + 3] << 16) | (p[offset + 4] << 8) | p[offset + 5];
                offset += 6;

                if (offset + seg_len > len) break;

                switch (tag_sub) {
                    case 0xA0: /* TS_TPAGE */
                        break;
                    case 0xA1: /* TS_TRULER */
                        if (seg_len >= 5 && p[offset] == 0x00) {
                            cur_style.line_pitch = (p[offset + 1] << 8) | p[offset + 2];
                            cur_style.indent = (p[offset + 3] << 8) | p[offset + 4];
                        } else if (seg_len >= 2) {
                            cur_style.line_pitch = p[offset];
                            cur_style.indent = p[offset + 1];
                        }
                        break;
                    case 0xA2: /* TS_TFONT */
                        if (seg_len >= 4 && p[offset] == 0x00) {
                            cur_style.font_id = (p[offset + 1] << 8) | p[offset + 2];
                        } else if (seg_len >= 3) {
                            cur_style.font_id = (p[offset + 1] << 8) | p[offset + 2];
                        } else if (seg_len >= 1) {
                            cur_style.font_id = p[offset];
                        }
                        break;
                    case 0xA3: /* TS_TCHAR */
                        if (seg_len >= 9 && p[offset] == 0x00) {
                            cur_style.font_size = (p[offset + 1] << 8) | p[offset + 2];
                            cur_style.weight = (p[offset + 3] << 8) | p[offset + 4];
                            cur_style.color = ((COLOR)p[offset + 5] << 24) | ((COLOR)p[offset + 6] << 16) | ((COLOR)p[offset + 7] << 8) | p[offset + 8] | 0xFF000000;
                        } else if (seg_len >= 6) {
                            cur_style.font_size = p[offset];
                            cur_style.weight = (p[offset + 1] << 8) | p[offset + 2];
                            cur_style.color = (p[offset + 3] << 16) | (p[offset + 4] << 8) | p[offset + 5] | 0xFF000000;
                        }
                        break;
                    case 0xA8: /* TS_VOBJ */
                        if (seg_len >= 5) {
                            TAD_SPAN *span = &tb->spans[tb->span_count++];
                            memset(span, 0, sizeof(TAD_SPAN));
                            span->style = cur_style;
                            span->style.is_vobj = TRUE;
                            span->is_link = TRUE;

                            UW data_off = offset;
                            if (seg_len >= 7 && p[offset] == 0x00) {
                                data_off = offset + 1;
                            }

                            span->style.target_robj = (p[data_off] << 24) | (p[data_off + 1] << 16) | (p[data_off + 2] << 8) | p[data_off + 3];

                            UW label_len = (p[data_off + 4] << 8) | p[data_off + 5];
                            UW next_off = data_off + 6;
                            if (label_len == 0 && data_off + 5 < len && p[data_off + 5] > 0) {
                                label_len = p[data_off + 5];
                                next_off = data_off + 6;
                            }

                            if (label_len > 0 && next_off + label_len <= len) {
                                int copy_len = (label_len < sizeof(span->style.vobj_label) - 1) ?
                                               (int)label_len : (int)(sizeof(span->style.vobj_label) - 1);
                                if (copy_len < (int)label_len) {
                                    int cont = 0;
                                    while (copy_len > 0 && (((unsigned char)p[next_off + copy_len - 1]) & 0xC0) == 0x80) {
                                        cont++;
                                        copy_len--;
                                    }
                                    if (copy_len > 0 && (((unsigned char)p[next_off + copy_len - 1]) & 0x80) != 0) {
                                        unsigned char lead = (unsigned char)p[next_off + copy_len - 1];
                                        int need = 0;
                                        if ((lead & 0xE0) == 0xC0) need = 1;
                                        else if ((lead & 0xF0) == 0xE0) need = 2;
                                        else if ((lead & 0xF8) == 0xF0) need = 3;
                                        if (cont < need) {
                                            copy_len--;
                                        } else {
                                            copy_len += cont;
                                        }
                                    } else {
                                        copy_len += cont;
                                    }
                                }
                                memcpy(span->style.vobj_label, &p[next_off], copy_len);
                                span->style.vobj_label[copy_len] = '\0';
                                next_off += label_len;
                            }

                            if (next_off + 2 <= len) {
                                UW path_len = (p[next_off] << 8) | p[next_off + 1];
                                if (path_len > 0 && next_off + 2 + path_len <= len) {
                                    int copy_len = (path_len < sizeof(span->style.vobj_path) - 1) ?
                                                   (int)path_len : (int)(sizeof(span->style.vobj_path) - 1);
                                    memcpy(span->style.vobj_path, &p[next_off + 2], copy_len);
                                    span->style.vobj_path[copy_len] = '\0';
                                }
                            }

                            span->style.line_pitch = 22;
                            span->style.indent = 20;
                            snprintf(span->text, sizeof(span->text), "[仮身] %s",
                                     span->style.vobj_label[0] ? span->style.vobj_label : "Link");
                        }
                        break;
                    case 0xB0: /* TS_FPRIM */
                        {
                            UB subid = p[offset];
                            TAD_SPAN *span = &tb->spans[tb->span_count++];
                            memset(span, 0, sizeof(TAD_SPAN));
                            span->style = cur_style;

                            if (subid == 10) {
                                /* BTRON3 Figure / Picture Segment (TS_FPRIM SubID 10) */
                                span->style.is_image = TRUE;
                                if (seg_len >= 5) {
                                    span->style.img_w = (p[offset + 1] << 8) | p[offset + 2];
                                    span->style.img_h = (p[offset + 3] << 8) | p[offset + 4];
                                    span->style.img_type = (seg_len >= 6) ? p[offset + 5] : 0;
                                }
                                if (span->style.img_w <= 0) span->style.img_w = 480;
                                if (span->style.img_h <= 0) span->style.img_h = 130;
                                span->style.line_pitch = span->style.img_h + 26;
                                span->style.indent = 20;

                                if (seg_len >= 8) {
                                    UH cap_len = (p[offset + 6] << 8) | p[offset + 7];
                                    if (cap_len > 0 && offset + 8 + cap_len <= offset + seg_len) {
                                        int copy_c = (cap_len < 127) ? cap_len : 127;
                                        memcpy(span->style.img_caption, &p[offset + 8], copy_c);
                                        span->style.img_caption[copy_c] = '\0';
                                    }
                                    UW next_off = offset + 8 + cap_len;
                                    if (next_off + 2 <= offset + seg_len) {
                                        UH src_len = (p[next_off] << 8) | p[next_off + 1];
                                        if (src_len > 0 && next_off + 2 + src_len <= offset + seg_len) {
                                            int copy_s = (src_len < 127) ? src_len : 127;
                                            memcpy(span->style.img_src, &p[next_off + 2], copy_s);
                                            span->style.img_src[copy_s] = '\0';
                                        }
                                    }
                                }
                                snprintf(span->text, sizeof(span->text), "[図形] %s", span->style.img_caption[0] ? span->style.img_caption : "Figure");
                            } else {
                                /* SubID 1: Vector separator line */
                                span->style.is_hr = TRUE;
                                span->style.line_pitch = 12;
                                span->text[0] = '\0';
                            }
                        }
                        break;
                    default:
                        break;
                }
                offset += seg_len;
            } else {
                /* Text segment */
                UW txt_start = offset;
                while (offset < len && p[offset] != 0xFF) offset++;

                UW max_off = offset;
                offset = txt_start;
                char line[2048];
                int l_idx = 0;
                while (offset < max_off && p[offset] != '\n' && l_idx < (int)sizeof(line) - 1) {
                    line[l_idx++] = p[offset++];
                }
                line[l_idx] = '\0';
                if (offset < max_off && p[offset] != '\n') {
                    int safe_idx = l_idx;
                    while (safe_idx > l_idx / 2 && line[safe_idx - 1] != ' ') safe_idx--;
                    if (safe_idx > l_idx / 2) {
                        offset -= (l_idx - safe_idx);
                        l_idx = safe_idx;
                        line[l_idx] = '\0';
                    } else {
                        while (l_idx > 0 && ((unsigned char)p[offset] & 0xC0) == 0x80) {
                            offset--;
                            l_idx--;
                        }
                        line[l_idx] = '\0';
                    }
                }
                if (offset < max_off && p[offset] == '\n') offset++;

                while (l_idx > 0 && line[l_idx - 1] == '\r') {
                    line[--l_idx] = '\0';
                }

                BOOL all_whitespace = TRUE;
                for (int c = 0; c < l_idx; c++) {
                    if ((unsigned char)line[c] > ' ') {
                        all_whitespace = FALSE;
                        break;
                    }
                }

                if (l_idx > 0 && !all_whitespace) {
                    TAD_SPAN *span = &tb->spans[tb->span_count++];
                    memset(span, 0, sizeof(TAD_SPAN));
                    span->style = cur_style;
                    if (line_has_monospace_glyphs(line)) {
                        span->style.font_id = 2;
                    }
                    strncpy(span->text, line, sizeof(span->text) - 1);
                } else {
                    /* Empty line spacing for double newlines (\n\n) / paragraph breaks */
                    TAD_SPAN *span = &tb->spans[tb->span_count++];
                    memset(span, 0, sizeof(TAD_SPAN));
                    span->style = cur_style;
                    span->style.line_pitch = (cur_style.line_pitch > 0) ? cur_style.line_pitch : 18;
                    span->text[0] = '\0';
                }
            }
        }
    } else {
        int le_off = tb_detect_chokanji_tad(tb, p, len);
        if (le_off >= 0) {
            parse_chokanji_tad_le(tb, p, len, (UW)le_off);
        } else {
            /* Fallback text TAD parser */
            tb->is_binary_tad = FALSE;
            parse_text_tad_lines(tb, (const char*)buf, len);
        }
    }

    tad_browser_layout(tb, 640);
    return E_OK;
}

ER tad_browser_load_file(TAD_BROWSER *tb, const char *filepath) {
    if (!tb || !filepath) return E_PAR;
    strncpy(tb->file_path, filepath, sizeof(tb->file_path) - 1);

#if BTRON_HOSTED
    FILE *f = fopen(filepath, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);

        if (sz > 0) {
            char *buf = (char*)malloc(sz + 1);
            if (buf) {
                size_t read_bytes = fread(buf, 1, sz, f);
                fclose(f);
                buf[read_bytes] = '\0';

                ER er = tad_browser_load_buffer(tb, buf, (UW)read_bytes, filepath);
                free(buf);
                return er;
            }
        }
        fclose(f);
    }
#endif

    /* Cleanroom VFS fallback (bare-metal BTRON volumes /SYS, /ANDERS, etc.) */
    char vfs_path[256];
    if (filepath[0] == '/') {
        strncpy(vfs_path, filepath, sizeof(vfs_path) - 1);
    } else {
        snprintf(vfs_path, sizeof(vfs_path), "/SYS/%s", filepath);
    }
    vfs_path[sizeof(vfs_path) - 1] = '\0';

    size_t cap = 512 * 1024;
    char *vbuf = (char*)malloc(cap + 1);
    if (!vbuf) return E_NOMEM;

    size_t out_bytes = 0;
    int vol_links[TAD_MAX_LINKS];
    int vol_nlinks = 0;
    int rc = vfs_read_tad_record(vfs_path, vbuf, cap, &out_bytes, vol_links, TAD_MAX_LINKS, &vol_nlinks);
    if (rc != 0 && filepath[0] != '/') {
        rc = vfs_read_tad_record(filepath, vbuf, cap, &out_bytes, vol_links, TAD_MAX_LINKS, &vol_nlinks);
    }
    if (rc != 0) {
        vol_nlinks = 0;
        rc = vfs_read_blob(vfs_path, vbuf, cap, &out_bytes);
        if (rc != 0 && filepath[0] != '/') {
            rc = vfs_read_blob(filepath, vbuf, cap, &out_bytes);
        }
    }

    if (rc == 0 && out_bytes > 0) {
        vbuf[out_bytes] = '\0';
        ER er = tad_browser_load_buffer(tb, vbuf, (UW)out_bytes, vfs_path);
        if (er == E_OK && vol_nlinks > 0 && tb->vobj_link_fid_count == 0) {
            int n = (vol_nlinks < TAD_MAX_LINKS) ? vol_nlinks : TAD_MAX_LINKS;
            for (int i = 0; i < n; i++) tb->vobj_link_fids[i] = (ID)vol_links[i];
            tb->vobj_link_fid_count = n;
            /* Bind RT_LINK FIDs onto VOBJ spans */
            int vidx = 0;
            for (int i = 0; i < tb->span_count && vidx < n; i++) {
                if (tb->spans[i].style.is_vobj) {
                    tb->spans[i].style.target_robj = (ID)vol_links[vidx];
                    snprintf(tb->spans[i].style.vobj_path, sizeof(tb->spans[i].style.vobj_path),
                             "#%d", vol_links[vidx]);
                    vidx++;
                }
            }
        }
        free(vbuf);
        return er;
    }

    free(vbuf);
    return E_NOEXS;
}

/* Japanese / CJK Kinsoku Shori & Common BTRON Word Wrap delegates to window subsystem */
int tad_browser_wrap_text(const char *utf8_text, int max_w, tad_wrap_line_cb cb, void *user_data) {
    return btron_wrap_text(utf8_text, max_w, (btron_wrap_line_cb)cb, user_data);
}

typedef struct {
    int max_line_w;
    int line_count;
} TAD_WRAP_MEAS_CTX;

static void tad_measure_wrap_cb(const char *line_str, int line_len, H line_w, int line_idx, void *user_data) {
    (void)line_str;
    (void)line_len;
    (void)line_idx;
    TAD_WRAP_MEAS_CTX *ctx = (TAD_WRAP_MEAS_CTX*)user_data;
    if (ctx) {
        ctx->line_count++;
        if (line_w > ctx->max_line_w) {
            ctx->max_line_w = line_w;
        }
    }
}

void tad_browser_layout(TAD_BROWSER *tb, int view_width) {
    if (!tb) return;
    tb->doc_width = (view_width > 200) ? view_width : 640;

    if (tb->is_figure_tad) {
        /* 2D Figure Canvas Layout (auto-calibrated to 16px bitmap font * zoom_percent) */
        int fw = (int)(tb->fig_bounds.right - tb->fig_bounds.left);
        int fh = (int)(tb->fig_bounds.bottom - tb->fig_bounds.top);
        if (fw <= 0) fw = 640;
        if (fh <= 0) fh = 480;
        int scaled_w = tb_fig_scale_coord(tb, fw);
        int scaled_h = tb_fig_scale_coord(tb, fh);
        if (scaled_w < 200) scaled_w = 200;
        if (scaled_h < 200) scaled_h = 200;

        /* Position VOBJ and text spans in document space for hit-testing */
        for (int i = 0; i < tb->fig_prim_count; i++) {
            const TAD_FIG_PRIM *pr = &tb->fig_prims[i];
            if ((pr->kind == TAD_FPRIM_VOBJ || pr->kind == TAD_FPRIM_TEXT) && pr->span_idx < (UH)tb->span_count) {
                TAD_SPAN *s = &tb->spans[pr->span_idx];
                int ox = 16;
                int oy = 56;
                s->bounds.left   = (H)(ox + tb_fig_scale_coord(tb, (int)(pr->x1 - tb->fig_bounds.left)));
                s->bounds.top    = (H)(oy + tb_fig_scale_coord(tb, (int)(pr->y1 - tb->fig_bounds.top)));
                s->bounds.right  = (H)(ox + tb_fig_scale_coord(tb, (int)(pr->x2 - tb->fig_bounds.left)));
                s->bounds.bottom = (H)(oy + tb_fig_scale_coord(tb, (int)(pr->y2 - tb->fig_bounds.top)));
                if (s->bounds.right <= s->bounds.left + 16) s->bounds.right = s->bounds.left + 80;
                if (s->bounds.bottom <= s->bounds.top + 16) s->bounds.bottom = s->bounds.top + 20;
            }
        }
        tb->max_content_width = (scaled_w + 48 > tb->doc_width) ? (scaled_w + 48) : tb->doc_width;
        tb->doc_height = scaled_h + 80;
        return;
    }

    int max_w = tb->doc_width;
    int cur_y = 36; /* Start below the 32px navigation toolbar */
    for (int i = 0; i < tb->span_count; i++) {
        TAD_SPAN *s = &tb->spans[i];

        if (s->style.is_image) {
            int fig_w = s->style.img_w ? s->style.img_w : 576;
            int fig_h = s->style.img_h ? s->style.img_h : 180;
            if (fig_w < 200) fig_w = 200;
            if (fig_h < 40) fig_h = 40;

            int box_w = fig_w + 16;
            if (box_w < tb->doc_width - 40) box_w = tb->doc_width - 40;

            s->bounds.left = 16;
            s->bounds.top = cur_y;
            s->bounds.right = s->bounds.left + box_w;
            s->bounds.bottom = cur_y + fig_h + 46;
            if (s->bounds.right + 24 > max_w) max_w = s->bounds.right + 24;
            cur_y += fig_h + 52;
            continue;
        }

        int pitch = s->style.line_pitch;
        if (pitch <= 0) pitch = (s->style.font_size > 0) ? s->style.font_size + 6 : 20;

        int indent = s->style.indent;
        if (indent <= 0) indent = 10;

        if (s->style.is_hr) {
            s->bounds.left = indent;
            s->bounds.top = cur_y;
            s->bounds.right = tb->doc_width - 24;
            s->bounds.bottom = cur_y + pitch;
            cur_y += pitch;
            continue;
        }

        if (s->text[0] == '\0') {
            s->bounds.left = indent;
            s->bounds.top = cur_y;
            s->bounds.right = indent;
            s->bounds.bottom = cur_y + pitch;
            cur_y += pitch;
            continue;
        }

        int avail_w = tb->doc_width - indent - 24;
        if (avail_w < 80) avail_w = 80;
        int wrap_w = (s->style.is_vobj) ? (avail_w - 8) : avail_w;

        int num_lines = 1;
        int max_line_w = 0;
        if (s->style.font_id == 2 || !tb->wrap_text) {
            /* Monospace Preformatted Text or Unwrapped Mode:
             * Measure each explicit line separated by \n with respect to font/encoding */
            const char *q = s->text;
            num_lines = 0;
            while (*q) {
                num_lines++;
                const char *nl = strchr(q, '\n');
                int llen = nl ? (int)(nl - q) : (int)strlen(q);
                int lw = tc_calc_string_width(q, llen);
                if (lw > max_line_w) max_line_w = lw;
                if (!nl) break;
                q = nl + 1;
            }
            if (num_lines < 1) num_lines = 1;
        } else {
            /* Wrapped Mode: Wrap text and measure exact line width in pixels using TRON Code advances */
            TAD_WRAP_MEAS_CTX meas = { 0, 0 };
            tad_browser_wrap_text(s->text, wrap_w, tad_measure_wrap_cb, &meas);
            num_lines = (meas.line_count > 0) ? meas.line_count : 1;
            max_line_w = meas.max_line_w;
        }
        int span_h = num_lines * pitch + (s->style.is_vobj ? 4 : 0);

        int calc_w = 0;
        if (s->style.is_vobj || s->is_link) {
            /* Virtual Body Link Bounding Box matches exact string width with respect to encoding/language */
            calc_w = max_line_w + 6;
            if (calc_w > wrap_w) calc_w = wrap_w;
            if (calc_w < 32) calc_w = 32;
        } else {
            /* Standard text line / paragraph */
            if (tb->wrap_text && num_lines > 1) {
                calc_w = avail_w;
            } else {
                calc_w = max_line_w;
                if (calc_w > avail_w) calc_w = avail_w;
            }
        }

        s->bounds.left = indent;
        s->bounds.top = cur_y;
        s->bounds.right = indent + calc_w;
        s->bounds.bottom = cur_y + span_h;

        if (s->bounds.right + 24 > max_w) {
            max_w = s->bounds.right + 24;
        }

        cur_y += span_h;
    }
    tb->max_content_width = max_w;
    tb->doc_height = cur_y + 30;
}

static void render_figure_diagram(GDEV *dev, const TAD_SPAN *s, const RECT *cvs) {
    if (!dev || !s || !cvs) return;

    UB type = s->style.img_type;
    /* Auto-detect type from caption/src if type == 0 */
    if (type == 0) {
        const char *cap = s->style.img_caption;
        const char *src = s->style.img_src;
        if (strstr(cap, "タスク") || strstr(cap, "Task") || strstr(cap, "FSM") || strstr(src, "task") || strstr(cap, "стан") || strstr(cap, "proc")) type = 1;
        else if (strstr(cap, "ウィンドウ") || strstr(cap, "Window") || strstr(cap, "HMI") || strstr(src, "window") || strstr(cap, "вікн") || strstr(src, "hmi")) type = 2;
        else if (strstr(cap, "実身") || strstr(cap, "仮身") || strstr(cap, "Real") || strstr(cap, "Virtual") || strstr(src, "store") || strstr(cap, "об'єкт") || strstr(src, "fd")) type = 3;
        else if (strstr(cap, "TRONコード") || strstr(cap, "Code") || strstr(cap, "文字") || strstr(src, "tron_code") || strstr(cap, "шрифт")) type = 4;
        else if (strstr(cap, "図形") || strstr(cap, "Display") || strstr(cap, "DP") || strstr(src, "dp") || strstr(cap, "фігур") || strstr(src, "figure")) type = 5;
        else if (strstr(cap, "メモリ") || strstr(cap, "Memory") || strstr(cap, "JPL") || strstr(src, "indexfig") || strstr(cap, "пам'ят")) type = 6;
        else if (strstr(cap, "オーディオ") || strstr(cap, "Audio") || strstr(cap, "Meter") || strstr(src, "audio")) type = 7;
    }

    int mid_y = (cvs->top + cvs->bottom) / 2;
    int cvs_w = cvs->right - cvs->left;

    switch (type) {
        case 1: /* ── Type 1: Task State Transition FSM (μITRON / T-Kernel) ── */
            {
                int box_w = (cvs_w - 60) / 4;
                if (box_w > 90) box_w = 90;
                int b_h = 28;

                RECT b_dorm = { cvs->left + 8, mid_y - b_h/2, cvs->left + 8 + box_w, mid_y + b_h/2 };
                RECT b_rdy  = { b_dorm.right + 12, cvs->top + 6, b_dorm.right + 12 + box_w, cvs->top + 6 + b_h };
                RECT b_run  = { b_rdy.right + 12, mid_y - b_h/2, b_rdy.right + 12 + box_w, mid_y + b_h/2 };
                RECT b_wait = { b_dorm.right + 12, cvs->bottom - 6 - b_h, b_dorm.right + 12 + box_w, cvs->bottom - 6 };

                fill_rec(dev, &b_dorm, COLOR_LTGRAY); drw_rec(dev, &b_dorm);
                drw_tc_string(dev, b_dorm.left + 6, b_dorm.top + 6, "DORMANT", COLOR_DKGRAY, 0);

                fill_rec(dev, &b_rdy, COLOR_LTGRAY); drw_rec(dev, &b_rdy);
                drw_tc_string(dev, b_rdy.left + 12, b_rdy.top + 6, "READY", COLOR_BLUE, 0);

                fill_rec(dev, &b_run, COLOR_NAVY); drw_rec(dev, &b_run);
                drw_tc_string(dev, b_run.left + 10, b_run.top + 6, "RUNNING", COLOR_WHITE, 0);

                fill_rec(dev, &b_wait, COLOR_LTGRAY); drw_rec(dev, &b_wait);
                drw_tc_string(dev, b_wait.left + 8, b_wait.top + 6, "WAITING", COLOR_BLACK, 0);

                drw_lin(dev, b_dorm.right, b_dorm.top + 8, b_rdy.left, b_rdy.bottom - 4);
                drw_lin(dev, b_rdy.right, b_rdy.bottom - 4, b_run.left, b_run.top + 8);
                drw_lin(dev, b_run.left, b_run.bottom - 4, b_wait.right, b_wait.top + 8);
                drw_lin(dev, b_wait.left, b_wait.top + 8, b_rdy.left + 10, b_rdy.bottom);
            }
            break;

        case 2: /* ── Type 2: TRON HMI Window Geometry & Corner Resize Blueprint ── */
            {
                RECT w_box = { cvs->left + 10, cvs->top + 6, cvs->left + 220, cvs->bottom - 6 };
                fill_rec(dev, &w_box, COLOR_LTGRAY);
                drw_rec(dev, &w_box);

                RECT w_tb = { w_box.left + 2, w_box.top + 2, w_box.right - 2, w_box.top + 16 };
                fill_rec(dev, &w_tb, COLOR_NAVY);
                drw_tc_string(dev, w_tb.left + 4, w_tb.top + 1, "[■ Window Title]", COLOR_WHITE, 0);
                drw_tc_string(dev, w_tb.right - 12, w_tb.top + 1, "x", COLOR_WHITE, 0);

                RECT w_cl = { w_box.left + 4, w_tb.bottom + 2, w_box.right - 14, w_box.bottom - 4 };
                fill_rec(dev, &w_cl, COLOR_WHITE);
                drw_rec(dev, &w_cl);
                drw_tc_string(dev, w_cl.left + 4, w_cl.top + 6, "Client Viewport", COLOR_DKGRAY, 0);

                RECT w_sb = { w_box.right - 12, w_tb.bottom + 2, w_box.right - 2, w_box.bottom - 14 };
                fill_rec(dev, &w_sb, COLOR_LTGRAY); drw_rec(dev, &w_sb);
                RECT w_th = { w_sb.left + 1, w_sb.top + 8, w_sb.right - 1, w_sb.top + 20 };
                fill_rec(dev, &w_th, COLOR_DKGRAY);

                RECT w_rz = { w_box.right - 14, w_box.bottom - 14, w_box.right - 2, w_box.bottom - 2 };
                fill_rec(dev, &w_rz, COLOR_LTGRAY);
                drw_lin(dev, w_box.right - 12, w_box.bottom - 3, w_box.right - 3, w_box.bottom - 12);
                drw_lin(dev, w_box.right - 8,  w_box.bottom - 3, w_box.right - 3, w_box.bottom - 8);
                drw_lin(dev, w_box.right - 4,  w_box.bottom - 3, w_box.right - 3, w_box.bottom - 4);

                int anno_x = w_box.right + 15;
                drw_tc_string(dev, anno_x, cvs->top + 8, "▶ Titlebar + Close Button", COLOR_NAVY, 0);
                drw_tc_string(dev, anno_x, cvs->top + 26, "▶ Client Scroll Viewport", COLOR_BLACK, 0);
                drw_tc_string(dev, anno_x, cvs->top + 44, "▶ Right Scrollbar & Thumb", COLOR_DKGRAY, 0);
                drw_tc_string(dev, anno_x, cvs->top + 62, "▶ [▞] 16x16 Corner Resize Grip", COLOR_BLUE, 0);
            }
            break;

        case 3: /* ── Type 3: Real Body & Virtual Body Hyper-Tree ── */
            {
                RECT r_root = { cvs->left + 10, mid_y - 18, cvs->left + 130, mid_y + 18 };
                fill_rec(dev, &r_root, COLOR_NAVY);
                drw_rec(dev, &r_root);
                drw_tc_string(dev, r_root.left + 6, r_root.top + 3, "[実身 Real Body]", COLOR_WHITE, 0);
                drw_tc_string(dev, r_root.left + 6, r_root.top + 18, "ID #101: Cabinet", COLOR_WHITE, 0);

                int k_x = r_root.right + 40;
                int k_w = cvs->right - k_x - 10;
                if (k_w > 200) k_w = 200;

                RECT k1 = { k_x, cvs->top + 6, k_x + k_w, cvs->top + 24 };
                RECT k2 = { k_x, mid_y - 9, k_x + k_w, mid_y + 9 };
                RECT k3 = { k_x, cvs->bottom - 24, k_x + k_w, cvs->bottom - 6 };

                fill_rec(dev, &k1, COLOR_LTGRAY); drw_rec(dev, &k1);
                drw_tc_string(dev, k1.left + 6, k1.top + 3, "[仮身] 01_btron3_spec.tad", COLOR_BLUE, 0);

                fill_rec(dev, &k2, COLOR_LTGRAY); drw_rec(dev, &k2);
                drw_tc_string(dev, k2.left + 6, k2.top + 3, "[仮身] 05_kernel_core.tad", COLOR_BLUE, 0);

                fill_rec(dev, &k3, COLOR_LTGRAY); drw_rec(dev, &k3);
                drw_tc_string(dev, k3.left + 6, k3.top + 3, "[仮身] 07_gui_shell.tad", COLOR_BLUE, 0);

                drw_lin(dev, r_root.right, mid_y, k_x - 12, mid_y);
                drw_lin(dev, k_x - 12, k1.top + 9, k_x - 12, k3.top + 9);
                drw_lin(dev, k_x - 12, k1.top + 9, k1.left, k1.top + 9);
                drw_lin(dev, k_x - 12, k2.top + 9, k2.left, k2.top + 9);
                drw_lin(dev, k_x - 12, k3.top + 9, k3.left, k3.top + 9);
            }
            break;

        case 4: /* ── Type 4: TRON Multilingual Code Map ── */
            {
                int col_w = (cvs_w - 40) / 3;
                RECT c1 = { cvs->left + 10, cvs->top + 6, cvs->left + 10 + col_w, cvs->bottom - 6 };
                RECT c2 = { c1.right + 10, cvs->top + 6, c1.right + 10 + col_w, cvs->bottom - 6 };
                RECT c3 = { c2.right + 10, cvs->top + 6, cvs->right - 10, cvs->bottom - 6 };

                fill_rec(dev, &c1, COLOR_LTGRAY); drw_rec(dev, &c1);
                drw_tc_string(dev, c1.left + 6, c1.top + 4, "Plane 1: ASCII", COLOR_NAVY, 0);
                drw_tc_string(dev, c1.left + 6, c1.top + 22, "0x00..0x7F (8x16)", COLOR_BLACK, 0);
                drw_tc_string(dev, c1.left + 6, c1.top + 42, "A B C D E 1 2 3", COLOR_DKGRAY, 0);

                fill_rec(dev, &c2, COLOR_LTGRAY); drw_rec(dev, &c2);
                drw_tc_string(dev, c2.left + 6, c2.top + 4, "Plane 1: Cyrillic", COLOR_BLUE, 0);
                drw_tc_string(dev, c2.left + 6, c2.top + 22, "0x2700..0x27FF", COLOR_BLACK, 0);
                drw_tc_string(dev, c2.left + 6, c2.top + 42, "А Б В Є І Ї Ґ я", COLOR_NAVY, 0);

                fill_rec(dev, &c3, COLOR_LTGRAY); drw_rec(dev, &c3);
                drw_tc_string(dev, c3.left + 6, c3.top + 4, "Plane 1: JIS CJK", COLOR_BLACK, 0);
                drw_tc_string(dev, c3.left + 6, c3.top + 22, "0x2100+ (16x16)", COLOR_BLACK, 0);
                drw_tc_string(dev, c3.left + 6, c3.top + 42, "超漢字 漢 和 日本", COLOR_DKGRAY, 0);
            }
            break;

        case 5: /* ── Type 5: 2D Vector Geometry Primitives (DP) ── */
            {
                RECT g_r = { cvs->left + 15, cvs->top + 10, cvs->left + 95, cvs->bottom - 10 };
                fill_rec(dev, &g_r, COLOR_LTGRAY);
                drw_rec(dev, &g_r);
                drw_tc_string(dev, g_r.left + 8, g_r.top + 16, "Rectangle", COLOR_BLACK, 0);

                int cx = cvs->left + 160;
                int cy = mid_y;
                drw_lin(dev, cx - 35, cy, cx + 35, cy);
                drw_lin(dev, cx, cy - 30, cx, cy + 30);
                drw_tc_string(dev, cx + 5, cy - 20, "(x, y)", COLOR_NAVY, 0);

                int tx = cvs->left + 250;
                drw_lin(dev, tx, cvs->bottom - 10, tx + 35, cvs->top + 10);
                drw_lin(dev, tx + 35, cvs->top + 10, tx + 70, cvs->bottom - 10);
                drw_lin(dev, tx + 70, cvs->bottom - 10, tx, cvs->bottom - 10);
                drw_tc_string(dev, tx + 10, cvs->bottom - 26, "Polygon", COLOR_BLUE, 0);

                int el_x = cvs->right - 85;
                RECT el_r = { el_x, cvs->top + 10, cvs->right - 10, cvs->bottom - 10 };
                fill_rec(dev, &el_r, COLOR_LTGRAY);
                drw_rec(dev, &el_r);
                drw_tc_string(dev, el_r.left + 10, el_r.top + 16, "Ellipse", COLOR_DKGRAY, 0);
            }
            break;

        case 6: /* ── Type 6: NASA JPL Rule 3 Bounded Memory Pool ── */
            {
                int p_w = (cvs_w - 40) / 3;
                RECT m1 = { cvs->left + 10, cvs->top + 6, cvs->left + 10 + p_w, mid_y - 4 };
                RECT m2 = { m1.right + 10, cvs->top + 6, m1.right + 10 + p_w, mid_y - 4 };
                RECT m3 = { m2.right + 10, cvs->top + 6, cvs->right - 10, mid_y - 4 };

                fill_rec(dev, &m1, COLOR_LTGRAY); drw_rec(dev, &m1);
                drw_tc_string(dev, m1.left + 6, m1.top + 4, "T_CMPF: Fixed", COLOR_BLUE, 0);
                drw_tc_string(dev, m1.left + 6, m1.top + 18, "512 x 64B Blocks", COLOR_DKGRAY, 0);

                fill_rec(dev, &m2, COLOR_LTGRAY); drw_rec(dev, &m2);
                drw_tc_string(dev, m2.left + 6, m2.top + 4, "T_CMPV: Var Pool", COLOR_NAVY, 0);
                drw_tc_string(dev, m2.left + 6, m2.top + 18, "Static 256KB Arena", COLOR_DKGRAY, 0);

                fill_rec(dev, &m3, COLOR_LTGRAY); drw_rec(dev, &m3);
                drw_tc_string(dev, m3.left + 6, m3.top + 4, "Event Buffer", COLOR_BLACK, 0);
                drw_tc_string(dev, m3.left + 6, m3.top + 18, "256 EVT Slots", COLOR_DKGRAY, 0);

                RECT bar = { cvs->left + 10, mid_y + 4, cvs->right - 10, cvs->bottom - 6 };
                fill_rec(dev, &bar, COLOR_NAVY);
                drw_rec(dev, &bar);
                drw_tc_string(dev, bar.left + 10, bar.top + 4, "NASA JPL Safety Rule 3: Zero Post-Boot Dynamic malloc() Allowed", COLOR_WHITE, 0);
            }
            break;

        case 7: /* ── Type 7:  Stereo Audio Deck & Controls ── */
            {
                RECT deck = { cvs->left + 10, cvs->top + 6, cvs->left + 170, cvs->bottom - 6 };
                fill_rec(dev, &deck, COLOR_BLACK);
                drw_rec(dev, &deck);
                drw_tc_string(dev, deck.left + 12, mid_y - 8, "(◎)", COLOR_WHITE, 0);
                drw_lin(dev, deck.left + 40, mid_y, deck.right - 40, mid_y);
                drw_tc_string(dev, deck.right - 40, mid_y - 8, "(◎)", COLOR_WHITE, 0);
                drw_tc_string(dev, deck.left + 24, deck.bottom - 16, "TC-K Deck", COLOR_LTGRAY, 0);

                int m_x = deck.right + 15;
                int m_w = cvs->right - m_x - 10;
                RECT vu_l = { m_x, cvs->top + 10, m_x + m_w, cvs->top + 24 };
                RECT vu_r = { m_x, cvs->top + 30, m_x + m_w, cvs->top + 44 };

                fill_rec(dev, &vu_l, COLOR_LTGRAY); drw_rec(dev, &vu_l);
                RECT vu_l_bar = { vu_l.left + 2, vu_l.top + 2, vu_l.left + (m_w * 7)/10, vu_l.bottom - 2 };
                fill_rec(dev, &vu_l_bar, COLOR_NAVY);
                drw_tc_string(dev, vu_l.right - 45, vu_l.top + 1, "L: -2dB", COLOR_BLACK, 0);

                fill_rec(dev, &vu_r, COLOR_LTGRAY); drw_rec(dev, &vu_r);
                RECT vu_r_bar = { vu_r.left + 2, vu_r.top + 2, vu_r.left + (m_w * 6)/10, vu_r.bottom - 2 };
                fill_rec(dev, &vu_r_bar, COLOR_BLUE);
                drw_tc_string(dev, vu_r.right - 45, vu_r.top + 1, "R: -4dB", COLOR_BLACK, 0);

                drw_tc_string(dev, m_x, cvs->bottom - 18, "TRON HMI Standard Audio Instrument Deck", COLOR_DKGRAY, 0);
            }
            break;

        case 0:
        default: /* ── Type 0: Multi-Layer Architecture Stack ── */
            {
                int b_w = (cvs_w - 50) / 3;
                if (b_w > 140) b_w = 140;

                RECT b1 = { cvs->left + 10, cvs->top + 10, cvs->left + 10 + b_w, mid_y - 4 };
                fill_rec(dev, &b1, COLOR_LTGRAY);
                drw_rec(dev, &b1);
                drw_tc_string(dev, b1.left + 6, b1.top + 8, "TAD / Shell", COLOR_NAVY, 0);

                int arr1_x = b1.right + 2;
                drw_lin(dev, arr1_x, mid_y - 12, arr1_x + 14, mid_y - 12);
                drw_lin(dev, arr1_x + 14, mid_y - 12, arr1_x + 10, mid_y - 16);
                drw_lin(dev, arr1_x + 14, mid_y - 12, arr1_x + 10, mid_y - 8);

                RECT b2 = { arr1_x + 16, cvs->top + 10, arr1_x + 16 + b_w, mid_y - 4 };
                fill_rec(dev, &b2, COLOR_LTGRAY);
                drw_rec(dev, &b2);
                drw_tc_string(dev, b2.left + 6, b2.top + 8, "DP Graphics", COLOR_BLUE, 0);

                int arr2_x = b2.right + 2;
                drw_lin(dev, arr2_x, mid_y - 12, arr2_x + 14, mid_y - 12);
                drw_lin(dev, arr2_x + 14, mid_y - 12, arr2_x + 10, mid_y - 16);
                drw_lin(dev, arr2_x + 14, mid_y - 12, arr2_x + 10, mid_y - 8);

                RECT b3 = { arr2_x + 16, cvs->top + 10, cvs->right - 10, mid_y - 4 };
                fill_rec(dev, &b3, COLOR_LTGRAY);
                drw_rec(dev, &b3);
                drw_tc_string(dev, b3.left + 6, b3.top + 8, "μITRON Kernel", COLOR_BLACK, 0);

                RECT base = { cvs->left + 10, mid_y + 4, cvs->right - 10, cvs->bottom - 8 };
                fill_rec(dev, &base, COLOR_LTGRAY);
                drw_rec(dev, &base);
                drw_tc_string(dev, base.left + 10, base.top + 6, "NASA JPL Rule 3 Bounded Memory Engine (Zero Post-Boot malloc)", COLOR_DKGRAY, 0);
            }
            break;
    }
}

#if BTRON_HOSTED

#define MAX_GIF_PIXELS (2048 * 3000)
#define MAX_LZW_DICT 4096

static UH s_gif_prefix[MAX_LZW_DICT];
static UB s_gif_suffix[MAX_LZW_DICT];
static UB s_gif_stack[MAX_LZW_DICT + 1];
static UB s_gif_raw[MAX_GIF_PIXELS];

/* ── Native BTRON3 GIF Specification Diagram Decoder (NASA JPL Rule 3 Bounded) ── */
int decode_and_draw_gif(GDEV *dev, const char *filepath, int dst_x, int dst_y, int max_w, int max_h) {
    if (!dev || !filepath) return -1;
    FILE *fp = fopen(filepath, "rb");
    if (!fp) return -1;

    UB hdr[13];
    if (fread(hdr, 1, 13, fp) != 13) {
        fclose(fp);
        return -1;
    }

    if (memcmp(hdr, "GIF87a", 6) != 0 && memcmp(hdr, "GIF89a", 6) != 0) {
        fclose(fp);
        return -1;
    }

    UB flags = hdr[10];
    int has_gct = (flags & 0x80) != 0;
    int gct_size = 1 << ((flags & 0x07) + 1);

    UW gct[256];
    memset(gct, 0, sizeof(gct));

    if (has_gct) {
        UB gct_raw[768];
        if (fread(gct_raw, 1, gct_size * 3, fp) != (size_t)(gct_size * 3)) {
            fclose(fp);
            return -1;
        }
        for (int i = 0; i < gct_size; i++) {
            UB r = gct_raw[i * 3 + 0];
            UB g = gct_raw[i * 3 + 1];
            UB b = gct_raw[i * 3 + 2];
            gct[i] = (r << 16) | (g << 8) | b;
        }
    }

    int trans_idx = -1;
    int img_w = 0, img_h = 0;
    BOOL img_read = FALSE;

    while (!feof(fp)) {
        int b = fgetc(fp);
        if (b == EOF || b == 0x3B) break;

        if (b == 0x21) {
            /* Extension block */
            int ext_label = fgetc(fp);
            if (ext_label == EOF) break;
            int ext_err = 0;
            if (ext_label == 0xF9) {
                int block_size = fgetc(fp);
                if (block_size == EOF) break;
                if (block_size == 4) {
                    UB gce[4];
                    if (fread(gce, 1, 4, fp) != 4) break;
                    if (gce[0] & 0x01) {
                        trans_idx = gce[3];
                    }
                }
                while (1) {
                    int sub_len = fgetc(fp);
                    if (sub_len == EOF) { ext_err = 1; break; }
                    if (sub_len <= 0) break;
                    if (fseek(fp, sub_len, SEEK_CUR) != 0) { ext_err = 1; break; }
                }
            } else {
                while (1) {
                    int sub_len = fgetc(fp);
                    if (sub_len == EOF) { ext_err = 1; break; }
                    if (sub_len <= 0) break;
                    if (fseek(fp, sub_len, SEEK_CUR) != 0) { ext_err = 1; break; }
                }
            }
            if (ext_err) break;
        } else if (b == 0x2C) {
            /* Image Descriptor */
            UB desc[9];
            if (fread(desc, 1, 9, fp) != 9) break;

            img_w = desc[4] | (desc[5] << 8);
            img_h = desc[6] | (desc[7] << 8);
            UB iflags = desc[8];

            int has_lct = (iflags & 0x80) != 0;
            UW palette[256];
            memcpy(palette, gct, sizeof(palette));

            if (has_lct) {
                int lct_size = 1 << ((iflags & 0x07) + 1);
                UB lct_raw[768];
                if (fread(lct_raw, 1, lct_size * 3, fp) != (size_t)(lct_size * 3)) break;
                for (int i = 0; i < lct_size; i++) {
                    UB r = lct_raw[i * 3 + 0];
                    UB g = lct_raw[i * 3 + 1];
                    UB b = lct_raw[i * 3 + 2];
                    palette[i] = (r << 16) | (g << 8) | b;
                }
            } else if (!has_gct) {
                palette[0] = 0x00FFFFFF;
                palette[1] = 0x00000000;
            }

            int min_code_size = fgetc(fp);
            if (min_code_size == EOF) break;
            if (min_code_size < 2 || min_code_size > 8) min_code_size = 8;

            int clear_code = 1 << min_code_size;
            int eoi_code = clear_code + 1;
            int next_code = eoi_code + 1;
            int code_size = min_code_size + 1;
            int code_mask = (1 << code_size) - 1;

            for (int i = 0; i < clear_code; i++) {
                s_gif_prefix[i] = 0;
                s_gif_suffix[i] = (UB)i;
            }

            int bit_buf = 0;
            int bit_count = 0;
            int old_code = -1;
            int first_char = 0;
            int stack_top = 0;
            int pixel_count = 0;
            int total_pixels = img_w * img_h;
            if (total_pixels > MAX_GIF_PIXELS) total_pixels = MAX_GIF_PIXELS;

            UB sub_buf[256];
            int sub_len = 0;
            int sub_pos = 0;

            int sub_eof = 0;
            while (pixel_count < total_pixels && !sub_eof) {
                while (bit_count < code_size) {
                    if (sub_pos >= sub_len) {
                        sub_len = fgetc(fp);
                        if (sub_len <= 0) { sub_eof = 1; break; }
                        if (fread(sub_buf, 1, sub_len, fp) != (size_t)sub_len) { sub_eof = 1; break; }
                        sub_pos = 0;
                    }
                    bit_buf |= (sub_buf[sub_pos++] << bit_count);
                    bit_count += 8;
                }

                if (sub_eof || bit_count < code_size) break;

                int code = bit_buf & code_mask;
                bit_buf >>= code_size;
                bit_count -= code_size;

                if (code == clear_code) {
                    code_size = min_code_size + 1;
                    code_mask = (1 << code_size) - 1;
                    next_code = eoi_code + 1;
                    old_code = -1;
                    continue;
                }
                if (code == eoi_code) break;

                int cur_code = code;
                if (cur_code >= next_code) {
                    s_gif_stack[stack_top++] = (UB)first_char;
                    cur_code = old_code;
                }

                while (cur_code >= clear_code && cur_code < MAX_LZW_DICT) {
                    s_gif_stack[stack_top++] = s_gif_suffix[cur_code];
                    cur_code = s_gif_prefix[cur_code];
                }
                first_char = s_gif_suffix[cur_code];
                s_gif_stack[stack_top++] = (UB)first_char;

                while (stack_top > 0 && pixel_count < total_pixels) {
                    s_gif_raw[pixel_count++] = s_gif_stack[--stack_top];
                }

                if (old_code >= 0 && next_code < MAX_LZW_DICT) {
                    s_gif_prefix[next_code] = old_code;
                    s_gif_suffix[next_code] = (UB)first_char;
                    next_code++;
                    if (next_code > code_mask && code_size < 12) {
                        code_size++;
                        code_mask = (1 << code_size) - 1;
                    }
                }
                old_code = code;
            }

            /* Draw 1:1 Pixel-Perfect (Centered if max_w > img_w) */
            int draw_x = dst_x;
            if (max_w > img_w) {
                draw_x = dst_x + (max_w - img_w) / 2;
            }
            int draw_y = dst_y;

            for (int y = 0; y < img_h; y++) {
                int out_y = draw_y + y;
                /* Clip between toolbar (32px) and statusbar (height - 22px) */
                if (out_y < 32 || out_y >= dev->height - 22) continue;
                if (max_h > 0 && y >= max_h) break;

                for (int x = 0; x < img_w; x++) {
                    int out_x = draw_x + x;
                    if (out_x < dst_x || out_x >= dst_x + max_w) continue;
                    if (out_x < 0 || out_x >= dev->width) continue;

                    UB p_idx = s_gif_raw[y * img_w + x];
                    if (p_idx == trans_idx) continue;

                    UW col = palette[p_idx];
                    dev->pixels[out_y * dev->width + out_x] = BTRON_PIXEL_FB((COLOR)(0xFF000000 | col));
                }
            }

            img_read = TRUE;
            break;
        }
    }

    fclose(fp);
    return img_read ? 0 : -1;
}

#define MAX_PNG_IDAT (1024 * 1024 * 4)
#define MAX_PNG_RAW  (2048 * 2048 * 4)

static UB s_png_idat_buf[MAX_PNG_IDAT];
static UB s_png_decomp_buf[MAX_PNG_RAW];
static UB s_png_scan_buf[MAX_PNG_RAW];

static inline UB paeth_predictor(UB a, UB b, UB c) {
    int p = (int)a + (int)b - (int)c;
    int pa = abs(p - (int)a);
    int pb = abs(p - (int)b);
    int pc = abs(p - (int)c);
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

/* ── Native BTRON3 PNG Image Decoder (NASA JPL Rule 3 Bounded Static) ── */
int decode_and_draw_png(GDEV *dev, const char *filepath, int dst_x, int dst_y, int max_w, int max_h) {
    if (!dev || !filepath) return -1;
    FILE *fp = fopen(filepath, "rb");
    if (!fp) return -1;

    UB sig[8];
    if (fread(sig, 1, 8, fp) != 8 || sig[0] != 0x89 || sig[1] != 'P' || sig[2] != 'N' || sig[3] != 'G') {
        fclose(fp);
        return -1;
    }

    int img_w = 0, img_h = 0;
    int color_type = 0;
    int idat_len = 0;

    while (!feof(fp)) {
        UB chdr[8];
        if (fread(chdr, 1, 8, fp) != 8) break;
        UW clen = (chdr[0] << 24) | (chdr[1] << 16) | (chdr[2] << 8) | chdr[3];
        char ctype[5] = { chdr[4], chdr[5], chdr[6], chdr[7], 0 };

        if (strcmp(ctype, "IHDR") == 0) {
            UB ihdr[13];
            if (fread(ihdr, 1, 13, fp) != 13) break;
            img_w = (ihdr[0] << 24) | (ihdr[1] << 16) | (ihdr[2] << 8) | ihdr[3];
            img_h = (ihdr[4] << 24) | (ihdr[5] << 16) | (ihdr[6] << 8) | ihdr[7];
            color_type = ihdr[9];
            fseek(fp, 4, SEEK_CUR);
        } else if (strcmp(ctype, "IDAT") == 0) {
            if (idat_len + clen <= MAX_PNG_IDAT) {
                if (fread(s_png_idat_buf + idat_len, 1, clen, fp) == clen) {
                    idat_len += clen;
                }
            } else {
                fseek(fp, clen, SEEK_CUR);
            }
            fseek(fp, 4, SEEK_CUR);
        } else if (strcmp(ctype, "IEND") == 0) {
            break;
        } else {
            fseek(fp, clen + 4, SEEK_CUR);
        }
    }
    fclose(fp);

    if (img_w <= 0 || img_h <= 0 || idat_len <= 0) return -1;

    int bpp = 3;
    if (color_type == 6) bpp = 4;
    else if (color_type == 0) bpp = 1;
    else if (color_type == 2) bpp = 3;

    int row_bytes = img_w * bpp;
    int stride = row_bytes + 1;
    uLongf dest_len = MAX_PNG_RAW;

    if (uncompress(s_png_decomp_buf, &dest_len, s_png_idat_buf, idat_len) != Z_OK) {
        return -2;
    }

    /* Unfilter scanlines */
    for (int y = 0; y < img_h; y++) {
        UB *src_row = s_png_decomp_buf + y * stride;
        UB filter = src_row[0];
        UB *raw = src_row + 1;
        UB *dst = s_png_scan_buf + y * row_bytes;
        UB *prev = (y > 0) ? s_png_scan_buf + (y - 1) * row_bytes : NULL;

        switch (filter) {
            case 0:
                memcpy(dst, raw, row_bytes);
                break;
            case 1:
                for (int x = 0; x < row_bytes; x++) {
                    UB a = (x >= bpp) ? dst[x - bpp] : 0;
                    dst[x] = raw[x] + a;
                }
                break;
            case 2:
                for (int x = 0; x < row_bytes; x++) {
                    UB b = prev ? prev[x] : 0;
                    dst[x] = raw[x] + b;
                }
                break;
            case 3:
                for (int x = 0; x < row_bytes; x++) {
                    UB a = (x >= bpp) ? dst[x - bpp] : 0;
                    UB b = prev ? prev[x] : 0;
                    dst[x] = raw[x] + ((a + b) >> 1);
                }
                break;
            case 4:
                for (int x = 0; x < row_bytes; x++) {
                    UB a = (x >= bpp) ? dst[x - bpp] : 0;
                    UB b = prev ? prev[x] : 0;
                    UB c = (prev && x >= bpp) ? prev[x - bpp] : 0;
                    dst[x] = raw[x] + paeth_predictor(a, b, c);
                }
                break;
            default:
                memcpy(dst, raw, row_bytes);
                break;
        }
    }

    /* Draw 1:1 Pixel-Perfect (Centered horizontally if max_w > img_w) */
    int draw_x = dst_x;
    if (max_w > img_w) {
        draw_x = dst_x + (max_w - img_w) / 2;
    }
    int draw_y = dst_y;

    for (int y = 0; y < img_h; y++) {
        int out_y = draw_y + y;
        if (out_y < 32 || out_y >= dev->height - 22) continue;
        if (max_h > 0 && y >= max_h) break;

        for (int x = 0; x < img_w; x++) {
            int out_x = draw_x + x;
            if (out_x < dst_x || out_x >= dst_x + max_w) continue;
            if (out_x < 0 || out_x >= dev->width) continue;

            UB *pix_ptr = s_png_scan_buf + (y * row_bytes) + (x * bpp);
            COLOR col = COLOR_BLACK;

            if (bpp == 4) {
                UB r = pix_ptr[0];
                UB g = pix_ptr[1];
                UB b = pix_ptr[2];
                UB a = pix_ptr[3];
                if (a < 16) continue;
                col = (COLOR)(0xFF000000 | (r << 16) | (g << 8) | b);
            } else if (bpp == 3) {
                UB r = pix_ptr[0];
                UB g = pix_ptr[1];
                UB b = pix_ptr[2];
                col = (COLOR)(0xFF000000 | (r << 16) | (g << 8) | b);
            } else if (bpp == 1) {
                UB v = pix_ptr[0];
                col = (COLOR)(0xFF000000 | (v << 16) | (v << 8) | v);
            }

            dev->pixels[out_y * dev->width + out_x] = BTRON_PIXEL_FB(col);
        }
    }

    return 0;
}

#else

int decode_and_draw_gif(GDEV *dev, const char *filepath, int dst_x, int dst_y, int max_w, int max_h) {
    (void)dev; (void)filepath; (void)dst_x; (void)dst_y; (void)max_w; (void)max_h;
    return -1;
}

int decode_and_draw_png(GDEV *dev, const char *filepath, int dst_x, int dst_y, int max_w, int max_h) {
    (void)dev; (void)filepath; (void)dst_x; (void)dst_y; (void)max_w; (void)max_h;
    return -1;
}

#endif

static int decode_and_draw_image(GDEV *dev, const char *filepath, int dst_x, int dst_y, int max_w, int max_h) {
    if (!dev || !filepath) return -1;
    if (strstr(filepath, ".png") || strstr(filepath, ".PNG")) {
        return decode_and_draw_png(dev, filepath, dst_x, dst_y, max_w, max_h);
    }
    return decode_and_draw_gif(dev, filepath, dst_x, dst_y, max_w, max_h);
}

static int tb_blit_inline_img(GDEV *dev, int slot, int dst_x, int dst_y, int max_w, int max_h) {
    if (!dev || !dev->pixels || slot < 0 || slot >= TAD_INLINE_IMG_SLOTS) return -1;
    const TAD_INLINE_IMG *img = &s_inline_imgs[slot];
    if (!img->used || img->w <= 0 || img->h <= 0) return -1;
    int draw_w = (max_w > 0 && img->w > max_w) ? max_w : img->w;
    int draw_h = (max_h > 0 && img->h > max_h) ? max_h : img->h;
    for (int y = 0; y < draw_h; y++) {
        int py = dst_y + y;
        if (py < dev->clip.top || py >= dev->clip.bottom) continue;
        int sy = (y * img->h) / draw_h;
        for (int x = 0; x < draw_w; x++) {
            int px = dst_x + x;
            if (px < dev->clip.left || px >= dev->clip.right) continue;
            int sx = (x * img->w) / draw_w;
            dev->pixels[py * dev->width + px] = img->pixels[sy * img->w + sx];
        }
    }
    return 0;
}

static int resolve_and_draw_image(const TAD_BROWSER *tb, GDEV *dev, const TAD_SPAN *s, const RECT *cvs) {
    if (!dev || !s || !cvs || s->style.img_src[0] == '\0') return -1;

    int max_w = cvs->right - cvs->left;
    int max_h = cvs->bottom - cvs->top;

    /* 0. Inline decoded TS_IMAGE (0xFFE5) bitmap slot */
    if (strncmp(s->style.img_src, "@inline:", 8) == 0) {
        int slot = atoi(s->style.img_src + 8);
        return tb_blit_inline_img(dev, slot, cvs->left + 2, cvs->top + 2, max_w - 4, max_h - 4);
    }

    char candidate[256];

    /* 1. Direct path as specified */
    if (decode_and_draw_image(dev, s->style.img_src, cvs->left + 2, cvs->top + 2, max_w - 4, max_h - 4) == 0) {
        return 0;
    }

    /* 2. Relative to tb->file_path */
    if (tb && tb->file_path[0] != '\0') {
        char doc_dir[256];
        strncpy(doc_dir, tb->file_path, sizeof(doc_dir) - 1);
        doc_dir[sizeof(doc_dir) - 1] = '\0';
        char *last_slash = strrchr(doc_dir, '/');
        if (last_slash) {
            *last_slash = '\0';
            snprintf(candidate, sizeof(candidate), "%s/%s", doc_dir, s->style.img_src);
            if (decode_and_draw_image(dev, candidate, cvs->left + 2, cvs->top + 2, max_w - 4, max_h - 4) == 0) {
                return 0;
            }
        }
    }

    /* 3. Substituted tad_bin/ -> source trees */
    if (tb && tb->file_path[0] != '\0') {
        const char *p = tb->file_path;
        if (strncmp(p, "tad_bin/", 8) == 0) {
            const char *src_dirs[] = { "doc", "b-hmi", "b-system", "b-free", "t-kernel", NULL };
            for (int i = 0; src_dirs[i]; i++) {
                char doc_dir[256];
                snprintf(doc_dir, sizeof(doc_dir), "%s/%s", src_dirs[i], p + 8);
                char *last_slash = strrchr(doc_dir, '/');
                if (last_slash) {
                    *last_slash = '\0';
                    snprintf(candidate, sizeof(candidate), "%s/%s", doc_dir, s->style.img_src);
                    if (decode_and_draw_image(dev, candidate, cvs->left + 2, cvs->top + 2, max_w - 4, max_h - 4) == 0) {
                        return 0;
                    }
                }
            }
        }
    }

    /* 4. Common specification directories */
    const char *common_dirs[] = {
        "tad_bin/b-hmi",
        "b-hmi",
        "tad_bin/b-system",
        "b-system",
        "tad_bin/b-spec",
        "b-spec",
        "tad_bin/b-free",
        "b-free",
        "tad_bin/t-kernel",
        "t-kernel",
        "tad_bin/b-book",
        "b-book",
        NULL
    };

    for (int i = 0; common_dirs[i]; i++) {
        snprintf(candidate, sizeof(candidate), "%s/%s", common_dirs[i], s->style.img_src);
        if (decode_and_draw_image(dev, candidate, cvs->left + 2, cvs->top + 2, max_w - 4, max_h - 4) == 0) {
            return 0;
        }
    }

    return -1;
}

typedef struct {
    GDEV *dev;
    H x;
    H y;
    H pitch;
    COLOR text_col;
} TAD_PAINT_WRAP_CTX;

static void paint_wrap_line_cb(const char *line_str, int line_len, H line_w, int line_idx, void *user_data) {
    (void)line_len;
    (void)line_w;
    TAD_PAINT_WRAP_CTX *ctx = (TAD_PAINT_WRAP_CTX*)user_data;
    H line_y = ctx->y + line_idx * ctx->pitch;
    if (line_y + ctx->pitch >= ctx->dev->clip.top && line_y < ctx->dev->clip.bottom) {
        drw_tc_string(ctx->dev, ctx->x, line_y, line_str, ctx->text_col, 0x00000000);
    }
}

#define TMENU_HDR_FILE          0
#define TMENU_HDR_VIEW          1
#define TMENU_HDR_VOBJ          2
#define TMENU_HDR_HELP          3
#define MAX_TAD_FILES           32

static void tad_sync_menu_state(TAD_BROWSER *tb) {
    if (!tb) return;
    tb->active_menu = tb->menu_bar.active_menu;
    tb->hover_menu = tb->menu_bar.hover_menu;
    tb->hover_item = tb->menu_bar.hover_item;
    tb->hover_submenu = tb->menu_bar.hover_subitem;
}

static void tad_init_menu_bar(TAD_BROWSER *tb) {
    if (!tb) return;
    app_menu_init(&tb->menu_bar, APP_MENU_STYLE_CLASSIC_3D);

    int h0 = app_menu_add_header(&tb->menu_bar, "ファイル(F)", 104);
    app_menu_add_submenu_item(&tb->menu_bar, h0, "開く (Open Document...) ▶", TCMD_FILE_OPEN_CASCADE, 1);
    app_menu_add_separator(&tb->menu_bar, h0);
    app_menu_add_item(&tb->menu_bar, h0, "閉じる (Close Window)", "Ctrl+Q", TCMD_FILE_CLOSE, TRUE);

    int h1 = app_menu_add_header(&tb->menu_bar, "表示(V)", 72);
    app_menu_add_item(&tb->menu_bar, h1, "戻る (Back)", "Alt+Left", TCMD_VIEW_BACK, TRUE);
    app_menu_add_item(&tb->menu_bar, h1, "進む (Forward)", "Alt+Right", TCMD_VIEW_FORWARD, TRUE);
    app_menu_add_item(&tb->menu_bar, h1, "ホーム / 先頭 (Home)", "Alt+Home", TCMD_VIEW_HOME, TRUE);
    app_menu_add_item(&tb->menu_bar, h1, "再読込 (Reload)", "Ctrl+R", TCMD_VIEW_RELOAD, TRUE);
    app_menu_add_separator(&tb->menu_bar, h1);
    app_menu_add_item(&tb->menu_bar, h1, "拡大 (Zoom In)", "+", TCMD_VIEW_ZOOM_IN, TRUE);
    app_menu_add_item(&tb->menu_bar, h1, "縮小 (Zoom Out)", "-", TCMD_VIEW_ZOOM_OUT, TRUE);
    app_menu_add_item(&tb->menu_bar, h1, "標準サイズ (100%)", "0", TCMD_VIEW_ZOOM_100, TRUE);
    app_menu_add_separator(&tb->menu_bar, h1);
    app_menu_add_item(&tb->menu_bar, h1, "行折り返し (Wrap Text)", "Ctrl+W", TCMD_VIEW_WRAP_TOGGLE, TRUE);
    app_menu_set_item_checked(&tb->menu_bar, TCMD_VIEW_WRAP_TOGGLE, tb->wrap_text);

    int h2 = app_menu_add_header(&tb->menu_bar, "仮身(O)", 72);
    app_menu_add_item(&tb->menu_bar, h2, "リンク先を開く (Follow Fusen)", "Enter", TCMD_VOBJ_FOLLOW, TRUE);
    app_menu_add_item(&tb->menu_bar, h2, "別窓で開く (New Window)", "", TCMD_VOBJ_OPEN_NEW, TRUE);
    app_menu_add_item(&tb->menu_bar, h2, "実身キャビネットで表示", "Ctrl+O", TCMD_VOBJ_CABINET, TRUE);

    int h3 = app_menu_add_header(&tb->menu_bar, "ヘルプ(H)", 88);
    app_menu_add_item(&tb->menu_bar, h3, "TADブラウザ について (About)", "", TCMD_HELP_ABOUT, TRUE);
    app_menu_add_item(&tb->menu_bar, h3, "BTRON 仕様書 (TAD Spec...)", "", TCMD_HELP_SPEC, TRUE);

    tad_sync_menu_state(tb);
}

static int tad_scan_available_files(char files[MAX_TAD_FILES][64]) {
    int count = 0;
#if BTRON_HOSTED
    const char *dirs[] = { "tad_bin", "tad_bin/shared_data", "tad_bin/os_spec/kernel", "assets" };
    for (int d = 0; d < 4 && count < MAX_TAD_FILES; d++) {
        DIR *dir = opendir(dirs[d]);
        if (!dir) continue;
        struct dirent *de;
        while ((de = readdir(dir)) != NULL && count < MAX_TAD_FILES) {
            if (de->d_name[0] == '.') continue;
            size_t l = strlen(de->d_name);
            if (l > 4 && strcmp(de->d_name + l - 4, ".tad") == 0) {
                snprintf(files[count], 64, "%s/%s", dirs[d], de->d_name);
                count++;
            }
        }
        closedir(dir);
    }
#endif
    if (count == 0) {
        static const char *defaults[] = {
            "tad_bin/01_btron_overview.tad",
            "tad_bin/02_micro_tkernel_intro.tad",
            "tad_bin/03_bfree_os_book.tad",
            "tad_bin/shared_data/data_type.tad",
            "tad_bin/shared_data/segment_record.tad",
            "tad_bin/os_spec/kernel/tk_cre_tsk.tad"
        };
        for (int i = 0; i < 6; i++) {
            strncpy(files[count], defaults[i], 63);
            files[count][63] = '\0';
            count++;
        }
    }
    return count;
}

WND* open_tad_browser_about_window(void) {
    return app_menu_create_about_dialog("TAD Browser", "実身閲覧",
                                        "Cleanroom BTRON Document Viewer",
                                        "Brought to B-System by 5HT",
                                        260, 180);
}

/* ── Windows 95 vertical scrollbar (right gutter), Terminal-style arrows ────
 * Arrow click steps, track click pages, thumb drag scrolls proportionally, and
 * the mouse wheel scrolls the content. When the document fits the thumb fills
 * the track and the arrows render greyed rather than the bar being hidden. */
#define TAD_SB_W   16
#define TAD_SB_BTN 16
#define TAD_SB_TOP 48
#define TAD_HSB_H  16
#define TAD_HSB_BTN 16

typedef struct {
    RECT  bar, up_btn, dn_btn, thumb;
    int   track_top, track_bot;
    BOOL  overflow;
} tad_sbar_t;

static void tad_sbar_layout(TAD_BROWSER *tb, GDEV *dev, tad_sbar_t *sb) {
    int bar_top = TAD_SB_TOP;
    int bar_bot = dev->height - 22 - (tb_show_hsb(tb) ? TAD_HSB_H : 0);
    sb->bar.left = dev->width - TAD_SB_W;   sb->bar.top = bar_top;
    sb->bar.right = dev->width;             sb->bar.bottom = bar_bot;
    sb->up_btn.left = sb->bar.left; sb->up_btn.right = sb->bar.right;
    sb->up_btn.top = bar_top;       sb->up_btn.bottom = bar_top + TAD_SB_BTN;
    sb->dn_btn.left = sb->bar.left;  sb->dn_btn.right = sb->bar.right;
    sb->dn_btn.top = bar_bot - TAD_SB_BTN; sb->dn_btn.bottom = bar_bot;
    sb->track_top = bar_top + TAD_SB_BTN;
    sb->track_bot = bar_bot - TAD_SB_BTN;
    int track_h = sb->track_bot - sb->track_top;
    if (track_h < 1) track_h = 1;

    int max_scroll = tb->doc_height - tb->page_height;
    if (max_scroll < 0) max_scroll = 0;
    sb->overflow = (max_scroll > 0 && bar_bot > bar_top + 2 * TAD_SB_BTN);

    int th_h, ty;
    if (sb->overflow && tb->doc_height > 0) {
        th_h = (tb->page_height * track_h) / tb->doc_height;
        if (th_h < 15) th_h = 15;
        if (th_h > track_h) th_h = track_h;
        int sy = tb->scroll_y;
        if (sy < 0) sy = 0;
        if (sy > max_scroll) sy = max_scroll;
        ty = sb->track_top + (sy * (track_h - th_h)) / max_scroll;
    } else {
        th_h = track_h;
        ty = sb->track_top;
    }
    sb->thumb.left = sb->bar.left + 2; sb->thumb.right = sb->bar.right - 2;
    sb->thumb.top = ty;                sb->thumb.bottom = ty + th_h;
}

static void tad_set_scroll_clamped(TAD_BROWSER *tb, int ns) {
    int max_scroll = tb->doc_height - tb->page_height;
    if (max_scroll < 0) max_scroll = 0;
    if (ns < 0) ns = 0;
    if (ns > max_scroll) ns = max_scroll;
    tb->scroll_y = ns;
}

typedef struct {
    RECT  bar, left_btn, right_btn, thumb;
    int   track_left, track_right;
    BOOL  overflow;
} tad_hsbar_t;

static void tad_hsbar_layout(TAD_BROWSER *tb, GDEV *dev, tad_hsbar_t *sb) {
    int bar_left = 0;
    int bar_right = dev->width - TAD_SB_W;
    int bar_top = dev->height - 22 - TAD_HSB_H;
    int bar_bot = dev->height - 22;

    sb->bar.left = bar_left;   sb->bar.top = bar_top;
    sb->bar.right = bar_right; sb->bar.bottom = bar_bot;

    sb->left_btn.left = bar_left; sb->left_btn.right = bar_left + TAD_HSB_BTN;
    sb->left_btn.top = bar_top;   sb->left_btn.bottom = bar_bot;

    sb->right_btn.left = bar_right - TAD_HSB_BTN; sb->right_btn.right = bar_right;
    sb->right_btn.top = bar_top;   sb->right_btn.bottom = bar_bot;

    sb->track_left = bar_left + TAD_HSB_BTN;
    sb->track_right = bar_right - TAD_HSB_BTN;
    int track_w = sb->track_right - sb->track_left;
    if (track_w < 1) track_w = 1;

    int max_scroll = tb->max_content_width - tb->page_width;
    if (max_scroll < 0) max_scroll = 0;
    sb->overflow = (max_scroll > 0 && bar_right > bar_left + 2 * TAD_HSB_BTN);

    int th_w, tx;
    if (sb->overflow && tb->max_content_width > 0) {
        th_w = (tb->page_width * track_w) / tb->max_content_width;
        if (th_w < 15) th_w = 15;
        if (th_w > track_w) th_w = track_w;
        int sx = tb->scroll_x;
        if (sx < 0) sx = 0;
        if (sx > max_scroll) sx = max_scroll;
        tx = sb->track_left + (sx * (track_w - th_w)) / max_scroll;
    } else {
        th_w = track_w;
        tx = sb->track_left;
    }
    sb->thumb.left = tx;              sb->thumb.right = tx + th_w;
    sb->thumb.top = sb->bar.top + 2;  sb->thumb.bottom = sb->bar.bottom - 2;
}

static void tad_set_hscroll_clamped(TAD_BROWSER *tb, int ns) {
    int max_scroll = tb->max_content_width - tb->page_width;
    if (max_scroll < 0) max_scroll = 0;
    if (ns < 0) ns = 0;
    if (ns > max_scroll) ns = max_scroll;
    tb->scroll_x = ns;
}

static void tad_draw_hscrollbar(TAD_BROWSER *tb, GDEV *dev) {
    if (dev->height <= 90 || dev->width <= 60) return;
    tad_hsbar_t sb;
    tad_hsbar_layout(tb, dev, &sb);
    const int sx = sb.bar.left, sy = sb.bar.top, sw = sb.bar.right - sb.bar.left;
    const COLOR btn_pen = sb.overflow ? COLOR_BLACK : COLOR_DKGRAY;

    fill_rec(dev, &sb.bar, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_lin(dev, sx, sy, sx + sw, sy);
    drw_lin(dev, sx + TAD_HSB_BTN, sy, sx + TAD_HSB_BTN, sy + TAD_HSB_H - 1);
    drw_lin(dev, sx + sw - TAD_HSB_BTN, sy, sx + sw - TAD_HSB_BTN, sy + TAD_HSB_H - 1);

    fill_rec(dev, &sb.left_btn, COLOR_LTGRAY);
    drw_rec(dev, &sb.left_btn);
    set_col(dev, btn_pen, COLOR_LTGRAY);
    drw_lin(dev, sx + 4, sy + 8, sx + 11, sy + 4);
    drw_lin(dev, sx + 4, sy + 8, sx + 11, sy + 12);
    drw_lin(dev, sx + 11, sy + 4, sx + 11, sy + 12);

    const int rx = sb.right_btn.left;
    fill_rec(dev, &sb.right_btn, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_rec(dev, &sb.right_btn);
    set_col(dev, btn_pen, COLOR_LTGRAY);
    drw_lin(dev, rx + 11, sy + 8, rx + 4, sy + 4);
    drw_lin(dev, rx + 11, sy + 8, rx + 4, sy + 12);
    drw_lin(dev, rx + 4, sy + 4, rx + 4, sy + 12);

    fill_rec(dev, &sb.thumb, sb.overflow ? COLOR_GRAY : COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_rec(dev, &sb.thumb);
    drw_lin(dev, sb.thumb.left, sb.thumb.top, sb.thumb.right - 1, sb.thumb.top);
    drw_lin(dev, sb.thumb.left, sb.thumb.top, sb.thumb.left, sb.thumb.bottom - 1);
    drw_lin(dev, sb.thumb.left, sb.thumb.bottom - 1, sb.thumb.right - 1, sb.thumb.bottom - 1);
    drw_lin(dev, sb.thumb.right - 1, sb.thumb.top, sb.thumb.right - 1, sb.thumb.bottom - 1);

    /* Corner junction between vertical and horizontal scrollbars */
    RECT corner = { dev->width - TAD_SB_W, sy, dev->width, sy + TAD_HSB_H };
    fill_rec(dev, &corner, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_rec(dev, &corner);
}

static void tad_draw_scrollbar(TAD_BROWSER *tb, GDEV *dev) {
    if (dev->height <= 75) return;
    tad_sbar_t sb;
    tad_sbar_layout(tb, dev, &sb);
    const int sx = sb.bar.left, sy = sb.bar.top, sh = sb.bar.bottom - sb.bar.top;
    const COLOR btn_pen = sb.overflow ? COLOR_BLACK : COLOR_DKGRAY;

    fill_rec(dev, &sb.bar, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_lin(dev, sx, sy + TAD_SB_BTN, sx + TAD_SB_W - 1, sy + TAD_SB_BTN);
    drw_lin(dev, sx, sy + sh - TAD_SB_BTN, sx + TAD_SB_W - 1, sy + sh - TAD_SB_BTN);

    fill_rec(dev, &sb.up_btn, COLOR_LTGRAY);
    drw_rec(dev, &sb.up_btn);
    set_col(dev, btn_pen, COLOR_LTGRAY);
    drw_lin(dev, sx + 8, sy + 4, sx + 4, sy + 11);
    drw_lin(dev, sx + 8, sy + 4, sx + 12, sy + 11);
    drw_lin(dev, sx + 4, sy + 11, sx + 12, sy + 11);

    const int dy_b = sy + sh - TAD_SB_BTN;
    fill_rec(dev, &sb.dn_btn, COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_rec(dev, &sb.dn_btn);
    set_col(dev, btn_pen, COLOR_LTGRAY);
    drw_lin(dev, sx + 4, dy_b + 5, sx + 12, dy_b + 5);
    drw_lin(dev, sx + 4, dy_b + 5, sx + 8, dy_b + 12);
    drw_lin(dev, sx + 12, dy_b + 5, sx + 8, dy_b + 12);

    fill_rec(dev, &sb.thumb, sb.overflow ? COLOR_GRAY : COLOR_LTGRAY);
    set_col(dev, COLOR_BLACK, COLOR_LTGRAY);
    drw_rec(dev, &sb.thumb);
    drw_lin(dev, sb.thumb.left, sb.thumb.top, sb.thumb.right - 1, sb.thumb.top);
    drw_lin(dev, sb.thumb.left, sb.thumb.top, sb.thumb.left, sb.thumb.bottom - 1);
    drw_lin(dev, sb.thumb.left, sb.thumb.bottom - 1, sb.thumb.right - 1, sb.thumb.bottom - 1);
    drw_lin(dev, sb.thumb.right - 1, sb.thumb.top, sb.thumb.right - 1, sb.thumb.bottom - 1);
}

void tad_browser_paint(TAD_BROWSER *tb, GDEV *dev, const RECT *client_rect) {
    if (!tb || !dev || !client_rect) return;

    int view_w = client_rect->right - client_rect->left;
    if (view_w > 100 && tb->doc_width != view_w) {
        tad_browser_layout(tb, view_w);
    }

    /* Background Fill */
    RECT bg = { 0, 0, dev->width, dev->height };
    fill_rec(dev, &bg, COLOR_WHITE);

    int content_bot = dev->height - 22 - (tb_show_hsb(tb) ? TAD_HSB_H : 0);
    tb->page_height = content_bot - 48; /* Account for Menu Bar, Toolbar & status bar */
    tb->page_width = dev->width - TAD_SB_W;

    int max_scroll = tb->doc_height - tb->page_height;
    if (max_scroll < 0) max_scroll = 0;
    if (tb->scroll_y > max_scroll) tb->scroll_y = max_scroll;
    if (tb->scroll_y < 0) tb->scroll_y = 0;

    int max_hscroll = tb->max_content_width - tb->page_width;
    if (max_hscroll < 0) max_hscroll = 0;
    if (tb->wrap_text && !tb->is_figure_tad) {
        tb->scroll_x = 0;
    } else {
        if (tb->scroll_x > max_hscroll) tb->scroll_x = max_hscroll;
        if (tb->scroll_x < 0) tb->scroll_x = 0;
    }

    /* ── Render Visible Document Spans (Strictly Clipped to Content Viewport) ── */
    RECT orig_clip = dev->clip;
    RECT content_clip = { 0, 48, dev->width - TAD_SB_W, content_bot };
    set_clip(dev, &content_clip);

    if (tb->is_figure_tad) {
        /* ── 2D Figure Canvas Renderer (Chokanji TS_FIG / TS_FPRIM / TS_FDEF) ── */
        int ox = 16 - tb->scroll_x;
        int oy = 56 - tb->scroll_y;
        int fw = (int)(tb->fig_bounds.right - tb->fig_bounds.left);
        int fh = (int)(tb->fig_bounds.bottom - tb->fig_bounds.top);
        if (fw <= 0) fw = 640;
        if (fh <= 0) fh = 480;
        RECT sheet = {
            (H)ox, (H)oy,
            (H)(ox + tb_fig_scale_coord(tb, fw)),
            (H)(oy + tb_fig_scale_coord(tb, fh))
        };
        fill_rec(dev, &sheet, tb->fig_bg ? tb->fig_bg : COLOR_WHITE);
        set_col(dev, COLOR_GRAY, COLOR_WHITE);
        drw_rec(dev, &sheet);

        for (int i = 0; i < tb->fig_prim_count; i++) {
            const TAD_FIG_PRIM *pr = &tb->fig_prims[i];
            int sx1 = ox + tb_fig_scale_coord(tb, (int)(pr->x1 - tb->fig_bounds.left));
            int sy1 = oy + tb_fig_scale_coord(tb, (int)(pr->y1 - tb->fig_bounds.top));
            int sx2 = ox + tb_fig_scale_coord(tb, (int)(pr->x2 - tb->fig_bounds.left));
            int sy2 = oy + tb_fig_scale_coord(tb, (int)(pr->y2 - tb->fig_bounds.top));

            if (pr->kind == TAD_FPRIM_LINE) {
                if ((sy1 < 48 && sy2 < 48) || (sy1 >= content_bot && sy2 >= content_bot)) continue;
                if ((sx1 < 0 && sx2 < 0) || (sx1 >= content_clip.right && sx2 >= content_clip.right)) continue;
                set_col(dev, pr->stroke_col ? pr->stroke_col : COLOR_BLACK, COLOR_WHITE);
                drw_lin(dev, (H)sx1, (H)sy1, (H)sx2, (H)sy2);
            } else {
                if (sy2 < 48 || sy1 >= content_bot) continue;
                if (sx2 < 0 || sx1 >= content_clip.right) continue;
                RECT r = { (H)sx1, (H)sy1, (H)sx2, (H)sy2 };
                if (pr->kind == TAD_FPRIM_OVAL) {
                    if (pr->has_fill) fill_ovl(dev, &r, pr->fill_col);
                    if (pr->has_stroke) { set_col(dev, pr->stroke_col, COLOR_WHITE); drw_ovl(dev, &r); }
                } else if (pr->kind == TAD_FPRIM_RECT || pr->kind == TAD_FPRIM_RRECT) {
                    if (pr->has_fill) fill_rec(dev, &r, pr->fill_col);
                    if (pr->has_stroke) { set_col(dev, pr->stroke_col, COLOR_WHITE); drw_rec(dev, &r); }
                } else if (pr->kind == TAD_FPRIM_TEXT && pr->span_idx < (UH)tb->span_count) {
                    const TAD_SPAN *s = &tb->spans[pr->span_idx];
                    if (s->text[0] != '\0') {
                        /* Clip strictly to the text frame bounds intersected with content_clip */
                        RECT tclip;
                        tclip.left   = (sx1 > content_clip.left) ? (H)sx1 : content_clip.left;
                        tclip.top    = (sy1 > content_clip.top)  ? (H)sy1 : content_clip.top;
                        tclip.right  = (sx2 + 4 < content_clip.right) ? (H)(sx2 + 4) : content_clip.right;
                        tclip.bottom = (sy2 + 4 < content_clip.bottom) ? (H)(sy2 + 4) : content_clip.bottom;
                        if (tclip.right > tclip.left && tclip.bottom > tclip.top) {
                            set_clip(dev, &tclip);
                            COLOR tc = s->style.color ? s->style.color : COLOR_BLACK;
                            /* Count lines to distribute cleanly inside the text box */
                            int nlines = 1;
                            for (const char *q = s->text; *q; q++) if (*q == '\n') nlines++;
                            int box_h = sy2 - sy1;
                            int lstep = (nlines > 1 && box_h > 0) ? (box_h / nlines) : 17;
                            if (lstep < 15) lstep = 15;
                            const char *lp = s->text;
                            int ly = sy1;
                            while (*lp && ly < tclip.bottom) {
                                const char *le = strchr(lp, '\n');
                                int llen = le ? (int)(le - lp) : (int)strlen(lp);
                                char line_tmp[512];
                                if (llen > (int)sizeof(line_tmp) - 1) llen = (int)sizeof(line_tmp) - 1;
                                memcpy(line_tmp, lp, (size_t)llen);
                                line_tmp[llen] = '\0';
                                if (llen > 0) {
                                    drw_tc_string(dev, (H)sx1, (H)ly, line_tmp, tc, 0x00000000);
                                }
                                ly += lstep;
                                if (!le) break;
                                lp = le + 1;
                            }
                            set_clip(dev, &content_clip);
                        }
                    }
                } else if (pr->kind == TAD_FPRIM_VOBJ && pr->span_idx < (UH)tb->span_count) {
                    const TAD_SPAN *s = &tb->spans[pr->span_idx];
                    if (r.right <= r.left + 16) r.right = r.left + 80;
                    if (r.bottom <= r.top + 16) r.bottom = r.top + 20;
                    fill_rec(dev, &r, (tb->hovered_link_idx == (int)pr->span_idx) ? COLOR_LTGRAY : pr->fill_col);
                    set_col(dev, COLOR_NAVY, COLOR_WHITE);
                    drw_rec(dev, &r);
                    drw_tc_string(dev, r.left + 4, r.top + 2, s->text, COLOR_BLUE, 0x00000000);
                } else if (pr->kind == TAD_FPRIM_IMAGE && pr->span_idx < (UH)tb->span_count) {
                    const TAD_SPAN *s = &tb->spans[pr->span_idx];
                    resolve_and_draw_image(tb, dev, s, &r);
                }
            }
        }
        set_col(dev, COLOR_BLACK, COLOR_WHITE);
    } else for (int i = 0; i < tb->span_count; i++) {
        TAD_SPAN *s = &tb->spans[i];
        int vy = s->bounds.top - tb->scroll_y;
        int vx = s->bounds.left - (tb->wrap_text ? 0 : tb->scroll_x);
        int span_h = s->bounds.bottom - s->bounds.top;
        int span_w = s->bounds.right - s->bounds.left;

        /* Skip items entirely outside the vertical viewport */
        if (vy + span_h < 48 || vy >= content_bot) continue;

        if (s->style.is_image) {
            /* ── BTRON3 Figure / Picture Box Container (TS_FPRIM 0xFFB0 SubID 10) ── */
            RECT pic_box = { vx, vy, vx + span_w, vy + span_h - 4 };
            fill_rec(dev, &pic_box, COLOR_LTGRAY);
            drw_rec(dev, &pic_box);

            /* Title Header */
            RECT hdr = { pic_box.left, pic_box.top, pic_box.right, pic_box.top + 20 };
            fill_rec(dev, &hdr, COLOR_NAVY);
            char hdr_title[128];
            snprintf(hdr_title, sizeof(hdr_title), "[🖼 %s]", s->style.img_src[0] ? s->style.img_src : "BTRON3 図形・実身画像");
            drw_tc_string(dev, hdr.left + 8, hdr.top + 3, hdr_title, COLOR_WHITE, 0x00000000);

            /* Canvas Area */
            RECT cvs = { pic_box.left + 4, pic_box.top + 22, pic_box.right - 4, pic_box.bottom - 22 };
            fill_rec(dev, &cvs, COLOR_WHITE);
            drw_rec(dev, &cvs);

            /* Decode and render exact specification GIF/PNG diagram */
            int ret = resolve_and_draw_image(tb, dev, s, &cvs);
            if (ret != 0) {
                render_figure_diagram(dev, s, &cvs);
            }

            /* Caption */
            drw_tc_string(dev, pic_box.left + 8, pic_box.bottom - 17, s->style.img_caption[0] ? s->style.img_caption : "BTRON3 Figure Segment", COLOR_BLACK, 0x00000000);
        } else if (s->style.is_hr) {
            /* Vector horizontal separator */
            drw_lin(dev, vx, vy + 6, vx + span_w, vy + 6);
        } else if (s->style.is_vobj || s->is_link) {
            /* Virtual Body Hyper-Link Container */
            int avail_w = tb->doc_width - s->bounds.left - 24;
            if (avail_w < 80) avail_w = 80;
            int pitch = (s->style.line_pitch > 0) ? s->style.line_pitch : 22;

            RECT link_bg = { vx - 2, vy - 1, vx + span_w + 4, vy + span_h - 2 };
            COLOR bg_col = (tb->hovered_link_idx == i) ? COLOR_LTGRAY : COLOR_WHITE;

            fill_rec(dev, &link_bg, bg_col);
            drw_rec(dev, &link_bg);

            TAD_PAINT_WRAP_CTX ctx;
            ctx.dev = dev;
            ctx.x = vx + 4;
            ctx.y = vy + 2;
            ctx.pitch = pitch;
            ctx.text_col = COLOR_BLUE;
            if (tb->wrap_text) {
                tad_browser_wrap_text(s->text, avail_w - 8, paint_wrap_line_cb, &ctx);
            } else {
                paint_wrap_line_cb(s->text, (int)strlen(s->text), 0, 0, &ctx);
            }

            if (tb->hovered_link_idx == i) {
                drw_lin(dev, vx + 4, vy + span_h - 3, vx + span_w - 2, vy + span_h - 3);
            }
        } else {
            /* Standard text line / paragraph */
            if (s->text[0] != '\0') {
                COLOR text_col = (s->style.color != 0) ? s->style.color : COLOR_BLACK;
                int pitch = (s->style.line_pitch > 0) ? s->style.line_pitch : 20;
                int avail_w = tb->doc_width - s->bounds.left - 24;
                if (avail_w < 80) avail_w = 80;

                TAD_PAINT_WRAP_CTX ctx;
                ctx.dev = dev;
                ctx.x = vx;
                ctx.y = vy;
                ctx.pitch = pitch;
                ctx.text_col = text_col;
                if (s->style.font_id == 2 || !tb->wrap_text) {
                    /* Monospace / Preformatted or Unwrapped: render line by line split by \n */
                    const char *lp = s->text;
                    int l_idx = 0;
                    while (*lp) {
                        const char *le = strchr(lp, '\n');
                        int llen = le ? (int)(le - lp) : (int)strlen(lp);
                        char lbuf[512];
                        if (llen > (int)sizeof(lbuf) - 1) llen = (int)sizeof(lbuf) - 1;
                        memcpy(lbuf, lp, llen);
                        lbuf[llen] = '\0';
                        paint_wrap_line_cb(lbuf, llen, 0, l_idx++, &ctx);
                        if (!le) break;
                        lp = le + 1;
                    }
                } else {
                    tad_browser_wrap_text(s->text, avail_w, paint_wrap_line_cb, &ctx);
                }
            }
        }
    }

    /* Restore device clip for window chrome layer */
    set_clip(dev, &orig_clip);

    /* ── 1. In-Window Application Menu Bar (y = 0..21) ────────────────────────── */
    if (tb->menu_bar.header_count == 0) tad_init_menu_bar(tb);
    char zoom_buf[32];
    snprintf(zoom_buf, sizeof(zoom_buf), "[%d%%] (実身閲覧)", tb->zoom_percent);
    app_menu_set_right_text(&tb->menu_bar, zoom_buf);
    app_menu_paint_bar(&tb->menu_bar, dev);

    /* ── 2. Japanese Navigation Toolbar (y = 22..46) ───────────────────────── */
    RECT nb_bar = { 0, 22, dev->width, 46 };
    fill_rec(dev, &nb_bar, COLOR_LTGRAY);
    drw_lin(dev, 0, 46, dev->width, 46);

    /* [◄ 戻る] Button */
    RECT btn_back = { 6, 24, 68, 44 };
    fill_rec(dev, &btn_back, tad_browser_can_go_back(tb) ? COLOR_WHITE : COLOR_LTGRAY);
    drw_rec(dev, &btn_back);
    drw_tc_string(dev, 10, 26, "[◄ 戻る]", tad_browser_can_go_back(tb) ? COLOR_BLACK : COLOR_GRAY, 0x00000000);

    /* [► 進む] Button */
    RECT btn_fwd = { 72, 24, 134, 44 };
    fill_rec(dev, &btn_fwd, tad_browser_can_go_forward(tb) ? COLOR_WHITE : COLOR_LTGRAY);
    drw_rec(dev, &btn_fwd);
    drw_tc_string(dev, 76, 26, "[► 進む]", tad_browser_can_go_forward(tb) ? COLOR_BLACK : COLOR_GRAY, 0x00000000);

    /* [⌂ 原点] Button */
    RECT btn_home = { 138, 24, 200, 44 };
    fill_rec(dev, &btn_home, COLOR_WHITE);
    drw_rec(dev, &btn_home);
    drw_tc_string(dev, 142, 26, "[⌂ 原点]", COLOR_NAVY, 0x00000000);

    /* [↻ 更新] Button */
    RECT btn_reload = { 204, 24, 266, 44 };
    fill_rec(dev, &btn_reload, COLOR_WHITE);
    drw_rec(dev, &btn_reload);
    drw_tc_string(dev, 208, 26, "[↻ 更新]", COLOR_BLACK, 0x00000000);

    /* Location Bar / Current Filepath */
    RECT loc_box = { 272, 24, dev->width - 12, 44 };
    fill_rec(dev, &loc_box, COLOR_WHITE);
    drw_rec(dev, &loc_box);
    if (tb->addr_active) {
        char disp[TAD_MAX_PATH + 4];
        snprintf(disp, sizeof(disp), "%s|", tb->addr_input);
        drw_tc_string(dev, 278, 26, disp, COLOR_NAVY, 0x00000000);
    } else {
        char loc_text[128];
        snprintf(loc_text, sizeof(loc_text), "%s", tb->file_path[0] ? tb->file_path : "TAD Document (実身文書)");
        drw_tc_string(dev, 278, 26, loc_text, COLOR_DKGRAY, 0x00000000);
    }

    /* ── 3. Windows 95 scrollbars (right gutter and optional bottom gutter) ── */
    tad_draw_scrollbar(tb, dev);
    if (tb_show_hsb(tb)) {
        tad_draw_hscrollbar(tb, dev);
    }

    /* ── 4. Status Bar Footer (Bottom: height-22 .. height) ────────────────── */
    RECT status_r = { 0, dev->height - 22, dev->width, dev->height };
    fill_rec(dev, &status_r, COLOR_LTGRAY);
    drw_lin(dev, 0, dev->height - 22, dev->width, dev->height - 22);

    if (tb->hovered_link_idx >= 0 && tb->hovered_link_idx < tb->span_count) {
        TAD_SPAN *s = &tb->spans[tb->hovered_link_idx];
        char hover_msg[256];
        snprintf(hover_msg, sizeof(hover_msg), "🔗 [仮身] 参照先: %s (実身 #%d) [クリックで開く]",
                 s->style.vobj_path[0] ? s->style.vobj_path : s->style.vobj_label,
                 s->style.target_robj);
        drw_tc_string(dev, 8, dev->height - 17, hover_msg, COLOR_NAVY, 0x00000000);
    } else {
        char status_msg[256];
        snprintf(status_msg, sizeof(status_msg), "TAD 3.20 | %d 項目 | %u B | [◄ 戻る] [► 進む] [⌂ 原点] [↻ 更新]",
                 tb->span_count, tb->total_bytes);
        drw_tc_string(dev, 8, dev->height - 17, status_msg, COLOR_BLACK, 0x00000000);
    }

    /* ── 5. Dropdown Menu Overlay ──────────────────────────────────────────── */
    if (tb->menu_bar.active_menu >= 0) {
        app_menu_paint_dropdown(&tb->menu_bar, dev);
        if (tb->menu_bar.active_menu == 0 && tb->menu_bar.active_submenu >= 0) {
            char tad_files[MAX_TAD_FILES][64];
            int tad_count = tad_scan_available_files(tad_files);
            app_menu_paint_cascading_strings(&tb->menu_bar, dev, (const char(*)[64])tad_files, tad_count);
        }
    }
}

static int file_exists(const char *path) {
#if BTRON_HOSTED
    if (!path) return 0;
    FILE *f = fopen(path, "rb");
    if (f) {
        fclose(f);
        return 1;
    }
    return 0;
#else
    (void)path;
    return 0;
#endif
}

/* ── Robust Path Resolution ────────────────────────────────────────────────── */
void tad_browser_resolve_path(const char *current_path, const char *target, char *out_resolved, size_t max_len) {
    if (!target || !out_resolved || max_len == 0) return;

    char norm_target[128];
    strncpy(norm_target, target, sizeof(norm_target) - 1);
    norm_target[sizeof(norm_target) - 1] = '\0';

    /* Strip URI anchor fragments (#section) and queries (?param) */
    char *hash = strchr(norm_target, '#');
    if (hash) *hash = '\0';
    char *query = strchr(norm_target, '?');
    if (query) *query = '\0';

    /* Convert .html / .htm to .tad */
    char *dot_html = strstr(norm_target, ".html");
    if (dot_html) {
        memcpy(dot_html, ".tad", 5);
    } else {
        char *dot_htm = strstr(norm_target, ".htm");
        if (dot_htm && dot_htm[4] == '\0') {
            memcpy(dot_htm, ".tad", 5);
        }
    }

    /* 1. Direct path check */
    if (file_exists(norm_target)) {
        strncpy(out_resolved, norm_target, max_len - 1);
        out_resolved[max_len - 1] = '\0';
        return;
    }

    /* 2. Relative to current file directory (supports multiple ../ hops) */
    if (current_path && current_path[0]) {
        char dir[128] = "";
        strncpy(dir, current_path, sizeof(dir) - 1);
        dir[sizeof(dir) - 1] = '\0';
        char *last_slash = strrchr(dir, '/');
        if (last_slash) {
            *(last_slash + 1) = '\0';
        } else {
            dir[0] = '\0';
        }

        const char *rel = norm_target;
        while (strncmp(rel, "../", 3) == 0) {
            size_t dlen = strlen(dir);
            if (dlen > 0 && dir[dlen - 1] == '/') {
                dir[dlen - 1] = '\0';
            }
            char *s = strrchr(dir, '/');
            if (s) {
                *(s + 1) = '\0';
            } else {
                dir[0] = '\0';
            }
            rel += 3;
        }
        while (strncmp(rel, "./", 2) == 0) {
            rel += 2;
        }

        char combined[256];
        snprintf(combined, sizeof(combined), "%s%s", dir, rel);
        if (file_exists(combined)) {
            strncpy(out_resolved, combined, max_len - 1);
            out_resolved[max_len - 1] = '\0';
            return;
        }
    }

    /* 3. Prefix fallbacks: five canonical tad_bin/ books */
    const char *rel_target = norm_target;
    while (strncmp(rel_target, "../", 3) == 0) rel_target += 3;
    while (strncmp(rel_target, "./", 2) == 0)  rel_target += 2;

    const char *prefixes[] = {
        "tad_bin/",
        "tad_bin/b-book/",
        "tad_bin/b-media/",
        "tad_bin/b-spec/",
        "tad_bin/b-spec/shared_data/",
        "tad_bin/b-spec/os_spec/",
        "tad_bin/b-spec/os_spec/kernel/",
        "tad_bin/b-spec/os_spec/shell/",
        "tad_bin/b-spec/os_spec/dp/",
        "tad_bin/b-system/",
        "tad_bin/b-system/apps/",
        "tad_bin/b-system/settings/",
        "tad_bin/b-system/kernel/",
        "tad_bin/b-system/virtualization/",
        "tad_bin/b-system/conformance/",
        "tad_bin/b-system/verification/",
        "tad_bin/b-system/verification/theorems/",
        "tad_bin/osal/",
        "btron_store/extracted/",
        "btron_store/",
        NULL
    };
    for (int p = 0; prefixes[p] != NULL; p++) {
        char try_path[256];
        snprintf(try_path, sizeof(try_path), "%s%s", prefixes[p], rel_target);
        if (file_exists(try_path)) {
            strncpy(out_resolved, try_path, max_len - 1);
            out_resolved[max_len - 1] = '\0';
            return;
        }
    }

    /* Fallback default */
    strncpy(out_resolved, norm_target, max_len - 1);
}

/* ── History Navigation Implementation ─────────────────────────────────────── */
ER tad_browser_navigate(TAD_BROWSER *tb, const char *target_path) {
    if (!tb || !target_path) return E_PAR;

    char resolved[TAD_MAX_PATH];
    tad_browser_resolve_path(tb->file_path, target_path, resolved, sizeof(resolved));

    /* Save current scroll position before navigating away */
    if (tb->history_idx >= 0 && tb->history_idx < tb->history_count) {
        tb->history[tb->history_idx].scroll_y = tb->scroll_y;
    }

    ER er = tad_browser_load_file(tb, resolved);
    if (er == E_OK) {
        /* Avoid pushing consecutive duplicate entries for the same document */
        if (!(tb->history_idx >= 0 && tb->history_idx < tb->history_count &&
              strcmp(tb->history[tb->history_idx].path, resolved) == 0)) {
            if (tb->history_idx >= TAD_MAX_HISTORY - 1) {
                /* Keep history[0] as this window's locally opened root */
                for (int i = 2; i < TAD_MAX_HISTORY; i++) {
                    tb->history[i - 1] = tb->history[i];
                }
                tb->history_idx = TAD_MAX_HISTORY - 2;
            }
            tb->history_idx++;
            strncpy(tb->history[tb->history_idx].path, resolved, sizeof(tb->history[0].path) - 1);
            tb->history[tb->history_idx].path[sizeof(tb->history[0].path) - 1] = '\0';
            tb->history[tb->history_idx].scroll_y = 0;
            tb->history_count = tb->history_idx + 1;
        }
        tb->scroll_y = 0;
    }
    return er;
}

BOOL tad_browser_can_go_back(const TAD_BROWSER *tb) {
    return (tb && tb->history_idx > 0);
}

BOOL tad_browser_can_go_forward(const TAD_BROWSER *tb) {
    return (tb && tb->history_idx >= 0 && tb->history_idx < tb->history_count - 1);
}

void tad_browser_go_back(TAD_BROWSER *tb) {
    if (!tad_browser_can_go_back(tb)) return;
    tb->history[tb->history_idx].scroll_y = tb->scroll_y;
    tb->history_idx--;
    tad_browser_load_file(tb, tb->history[tb->history_idx].path);
    tb->scroll_y = tb->history[tb->history_idx].scroll_y;
}

void tad_browser_go_forward(TAD_BROWSER *tb) {
    if (!tad_browser_can_go_forward(tb)) return;
    tb->history[tb->history_idx].scroll_y = tb->scroll_y;
    tb->history_idx++;
    tad_browser_load_file(tb, tb->history[tb->history_idx].path);
    tb->scroll_y = tb->history[tb->history_idx].scroll_y;
}

void tad_browser_go_home(TAD_BROWSER *tb) {
    if (!tb) return;
    const char *home = (tb->history_count > 0 && tb->history[0].path[0] != '\0')
                           ? tb->history[0].path
                           : "tad_bin/b-spec/01_btron3_spec.tad";
    if (strcmp(tb->file_path, home) == 0) {
        tb->scroll_y = 0;
        return;
    }
    tad_browser_navigate(tb, home);
}

void tad_browser_reload(TAD_BROWSER *tb) {
    if (!tb || !tb->file_path[0]) return;
    int saved_scroll = tb->scroll_y;
    tad_browser_load_file(tb, tb->file_path);
    tb->scroll_y = saved_scroll;
}

BOOL tad_browser_handle_mouse(TAD_BROWSER *tb, int mouse_x, int mouse_y, BOOL is_click, ID *out_clicked_robj, char *out_clicked_path) {
    if (!tb) return FALSE;

    /* Toolbar clicks (Top 0..30px) */
    if (mouse_y >= 0 && mouse_y <= 30) {
        if (is_click) {
            if (mouse_x >= 6 && mouse_x <= 70) {
                /* [◄ Back] */
                tad_browser_go_back(tb);
                return TRUE;
            } else if (mouse_x >= 76 && mouse_x <= 144) {
                /* [► Forward] */
                tad_browser_go_forward(tb);
                return TRUE;
            } else if (mouse_x >= 150 && mouse_x <= 210) {
                /* [⌂ Home] */
                tad_browser_go_home(tb);
                return TRUE;
            } else if (mouse_x >= 216 && mouse_x <= 286) {
                /* [↻ Reload] */
                tad_browser_reload(tb);
                return TRUE;
            }
        }
        return FALSE;
    }

    /* Document span clicks / hovers */
    int doc_y = mouse_y + tb->scroll_y;
    int doc_x = mouse_x + (tb_show_hsb(tb) ? tb->scroll_x : 0);
    tb->hovered_link_idx = -1;

    for (int i = 0; i < tb->span_count; i++) {
        TAD_SPAN *s = &tb->spans[i];
        if (!s->is_link) continue;

        int pad_l = s->style.is_vobj ? 2 : 0;
        int pad_r = s->style.is_vobj ? 4 : 0;
        if (doc_x >= s->bounds.left - pad_l && doc_x <= s->bounds.right + pad_r &&
            doc_y >= s->bounds.top && doc_y <= s->bounds.bottom) {
            tb->hovered_link_idx = i;
            if (is_click) {
                tb->active_link_idx = i;
                if (out_clicked_robj) *out_clicked_robj = s->style.target_robj;
                if (out_clicked_path) strncpy(out_clicked_path, s->style.vobj_path[0] ? s->style.vobj_path : s->style.vobj_label, 127);
                return TRUE;
            }
            break;
        }
    }
    return FALSE;
}

void tad_browser_scroll(TAD_BROWSER *tb, int delta_y) {
    if (!tb) return;
    tb->scroll_y += delta_y;
    int max_scroll = tb->doc_height - tb->page_height;
    if (max_scroll < 0) max_scroll = 0;
    if (tb->scroll_y < 0) tb->scroll_y = 0;
    if (tb->scroll_y > max_scroll) tb->scroll_y = max_scroll;
}

static void destroy_browser_wnd(WND *wnd) {
    if (wnd && wnd->user_data) {
        TAD_BROWSER *tb = (TAD_BROWSER*)(uintptr_t)wnd->user_data;
        free(tb);
        wnd->user_data = 0;
    }
}

static void tad_browser_execute_menu_cmd(TAD_BROWSER *tb, WND *wnd, int cmd) {
    if (!tb) return;
    switch (cmd) {
        case TCMD_FILE_CLOSE:
            if (wnd) cls_wnd(wnd);
            return;
        case TCMD_VIEW_BACK:
            tad_browser_go_back(tb);
            break;
        case TCMD_VIEW_FORWARD:
            tad_browser_go_forward(tb);
            break;
        case TCMD_VIEW_HOME:
            tad_browser_go_home(tb);
            break;
        case TCMD_VIEW_RELOAD:
            tad_browser_reload(tb);
            break;
        case TCMD_VIEW_ZOOM_IN:
            tb->zoom_percent += 10;
            if (tb->zoom_percent > 200) tb->zoom_percent = 200;
            break;
        case TCMD_VIEW_ZOOM_OUT:
            tb->zoom_percent -= 10;
            if (tb->zoom_percent < 50) tb->zoom_percent = 50;
            break;
        case TCMD_VIEW_ZOOM_100:
            tb->zoom_percent = 100;
            break;
        case TCMD_VIEW_WRAP_TOGGLE:
            tb->wrap_text = !tb->wrap_text;
            app_menu_set_item_checked(&tb->menu_bar, TCMD_VIEW_WRAP_TOGGLE, tb->wrap_text);
            if (tb->wrap_text) {
                tb->scroll_x = 0;
            }
            tad_browser_layout(tb, tb->doc_width);
            break;
        case TCMD_VOBJ_CABINET:
            if (open_vobj_manager_window) open_vobj_manager_window();
            break;
        case TCMD_HELP_ABOUT:
            open_tad_browser_about_window();
            break;
        default:
            break;
    }
    if (wnd) inval_wnd(wnd);
}

void handle_tad_browser_event(WND *wnd, const EVT *evt) {
    if (!wnd || !evt) return;
    TAD_BROWSER *tb = (wnd->user_data) ? (TAD_BROWSER*)(uintptr_t)wnd->user_data : &g_active_browser;

    H rel_x = evt->pos.x - (wnd->bounds.left + 4);
    H rel_y = evt->pos.y - (wnd->bounds.top + 26);

    if (evt->type == EV_MOUSE_MOVE) {
        if (app_menu_handle_mouse_move(&tb->menu_bar, rel_x, rel_y)) {
            tad_sync_menu_state(tb);
            inval_wnd(wnd);
            return;
        }
        tad_sync_menu_state(tb);

        /* Windows 95 vertical thumb drag: proportional to pointer travel. */
        if (tb->sb_dragging && wnd->dev) {
            tad_sbar_t sb;
            tad_sbar_layout(tb, wnd->dev, &sb);
            int max_scroll = tb->doc_height - tb->page_height;
            if (max_scroll < 0) max_scroll = 0;
            int travel = (sb.track_bot - sb.track_top) - (sb.thumb.bottom - sb.thumb.top);
            if (travel > 0 && max_scroll > 0) {
                int dy = rel_y - tb->sb_drag_start_y;
                tad_set_scroll_clamped(tb, tb->sb_drag_start_scroll + (dy * max_scroll) / travel);
                inval_wnd(wnd);
            }
            return;
        }

        /* Windows 95 horizontal thumb drag: proportional to pointer travel */
        if (tb->hsb_dragging && wnd->dev && tb_show_hsb(tb)) {
            tad_hsbar_t hsb;
            tad_hsbar_layout(tb, wnd->dev, &hsb);
            int max_scroll = tb->max_content_width - tb->page_width;
            if (max_scroll < 0) max_scroll = 0;
            int travel = (hsb.track_right - hsb.track_left) - (hsb.thumb.right - hsb.thumb.left);
            if (travel > 0 && max_scroll > 0) {
                int dx = rel_x - tb->hsb_drag_start_x;
                tad_set_hscroll_clamped(tb, tb->hsb_drag_start_scroll + (dx * max_scroll) / travel);
                inval_wnd(wnd);
            }
            return;
        }

        /* Pass mouse move to content area if below chrome */
        if (rel_y >= 48) {
            tad_browser_handle_mouse(tb, rel_x, rel_y, FALSE, NULL, NULL);
        }
        return;
    }

    if (evt->type == EV_BUT_DOWN) {
        int cmd = 0, sub_idx = -1;
        if (app_menu_handle_mouse_down(&tb->menu_bar, rel_x, rel_y, &cmd, &sub_idx)) {
            tad_sync_menu_state(tb);
            if (cmd == TCMD_FILE_OPEN_CASCADE && sub_idx >= 0) {
                char files[MAX_TAD_FILES][64];
                int cnt = tad_scan_available_files(files);
                if (sub_idx < cnt) {
                    tad_browser_navigate(tb, files[sub_idx]);
                    inval_wnd(wnd);
                }
            } else if (cmd != 0) {
                tad_browser_execute_menu_cmd(tb, wnd, cmd);
                return;
            }
            inval_wnd(wnd);
            return;
        }
        tad_sync_menu_state(tb);

        /* If dropdown menu was open and user clicked elsewhere, close it */
        if (tb->menu_bar.active_menu >= 0) {
            app_menu_close(&tb->menu_bar);
            tad_sync_menu_state(tb);
            inval_wnd(wnd);
            return;
        }

        /* C. Navigation Toolbar Clicks (y = 22..46) */
        if (rel_y >= 22 && rel_y <= 46) {
            /* [◄ 戻る] (6..68) */
            if (rel_x >= 6 && rel_x <= 68) {
                tad_browser_go_back(tb);
                inval_wnd(wnd);
                return;
            }
            /* [► 進む] (72..134) */
            if (rel_x >= 72 && rel_x <= 134) {
                tad_browser_go_forward(tb);
                inval_wnd(wnd);
                return;
            }
            /* [⌂ 原点] (138..200) */
            if (rel_x >= 138 && rel_x <= 200) {
                tad_browser_go_home(tb);
                inval_wnd(wnd);
                return;
            }
            /* [↻ 更新] (204..266) */
            if (rel_x >= 204 && rel_x <= 266) {
                tad_browser_reload(tb);
                inval_wnd(wnd);
                return;
            }
            /* Location Bar / Address Input (272 .. dev->width - 12) */
            if (rel_x >= 272) {
                tb->addr_active = TRUE;
                strncpy(tb->addr_input, tb->file_path, sizeof(tb->addr_input) - 1);
                tb->addr_input[sizeof(tb->addr_input) - 1] = '\0';
                tb->addr_cursor = (int)strlen(tb->addr_input);
                inval_wnd(wnd);
                return;
            }
            return;
        }

        /* Windows 95 vertical scrollbar: arrows step, track pages, thumb drags. */
        if (wnd->dev) {
            tad_sbar_t sb;
            tad_sbar_layout(tb, wnd->dev, &sb);
            if (rel_x >= sb.bar.left && rel_x < sb.bar.right &&
                rel_y >= sb.bar.top && rel_y < sb.bar.bottom) {
                if (sb.overflow) {
                    if (rel_y >= sb.up_btn.top && rel_y < sb.up_btn.bottom) {
                        tad_set_scroll_clamped(tb, tb->scroll_y - 24);
                    } else if (rel_y >= sb.dn_btn.top && rel_y < sb.dn_btn.bottom) {
                        tad_set_scroll_clamped(tb, tb->scroll_y + 24);
                    } else if (rel_y < sb.thumb.top || rel_y >= sb.thumb.bottom) {
                        int pg = tb->page_height - 40;
                        if (pg < 1) pg = 1;
                        tad_set_scroll_clamped(tb, tb->scroll_y + ((rel_y < sb.thumb.top) ? -pg : pg));
                    } else {
                        tb->sb_dragging = TRUE;
                        tb->sb_drag_start_y = rel_y;
                        tb->sb_drag_start_scroll = tb->scroll_y;
                    }
                    inval_wnd(wnd);
                }
                return;
            }
        }

        /* Horizontal scrollbar (when unwrapped): arrows step, track pages, thumb drags */
        if (tb_show_hsb(tb) && wnd->dev) {
            tad_hsbar_t hsb;
            tad_hsbar_layout(tb, wnd->dev, &hsb);
            if (rel_x >= hsb.bar.left && rel_x < hsb.bar.right &&
                rel_y >= hsb.bar.top && rel_y < hsb.bar.bottom) {
                if (hsb.overflow) {
                    if (rel_x >= hsb.left_btn.left && rel_x < hsb.left_btn.right) {
                        tad_set_hscroll_clamped(tb, tb->scroll_x - 32);
                    } else if (rel_x >= hsb.right_btn.left && rel_x < hsb.right_btn.right) {
                        tad_set_hscroll_clamped(tb, tb->scroll_x + 32);
                    } else if (rel_x < hsb.thumb.left || rel_x >= hsb.thumb.right) {
                        int pg = tb->page_width / 2;
                        if (pg < 32) pg = 32;
                        tad_set_hscroll_clamped(tb, tb->scroll_x + ((rel_x < hsb.thumb.left) ? -pg : pg));
                    } else {
                        tb->hsb_dragging = TRUE;
                        tb->hsb_drag_start_x = rel_x;
                        tb->hsb_drag_start_scroll = tb->scroll_x;
                    }
                    inval_wnd(wnd);
                }
                return;
            }
        }

        /* D. Bottom Status Bar Clicks */
        if (wnd->dev && rel_y >= wnd->dev->height - 22) {
            char pfx[64];
            snprintf(pfx, sizeof(pfx), "TAD 3.20 | %d 項目 | %u B | ", tb->span_count, tb->total_bytes);
            int pfx_w = 8 + tc_calc_string_width(pfx, (int)strlen(pfx));
            int back_w = tc_calc_string_width("[◄ 戻る]", (int)strlen("[◄ 戻る]"));
            int fwd_w  = tc_calc_string_width(" [► 進む]", (int)strlen(" [► 進む]"));
            int home_w = tc_calc_string_width(" [⌂ 原点]", (int)strlen(" [⌂ 原点]"));
            int rel_w  = tc_calc_string_width(" [↻ 更新]", (int)strlen(" [↻ 更新]"));

            if (rel_x >= pfx_w && rel_x < pfx_w + back_w) {
                tad_browser_go_back(tb);
                inval_wnd(wnd);
                return;
            } else if (rel_x >= pfx_w + back_w && rel_x < pfx_w + back_w + fwd_w) {
                tad_browser_go_forward(tb);
                inval_wnd(wnd);
                return;
            } else if (rel_x >= pfx_w + back_w + fwd_w && rel_x < pfx_w + back_w + fwd_w + home_w) {
                tad_browser_go_home(tb);
                inval_wnd(wnd);
                return;
            } else if (rel_x >= pfx_w + back_w + fwd_w + home_w && rel_x < pfx_w + back_w + fwd_w + home_w + rel_w) {
                tad_browser_reload(tb);
                inval_wnd(wnd);
                return;
            }
        }

        /* E. Document Content Link Clicks (y >= 48) */
        tb->addr_active = FALSE;
        ID clicked_robj = 0;
        char clicked_path[128] = "";
        if (tad_browser_handle_mouse(tb, rel_x, rel_y, TRUE, &clicked_robj, clicked_path)) {
            if (clicked_path[0] != '\0') {
                tad_browser_navigate(tb, clicked_path);
            }
            inval_wnd(wnd);
        }
        return;
    }

    if (evt->type == EV_BUT_UP) {
        BOOL need_inv = FALSE;
        if (tb->sb_dragging) {
            tb->sb_dragging = FALSE;
            need_inv = TRUE;
        }
        if (tb->hsb_dragging) {
            tb->hsb_dragging = FALSE;
            need_inv = TRUE;
        }
        if (need_inv) inval_wnd(wnd);
        return;
    }

    if (evt->type == EV_KEY_DOWN) {
        UW key = evt->key;

        /* Wheel scroll events tagged from event.c */
        if (evt->button == EV_KEY_FROM_WHEEL) {
            tb->addr_active = FALSE;
            tad_browser_scroll(tb, (key == BTRON_KEY_UP) ? -24 : 24);
            inval_wnd(wnd);
            return;
        }

        /* Address Bar Text Input */
        if (tb->addr_active) {
            if (key == BTRON_KEY_RETURN || key == '\r' || key == '\n' || key == 10 || key == 13) {
                tb->addr_active = FALSE;
                if (tb->addr_input[0] != '\0') {
                    tad_browser_navigate(tb, tb->addr_input);
                    inval_wnd(wnd);
                }
                return;
            } else if (key == BTRON_KEY_ESCAPE || key == 27) {
                tb->addr_active = FALSE;
                inval_wnd(wnd);
                return;
            } else if (key == BTRON_KEY_BACKSPACE || key == 8 || key == 127) {
                if (tb->addr_cursor > 0) {
                    tb->addr_cursor--;
                    tb->addr_input[tb->addr_cursor] = '\0';
                    inval_wnd(wnd);
                }
                return;
            } else if (key >= 32 && key <= 126 && tb->addr_cursor < (int)sizeof(tb->addr_input) - 2) {
                tb->addr_input[tb->addr_cursor++] = (char)key;
                tb->addr_input[tb->addr_cursor] = '\0';
                inval_wnd(wnd);
                return;
            }
            return;
        }

        /* Menu shortcuts & navigation */
        int menu_cmd = 0;
        if (app_menu_handle_key(&tb->menu_bar, key, (uint16_t)(uintptr_t)evt->data, &menu_cmd)) {
            tad_sync_menu_state(tb);
            if (menu_cmd != 0) {
                tad_browser_execute_menu_cmd(tb, wnd, menu_cmd);
            }
            inval_wnd(wnd);
            return;
        }
        tad_sync_menu_state(tb);

        /* Explicit Ctrl+W accelerator check */
        BOOL is_ctrl = (((uint16_t)(uintptr_t)evt->data & (BTRON_KMOD_CTRL | 0x00C0)) != 0);
        if (is_ctrl && (key == 'w' || key == 'W' || key == 23)) {
            tad_browser_execute_menu_cmd(tb, wnd, TCMD_VIEW_WRAP_TOGGLE);
            return;
        }

        if (key == BTRON_KEY_BACKSPACE || key == 'b' || key == 'B') {
            tad_browser_go_back(tb);
            inval_wnd(wnd);
        } else if (key == 'f' || key == 'F') {
            tad_browser_go_forward(tb);
            inval_wnd(wnd);
        } else if (key == 'h' || key == 'H') {
            tad_browser_go_home(tb);
            inval_wnd(wnd);
        } else if (key == 'r' || key == 'R') {
            tad_browser_reload(tb);
            inval_wnd(wnd);
        } else if (key == '+' || key == '=') {
            tb->zoom_percent += 10;
            if (tb->zoom_percent > 200) tb->zoom_percent = 200;
            inval_wnd(wnd);
        } else if (key == '-') {
            tb->zoom_percent -= 10;
            if (tb->zoom_percent < 50) tb->zoom_percent = 50;
            inval_wnd(wnd);
        } else if (key == '0') {
            tb->zoom_percent = 100;
            inval_wnd(wnd);
        } else if (key == BTRON_KEY_UP || key == 'k') {
            tad_browser_scroll(tb, -24);
            inval_wnd(wnd);
        } else if (key == BTRON_KEY_DOWN || key == 'j') {
            tad_browser_scroll(tb, 24);
            inval_wnd(wnd);
        } else if (key == BTRON_KEY_PAGE_UP) {
            tad_browser_scroll(tb, -tb->page_height + 40);
            inval_wnd(wnd);
        } else if (key == BTRON_KEY_PAGE_DOWN || key == ' ') {
            tad_browser_scroll(tb, tb->page_height - 40);
            inval_wnd(wnd);
        } else if (key == BTRON_KEY_LEFT) {
            if (tb_show_hsb(tb)) {
                tad_set_hscroll_clamped(tb, tb->scroll_x - 32);
                inval_wnd(wnd);
            }
        } else if (key == BTRON_KEY_RIGHT) {
            if (tb_show_hsb(tb)) {
                tad_set_hscroll_clamped(tb, tb->scroll_x + 32);
                inval_wnd(wnd);
            }
        }
    }
}

static void paint_browser_wnd(WND *wnd, GDEV *dev) {
    if (!wnd || !dev) return;
    TAD_BROWSER *tb = (wnd->user_data) ? (TAD_BROWSER*)(uintptr_t)wnd->user_data : &g_active_browser;
    RECT cr = { 0, 0, dev->width, dev->height };
    tad_browser_paint(tb, dev, &cr);
}

static BOOL tad_menu_open(WND *wnd) {
    if (!wnd) return FALSE;
    TAD_BROWSER *tb = (wnd->user_data) ? (TAD_BROWSER*)(uintptr_t)wnd->user_data : &g_active_browser;
    return (tb && tb->menu_bar.active_menu >= 0) ? TRUE : FALSE;
}

WND* open_tad_browser_window(const char *filepath, const char *title) {
    TAD_BROWSER *tb = (TAD_BROWSER*)calloc(1, sizeof(TAD_BROWSER));
    if (!tb) return NULL;
    tad_browser_init(tb);
    if (filepath) {
        tad_browser_navigate(tb, filepath);
    }
    const char *w_title = title ? title : (filepath ? filepath : "BTRON TAD Browser (TAD文書ブラウザ)");
    WND *wnd = opn_wnd(w_title, 60, 40, 720, 500,
                       WND_ATTR_TITLE | WND_ATTR_CLOSE | WND_ATTR_RESIZE | WND_ATTR_BORDER);
    if (wnd) {
        wnd->user_data = (VW)(uintptr_t)tb;
        wnd->paint = paint_browser_wnd;
        wnd->event_handler = handle_tad_browser_event;
        wnd->destroy = destroy_browser_wnd;
        wnd->menu_open = tad_menu_open;
    } else {
        free(tb);
    }
    return wnd;
}
