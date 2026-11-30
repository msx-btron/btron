/*
 * B-System BTRON3 — mx_forth.c
 * M-expression parser and Forth lowerer for the Math lessons.
 * Pure C99. One fixed node table. Depth is capped at MX_DEPTH.
 */
#include <btron/mx_forth.h>
#include <btron/forth_vm.h>

#include <stdio.h>
#include <string.h>

typedef enum {
    T_EOF = 0, T_SEMI, T_INT, T_SYM,
    T_LP, T_RP, T_LB, T_RB, T_LC, T_RC,
    T_COMMA, T_PLUS, T_MINUS, T_STAR, T_SLASH, T_CARET,
    T_SET, T_SETD
} TKind;

typedef struct Tok {
    TKind k;
    int32_t ival;
    int blank;
    char text[MX_NAME];
    int tlen;
} Tok;

typedef struct Ps {
    MxProg *prog;
    const char *s;
    const char *end;
    int depth;
    int brack;
    int has_tok;
    Tok tok;
} Ps;

static void mx_err(MxProg *p, const char *msg) {
    size_t n;
    if (!p || p->err[0]) return;
    n = strlen(msg);
    if (n >= MX_ERR) n = MX_ERR - 1;
    memcpy(p->err, msg, n);
    p->err[n] = '\0';
}

static int name_put(MxProg *p, const char *s, int n, uint16_t *off, uint8_t *len) {
    if (n < 0 || n >= MX_NAME) {
        mx_err(p, "name too long");
        return -1;
    }
    if (p->name_used + n + 1 > MX_NAME_ARENA) {
        mx_err(p, "name arena full");
        return -1;
    }
    *off = (uint16_t)p->name_used;
    *len = (uint8_t)n;
    memcpy(p->names + p->name_used, s, (size_t)n);
    p->name_used += n;
    p->names[p->name_used++] = '\0';
    return 0;
}

static int node_new(MxProg *p, uint8_t kind) {
    MxNode *nd;
    if (p->nnodes >= MX_MAX_NODES) {
        mx_err(p, "expression too large");
        return -1;
    }
    nd = &p->node[p->nnodes];
    memset(nd, 0, sizeof *nd);
    nd->kind = kind;
    nd->head = -1;
    nd->child = -1;
    nd->next = -1;
    return p->nnodes++;
}

static const char *node_name(const MxProg *p, const MxNode *nd) {
    return p->names + nd->name_off;
}

static int same_name(const MxProg *p, const MxNode *nd, const char *s) {
    size_t n = strlen(s);
    return nd->name_len == n && memcmp(node_name(p, nd), s, n) == 0;
}

static void skip_gap(Ps *ps) {
    for (;;) {
        while (ps->s < ps->end) {
            char c = *ps->s;
            if (c == ' ' || c == '\t' || c == '\r') {
                ps->s++;
                continue;
            }
            if ((c == '\n') && ps->brack > 0) {
                ps->s++;
                continue;
            }
            break;
        }
        if (ps->s + 1 < ps->end && ps->s[0] == '(' && ps->s[1] == '*') {
            ps->s += 2;
            while (ps->s + 1 < ps->end && !(ps->s[0] == '*' && ps->s[1] == ')')) ps->s++;
            if (ps->s + 1 >= ps->end) {
                mx_err(ps->prog, "unclosed comment");
                ps->s = ps->end;
                return;
            }
            ps->s += 2;
            continue;
        }
        return;
    }
}

