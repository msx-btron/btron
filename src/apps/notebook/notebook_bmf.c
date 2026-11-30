/*
 * BMF part header. The tokens match a BSF track:
 *   (* @PARTS n *)
 *   (* @PART k name *)
 * Up and Down read those names. A plot statement under a part is that
 * part's picture. The visualizer does not rewrite this header.
 */
#include "notebook_int.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *skip_sp(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    return s;
}

static void copy_cap(char *dst, int dst_n, const char *s, int n) {
    if (n < 0) n = 0;
    if (n >= dst_n) n = dst_n - 1;
    if (n > 0) memcpy(dst, s, (size_t)n);
    dst[n] = '\0';
}

static int copy_trim(const char *s, int n, char *dst, int dst_n) {
    while (n > 0 && (s[0] == ' ' || s[0] == '\t')) { s++; n--; }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    if (n <= 0 || n >= dst_n) return -1;
    memcpy(dst, s, (size_t)n);
    dst[n] = '\0';
    return 0;
}

static void note(char *err, int err_n, const char *msg) {
    if (err && err_n > 0) {
        strncpy(err, msg, (size_t)err_n - 1);
        err[err_n - 1] = '\0';
    }
}

static int split_args(const char *open_br, const char *args[], int *lens, int max, const char **after) {
    int depth;
    int n;
    const char *p;
    const char *start;
    if (*open_br != '[') return -1;
    p = open_br + 1;
    start = p;
    depth = 1;
    n = 0;
    for (; *p && depth > 0; p++) {
        if (*p == '[' || *p == '{' || *p == '(') depth++;
        else if (*p == ']' || *p == '}' || *p == ')') {
            depth--;
            if (depth == 0) break;
        } else if (*p == ',' && depth == 1) {
            if (n >= max) return -1;
            args[n] = start;
            lens[n] = (int)(p - start);
            n++;
            start = p + 1;
        }
    }
    if (depth != 0) return -1;
    if (n >= max) return -1;
    args[n] = start;
    lens[n] = (int)(p - start);
    n++;
    *after = p + 1;
    return n;
}

static int parse_range(const char *s, int n, float *a, float *b) {
    char buf[96];
    char *p;
    char *e1;
    char *e2;
    if (n <= 0 || n >= (int)sizeof buf) return -1;
    memcpy(buf, s, (size_t)n);
    buf[n] = '\0';
    p = buf;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '{') return -1;
    p++;
    while (*p && *p != ',') p++;
    if (*p != ',') return -1;
    p++;
    *a = (float)strtod(p, &e1);
    if (e1 == p) return -1;
    p = e1;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != ',') return -1;
    p++;
    *b = (float)strtod(p, &e2);
    if (e2 == p) return -1;
    return 0;
}

static int unwrap_re(const char *s, int n, char *dst, int dst_n) {
    int i;
    for (i = 0; i + 3 < n; i++) {
        if (s[i] == 'R' && s[i + 1] == 'e' && s[i + 2] == '[') {
            int depth = 1;
            int j = i + 3;
            int o = 0;
            for (; j < n && depth > 0; j++) {
                if (s[j] == '[') depth++;
                else if (s[j] == ']') {
                    depth--;
                    if (depth == 0) break;
                }
                if (depth > 0) {
                    if (o + 1 >= dst_n) return -1;
                    dst[o++] = s[j];
                }
            }
            if (depth != 0) return -1;
            dst[o] = '\0';
            return o > 0 ? 0 : -1;
        }
    }
    return -1;
}

static int parse_one(const char *src, NbDraw *d, char *err, int err_n, const char **end) {
    const char *s;
    const char *rest;
    const char *after;
    const char *args[4];
    int lens[4];
    int argc;
    int kind;
    int span;
    NbDraw out;
    if (end) *end = src;
    if (!src || !d) return 0;
    s = skip_sp(src);
    kind = -1;
    rest = s;
    if (strncmp(s, "Plot3D", 6) == 0) { kind = NB_SURFACE; rest = s + 6; }
    else if (strncmp(s, "ParametricPlot", 14) == 0) { kind = NB_ORBIT; rest = s + 14; }
    else if (strncmp(s, "Plot", 4) == 0) { kind = NB_CURVE; rest = s + 4; }
    else return 0;
    rest = skip_sp(rest);
    if (*rest != '[') {
        note(err, err_n, "picture needs brackets");
        return -1;
    }
    argc = split_args(rest, args, lens, 4, &after);
    if (argc < 0) {
        note(err, err_n, "picture brackets do not match");
        return -1;
    }
    memset(&out, 0, sizeof out);
    out.kind = kind;
    span = (int)(after - s);
    if (copy_trim(s, span, out.formula, NB_EXPR) != 0) {
        note(err, err_n, "picture is too long");
        return -1;
    }
    if (kind == NB_SURFACE) {
        if (argc != 3 ||
            copy_trim(args[0], lens[0], out.expr, NB_EXPR) != 0 ||
            parse_range(args[1], lens[1], &out.x0, &out.x1) != 0 ||
            parse_range(args[2], lens[2], &out.y0, &out.y1) != 0) {
            note(err, err_n, "Plot3D[expr, {x, a, b}, {y, c, d}]");
            return -1;
        }
    } else if (kind == NB_CURVE) {
        if (argc != 2 ||
            copy_trim(args[0], lens[0], out.expr, NB_EXPR) != 0 ||
            parse_range(args[1], lens[1], &out.x0, &out.x1) != 0) {
            note(err, err_n, "Plot[expr, {x, a, b}]");
            return -1;
        }
        out.y0 = -6.0f;
        out.y1 = 6.0f;
    } else {
        if (argc != 2 ||
            unwrap_re(args[0], lens[0], out.expr, NB_EXPR) != 0 ||
            parse_range(args[1], lens[1], &out.x0, &out.x1) != 0) {
            note(err, err_n, "ParametricPlot[{Re[expr], Im[expr]}, {x, a, b}]");
            return -1;
        }
    }
    if (out.x1 == out.x0) {
        note(err, err_n, "empty domain");
        return -1;
    }
    *d = out;
    if (end) *end = after;
    if (err && err_n > 0) err[0] = '\0';
    return 1;
}

