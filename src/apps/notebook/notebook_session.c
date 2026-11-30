/*
 * Working copy of one station. The status bar may replace the expression
 * of the current part. @PARTS and @PART names change only when a BMF file
 * is loaded. A picture posted from the eval window is drawn on top and
 * does not enter the part list.
 */
#include "notebook_int.h"

#include <btron/libc_shim.h>

#include <stdio.h>
#include <string.h>

static int s_open;
static int s_st;
static int s_pt;
static int s_gen;
static int s_debug_on;
static NbView s_view;
static NbDraw s_debug;
static char s_bar[NB_EXPR];
static char s_err[96];

static void bump(void) { s_gen++; }

static void set_err(const char *msg) {
    if (!msg) msg = "";
    strncpy(s_err, msg, sizeof s_err - 1);
    s_err[sizeof s_err - 1] = '\0';
}

static void bar_from_part(void) {
    const char *e = s_view.expr[s_pt];
    strncpy(s_bar, e ? e : "", sizeof s_bar - 1);
    s_bar[sizeof s_bar - 1] = '\0';
}

static void load_catalog(int idx) {
    const NbStation *st;
    int i;
    if (idx < 0) idx = 0;
    if (idx >= nb_station_count) idx = nb_station_count - 1;
    st = &nb_stations[idx];
    memset(&s_view, 0, sizeof s_view);
    s_st = idx;
    s_pt = 0;
    s_view.id = idx + 1;
    s_view.npart = st->npart;
    strncpy(s_view.roman, st->roman, sizeof s_view.roman - 1);
    strncpy(s_view.title, st->title, sizeof s_view.title - 1);
    for (i = 0; i < st->npart && i < NB_PARTS; i++) {
        strncpy(s_view.name[i], st->part[i].tag, NB_NAME - 1);
        strncpy(s_view.expr[i], st->part[i].expr, NB_EXPR - 1);
        strncpy(s_view.formula[i], st->part[i].formula, NB_EXPR - 1);
        s_view.kind[i] = st->part[i].kind;
        s_view.x0[i] = st->part[i].x0;
        s_view.x1[i] = st->part[i].x1;
        s_view.y0[i] = st->part[i].y0;
        s_view.y1[i] = st->part[i].y1;
    }
    s_debug_on = 0;
    set_err("");
    bar_from_part();
    bump();
}

void nb_session_open(void) {
    if (s_open) return;
    s_open = 1;
    load_catalog(nb_riemann_index);
    nb_repl_boot();
}

int nb_station_index(void) { nb_session_open(); return s_st; }
int nb_part_index(void) { nb_session_open(); return s_pt; }
int nb_part_count(void) { nb_session_open(); return s_view.npart; }
const char *nb_part_name(void) { nb_session_open(); return s_view.name[s_pt]; }
const char *nb_part_expr(void) { nb_session_open(); return s_view.expr[s_pt]; }
const char *nb_part_formula(void) { nb_session_open(); return s_view.formula[s_pt]; }
const char *nb_station_roman(void) { nb_session_open(); return s_view.roman; }
const char *nb_station_title(void) { nb_session_open(); return s_view.title; }
int nb_station_no(void) { nb_session_open(); return s_view.id; }
const char *nb_last_error(void) { return s_err; }
int nb_picture_gen(void) { return s_gen; }
const char *nb_bar_text(void) { nb_session_open(); return s_bar; }

void nb_step_station(int dir) {
    int n;
    int i;
    nb_session_open();
    n = nb_station_count;
    if (n < 1) return;
    i = s_st + (dir < 0 ? -1 : 1);
    if (i < 0) i = n - 1;
    if (i >= n) i = 0;
    load_catalog(i);
}

void nb_step_part(int dir) {
    int n;
    nb_session_open();
    n = s_view.npart;
    if (n < 1) return;
    s_pt += (dir < 0 ? -1 : 1);
    if (s_pt < 0) s_pt = n - 1;
    if (s_pt >= n) s_pt = 0;
    s_debug_on = 0;
    set_err("");
    bar_from_part();
    bump();
}

