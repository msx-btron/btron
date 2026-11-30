/*
 * Parse the Math lessons, lower them to Forth, and run the three lessons
 * that the VM can already execute. The surface sketch must lower, and it
 * must not be executed: the GL words are not opcodes yet.
 */
#include <btron/forth_vm.h>
#include <btron/mx_forth.h>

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

static char *read_file(const char *path, size_t *out_n) {
    FILE *f;
    long sz;
    char *buf;
    *out_n = 0;
    f = fopen(path, "rb");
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
    *out_n = (size_t)sz;
    return buf;
}

static int run_src(ForthVM *vm, const char *src, const char *label, char *forth, size_t forth_cap) {
    MxProg prog;
    if (mx_parse(&prog, src, strlen(src)) != 0) {
        fprintf(stderr, "FAIL: %s parse: %s\n", label, prog.err);
        g_fail++;
        return -1;
    }
    if (mx_lower_forth(&prog, forth, forth_cap) != 0) {
        fprintf(stderr, "FAIL: %s lower: %s\n", label, prog.err);
        g_fail++;
        return -1;
    }
    if (mx_eval(vm, &prog) != 0) {
        fprintf(stderr, "FAIL: %s eval: %s\n%s\n", label, prog.err, forth);
        g_fail++;
        return -1;
    }
    return 0;
}

static void test_arithmetic(void) {
    ForthVM vm;
    char *src;
    char forth[MX_FORTH_MAX];
    size_t n = 0;
    forth_cell_t a, b, c, d;
    forth_vm_init(&vm);
    src = read_file("assets/math/01_arithmetic.bmf", &n);
    expect(src != NULL, "read arithmetic");
    if (!src) return;
    if (run_src(&vm, src, "arithmetic", forth, sizeof forth) == 0) {
        expect(vm.dsp == 3, "arithmetic leaves four values");
        d = forth_pop(&vm);
        c = forth_pop(&vm);
        b = forth_pop(&vm);
        a = forth_pop(&vm);
        expect(a == 5 && b == 20 && c == 1 && d == 100, "5, 20, 1, 100");
    }
    free(src);
}

static void test_sugar(void) {
    ForthVM vm;
    MxProg prog;
    char forth[MX_FORTH_MAX];
    const char *src = "2 + 3\nPower[3 + 4, 0]\nSetDelayed[sq[x_], Power[x, 2]]\nsq[8]\n";
    forth_vm_init(&vm);
    expect(mx_parse(&prog, src, strlen(src)) == 0, "sugar parses");
    if (prog.err[0]) fprintf(stderr, "  %s\n", prog.err);
    expect(mx_eval(&vm, &prog) == 0, "sugar evals");
    if (vm.dsp == 2) {
        forth_cell_t sq = forth_pop(&vm);
        forth_cell_t z = forth_pop(&vm);
        forth_cell_t sum = forth_pop(&vm);
        expect(sum == 5 && z == 1 && sq == 64, "sugar is 5, 1, 64");
    } else {
        expect(0, "sugar stack depth");
    }
    expect(mx_parse(&prog, "Power[x, y]\n", 12) == 0, "symbolic power parses");
    expect(mx_lower_forth(&prog, forth, sizeof forth) != 0, "symbolic power does not lower");
}

static void test_window(void) {
    ForthVM vm;
    char *src;
    char forth[MX_FORTH_MAX];
    size_t n = 0;
    forth_vm_init(&vm);
    src = read_file("assets/math/02_window.bmf", &n);
    expect(src != NULL, "read window");
    if (!src) return;
    if (run_src(&vm, src, "window", forth, sizeof forth) == 0) {
        expect(strstr(forth, "320 240 WND-OPEN") != NULL, "window opens 320 240");
        expect(strstr(forth, "WND-RECT") != NULL, "window draws a rect");
        expect(strstr(forth, "WND-UPDATE") != NULL, "window updates");
        expect(vm.dsp == -1, "window words consume their arguments");
    }
    free(src);
}

static void test_square(void) {
    ForthVM vm;
    char *src;
    char forth[MX_FORTH_MAX];
    size_t n = 0;
    forth_vm_init(&vm);
    src = read_file("assets/math/03_square.bmf", &n);
    expect(src != NULL, "read square");
    if (!src) return;
    if (run_src(&vm, src, "square", forth, sizeof forth) == 0) {
        expect(strstr(forth, ": sq >R") != NULL, "square is a definition");
        expect(vm.dsp == 0, "square leaves one value");
        expect(forth_pop(&vm) == 49, "sq[7] is 49");
    }
    free(src);
}

static void test_surface(void) {
    MxProg prog;
    char *src;
    char forth[MX_FORTH_MAX];
    size_t n = 0;
    src = read_file("assets/math/04_surface.bmf", &n);
    expect(src != NULL, "read surface");
    if (!src) return;
    expect(mx_parse(&prog, src, n) == 0, "surface parses");
    if (prog.err[0]) fprintf(stderr, "  %s\n", prog.err);
    expect(mx_lower_forth(&prog, forth, sizeof forth) == 0, "surface lowers");
    if (prog.err[0]) fprintf(stderr, "  %s\n", prog.err);
    expect(strstr(forth, "GL-BEGIN") != NULL, "surface begins a primitive");
    expect(strstr(forth, "4 GL-BEGIN") != NULL, "Triangles is GL mode 4");
    expect(strstr(forth, "GL-VERTEX") != NULL, "surface emits vertices");
    expect(strstr(forth, "16384 GL-CLEAR") != NULL, "ColorBuffer is the clear mask");
    expect(strstr(forth, "5889 GL-MATRIX-MODE") != NULL, "Projection is the matrix mode");
    free(src);
}

int main(void) {
    test_arithmetic();
    test_sugar();
    test_window();
    test_square();
    test_surface();
    if (g_fail) {
        fprintf(stderr, "%d math front-end checks failed\n", g_fail);
        return 1;
    }
    printf("math front end: lessons lowered and the three live lessons ran\n");
    return 0;
}
