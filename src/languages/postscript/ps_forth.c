/*
 * B-System BTRON3 — ps_forth.c
 * PostScript page front end. Source (.ps / .brf) is lowered to Forth,
 * the colon compiler writes FCode, and prefix-0x07 words paint the page.
 *
 * The subset is the one used by doc/ps/sample.ps and doc/ps/n64.ps:
 * procedures, /name exch def locals, globaldict /name literal put,
 * page =string cvs, and the painting operators.
 * Font words are findfont, scalefont, setfont, selectfont, show,
 * and stringwidth. show moves the pen by the same advance
 * stringwidth returns. Neither word kerns.
 */
#include <btron/ps_forth.h>
#include <rt/fix16.h>
#include <stdio.h>
#include <string.h>

enum {
    TK_WORD = 1,
    TK_NUM,
    TK_NAME,
    TK_STR,
    TK_LBRACE,
    TK_RBRACE,
    TK_DEF
};

typedef struct {
    const char *s;
    uint16_t    n;
    uint8_t     kind;
} PsTok;

typedef struct {
    char name[PS_FORTH_LOCN][32];
    int  n;
} PsLocs;

static PsForth *s_ps_emit;

static void ps_capture_emit(char c) {
    size_t n;
    if (!s_ps_emit) return;
    n = strlen(s_ps_emit->err);
    if (n + 1 < sizeof(s_ps_emit->err)) {
        s_ps_emit->err[n] = c;
        s_ps_emit->err[n + 1] = '\0';
    }
}

static void ps_fail(ForthVM *vm, const char *msg) {
    vm->halted = true;
    forth_abort(vm, msg);
}

static int ps_need(ForthVM *vm, int n) {
    if (vm->dsp + 1 < n) {
        ps_fail(vm, "PostScript stack underflow");
        return -1;
    }
    return 0;
}

static float ps_q(forth_cell_t c) {
    return fix16_to_float((fix16_t)c);
}

static PsForth *ps_of(ForthVM *vm) {
    return (PsForth *)vm->user_data;
}

static int ps_intern_bytes(PsForth *ps, const char *s, int n) {
    uint16_t i;
    if (n < 0) return -1;
    for (i = 1; i <= ps->nstrs; i++) {
        if (ps->strs[i].len == (uint16_t)n &&
            memcmp(ps->pool + ps->strs[i].off, s, (size_t)n) == 0) {
            return (int)i;
        }
    }
    if ((uint16_t)(ps->nstrs + 1) >= PS_FORTH_STRS) return -1;
    if ((size_t)ps->pool_used + (size_t)n + 1 > PS_FORTH_POOL) return -1;
    ps->nstrs++;
    ps->strs[ps->nstrs].off = ps->pool_used;
    ps->strs[ps->nstrs].len = (uint16_t)n;
    if (n > 0) memcpy(ps->pool + ps->pool_used, s, (size_t)n);
    ps->pool[ps->pool_used + (uint32_t)n] = '\0';
    ps->pool_used += (uint32_t)n + 1;
    return (int)ps->nstrs;
}

static const char *ps_str(PsForth *ps, int id, int *len) {
    if (id < 1 || id > (int)ps->nstrs) return NULL;
    if (len) *len = (int)ps->strs[id].len;
    return ps->pool + ps->strs[id].off;
}

/* Width of text in the current face. The painter supplies the advance. */
static float ps_text_width(PsForth *ps, const char *text, int len) {
    const char *font = "Palatino";
    float size = 10.0f;
    if (ps->cur_font >= 1 && ps->cur_font <= (int)ps->nfonts) {
        font = ps->fonts[ps->cur_font - 1].name;
        size = ps->fonts[ps->cur_font - 1].size;
    }
    if (ps->sink.stringwidth) {
        return ps->sink.stringwidth(ps->sink.user_data, text, len, size, font);
    }
    return (float)len * size * 0.5f;
}

static void ps_moveto(PsForth *ps, float x, float y) {
    ps->cx = x;
    ps->cy = y;
    ps->sx = x;
    ps->sy = y;
    ps->have_pt = 1;
    if (ps->npath < PS_FORTH_PATH) {
        ps->path[ps->npath].op = PS_SUB_MOVETO;
        ps->path[ps->npath].x = x;
        ps->path[ps->npath].y = y;
        ps->npath++;
    }
    if (ps->sink.moveto) ps->sink.moveto(ps->sink.user_data, x, y);
}