static int take_tok(Ps *ps, Tok *out) {
    const char *start;
    char c;
    memset(out, 0, sizeof *out);
    skip_gap(ps);
    if (ps->prog->err[0]) return -1;
    if (ps->s >= ps->end) {
        out->k = T_EOF;
        return 0;
    }
    c = *ps->s;
    if (c == '\n' || c == ';') {
        ps->s++;
        out->k = T_SEMI;
        return 0;
    }
    if (c == '(') { ps->s++; out->k = T_LP; ps->brack++; return 0; }
    if (c == ')') { ps->s++; out->k = T_RP; if (ps->brack > 0) ps->brack--; return 0; }
    if (c == '[') { ps->s++; out->k = T_LB; ps->brack++; return 0; }
    if (c == ']') { ps->s++; out->k = T_RB; if (ps->brack > 0) ps->brack--; return 0; }
    if (c == '{') { ps->s++; out->k = T_LC; ps->brack++; return 0; }
    if (c == '}') { ps->s++; out->k = T_RC; if (ps->brack > 0) ps->brack--; return 0; }
    if (c == ',') { ps->s++; out->k = T_COMMA; return 0; }
    if (c == '+') { ps->s++; out->k = T_PLUS; return 0; }
    if (c == '*') { ps->s++; out->k = T_STAR; return 0; }
    if (c == '/') { ps->s++; out->k = T_SLASH; return 0; }
    if (c == '^') { ps->s++; out->k = T_CARET; return 0; }
    if (c == ':') {
        if (ps->s + 1 < ps->end && ps->s[1] == '=') {
            ps->s += 2;
            out->k = T_SETD;
            return 0;
        }
        mx_err(ps->prog, "':' is only part of ':='");
        return -1;
    }
    if (c == '=') { ps->s++; out->k = T_SET; return 0; }
    if (c == '-') { ps->s++; out->k = T_MINUS; return 0; }
    if ((c >= '0' && c <= '9')) {
        int32_t v = 0;
        start = ps->s;
        while (ps->s < ps->end && *ps->s >= '0' && *ps->s <= '9') {
            int d = *ps->s - '0';
            if (v > (2147483647 - d) / 10) {
                mx_err(ps->prog, "integer overflow");
                return -1;
            }
            v = v * 10 + d;
            ps->s++;
        }
        if (ps->s < ps->end && *ps->s == '.') {
            mx_err(ps->prog, "real literals are the Q16.16 phase");
            return -1;
        }
        (void)start;
        out->k = T_INT;
        out->ival = v;
        return 0;
    }
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
        int n = 0;
        start = ps->s;
        while (ps->s < ps->end) {
            char d = *ps->s;
            if ((d >= 'A' && d <= 'Z') || (d >= 'a' && d <= 'z') || (d >= '0' && d <= '9')) {
                ps->s++;
                n++;
                continue;
            }
            break;
        }
        if (ps->s < ps->end && *ps->s == '_') {
            ps->s++;
            out->blank = 1;
        }
        if (n <= 0 || n >= MX_NAME) {
            mx_err(ps->prog, "bad name");
            return -1;
        }
        memcpy(out->text, start, (size_t)n);
        out->text[n] = '\0';
        out->tlen = n;
        out->k = T_SYM;
        return 0;
    }
    mx_err(ps->prog, "unexpected character");
    return -1;
}

static int peek(Ps *ps, Tok *out) {
    if (!ps->has_tok) {
        if (take_tok(ps, &ps->tok) != 0) return -1;
        ps->has_tok = 1;
    }
    *out = ps->tok;
    return 0;
}

static int eat(Ps *ps) {
    Tok t;
    if (peek(ps, &t) != 0) return -1;
    ps->has_tok = 0;
    return 0;
}

static int parse_bp(Ps *ps, int min_bp);

static int make_sym(Ps *ps, const Tok *t, int as_blank) {
    int id = node_new(ps->prog, as_blank ? (uint8_t)MX_BLANK : (uint8_t)MX_SYM);
    if (id < 0) return -1;
    if (name_put(ps->prog, t->text, t->tlen, &ps->prog->node[id].name_off,
                 &ps->prog->node[id].name_len) != 0) return -1;
    return id;
}

static int parse_args(Ps *ps, TKind end, int *first) {
    Tok t;
    int prev = -1;
    *first = -1;
    if (peek(ps, &t) != 0) return -1;
    if (t.k == end) return 0;
    for (;;) {
        int arg = parse_bp(ps, 0);
        if (arg < 0) return -1;
        if (prev < 0) *first = arg;
        else ps->prog->node[prev].next = (int16_t)arg;
        prev = arg;
        if (peek(ps, &t) != 0) return -1;
        if (t.k == end) return 0;
        if (t.k != T_COMMA) {
            mx_err(ps->prog, "expected ',' or a closer");
            return -1;
        }
        if (eat(ps) != 0) return -1;
    }
}

