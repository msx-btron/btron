/*
 * Eval window line. A picture is reported and not drawn here. The chat
 * window posts that program to the visualizer. Numbers and definitions
 * stay in this window.
 */
#include "notebook_int.h"

#include <btron/forth_vm.h>
#include <btron/mx_forth.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

static ForthVM *vm(void) {
    static ForthVM v;
    static int on;
    if (!on) {
        MxProg prog;
        static const char sq[] = "sq[x_] := Power[x, 2]";
        forth_vm_init(&v);
        on = 1;
        if (mx_parse(&prog, sq, sizeof sq - 1) == 0)
            (void)mx_eval(&v, &prog);
    }
    return &v;
}

void nb_repl_boot(void) {
    (void)vm();
}

static void put_text(NbRepl *out, int kind, const char *msg) {
    if (!out) return;
    out->kind = kind;
    out->text[0] = '\0';
    if (!msg) return;
    strncpy(out->text, msg, NB_EXPR - 1);
    out->text[NB_EXPR - 1] = '\0';
}

static int take_path(const char *s, char *path, int path_n) {
    const char *e;
    int n;
    while (*s == ' ' || *s == '\t') s++;
    if (strncmp(s, "Get[", 4) == 0) {
        s += 4;
        while (*s == ' ' || *s == '\t') s++;
        if (*s != '"') return -1;
        s++;
        e = strchr(s, '"');
        if (!e) return -1;
        n = (int)(e - s);
        if (n <= 0 || n >= path_n) return -1;
        memcpy(path, s, (size_t)n);
        path[n] = '\0';
        e++;
        while (*e == ' ' || *e == '\t') e++;
        if (*e != ']') return -1;
        e++;
        while (*e == ' ' || *e == '\t' || *e == '\n' || *e == '\r') e++;
        return *e == '\0' ? 0 : -1;
    }
    if (s[0] == '<' && s[1] == '<') {
        s += 2;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '"') {
            s++;
            e = strchr(s, '"');
            if (!e) return -1;
            n = (int)(e - s);
        } else {
            e = s;
            while (*e && *e != ' ' && *e != '\t' && *e != '\n' && *e != '\r') e++;
            n = (int)(e - s);
        }
        if (n <= 0 || n >= path_n) return -1;
        memcpy(path, s, (size_t)n);
        path[n] = '\0';
        return 0;
    }
    return 1;
}

static void fmt_cx(NbCx z, char *o, int n) {
    double r = z.re;
    if (fabs(z.im) <= 1e-8 * (1.0 + fabs(r))) {
        double near = r >= 0 ? floor(r + 0.5) : ceil(r - 0.5);
        if (fabs(r - near) < 1e-8 && fabs(r) < 1e12)
            snprintf(o, (size_t)n, "%.0f", near);
        else
            snprintf(o, (size_t)n, "%.8g", r);
    } else {
        snprintf(o, (size_t)n, "%.6g %+.6g I", z.re, z.im);
    }
}

int nb_import_src(const char *src, char *msg, int msg_n) {
    MxProg prog;
    if (!src) return -1;
    if (mx_parse(&prog, src, strlen(src)) != 0 || mx_eval(vm(), &prog) != 0) {
        if (msg && msg_n > 0) {
            strncpy(msg, prog.err[0] ? prog.err : "import failed", (size_t)msg_n - 1);
            msg[msg_n - 1] = '\0';
        }
        return -1;
    }
    if (msg && msg_n > 0) {
        strncpy(msg, "imported", (size_t)msg_n - 1);
        msg[msg_n - 1] = '\0';
    }
    return 0;
}

int nb_repl_line(const char *line, NbRepl *out) {
    char path[192];
    char err[96];
    char msg[NB_EXPR];
    const char *s;
    NbDraw draw;
    NbCx z;
    int which;
    int pic;
    (void)vm();
    s = line ? line : "";
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '\0') {
        put_text(out, NB_REPL_ERR, "empty");
        return -1;
    }
    if (strstr(s, "@PART")) {
        put_text(out, NB_REPL_ERR, "part structure is edited in the BMF file");
        return -1;
    }
    which = take_path(s, path, (int)sizeof path);
    if (which < 0) {
        put_text(out, NB_REPL_ERR, "Get[\"path\"]");
        return -1;
    }
    if (which == 0) {
        if (nb_load_path(path, msg, (int)sizeof msg) != 0) {
            put_text(out, NB_REPL_ERR, msg[0] ? msg : "file not found");
            return -1;
        }
        put_text(out, NB_REPL_LOAD, msg);
        return 0;
    }
    pic = nb_parse_picture(s, &draw, err, (int)sizeof err);
    if (pic < 0) {
        put_text(out, NB_REPL_ERR, err[0] ? err : "bad picture");
        return -1;
    }
    if (pic == 1) {
        put_text(out, NB_REPL_PICTURE, "picture on the visualizer");
        return 0;
    }
    if (strstr(s, ":=") == NULL &&
        nb_cx_eval(s, 0.0, 0.0, &z, err, (int)sizeof err) == 0) {
        if (out) {
            out->kind = NB_REPL_NUM;
            fmt_cx(z, out->text, NB_EXPR);
        }
        return 0;
    }
    {
        MxProg prog;
        ForthVM *v = vm();
        if (mx_parse(&prog, s, strlen(s)) != 0 || mx_eval(v, &prog) != 0) {
            put_text(out, NB_REPL_ERR, prog.err[0] ? prog.err : (err[0] ? err : "not an expression"));
            return -1;
        }
        if (strstr(s, ":=") != NULL || !v->tos_valid) {
            put_text(out, NB_REPL_DEF, "ok");
            return 0;
        }
        if (out) {
            out->kind = NB_REPL_NUM;
            snprintf(out->text, NB_EXPR, "%lld", (long long)v->tos);
        }
        return 0;
    }
}