static void ps_lineto(PsForth *ps, float x, float y) {
    ps->cx = x;
    ps->cy = y;
    ps->have_pt = 1;
    if (ps->npath < PS_FORTH_PATH) {
        ps->path[ps->npath].op = PS_SUB_LINETO;
        ps->path[ps->npath].x = x;
        ps->path[ps->npath].y = y;
        ps->npath++;
    }
    if (ps->sink.lineto) ps->sink.lineto(ps->sink.user_data, x, y);
}

static void ps_dispatch(ForthVM *vm, uint8_t sub) {
    PsForth *ps = ps_of(vm);
    float x, y, x1, y1, x2, y2, x3, y3;
    int id, n, len = 0;
    const char *text;
    char num[16];

    if (!ps) {
        ps_fail(vm, "PostScript context missing");
        return;
    }
    switch (sub) {
    case PS_SUB_MOVETO:
        if (ps_need(vm, 2)) return;
        y = ps_q(forth_pop(vm));
        x = ps_q(forth_pop(vm));
        ps_moveto(ps, x, y);
        break;
    case PS_SUB_LINETO:
        if (ps_need(vm, 2)) return;
        y = ps_q(forth_pop(vm));
        x = ps_q(forth_pop(vm));
        ps_lineto(ps, x, y);
        break;
    case PS_SUB_RLINETO:
        if (ps_need(vm, 2)) return;
        y = ps_q(forth_pop(vm));
        x = ps_q(forth_pop(vm));
        if (!ps->have_pt) {
            ps_fail(vm, "rlineto without a point");
            return;
        }
        ps_lineto(ps, ps->cx + x, ps->cy + y);
        break;
    case PS_SUB_CURVETO:
        if (ps_need(vm, 6)) return;
        y3 = ps_q(forth_pop(vm));
        x3 = ps_q(forth_pop(vm));
        y2 = ps_q(forth_pop(vm));
        x2 = ps_q(forth_pop(vm));
        y1 = ps_q(forth_pop(vm));
        x1 = ps_q(forth_pop(vm));
        ps->cx = x3;
        ps->cy = y3;
        ps->have_pt = 1;
        if (ps->npath < PS_FORTH_PATH) {
            ps->path[ps->npath].op = PS_SUB_CURVETO;
            ps->path[ps->npath].x = x3;
            ps->path[ps->npath].y = y3;
            ps->path[ps->npath].c1x = x1;
            ps->path[ps->npath].c1y = y1;
            ps->path[ps->npath].c2x = x2;
            ps->path[ps->npath].c2y = y2;
            ps->npath++;
        }
        if (ps->sink.curveto) ps->sink.curveto(ps->sink.user_data, x1, y1, x2, y2, x3, y3);
        break;
    case PS_SUB_CLOSEPATH:
        if (ps->have_pt) {
            ps->cx = ps->sx;
            ps->cy = ps->sy;
        }
        if (ps->sink.closepath) ps->sink.closepath(ps->sink.user_data);
        break;
    case PS_SUB_NEWPATH:
        ps->npath = 0;
        ps->have_pt = 0;
        if (ps->sink.newpath) ps->sink.newpath(ps->sink.user_data);
        break;
    case PS_SUB_STROKE:
        if (ps->sink.stroke) {
            ps->sink.stroke(ps->sink.user_data, ps->r, ps->g, ps->b, ps->width);
        }
        break;
    case PS_SUB_FILL:
    case PS_SUB_EOFILL:
        if (ps->sink.fill) {
            ps->sink.fill(ps->sink.user_data, ps->r, ps->g, ps->b, sub == PS_SUB_EOFILL);
        }
        break;
    case PS_SUB_SETLINEWIDTH:
        if (ps_need(vm, 1)) return;
        ps->width = ps_q(forth_pop(vm));
        break;
    case PS_SUB_SETGRAY:
        if (ps_need(vm, 1)) return;
        ps->r = ps->g = ps->b = ps_q(forth_pop(vm));
        break;
    case PS_SUB_SETRGBCOLOR:
        if (ps_need(vm, 3)) return;
        ps->b = ps_q(forth_pop(vm));
        ps->g = ps_q(forth_pop(vm));
        ps->r = ps_q(forth_pop(vm));
        break;
    case PS_SUB_GSAVE:
        if (ps->nsave >= PS_FORTH_GS) {
            ps_fail(vm, "gsave overflow");
            return;
        }
        ps->gs_x[ps->nsave] = ps->cx;
        ps->gs_y[ps->nsave] = ps->cy;
        ps->gs_w[ps->nsave] = ps->width;
        ps->gs_r[ps->nsave] = ps->r;
        ps->gs_g[ps->nsave] = ps->g;
        ps->gs_b[ps->nsave] = ps->b;
        ps->gs_font[ps->nsave] = ps->cur_font;
        ps->nsave++;
        break;
    case PS_SUB_GRESTORE:
        if (ps->nsave <= 0) {
            ps_fail(vm, "grestore underflow");
            return;
        }
        ps->nsave--;
        ps->cx = ps->gs_x[ps->nsave];
        ps->cy = ps->gs_y[ps->nsave];
        ps->width = ps->gs_w[ps->nsave];
        ps->r = ps->gs_r[ps->nsave];
        ps->g = ps->gs_g[ps->nsave];
        ps->b = ps->gs_b[ps->nsave];
        ps->cur_font = ps->gs_font[ps->nsave];
        break;
    case PS_SUB_FINDFONT:
        if (ps_need(vm, 1)) return;
        id = (int)forth_pop(vm);
        text = ps_str(ps, id, &len);
        if (!text) {
            ps_fail(vm, "findfont bad name");
            return;
        }
        for (n = 0; n < (int)ps->nfonts; n++) {
            if (strcmp(ps->fonts[n].name, text) == 0) {
                forth_push(vm, (forth_cell_t)(n + 1));
                return;
            }
        }
        if (ps->nfonts >= PS_FORTH_FONTS || len >= PS_FORTH_NAME) {
            ps_fail(vm, "font table full");
            return;
        }
        memcpy(ps->fonts[ps->nfonts].name, text, (size_t)len);
        ps->fonts[ps->nfonts].name[len] = '\0';
        ps->fonts[ps->nfonts].size = 10.0f;
        ps->nfonts++;
        forth_push(vm, (forth_cell_t)ps->nfonts);
        break;
    case PS_SUB_SCALEFONT:
        if (ps_need(vm, 2)) return;
        y = ps_q(forth_pop(vm));
        id = (int)forth_pop(vm);
        if (id < 1 || id > (int)ps->nfonts) {
            ps_fail(vm, "scalefont bad font");
            return;
        }
        ps->fonts[id - 1].size = y;
        forth_push(vm, (forth_cell_t)id);
        break;
    case PS_SUB_SETFONT:
        if (ps_need(vm, 1)) return;
        id = (int)forth_pop(vm);
        if (id < 1 || id > (int)ps->nfonts) {
            ps_fail(vm, "setfont bad font");
            return;
        }
        ps->cur_font = id;
        break;
    case PS_SUB_SHOW: {
        const char *font = "Palatino";
        float size = 10.0f;
        if (ps_need(vm, 1)) return;
        id = (int)forth_pop(vm);
        text = ps_str(ps, id, &len);
        if (!text) {
            ps_fail(vm, "show bad string");
            return;
        }
        if (ps->cur_font >= 1 && ps->cur_font <= (int)ps->nfonts) {
            font = ps->fonts[ps->cur_font - 1].name;
            size = ps->fonts[ps->cur_font - 1].size;
        }
        if (ps->sink.show) {
            ps->sink.show(ps->sink.user_data, text, len, ps->cx, ps->cy, size, font,
                          ps->r, ps->g, ps->b);
        }
        if (ps->have_pt) ps->cx += ps_text_width(ps, text, len);
        break;
    }
    case PS_SUB_STRINGWIDTH:
        if (ps_need(vm, 1)) return;
        id = (int)forth_pop(vm);
        text = ps_str(ps, id, &len);
        if (!text) {
            ps_fail(vm, "stringwidth bad string");
            return;
        }
        x = ps_text_width(ps, text, len);
        forth_push(vm, (forth_cell_t)fix16_from_float(x));
        forth_push(vm, (forth_cell_t)fix16_from_float(0.0f));
        break;
    case PS_SUB_SELECTFONT:
        if (ps_need(vm, 2)) return;
        y = ps_q(forth_pop(vm));
        id = (int)forth_pop(vm);
        text = ps_str(ps, id, &len);
        if (!text) {
            ps_fail(vm, "selectfont bad name");
            return;
        }
        for (n = 0; n < (int)ps->nfonts; n++) {
            if (strcmp(ps->fonts[n].name, text) == 0) {
                ps->fonts[n].size = y;
                ps->cur_font = n + 1;
                return;
            }
        }
        if (ps->nfonts >= PS_FORTH_FONTS || len <= 0 || len >= PS_FORTH_NAME) {
            ps_fail(vm, "font table full");
            return;
        }
        memcpy(ps->fonts[ps->nfonts].name, text, (size_t)len);
        ps->fonts[ps->nfonts].name[len] = '\0';
        ps->fonts[ps->nfonts].size = y;
        ps->nfonts++;
        ps->cur_font = (int)ps->nfonts;
        break;
    case PS_SUB_SHOWPAGE:
        if (ps->sink.showpage) ps->sink.showpage(ps->sink.user_data, ps->page);
        ps->page++;
        ps->npath = 0;
        ps->have_pt = 0;
        break;
    case PS_SUB_MUL:
        if (ps_need(vm, 2)) return;
        y = ps_q(forth_pop(vm));
        x = ps_q(forth_pop(vm));
        forth_push(vm, (forth_cell_t)fix16_mul(fix16_from_float(x), fix16_from_float(y)));
        break;
    case PS_SUB_DIV:
        if (ps_need(vm, 2)) return;
        y = ps_q(forth_pop(vm));
        x = ps_q(forth_pop(vm));
        forth_push(vm, (forth_cell_t)fix16_div(fix16_from_float(x), fix16_from_float(y)));
        break;
    case PS_SUB_IDIV:
        if (ps_need(vm, 2)) return;
        n = fix16_to_int((fix16_t)forth_pop(vm));
        id = fix16_to_int((fix16_t)forth_pop(vm));
        if (n == 0) {
            ps_fail(vm, "idiv by zero");
            return;
        }
        forth_push(vm, (forth_cell_t)fix16_from_int(id / n));
        break;
    case PS_SUB_ENTER:
        if (ps_need(vm, 1)) return;
        n = (int)forth_pop(vm);
        if (n < 0 || n > PS_FORTH_LOCN || ps->locsp + 1 >= PS_FORTH_FRAMES) {
            ps_fail(vm, "local frame overflow");
            return;
        }
        if (ps_need(vm, n)) return;
        ps->locsp++;
        ps->locn[ps->locsp] = (uint8_t)n;
        for (id = 0; id < n; id++) ps->loc[ps->locsp][id] = forth_pop(vm);
        break;
    case PS_SUB_LOCAL:
        if (ps_need(vm, 1)) return;
        id = (int)forth_pop(vm);
        if (ps->locsp < 0 || id < 0 || id >= (int)ps->locn[ps->locsp]) {
            ps_fail(vm, "local index");
            return;
        }
        forth_push(vm, ps->loc[ps->locsp][id]);
        break;
    case PS_SUB_LEAVE:
        if (ps->locsp < 0) {
            ps_fail(vm, "local frame underflow");
            return;
        }
        ps->locsp--;
        break;
    case PS_SUB_GSET:
        if (ps_need(vm, 2)) return;
        id = (int)forth_pop(vm);
        if (id < 1 || id > (int)ps->ng) {
            ps_fail(vm, "global index");
            return;
        }
        ps->gval[id - 1] = forth_pop(vm);
        ps->gset[id - 1] = 1;
        break;
    case PS_SUB_GGET:
        if (ps_need(vm, 1)) return;
        id = (int)forth_pop(vm);
        if (id < 1 || id > (int)ps->ng || !ps->gset[id - 1]) {
            ps_fail(vm, "global unset");
            return;
        }
        forth_push(vm, ps->gval[id - 1]);
        break;
    case PS_SUB_CVS:
        if (ps_need(vm, 1)) return;
        n = fix16_to_int((fix16_t)forth_pop(vm));
        snprintf(num, sizeof(num), "%d", n);
        id = ps_intern_bytes(ps, num, (int)strlen(num));
        if (id < 0) {
            ps_fail(vm, "cvs pool full");
            return;
        }
        forth_push(vm, (forth_cell_t)id);
        break;
    default:
        ps_fail(vm, "unknown PostScript word");
        break;
    }
}