static int nud(Ps *ps) {
    Tok t;
    if (peek(ps, &t) != 0) return -1;
    if (t.k == T_INT) {
        int id;
        if (eat(ps) != 0) return -1;
        id = node_new(ps->prog, MX_INT);
        if (id < 0) return -1;
        ps->prog->node[id].ival = t.ival;
        return id;
    }
    if (t.k == T_MINUS) {
        Tok n;
        if (eat(ps) != 0) return -1;
        if (peek(ps, &n) != 0) return -1;
        if (n.k == T_INT) {
            int id;
            if (eat(ps) != 0) return -1;
            if (n.ival < 0) {
                mx_err(ps->prog, "integer overflow");
                return -1;
            }
            id = node_new(ps->prog, MX_INT);
            if (id < 0) return -1;
            ps->prog->node[id].ival = -n.ival;
            return id;
        }
        {
            int arg = parse_bp(ps, 35);
            int id;
            int head;
            Tok minus;
            if (arg < 0) return -1;
            memset(&minus, 0, sizeof minus);
            memcpy(minus.text, "Minus", 5);
            minus.tlen = 5;
            head = make_sym(ps, &minus, 0);
            id = node_new(ps->prog, MX_CALL);
            if (head < 0 || id < 0) return -1;
            ps->prog->node[id].head = (int16_t)head;
            ps->prog->node[id].child = (int16_t)arg;
            return id;
        }
    }
    if (t.k == T_SYM) {
        int sym;
        Tok nxt;
        if (eat(ps) != 0) return -1;
        if (peek(ps, &nxt) != 0) return -1;
        if (nxt.k == T_LB || nxt.k == T_LC) {
            int id;
            int args = -1;
            TKind end = (nxt.k == T_LB) ? T_RB : T_RC;
            if (t.blank) {
                mx_err(ps->prog, "a pattern cannot be a head");
                return -1;
            }
            if (eat(ps) != 0) return -1;
            if (parse_args(ps, end, &args) != 0) return -1;
            if (eat(ps) != 0) return -1;
            if (nxt.k == T_LC) {
                Tok list;
                int head;
                int call;
                memset(&list, 0, sizeof list);
                memcpy(list.text, "List", 4);
                list.tlen = 4;
                head = make_sym(ps, &list, 0);
                call = node_new(ps->prog, MX_CALL);
                if (head < 0 || call < 0) return -1;
                ps->prog->node[call].head = (int16_t)head;
                ps->prog->node[call].child = (int16_t)args;
                return call;
            }
            sym = make_sym(ps, &t, 0);
            id = node_new(ps->prog, MX_CALL);
            if (sym < 0 || id < 0) return -1;
            ps->prog->node[id].head = (int16_t)sym;
            ps->prog->node[id].child = (int16_t)args;
            return id;
        }
        return make_sym(ps, &t, t.blank);
    }
    if (t.k == T_LP) {
        int inner;
        Tok c;
        if (eat(ps) != 0) return -1;
        inner = parse_bp(ps, 0);
        if (inner < 0) return -1;
        if (peek(ps, &c) != 0) return -1;
        if (c.k != T_RP) {
            mx_err(ps->prog, "expected ')'");
            return -1;
        }
        if (eat(ps) != 0) return -1;
        return inner;
    }
    if (t.k == T_LC) {
        int args = -1;
        int head;
        int call;
        Tok list;
        if (eat(ps) != 0) return -1;
        if (parse_args(ps, T_RC, &args) != 0) return -1;
        if (eat(ps) != 0) return -1;
        memset(&list, 0, sizeof list);
        memcpy(list.text, "List", 4);
        list.tlen = 4;
        head = make_sym(ps, &list, 0);
        call = node_new(ps->prog, MX_CALL);
        if (head < 0 || call < 0) return -1;
        ps->prog->node[call].head = (int16_t)head;
        ps->prog->node[call].child = (int16_t)args;
        return call;
    }
    mx_err(ps->prog, "expected an expression");
    return -1;
}

static int led_bp(TKind k, int *lbp, int *rbp) {
    if (k == T_PLUS || k == T_MINUS) { *lbp = 20; *rbp = 21; return 1; }
    if (k == T_STAR || k == T_SLASH) { *lbp = 30; *rbp = 31; return 1; }
    if (k == T_CARET) { *lbp = 40; *rbp = 40; return 1; }
    if (k == T_SET || k == T_SETD) { *lbp = 10; *rbp = 10; return 1; }
    return 0;
}

