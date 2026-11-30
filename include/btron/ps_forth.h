/*
 * B-System BTRON3 — ps_forth.h
 * PostScript front end for the Forth FCode VM (B-Review / .brf).
 *
 * Language folders: forth, mathematica, fontscript, postscript, sh.
 * Extensions: .fth general Forth, .bsf B-Sound, .brf and .ps FontScript, .bmf Math.
 * The name on the FontScript title is P-Script.
 * This front end accepts a slightly PostScript-compatible page (.ps or .brf),
 * lowers it to Forth, and the colon compiler emits IEEE 1275 FCode.
 * Typesetting and the few stack words PostScript spells differently from
 * Forth are BSF prefix 0x07. There is no second VM and no JavaScript.
 */
#ifndef _BTRON_PS_FORTH_H_
#define _BTRON_PS_FORTH_H_

#include <btron/forth_vm.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PS_SUB_MOVETO = 0x80,
    PS_SUB_LINETO,
    PS_SUB_RLINETO,
    PS_SUB_CURVETO,
    PS_SUB_CLOSEPATH,
    PS_SUB_NEWPATH,
    PS_SUB_STROKE,
    PS_SUB_FILL,
    PS_SUB_EOFILL,
    PS_SUB_SETLINEWIDTH,
    PS_SUB_SETGRAY,
    PS_SUB_SETRGBCOLOR,
    PS_SUB_GSAVE,
    PS_SUB_GRESTORE,
    PS_SUB_FINDFONT,
    PS_SUB_SCALEFONT,
    PS_SUB_SETFONT,
    PS_SUB_SHOW,
    PS_SUB_SHOWPAGE,
    PS_SUB_MUL,
    PS_SUB_DIV,
    PS_SUB_IDIV,
    PS_SUB_ENTER,
    PS_SUB_LOCAL,
    PS_SUB_LEAVE,
    PS_SUB_GSET,
    PS_SUB_GGET,
    PS_SUB_CVS,
    PS_SUB_STRINGWIDTH,
    PS_SUB_SELECTFONT
};

typedef struct PsForthSink {
    void *user_data;
    void (*moveto)(void *ud, float x, float y);
    void (*lineto)(void *ud, float x, float y);
    void (*curveto)(void *ud, float x1, float y1, float x2, float y2, float x3, float y3);
    void (*closepath)(void *ud);
    void (*stroke)(void *ud, float r, float g, float b, float width);
    void (*fill)(void *ud, float r, float g, float b, int eofill);
    void (*show)(void *ud, const char *str, int len, float x, float y, float size,
                 const char *font, float r, float g, float b);
    /* Horizontal advance of str in this face. No kerning. 0 if unknown. */
    float (*stringwidth)(void *ud, const char *str, int len, float size,
                         const char *font);
    void (*showpage)(void *ud, int page);
    void (*newpath)(void *ud);
} PsForthSink;

#define PS_FORTH_POOL    (48 * 1024)
#define PS_FORTH_STRS    512
#define PS_FORTH_FONTS   8
#define PS_FORTH_NAME    40
#define PS_FORTH_PATH    64
#define PS_FORTH_GS      8
#define PS_FORTH_TOKS    8192
#define PS_FORTH_SRC     (48 * 1024)
#define PS_FORTH_PAGE    (48 * 1024)
#define PS_FORTH_GLOB    16
#define PS_FORTH_LOCN    8
#define PS_FORTH_FRAMES  4

typedef struct PsForth PsForth;

struct PsForth {
    ForthVM     *vm;
    PsForthSink  sink;
    char         pool[PS_FORTH_POOL];
    uint32_t     pool_used;
    struct { uint32_t off; uint16_t len; } strs[PS_FORTH_STRS];
    uint16_t     nstrs;
    struct { char name[PS_FORTH_NAME]; float size; } fonts[PS_FORTH_FONTS];
    uint16_t     nfonts;
    int          cur_font;
    struct { uint8_t op; float x, y, c1x, c1y, c2x, c2y; } path[PS_FORTH_PATH];
    uint16_t     npath;
    float        cx, cy, sx, sy;
    int          have_pt;
    float        width, r, g, b;
    int          page;
    int          nsave;
    float        gs_x[PS_FORTH_GS], gs_y[PS_FORTH_GS], gs_w[PS_FORTH_GS];
    float        gs_r[PS_FORTH_GS], gs_g[PS_FORTH_GS], gs_b[PS_FORTH_GS];
    int          gs_font[PS_FORTH_GS];
    char         gname[PS_FORTH_GLOB][32];
    forth_cell_t gval[PS_FORTH_GLOB];
    uint8_t      gset[PS_FORTH_GLOB];
    uint8_t      ng;
    forth_cell_t loc[PS_FORTH_FRAMES][PS_FORTH_LOCN];
    uint8_t      locn[PS_FORTH_FRAMES];
    int          locsp;
    char         lowered[PS_FORTH_SRC];
    char         page_src[PS_FORTH_PAGE];
    char         err[96];
};

/* Bind typesetting words on vm and clear the page state. */
int ps_forth_init(PsForth *ps, ForthVM *vm, const ForthVMConfig *cfg, const PsForthSink *sink);

/* Lower src to FCode and run PS-PAGE. Returns 0 on success. */
int ps_forth_compile(PsForth *ps, const char *src, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_PS_FORTH_H_ */