static const struct {
    const char *name;
    uint8_t     sub;
} s_words[] = {
    { "moveto",       PS_SUB_MOVETO },
    { "lineto",       PS_SUB_LINETO },
    { "rlineto",      PS_SUB_RLINETO },
    { "curveto",      PS_SUB_CURVETO },
    { "closepath",    PS_SUB_CLOSEPATH },
    { "newpath",      PS_SUB_NEWPATH },
    { "stroke",       PS_SUB_STROKE },
    { "fill",         PS_SUB_FILL },
    { "eofill",       PS_SUB_EOFILL },
    { "setlinewidth", PS_SUB_SETLINEWIDTH },
    { "setgray",      PS_SUB_SETGRAY },
    { "setrgbcolor",  PS_SUB_SETRGBCOLOR },
    { "gsave",        PS_SUB_GSAVE },
    { "grestore",     PS_SUB_GRESTORE },
    { "findfont",     PS_SUB_FINDFONT },
    { "scalefont",    PS_SUB_SCALEFONT },
    { "setfont",      PS_SUB_SETFONT },
    { "show",         PS_SUB_SHOW },
    { "stringwidth",  PS_SUB_STRINGWIDTH },
    { "selectfont",   PS_SUB_SELECTFONT },
    { "showpage",     PS_SUB_SHOWPAGE },
    { "ps-mul",       PS_SUB_MUL },
    { "ps-div",       PS_SUB_DIV },
    { "ps-idiv",      PS_SUB_IDIV },
    { "ps-enter",     PS_SUB_ENTER },
    { "ps-local",     PS_SUB_LOCAL },
    { "ps-leave",     PS_SUB_LEAVE },
    { "ps-gset",      PS_SUB_GSET },
    { "ps-gget",      PS_SUB_GGET },
    { "ps-cvs",       PS_SUB_CVS }
};