int nb_parse_picture(const char *src, NbDraw *d, char *err, int err_n) {
    const char *after = NULL;
    int rc = parse_one(src, d, err, err_n, &after);
    if (rc != 1) return rc;
    after = skip_sp(after);
    if (*after != '\0') {
        note(err, err_n, "one part");
        return -1;
    }
    return 1;
}

static int comment_body(const char *q, const char *e, char *buf, int buf_n) {
    while (q < e && isspace((unsigned char)*q)) q++;
    while (e > q && isspace((unsigned char)e[-1])) e--;
    if (e <= q) {
        buf[0] = '\0';
        return 0;
    }
    copy_cap(buf, buf_n, q, (int)(e - q));
    return 1;
}

int nb_parse_bmf(const char *text, NbView *v) {
    const char *p;
    char pending[NB_EXPR];
    char buf[256];
    int plots = 0;
    int saw_parts = 0;
    if (!v) return -1;
    memset(v, 0, sizeof *v);
    pending[0] = '\0';
    if (!text) return -1;
    p = text;
    while (*p) {
        if (p[0] == '(' && p[1] == '*') {
            const char *q = p + 2;
            const char *e = strstr(q, "*)");
            if (!e) return -1;
            if (comment_body(q, e, buf, (int)sizeof buf) && buf[0] == '@') {
                if (strncmp(buf, "@PARTS ", 7) == 0) {
                    int n = (int)strtol(buf + 7, NULL, 10);
                    if (n < 1) n = 1;
                    if (n > NB_PARTS) n = NB_PARTS;
                    v->npart = n;
                    saw_parts = 1;
                } else if (strncmp(buf, "@PART ", 6) == 0) {
                    char *endp = NULL;
                    int pi = (int)strtol(buf + 6, &endp, 10) - 1;
                    if (pi >= 0 && pi < NB_PARTS && endp) {
                        while (*endp == ' ') endp++;
                        if (*endp) copy_cap(v->name[pi], NB_NAME, endp, (int)strlen(endp));
                    }
                } else if (strncmp(buf, "@ID ", 4) == 0) {
                    v->id = (int)strtol(buf + 4, NULL, 10);
                } else if (strncmp(buf, "@TITLE ", 7) == 0) {
                    copy_cap(v->title, (int)sizeof v->title, buf + 7, (int)strlen(buf + 7));
                } else if (strncmp(buf, "@SUBTITLE ", 10) == 0) {
                    const char *r = buf + 10;
                    int n = 0;
                    while (r[n] && r[n] != ' ' && n < 15) {
                        v->roman[n] = r[n];
                        n++;
                    }
                    v->roman[n] = '\0';
                }
            } else if (buf[0] && buf[0] != '@') {
                copy_cap(pending, NB_EXPR, buf, (int)strlen(buf));
            }
            p = e + 2;
            continue;
        }
        if (isspace((unsigned char)*p)) { p++; continue; }
        if (strncmp(p, "Plot3D", 6) == 0 || strncmp(p, "ParametricPlot", 14) == 0 ||
            strncmp(p, "Plot", 4) == 0) {
            NbDraw d;
            const char *after = NULL;
            int rc = parse_one(p, &d, NULL, 0, &after);
            if (rc < 0 || !after) return -1;
            if (rc == 1 && plots < NB_PARTS && (!saw_parts || plots < v->npart)) {
                copy_cap(v->expr[plots], NB_EXPR, d.expr, (int)strlen(d.expr));
                v->kind[plots] = d.kind;
                v->x0[plots] = d.x0;
                v->x1[plots] = d.x1;
                v->y0[plots] = d.y0;
                v->y1[plots] = d.y1;
                if (pending[0]) copy_cap(v->formula[plots], NB_EXPR, pending, (int)strlen(pending));
            }
            pending[0] = '\0';
            if (rc == 1) plots++;
            p = after;
            continue;
        }
        while (*p && *p != '\n') p++;
    }
    if (!saw_parts) {
        v->npart = plots > NB_PARTS ? NB_PARTS : plots;
    }
    if (v->npart < 1) return -1;
    {
        int i;
        for (i = 0; i < v->npart; i++) {
            if (v->name[i][0] == '\0') {
                char tmp[32];
                snprintf(tmp, sizeof tmp, "Part %d/%d", i + 1, v->npart);
                copy_cap(v->name[i], NB_NAME, tmp, (int)strlen(tmp));
            }
        }
    }
    return 0;
}