static int call2(Ps *ps, const char *head, int left, int right) {
    Tok h;
    int hid;
    int id;
    memset(&h, 0, sizeof h);
    h.tlen = (int)strlen(head);
    if (h.tlen >= MX_NAME) return -1;
    memcpy(h.text, head, (size_t)h.tlen);
    hid = make_sym(ps, &h, 0);
    id = node_new(ps->prog, MX_CALL);
    if (hid < 0 || id < 0) return -1;
    ps->prog->node[id].head = (int16_t)hid;
    ps->prog->node[id].child = (int16_t)left;
    ps->prog->node[left].next = (int16_t)right;
    return id;
}

static int parse_bp(Ps *ps, int min_bp) {
    int left;
    if (++ps->depth > MX_DEPTH) {
        mx_err(ps->prog, "expression too deep");
        return -1;
    }
    left = nud(ps);
    if (left < 0) {
        ps->depth--;
        return -1;
    }
    for (;;) {
        Tok op;
        int lbp = 0;
        int rbp = 0;
        int right;
        if (peek(ps, &op) != 0) {
            ps->depth--;
            return -1;
        }
        if (!led_bp(op.k, &lbp, &rbp) || lbp < min_bp) break;
        if (eat(ps) != 0) {
            ps->depth--;
            return -1;
        }
        right = parse_bp(ps, rbp);
        if (right < 0) {
            ps->depth--;
            return -1;
        }
        if (op.k == T_SET || op.k == T_SETD) {
            int id = node_new(ps->prog, op.k == T_SET ? (uint8_t)MX_SET : (uint8_t)MX_SETD);
            if (id < 0) {
                ps->depth--;
                return -1;
            }
            ps->prog->node[id].head = (int16_t)left;
            ps->prog->node[id].child = (int16_t)right;
            left = id;
        } else if (op.k == T_PLUS) {
            left = call2(ps, "Plus", left, right);
        } else if (op.k == T_MINUS) {
            left = call2(ps, "Subtract", left, right);
        } else if (op.k == T_STAR) {
            left = call2(ps, "Times", left, right);
        } else if (op.k == T_SLASH) {
            left = call2(ps, "Divide", left, right);
        } else {
            left = call2(ps, "Power", left, right);
        }
        if (left < 0) {
            ps->depth--;
            return -1;
        }
    }
    ps->depth--;
    return left;
}

int mx_parse(MxProg *prog, const char *src, size_t n) {
    Ps ps;
    if (!prog) return -1;
    memset(prog, 0, sizeof *prog);
    if (!src) {
        mx_err(prog, "null source");
        return -1;
    }
    memset(&ps, 0, sizeof ps);
    ps.prog = prog;
    ps.s = src;
    ps.end = src + n;
    for (;;) {
        Tok t;
        int expr;
        if (peek(&ps, &t) != 0) return -1;
        while (t.k == T_SEMI) {
            if (eat(&ps) != 0) return -1;
            if (peek(&ps, &t) != 0) return -1;
        }
        if (t.k == T_EOF) return 0;
        if (prog->nstmt >= MX_MAX_STMT) {
            mx_err(prog, "too many statements");
            return -1;
        }
        expr = parse_bp(&ps, 0);
        if (expr < 0) return -1;
        prog->stmt[prog->nstmt++] = (int16_t)expr;
        if (peek(&ps, &t) != 0) return -1;
        if (t.k == T_EOF) return 0;
        if (t.k != T_SEMI) {
            mx_err(prog, "expected a newline between statements");
            return -1;
        }
    }
}

typedef struct Low {
    MxProg *prog;
    char *dst;
    size_t cap;
    size_t n;
    char param[MX_NAME];
    int param_len;
    char bound[16][MX_NAME];
    int bound_len[16];
    int nbound;
} Low;

static int low_put(Low *o, const char *s, size_t n) {
    if (o->n + n >= o->cap) {
        mx_err(o->prog, "Forth buffer full");
        return -1;
    }
    memcpy(o->dst + o->n, s, n);
    o->n += n;
    o->dst[o->n] = '\0';
    return 0;
}

static int low_str(Low *o, const char *s) {
    return low_put(o, s, strlen(s));
}

static int low_expr(Low *o, int id);