int ps_forth_init(PsForth *ps, ForthVM *vm, const ForthVMConfig *cfg, const PsForthSink *sink) {
    size_t i;
    if (!ps || !vm || !cfg) return -1;
    memset(ps, 0, sizeof(*ps));
    ps->vm = vm;
    if (sink) ps->sink = *sink;
    ps->width = 1.0f;
    ps->page = 1;
    ps->locsp = -1;
    forth_vm_init_with_config(vm, cfg);
    if (!vm->arena) return -1;
    s_ps_emit = ps;
    vm->emit_fn = ps_capture_emit;
    vm->bsf_fix16_mode = true;
    vm->ext7_dispatch = ps_dispatch;
    vm->user_data = ps;
    for (i = 0; i < sizeof(s_words) / sizeof(s_words[0]); i++) {
        forth_register_prim2(vm, s_words[i].name, FORTH_TOK_PFX_BSF, s_words[i].sub);
    }
    return vm->last_error;
}

static int is_number(const char *s, uint16_t n) {
    uint16_t i = 0;
    int digit = 0;
    int dot = 0;
    if (n == 0) return 0;
    if (s[0] == '+' || s[0] == '-') {
        if (n == 1) return 0;
        i = 1;
    }
    for (; i < n; i++) {
        if (s[i] >= '0' && s[i] <= '9') digit = 1;
        else if (s[i] == '.' && !dot) dot = 1;
        else return 0;
    }
    return digit;
}

