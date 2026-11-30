/*
 * Complex sampler, BMF part headers, and the rule that the visualizer
 * edits one part while a picture program does not change the part list.
 */
#include "notebook_int.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;

static void expect(int cond, const char *msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        g_fail++;
    }
}

static void expect_near(double got, double want, double tol, const char *msg) {
    if (fabs(got - want) > tol) {
        fprintf(stderr, "FAIL: %s got %.8g want %.8g\n", msg, got, want);
        g_fail++;
    }
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    long sz;
    char *buf;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    sz = ftell(f);
    if (sz < 0 || sz > 65536) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    buf[sz] = '\0';
    return buf;
}

static void test_values(void) {
    NbCx z;
    char err[64];
    const double pi = acos(-1.0);
    expect(nb_cx_eval("Zeta[2]", 0, 0, &z, err, (int)sizeof err) == 0, "Zeta[2]");
    expect_near(z.re, pi * pi / 6.0, 1e-3, "Zeta[2] value");
    expect(fabs(z.im) < 1e-6, "Zeta[2] real");
    expect(nb_cx_eval("Gamma[1]", 0, 0, &z, err, (int)sizeof err) == 0, "Gamma[1]");
    expect_near(z.re, 1.0, 1e-8, "Gamma[1] value");
    expect(nb_cx_eval("Gamma[0.5]", 0, 0, &z, err, (int)sizeof err) == 0, "Gamma[1/2]");
    expect_near(z.re, sqrt(pi), 1e-4, "Gamma[0.5] value");
    expect(nb_cx_eval("Sin[0]", 0, 0, &z, err, (int)sizeof err) == 0, "Sin[0]");
    expect_near(z.re, 0.0, 1e-9, "Sin[0] value");
    expect(nb_cx_eval("Plus[2, 3]", 0, 0, &z, err, (int)sizeof err) == 0, "Plus");
    expect_near(z.re, 5.0, 1e-9, "Plus value");
    expect(nb_cx_eval("BesselJ[0, 0]", 0, 0, &z, err, (int)sizeof err) == 0, "BesselJ");
    expect_near(z.re, 1.0, 1e-6, "BesselJ value");
    expect(nb_cx_eval("EllipticK[0]", 0, 0, &z, err, (int)sizeof err) == 0, "EllipticK");
    expect_near(z.re, pi / 2.0, 1e-3, "EllipticK value");
}

static void test_catalog(void) {
    const NbStation *st;
    expect(nb_station_count == 21, "21 stations");
    expect(nb_riemann_index == 5, "Riemann index");
    st = &nb_stations[nb_riemann_index];
    expect(strcmp(st->roman, "VI") == 0, "roman VI");
    expect(st->npart == 4, "Riemann has 4 parts");
    expect(strcmp(st->part[0].tag, "3D Strip") == 0, "part 1 name");
    expect(strcmp(st->part[2].tag, "2D Spiral") == 0, "part 3 name");
    expect(strcmp(st->file, "06_riemann_zeta.bmf") == 0, "riemann file");
}

static void test_bmf_header(void) {
    char *text = read_file("assets/math/lib/06_riemann_zeta.bmf");
    NbView v;
    expect(text != NULL, "read riemann bmf");
    if (!text) return;
    expect(strstr(text, "(* @PARTS 4 *)") != NULL, "@PARTS 4");
    expect(strstr(text, "(* @PART 1 3D Strip *)") != NULL, "@PART 1");
    expect(strstr(text, "(* @PART 3 2D Spiral *)") != NULL, "@PART 3");
    expect(nb_parse_bmf(text, &v) == 0, "parse bmf");
    expect(v.npart == 4, "parsed count");
    expect(v.id == 6, "parsed id");
    expect(strcmp(v.roman, "VI") == 0, "parsed roman");
    expect(strcmp(v.name[0], "3D Strip") == 0, "parsed name 1");
    expect(strcmp(v.name[1], "3D Pole") == 0, "parsed name 2");
    expect(v.kind[0] == NB_SURFACE, "strip is a surface");
    expect(v.kind[2] == NB_ORBIT, "spiral is an orbit");
    expect(strstr(v.expr[0], "Zeta") != NULL, "strip samples zeta");
    free(text);
}

static void test_part_edit_and_port(void) {
    char err[96];
    NbRepl repl;
    int n;
    nb_session_open();
    expect(nb_station_index() == nb_riemann_index, "opens on Riemann");
    expect(strcmp(nb_station_roman(), "VI") == 0, "session roman");
    expect(strcmp(nb_part_name(), "3D Strip") == 0, "session part");
    n = nb_part_count();
    expect(nb_commit_text("(* @PARTS 9 *)", err, (int)sizeof err) != 0, "bar refuses structure");
    expect(nb_part_count() == n, "count unchanged");
    expect(strcmp(nb_part_name(), "3D Strip") == 0, "name unchanged");
    expect(nb_commit_text("Sin[x]", err, (int)sizeof err) == 0, "edit expression");
    expect(strcmp(nb_part_expr(), "Sin[x]") == 0, "part expr replaced");
    expect(nb_part_count() == n, "count still unchanged");
    expect(strcmp(nb_part_name(), "3D Strip") == 0, "name still unchanged");
    expect(nb_port_post("Plot3D[Cos[x]*Sin[y], {x, -1, 1}, {y, -1, 1}]") == 0, "post picture");
    expect(nb_debug_active(), "debug picture active");
    expect(strcmp(nb_part_expr(), "Sin[x]") == 0, "post does not replace the part");
    expect(nb_part_count() == n, "post does not add a part");
    nb_step_part(1);
    expect(!nb_debug_active(), "part step clears the posted picture");
    expect(strcmp(nb_part_name(), "3D Pole") == 0, "down reads the next BMF part");
    expect(nb_repl_line("Zeta[2]", &repl) == 0, "repl zeta");
    expect(repl.kind == NB_REPL_NUM, "repl kind");
    expect(strncmp(repl.text, "1.6449", 6) == 0, "repl prints zeta");
    expect(nb_repl_line("sq[7]", &repl) == 0, "repl sq");
    expect(strcmp(repl.text, "49") == 0, "sq[7] is 49");
    expect(nb_repl_line("Plot3D[Sin[x], {x, 0, 1}, {y, 0, 1}]", &repl) == 0, "repl picture");
    expect(repl.kind == NB_REPL_PICTURE, "repl classifies a picture");
    expect(nb_part_count() == n, "repl picture does not change the list");
}

int main(void) {
    test_values();
    test_catalog();
    test_bmf_header();
    test_part_edit_and_port();
    if (g_fail) {
        fprintf(stderr, "%d notebook checks failed\n", g_fail);
        return 1;
    }
    printf("notebook: zeta, gamma, 21 stations, BMF parts, one-part edit, picture port\n");
    return 0;
}