static int const_value(const MxProg *p, const MxNode *nd, int32_t *out) {
    if (nd->kind != MX_SYM) return 0;
    if (same_name(p, nd, "ColorBuffer")) { *out = 16384; return 1; }
    if (same_name(p, nd, "DepthBuffer")) { *out = 256; return 1; }
    if (same_name(p, nd, "Triangles")) { *out = 4; return 1; }
    if (same_name(p, nd, "TriangleStrip")) { *out = 5; return 1; }
    if (same_name(p, nd, "Quads")) { *out = 7; return 1; }
    if (same_name(p, nd, "Projection")) { *out = 5889; return 1; }
    if (same_name(p, nd, "Modelview")) { *out = 5888; return 1; }
    return 0;
}

static const char *forth_word(const MxProg *p, const MxNode *head) {
    if (same_name(p, head, "Plus")) return "+";
    if (same_name(p, head, "Subtract")) return "-";
    if (same_name(p, head, "Times")) return "*";
    if (same_name(p, head, "Divide")) return "/";
    if (same_name(p, head, "Minus")) return "NEGATE";
    if (same_name(p, head, "WndOpen")) return "WND-OPEN";
    if (same_name(p, head, "WndClose")) return "WND-CLOSE";
    if (same_name(p, head, "WndPixel")) return "WND-PIXEL";
    if (same_name(p, head, "WndVline")) return "WND-VLINE";
    if (same_name(p, head, "WndRect")) return "WND-RECT";
    if (same_name(p, head, "WndClear")) return "WND-CLEAR";
    if (same_name(p, head, "WndUpdate")) return "WND-UPDATE";
    if (same_name(p, head, "WndSize")) return "WND-SIZE";
    if (same_name(p, head, "RGB")) return "RGB";
    if (same_name(p, head, "WndOnPaint")) return "WND-ON-PAINT";
    if (same_name(p, head, "Pause")) return "MS";
    if (same_name(p, head, "DisplayQ")) return "DISPLAY?";
    if (same_name(p, head, "LoadFile")) return "LOAD-FILE";
    if (same_name(p, head, "Sin")) return "SIN";
    if (same_name(p, head, "Cos")) return "COS";
    if (same_name(p, head, "Exp")) return "EXP";
    if (same_name(p, head, "Log2")) return "LOG2";
    if (same_name(p, head, "GlViewport")) return "GL-VIEWPORT";
    if (same_name(p, head, "GlClearColor")) return "GL-CLEAR-COLOR";
    if (same_name(p, head, "GlClear")) return "GL-CLEAR";
    if (same_name(p, head, "GlMatrixMode")) return "GL-MATRIX-MODE";
    if (same_name(p, head, "GlLoadIdentity")) return "GL-LOAD-IDENTITY";
    if (same_name(p, head, "GlOrtho")) return "GL-ORTHO";
    if (same_name(p, head, "GlFrustum")) return "GL-FRUSTUM";
    if (same_name(p, head, "GlTranslate")) return "GL-TRANSLATE";
    if (same_name(p, head, "GlRotate")) return "GL-ROTATE";
    if (same_name(p, head, "GlScale")) return "GL-SCALE";
    if (same_name(p, head, "GlBegin")) return "GL-BEGIN";
    if (same_name(p, head, "GlEnd")) return "GL-END";
    if (same_name(p, head, "GlVertex")) return "GL-VERTEX";
    if (same_name(p, head, "GlNormal")) return "GL-NORMAL";
    if (same_name(p, head, "GlColor")) return "GL-COLOR";
    if (same_name(p, head, "GlEnable")) return "GL-ENABLE";
    if (same_name(p, head, "GlDisable")) return "GL-DISABLE";
    if (same_name(p, head, "GlShadeModel")) return "GL-SHADE-MODEL";
    return NULL;
}

static int is_bound(const Low *o, const char *name, int nlen) {
    int i;
    for (i = 0; i < o->nbound; i++) {
        if (o->bound_len[i] == nlen && memcmp(o->bound[i], name, (size_t)nlen) == 0) return 1;
    }
    return 0;
}

static int bind_name(Low *o, const char *name, int nlen) {
    if (nlen <= 0 || nlen >= MX_NAME) {
        mx_err(o->prog, "bad binding");
        return -1;
    }
    if (is_bound(o, name, nlen)) return 0;
    if (o->nbound >= 16) {
        mx_err(o->prog, "too many bindings");
        return -1;
    }
    memcpy(o->bound[o->nbound], name, (size_t)nlen);
    o->bound[o->nbound][nlen] = '\0';
    o->bound_len[o->nbound] = nlen;
    o->nbound++;
    return 0;
}