static int tok_eq(const PsTok *t, const char *w) {
    size_t n = strlen(w);
    return t->kind == TK_WORD && t->n == n && memcmp(t->s, w, n) == 0;
}

static int name_eq(const char *a, uint16_t an, const char *b) {
    size_t bn = strlen(b);
    return an == bn && memcmp(a, b, bn) == 0;
}

static PsTok s_tok[PS_FORTH_TOKS];

static int tokenize(PsForth *ps, const char *src, size_t len, int *out_n) {
    size_t i = 0;
    int n = 0;
    while (i < len) {
        char c = src[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f') {
            i++;
            continue;
        }
        if (c == '%') {
            while (i < len && src[i] != '\n') i++;
            continue;
        }
        if (n >= PS_FORTH_TOKS) {
            snprintf(ps->err, sizeof(ps->err), "too many tokens");
            return -1;
        }
        if (c == '(') {
            size_t start;
            int depth = 1;
            i++;
            start = i;
            while (i < len && depth) {
                if (src[i] == '\\' && i + 1 < len) {
                    i += 2;
                    continue;
                }
                if (src[i] == '(') depth++;
                else if (src[i] == ')') {
                    depth--;
                    if (depth == 0) break;
                }
                i++;
            }
            if (depth) {
                snprintf(ps->err, sizeof(ps->err), "unclosed string");
                return -1;
            }
            if (i - start > 65535u) {
                snprintf(ps->err, sizeof(ps->err), "string too long");
                return -1;
            }
            s_tok[n].s = src + start;
            s_tok[n].n = (uint16_t)(i - start);
            s_tok[n].kind = TK_STR;
            n++;
            if (i < len && src[i] == ')') i++;
            continue;
        }
        if (c == '{' || c == '}') {
            s_tok[n].s = src + i;
            s_tok[n].n = 1;
            s_tok[n].kind = (c == '{') ? TK_LBRACE : TK_RBRACE;
            n++;
            i++;
            continue;
        }
        {
            size_t start = i;
            while (i < len) {
                char d = src[i];
                if (d == ' ' || d == '\t' || d == '\r' || d == '\n' || d == '\f' ||
                    d == '(' || d == '{' || d == '}' || d == '%') break;
                i++;
            }
            if (i - start > 65535u) {
                snprintf(ps->err, sizeof(ps->err), "token too long");
                return -1;
            }
            s_tok[n].s = src + start;
            s_tok[n].n = (uint16_t)(i - start);
            if (s_tok[n].n == 3 && memcmp(src + start, "def", 3) == 0) s_tok[n].kind = TK_DEF;
            else if (src[start] == '/' && s_tok[n].n > 1) {
                s_tok[n].s++;
                s_tok[n].n--;
                s_tok[n].kind = TK_NAME;
            } else if (is_number(src + start, s_tok[n].n)) s_tok[n].kind = TK_NUM;
            else s_tok[n].kind = TK_WORD;
            n++;
        }
    }
    *out_n = n;
    return 0;
}