void nb_bar_type(char c) {
    size_t n;
    nb_session_open();
    if ((unsigned char)c < 32 || (unsigned char)c > 126) return;
    n = strlen(s_bar);
    if (n + 1 >= sizeof s_bar) return;
    s_bar[n] = c;
    s_bar[n + 1] = '\0';
}

void nb_bar_back(void) {
    size_t n;
    nb_session_open();
    n = strlen(s_bar);
    if (n > 0) s_bar[n - 1] = '\0';
}

void nb_bar_reset(void) {
    nb_session_open();
    s_debug_on = 0;
    set_err("");
    bar_from_part();
    bump();
}

int nb_commit_text(const char *text, char *err, int err_n) {
    char local[96];
    NbDraw d;
    int rc;
    int i;
    nb_session_open();
    if (!err) { err = local; err_n = (int)sizeof local; }
    err[0] = '\0';
    if (!text) text = "";
    while (*text == ' ' || *text == '\t') text++;
    if (*text == '\0') {
        strncpy(err, "empty", (size_t)err_n - 1);
        set_err(err);
        return -1;
    }
    if (strstr(text, "@PART")) {
        strncpy(err, "part structure is edited in the BMF file", (size_t)err_n - 1);
        err[err_n - 1] = '\0';
        set_err(err);
        return -1;
    }
    rc = nb_parse_picture(text, &d, err, err_n);
    if (rc < 0) {
        set_err(err);
        return -1;
    }
    i = s_pt;
    if (i < 0 || i >= s_view.npart) return -1;
    if (rc == 1) {
        strncpy(s_view.expr[i], d.expr, NB_EXPR - 1);
        s_view.expr[i][NB_EXPR - 1] = '\0';
        s_view.kind[i] = d.kind;
        s_view.x0[i] = d.x0;
        s_view.x1[i] = d.x1;
        s_view.y0[i] = d.y0;
        s_view.y1[i] = d.y1;
    } else {
        char probe[32];
        NbCx z;
        if (strlen(text) >= NB_EXPR) {
            strncpy(err, "expression is too long", (size_t)err_n - 1);
            set_err(err);
            return -1;
        }
        if (nb_cx_eval(text, 0.0, 0.0, &z, probe, (int)sizeof probe) != 0) {
            strncpy(err, probe[0] ? probe : "not an expression", (size_t)err_n - 1);
            err[err_n - 1] = '\0';
            set_err(err);
            return -1;
        }
        strncpy(s_view.expr[i], text, NB_EXPR - 1);
        s_view.expr[i][NB_EXPR - 1] = '\0';
    }
    s_debug_on = 0;
    set_err("");
    bar_from_part();
    bump();
    return 0;
}

int nb_bar_commit(char *err, int err_n) {
    nb_session_open();
    return nb_commit_text(s_bar, err, err_n);
}

int nb_port_post(const char *program) {
    NbDraw d;
    char err[96];
    nb_session_open();
    if (nb_parse_picture(program, &d, err, (int)sizeof err) != 1) {
        set_err(err[0] ? err : "not a picture");
        return -1;
    }
    s_debug = d;
    s_debug_on = 1;
    set_err("");
    bump();
    return 0;
}

int nb_debug_active(void) { return s_debug_on; }

void nb_debug_clear(void) {
    if (!s_debug_on) return;
    s_debug_on = 0;
    bump();
}

void nb_paint_spec(NbDraw *out) {
    nb_session_open();
    if (!out) return;
    if (s_debug_on) {
        *out = s_debug;
        return;
    }
    memset(out, 0, sizeof *out);
    out->kind = s_view.kind[s_pt];
    strncpy(out->expr, s_view.expr[s_pt], NB_EXPR - 1);
    strncpy(out->formula, s_view.formula[s_pt], NB_EXPR - 1);
    out->x0 = s_view.x0[s_pt];
    out->x1 = s_view.x1[s_pt];
    out->y0 = s_view.y0[s_pt];
    out->y1 = s_view.y1[s_pt];
}