static int low_power(Low *o, const MxNode *call) {
    const MxNode *base;
    const MxNode *exp;
    int n;
    int i;
    if (call->child < 0) {
        mx_err(o->prog, "Power needs a base and an exponent");
        return -1;
    }
    base = &o->prog->node[call->child];
    if (base->next < 0 || o->prog->node[base->next].next >= 0) {
        mx_err(o->prog, "Power takes two arguments");
        return -1;
    }
    exp = &o->prog->node[base->next];
    if (exp->kind != MX_INT || exp->ival < 0 || exp->ival > 12) {
        mx_err(o->prog, "Power exponent must be an integer 0..12");
        return -1;
    }
    if (low_expr(o, call->child) != 0) return -1;
    n = exp->ival;
    if (n == 0) return low_str(o, " DROP 1");
    for (i = 1; i < n; i++) {
        if (low_str(o, " DUP") != 0) return -1;
    }
    for (i = 1; i < n; i++) {
        if (low_str(o, " *") != 0) return -1;
    }
    return 0;
}

static int low_expr(Low *o, int id) {
    const MxNode *nd;
    int32_t cv;
    char num[16];
    int i;
    if (id < 0 || id >= o->prog->nnodes) {
        mx_err(o->prog, "bad node");
        return -1;
    }
    nd = &o->prog->node[id];
    if (nd->kind == MX_INT) {
        snprintf(num, sizeof num, "%d", nd->ival);
        return low_str(o, num);
    }
    if (nd->kind == MX_BLANK) {
        mx_err(o->prog, "a pattern is only legal on the left of :=");
        return -1;
    }
    if (nd->kind == MX_SYM) {
        if (const_value(o->prog, nd, &cv)) {
            snprintf(num, sizeof num, "%d", cv);
            return low_str(o, num);
        }
        if (o->param_len == nd->name_len &&
            memcmp(o->param, node_name(o->prog, nd), (size_t)nd->name_len) == 0) {
            return low_str(o, "R@");
        }
        if (is_bound(o, node_name(o->prog, nd), nd->name_len)) {
            if (low_put(o, node_name(o->prog, nd), nd->name_len) != 0) return -1;
            return low_str(o, " @");
        }
        return low_put(o, node_name(o->prog, nd), nd->name_len);
    }
    if (nd->kind == MX_CALL) {
        const MxNode *head;
        const char *word;
        int child;
        if (nd->head < 0) {
            mx_err(o->prog, "missing head");
            return -1;
        }
        head = &o->prog->node[nd->head];
        if (head->kind != MX_SYM) {
            mx_err(o->prog, "the head must be a name");
            return -1;
        }
        if (same_name(o->prog, head, "Power")) return low_power(o, nd);
        if (same_name(o->prog, head, "List")) {
            mx_err(o->prog, "List is not in this phase");
            return -1;
        }
        word = forth_word(o->prog, head);
        if (!word) word = node_name(o->prog, head);
        child = nd->child;
        i = 0;
        while (child >= 0) {
            if (i > 0 && low_str(o, " ") != 0) return -1;
            if (low_expr(o, child) != 0) return -1;
            child = o->prog->node[child].next;
            i++;
        }
        if (i > 0 && low_str(o, " ") != 0) return -1;
        return low_str(o, word);
    }
    mx_err(o->prog, "cannot lower this form");
    return -1;
}

static int blanks_only(const MxProg *p, int arg, char *param, int *param_len) {
    int n = 0;
    *param_len = 0;
    param[0] = '\0';
    while (arg >= 0) {
        const MxNode *a = &p->node[arg];
        if (a->kind != MX_BLANK) return -1;
        if (n == 0) {
            if (a->name_len >= MX_NAME) return -1;
            memcpy(param, node_name(p, a), a->name_len);
            param[a->name_len] = '\0';
            *param_len = a->name_len;
        }
        n++;
        arg = a->next;
    }
    if (n > 1) return -2;
    return n;
}