static int unescape(const char *s, uint16_t n, char *dst, int dstmax) {
    int o = 0;
    uint16_t i;
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (c == '\\' && i + 1 < n) {
            char e = s[++i];
            if (e == 'n') c = '\n';
            else if (e == 'r') c = '\r';
            else if (e == 't') c = '\t';
            else if (e == 'b') c = '\b';
            else if (e == 'f') c = '\f';
            else if (e >= '0' && e <= '7') {
                int v = e - '0';
                int k;
                for (k = 0; k < 2 && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '7'; k++) {
                    v = v * 8 + (s[++i] - '0');
                }
                c = (char)v;
            } else {
                c = e;
            }
        }
        if (o >= dstmax) return -1;
        dst[o++] = c;
    }
    return o;
}

static int app(char *dst, size_t cap, size_t *used, const char *s) {
    size_t n = strlen(s);
    if (*used + n + 1 > cap) return -1;
    memcpy(dst + *used, s, n);
    *used += n;
    dst[*used] = '\0';
    return 0;
}

static int emit_bare(char *dst, size_t cap, size_t *used, int v) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%d ", v);
    return app(dst, cap, used, buf);
}

static int emit_num(char *dst, size_t cap, size_t *used, const PsTok *t) {
    char buf[64];
    int dotted = 0;
    uint16_t i;
    if (t->n >= 48) return -1;
    memcpy(buf, t->s, t->n);
    buf[t->n] = '\0';
    for (i = 0; i < t->n; i++) if (t->s[i] == '.') dotted = 1;
    if (!dotted) {
        if (strlen(buf) + 3 >= sizeof(buf)) return -1;
        strcat(buf, ".0");
    }
    if (strlen(buf) + 2 >= sizeof(buf)) return -1;
    strcat(buf, " ");
    return app(dst, cap, used, buf);
}

static int emit_word(char *dst, size_t cap, size_t *used, const PsTok *t) {
    static const struct { const char *ps; const char *ft; } map[] = {
        { "add", "+" }, { "sub", "-" }, { "dup", "DUP" }, { "exch", "SWAP" },
        { "pop", "DROP" }, { "neg", "NEGATE" }, { "mod", "MOD" },
        { "mul", "ps-mul" }, { "div", "ps-div" }, { "idiv", "ps-idiv" }
    };
    char buf[40];
    size_t i;
    const char *out = NULL;
    if (t->n >= 32) return -1;
    for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (name_eq(t->s, t->n, map[i].ps)) {
            out = map[i].ft;
            break;
        }
    }
    if (!out) {
        memcpy(buf, t->s, t->n);
        buf[t->n] = '\0';
        out = buf;
    }
    if (app(dst, cap, used, out)) return -1;
    return app(dst, cap, used, " ");
}

static int glob_id(PsForth *ps, const char *s, uint16_t n, int create) {
    uint8_t i;
    if (n == 0 || n >= 32) return -1;
    for (i = 0; i < ps->ng; i++) {
        if (strlen(ps->gname[i]) == n && memcmp(ps->gname[i], s, n) == 0) return (int)i + 1;
    }
    if (!create) return 0;
    if (ps->ng >= PS_FORTH_GLOB) return -1;
    memcpy(ps->gname[ps->ng], s, n);
    ps->gname[ps->ng][n] = '\0';
    ps->ng++;
    return (int)ps->ng;
}

static int local_id(const PsLocs *loc, const PsTok *t) {
    int i;
    for (i = 0; i < loc->n; i++) {
        if (name_eq(t->s, t->n, loc->name[i])) return i;
    }
    return -1;
}