static int read_file(const char *path, char *dst, int dst_n) {
#if BTRON_HOSTED
    FILE *f;
    long sz;
    if (!path || dst_n < 2) return -1;
    f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    sz = ftell(f);
    if (sz < 0 || sz >= dst_n - 1) { fclose(f); return -1; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return -1; }
    if (fread(dst, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); return -1; }
    fclose(f);
    dst[sz] = '\0';
    return 0;
#else
    (void)path; (void)dst; (void)dst_n;
    return -1;
#endif
}

static int resolve_open(const char *in, char *text, int text_n) {
    char libp[192];
    char basep[192];
    const char *tries[3];
    int i;
    int ntry = 0;
    if (!in || !in[0]) return -1;
    if (strncmp(in, "assets/", 7) == 0 || in[0] == '/') {
        tries[ntry++] = in;
    } else if (strchr(in, '/') == NULL) {
        snprintf(libp, sizeof libp, "assets/math/lib/%s", in);
        snprintf(basep, sizeof basep, "assets/math/%s", in);
        tries[ntry++] = libp;
        tries[ntry++] = basep;
    } else {
        tries[ntry++] = in;
    }
    for (i = 0; i < ntry; i++) {
        if (read_file(tries[i], text, text_n) == 0) return 0;
    }
    return -1;
}

static void adopt(const NbView *src, int station) {
    int pt = s_pt;
    s_view = *src;
    if (station >= 0 && station < nb_station_count) s_st = station;
    if (s_view.npart < 1) s_view.npart = 1;
    if (s_view.npart > NB_PARTS) s_view.npart = NB_PARTS;
    if (pt < 0 || pt >= s_view.npart) pt = 0;
    s_pt = pt;
    s_debug_on = 0;
    bar_from_part();
    bump();
}

int nb_reload(char *err, int err_n) {
    static char text[16384];
    char path[192];
    static NbView got;
    const char *file;
    nb_session_open();
    file = nb_stations[s_st].file;
    snprintf(path, sizeof path, "assets/math/lib/%s", file);
    if (read_file(path, text, (int)sizeof text) != 0) {
        if (err && err_n > 0) {
            strncpy(err, "BMF file is not open", (size_t)err_n - 1);
            err[err_n - 1] = '\0';
        }
        set_err("BMF file is not open");
        return -1;
    }
    if (nb_parse_bmf(text, &got) != 0) {
        if (err && err_n > 0) strncpy(err, "BMF has no parts", (size_t)err_n - 1);
        set_err("BMF has no parts");
        return -1;
    }
    adopt(&got, s_st);
    if (s_view.roman[0] == '\0')
        strncpy(s_view.roman, nb_stations[s_st].roman, sizeof s_view.roman - 1);
    set_err("");
    if (err && err_n > 0) err[0] = '\0';
    return 0;
}

int nb_load_path(const char *path, char *msg, int msg_n) {
    static char text[16384];
    static NbView got;
    int station;
    int pictured = 0;
    int i;
    nb_session_open();
    if (resolve_open(path, text, (int)sizeof text) != 0) {
        if (msg && msg_n > 0) {
            strncpy(msg, "file not found", (size_t)msg_n - 1);
            msg[msg_n - 1] = '\0';
        }
        set_err("file not found");
        return -1;
    }
    if (nb_parse_bmf(text, &got) == 0 && strstr(text, "@PARTS") != NULL) {
        for (i = 0; i < got.npart; i++) {
            if (got.expr[i][0]) pictured = 1;
        }
    }
    if (pictured) {
        station = s_st;
        if (got.id >= 1 && got.id <= nb_station_count) station = got.id - 1;
        adopt(&got, station);
        s_pt = 0;
        bar_from_part();
        if (msg && msg_n > 0) {
            snprintf(msg, (size_t)msg_n, "%s  %s  %d parts",
                     s_view.roman, s_view.title, s_view.npart);
        }
        set_err("");
        return 0;
    }
    if (nb_import_src(text, msg, msg_n) != 0) return -1;
    set_err("");
    return 0;
}