static int low_setd(Low *o, int lhs, int rhs) {
    const MxNode *left = &o->prog->node[lhs];
    char param[MX_NAME];
    int param_len = 0;
    int blanks;
    const char *fname;
    int flen;
    if (left->kind == MX_SYM) {
        fname = node_name(o->prog, left);
        flen = left->name_len;
    } else if (left->kind == MX_CALL && left->head >= 0 &&
               o->prog->node[left->head].kind == MX_SYM) {
        fname = node_name(o->prog, &o->prog->node[left->head]);
        flen = o->prog->node[left->head].name_len;
        blanks = blanks_only(o->prog, left->child, param, &param_len);
        if (blanks < 0) {
            mx_err(o->prog, "a definition takes one pattern");
            return -1;
        }
    } else {
        mx_err(o->prog, "the left of := must be a name or a pattern");
        return -1;
    }
    if (low_str(o, ": ") != 0) return -1;
    if (low_put(o, fname, (size_t)flen) != 0) return -1;
    if (param_len > 0) {
        if (low_str(o, " >R") != 0) return -1;
        memcpy(o->param, param, (size_t)param_len);
        o->param[param_len] = '\0';
        o->param_len = param_len;
    }
    if (low_str(o, "\n") != 0) return -1;
    if (low_expr(o, rhs) != 0) return -1;
    if (param_len > 0) {
        if (low_str(o, "\nR> DROP ;\n") != 0) return -1;
    } else if (low_str(o, "\n;\n") != 0) {
        return -1;
    }
    o->param_len = 0;
    o->param[0] = '\0';
    return 0;
}

static int low_set(Low *o, int lhs, int rhs) {
    const MxNode *left = &o->prog->node[lhs];
    int already;
    if (left->kind != MX_SYM) {
        mx_err(o->prog, "the left of = must be a name");
        return -1;
    }
    already = is_bound(o, node_name(o->prog, left), left->name_len);
    if (!already) {
        if (low_str(o, "VARIABLE ") != 0) return -1;
        if (low_put(o, node_name(o->prog, left), left->name_len) != 0) return -1;
        if (low_str(o, "\n") != 0) return -1;
    }
    if (low_expr(o, rhs) != 0) return -1;
    if (low_str(o, " ") != 0) return -1;
    if (low_put(o, node_name(o->prog, left), left->name_len) != 0) return -1;
    if (low_str(o, " !\n") != 0) return -1;
    return bind_name(o, node_name(o->prog, left), left->name_len);
}

static int low_stmt(Low *o, int id) {
    const MxNode *nd = &o->prog->node[id];
    if (nd->kind == MX_SET) return low_set(o, nd->head, nd->child);
    if (nd->kind == MX_SETD) return low_setd(o, nd->head, nd->child);
    if (nd->kind == MX_CALL && nd->head >= 0) {
        const MxNode *head = &o->prog->node[nd->head];
        if (head->kind == MX_SYM &&
            (same_name(o->prog, head, "Set") || same_name(o->prog, head, "SetDelayed"))) {
            int lhs;
            int rhs;
            if (nd->child < 0) {
                mx_err(o->prog, "Set needs two arguments");
                return -1;
            }
            lhs = nd->child;
            rhs = o->prog->node[lhs].next;
            if (rhs < 0 || o->prog->node[rhs].next >= 0) {
                mx_err(o->prog, "Set takes two arguments");
                return -1;
            }
            if (same_name(o->prog, head, "Set")) return low_set(o, lhs, rhs);
            return low_setd(o, lhs, rhs);
        }
    }
    if (low_expr(o, id) != 0) return -1;
    return low_str(o, "\n");
}

int mx_lower_forth(MxProg *prog, char *dst, size_t cap) {
    Low o;
    int i;
    if (!prog || !dst || cap < 2) return -1;
    dst[0] = '\0';
    prog->err[0] = '\0';
    memset(&o, 0, sizeof o);
    o.prog = prog;
    o.dst = dst;
    o.cap = cap;
    for (i = 0; i < prog->nstmt; i++) {
        if (low_stmt(&o, prog->stmt[i]) != 0) return -1;
    }
    return 0;
}

int mx_eval(ForthVM *vm, MxProg *prog) {
    char buf[MX_FORTH_MAX];
    char *s;
    if (!vm || !prog) return -1;
    if (mx_lower_forth(prog, buf, sizeof buf) != 0) return -1;
    s = buf;
    while (*s) {
        char *nl = strchr(s, '\n');
        int rc;
        if (nl) *nl = '\0';
        if (*s) {
            rc = forth_eval(vm, s);
            if (rc != 0 || vm->last_error != 0) {
                mx_err(prog, "Forth rejected a lowered line");
                return -1;
            }
        }
        if (!nl) break;
        s = nl + 1;
    }
    return 0;
}