static int emit_str_id(PsForth *ps, char *dst, size_t cap, size_t *used, const char *s, uint16_t n) {
    char tmp[512];
    int un = unescape(s, n, tmp, (int)sizeof(tmp));
    int id;
    if (un < 0) {
        snprintf(ps->err, sizeof(ps->err), "string too long");
        return -1;
    }
    id = ps_intern_bytes(ps, tmp, un);
    if (id < 0) {
        snprintf(ps->err, sizeof(ps->err), "string pool full");
        return -1;
    }
    return emit_bare(dst, cap, used, id);
}

static int emit_step(PsForth *ps, const PsLocs *loc, int i, int end,
                     char *dst, size_t cap, size_t *used) {
    const PsTok *t;
    int gid, lid;
    if (i >= end) return 0;
    t = &s_tok[i];
    if (i + 3 < end && tok_eq(t, "globaldict") && s_tok[i + 1].kind == TK_NAME &&
        s_tok[i + 2].kind == TK_NUM && tok_eq(&s_tok[i + 3], "put")) {
        gid = glob_id(ps, s_tok[i + 1].s, s_tok[i + 1].n, 0);
        if (gid <= 0) {
            snprintf(ps->err, sizeof(ps->err), "unknown global");
            return -1;
        }
        if (emit_num(dst, cap, used, &s_tok[i + 2]) || emit_bare(dst, cap, used, gid) ||
            app(dst, cap, used, "ps-gset ")) {
            snprintf(ps->err, sizeof(ps->err), "lowered text full");
            return -1;
        }
        return 4;
    }
    if (i + 1 < end && tok_eq(t, "=string") && tok_eq(&s_tok[i + 1], "cvs")) {
        if (app(dst, cap, used, "ps-cvs ")) {
            snprintf(ps->err, sizeof(ps->err), "lowered text full");
            return -1;
        }
        return 2;
    }
    if (t->kind == TK_WORD && loc && (lid = local_id(loc, t)) >= 0) {
        if (emit_bare(dst, cap, used, lid) || app(dst, cap, used, "ps-local ")) {
            snprintf(ps->err, sizeof(ps->err), "lowered text full");
            return -1;
        }
        return 1;
    }
    if (t->kind == TK_WORD && (gid = glob_id(ps, t->s, t->n, 0)) > 0) {
        if (emit_bare(dst, cap, used, gid) || app(dst, cap, used, "ps-gget ")) {
            snprintf(ps->err, sizeof(ps->err), "lowered text full");
            return -1;
        }
        return 1;
    }
    if (t->kind == TK_NUM) {
        if (emit_num(dst, cap, used, t)) {
            snprintf(ps->err, sizeof(ps->err), "lowered text full");
            return -1;
        }
        return 1;
    }
    if (t->kind == TK_WORD) {
        if (emit_word(dst, cap, used, t)) {
            snprintf(ps->err, sizeof(ps->err), "lowered text full");
            return -1;
        }
        return 1;
    }
    if (t->kind == TK_NAME || t->kind == TK_STR) {
        if (emit_str_id(ps, dst, cap, used, t->s, t->n)) return -1;
        return 1;
    }
    snprintf(ps->err, sizeof(ps->err), "stray %s", t->kind == TK_DEF ? "def" : "brace");
    return -1;
}

static int brace_end(int open, int n) {
    int d = 0;
    int i;
    for (i = open; i < n; i++) {
        if (s_tok[i].kind == TK_LBRACE) d++;
        else if (s_tok[i].kind == TK_RBRACE) {
            d--;
            if (d == 0) return i;
        }
    }
    return -1;
}

static int emit_body(PsForth *ps, int begin, int end, char *dst, size_t cap, size_t *used) {
    PsLocs loc;
    int j = begin;
    memset(&loc, 0, sizeof(loc));
    while (j + 2 < end && s_tok[j].kind == TK_NAME && tok_eq(&s_tok[j + 1], "exch") &&
           s_tok[j + 2].kind == TK_DEF) {
        if (loc.n >= PS_FORTH_LOCN || s_tok[j].n == 0 || s_tok[j].n >= 32) {
            snprintf(ps->err, sizeof(ps->err), "too many locals");
            return -1;
        }
        memcpy(loc.name[loc.n], s_tok[j].s, s_tok[j].n);
        loc.name[loc.n][s_tok[j].n] = '\0';
        loc.n++;
        j += 3;
    }
    if (loc.n) {
        if (emit_bare(dst, cap, used, loc.n) || app(dst, cap, used, "ps-enter ")) {
            snprintf(ps->err, sizeof(ps->err), "lowered text full");
            return -1;
        }
    }
    while (j < end) {
        int used_n = emit_step(ps, &loc, j, end, dst, cap, used);
        if (used_n < 0) return -1;
        j += used_n;
    }
    if (loc.n && app(dst, cap, used, "ps-leave ")) {
        snprintf(ps->err, sizeof(ps->err), "lowered text full");
        return -1;
    }
    return 0;
}

int ps_forth_compile(PsForth *ps, const char *src, size_t len) {
    int nt = 0;
    int i;
    size_t used = 0;
    size_t page_used = 0;
    forth_cell_t xt;
    if (!ps || !ps->vm || !src) return -1;
    ps->nstrs = 0;
    ps->pool_used = 0;
    ps->nfonts = 0;
    ps->cur_font = 0;
    ps->npath = 0;
    ps->have_pt = 0;
    ps->cx = ps->cy = ps->sx = ps->sy = 0;
    ps->width = 1.0f;
    ps->r = ps->g = ps->b = 0;
    ps->page = 1;
    ps->nsave = 0;
    ps->ng = 0;
    ps->locsp = -1;
    memset(ps->gset, 0, sizeof(ps->gset));
    ps->err[0] = '\0';
    ps->lowered[0] = '\0';
    ps->page_src[0] = '\0';
    if (tokenize(ps, src, len, &nt) != 0) return -1;
    for (i = 0; i + 3 < nt; i++) {
        if (tok_eq(&s_tok[i], "globaldict") && s_tok[i + 1].kind == TK_NAME &&
            s_tok[i + 2].kind == TK_NUM && tok_eq(&s_tok[i + 3], "put")) {
            if (glob_id(ps, s_tok[i + 1].s, s_tok[i + 1].n, 1) < 0) {
                snprintf(ps->err, sizeof(ps->err), "too many globals");
                return -1;
            }
        }
    }
    i = 0;
    while (i < nt) {
        if (s_tok[i].kind == TK_NAME && i + 1 < nt && s_tok[i + 1].kind == TK_LBRACE) {
            int end = brace_end(i + 1, nt);
            char wname[32];
            if (end < 0 || end + 1 >= nt || s_tok[end + 1].kind != TK_DEF) {
                snprintf(ps->err, sizeof(ps->err), "missing def");
                return -1;
            }
            if (s_tok[i].n == 0 || s_tok[i].n > 31) {
                snprintf(ps->err, sizeof(ps->err), "bad def name");
                return -1;
            }
            memcpy(wname, s_tok[i].s, s_tok[i].n);
            wname[s_tok[i].n] = '\0';
            if (app(ps->lowered, sizeof(ps->lowered), &used, ": ") ||
                app(ps->lowered, sizeof(ps->lowered), &used, wname) ||
                app(ps->lowered, sizeof(ps->lowered), &used, " ")) {
                snprintf(ps->err, sizeof(ps->err), "lowered text full");
                return -1;
            }
            if (emit_body(ps, i + 2, end, ps->lowered, sizeof(ps->lowered), &used) != 0) return -1;
            if (app(ps->lowered, sizeof(ps->lowered), &used, "; ")) {
                snprintf(ps->err, sizeof(ps->err), "lowered text full");
                return -1;
            }
            i = end + 2;
            continue;
        }
        {
            int step = emit_step(ps, NULL, i, nt, ps->page_src, sizeof(ps->page_src), &page_used);
            if (step < 0) return -1;
            i += step;
        }
    }
    if (app(ps->lowered, sizeof(ps->lowered), &used, ": PS-PAGE ") ||
        app(ps->lowered, sizeof(ps->lowered), &used, ps->page_src) ||
        app(ps->lowered, sizeof(ps->lowered), &used, "; ")) {
        snprintf(ps->err, sizeof(ps->err), "lowered text full");
        return -1;
    }
    s_ps_emit = ps;
    ps->err[0] = '\0';
    if (forth_eval(ps->vm, ps->lowered) != 0) {
        if (ps->err[0] == '\0') snprintf(ps->err, sizeof(ps->err), "FCode compile failed");
        return -1;
    }
    xt = forth_find_xt(ps->vm, "PS-PAGE");
    if (xt < 0) {
        snprintf(ps->err, sizeof(ps->err), "PS-PAGE missing");
        return -1;
    }
    ps->err[0] = '\0';
    if (forth_exec_xt(ps->vm, xt) != 0 || ps->vm->last_error != 0) {
        if (ps->err[0] == '\0') snprintf(ps->err, sizeof(ps->err), "PS-PAGE aborted");
        return -1;
    }
    return 0;
}
