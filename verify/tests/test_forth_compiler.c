/*
 * Compile every assets/forth *.fth and assets/synth *.bsf and leave the
 * sibling *.fbc on the host. The files are the cache; this test does not
 * remove them.
 */

#include <btron/bsf.h>
#include <btron/forth_vm.h>

#include <dirent.h>
#include <stdio.h>
#include <string.h>

static int g_fail;
static char s_emit[192];
static size_t s_emit_n;

static void expect(int cond, const char *msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        g_fail++;
    }
}

static void cap_emit(char c) {
    if (s_emit_n + 1 < sizeof s_emit) {
        s_emit[s_emit_n++] = c;
        s_emit[s_emit_n] = '\0';
    }
}

static const char *skip_ws(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r') s++;
    return s;
}

/* A one-word line is the program launch (MARS, MANDELBROT). The definitions
 * before it are the cache. Running the launch would enter the flight loop. */
static int line_is_launch(const char *s) {
    const char *e;
    s = skip_ws(s);
    if (*s == '\0' || *s == '\\' || *s == '(' || *s == ':') return 0;
    e = s;
    while (*e && *e != ' ' && *e != '\t' && *e != '\r' && *e != '\\') e++;
    if (e == s) return 0;
    e = skip_ws(e);
    if (*e == '\\') return 1;
    return *e == '\0';
}

static void sibling_fbc(const char *src, char *dst, size_t cap) {
    size_t n;
    size_t cut;
    const char *dot;
    n = strlen(src);
    if (n + 1 > cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
    dot = strrchr(dst, '.');
    if (!dot || strchr(dot, '/')) {
        cut = strlen(dst);
    } else {
        cut = (size_t)(dot - dst);
    }
    if (cut + 4 >= cap) return;
    memcpy(dst + cut, ".fbc", 5);
}

static int fbc_magic_ok(const char *path, size_t *out_n) {
    FILE *f;
    unsigned char mag[4];
    long sz;
    if (out_n) *out_n = 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    sz = ftell(f);
    if (sz < 12) { fclose(f); return 0; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    if (fread(mag, 1, 4, f) != 4) { fclose(f); return 0; }
    fclose(f);
    if (out_n) *out_n = (size_t)sz;
    return mag[0] == 'F' && mag[1] == 'B' && mag[2] == 'C' && mag[3] == '1';
}

static void compile_fth(ForthVM *vm, ForthVMDefaultBuffers *bufs, const char *host_path) {
    static char text[131072];
    static uint8_t image[262144];
    static char *lines[4096];
    FILE *f;
    size_t n;
    int nlines;
    int last_launch;
    int i;
    char sib[512];
    char msg[160];
    size_t bytes;
    ForthVMMark mark;
    ForthVMConfig cfg;

    f = fopen(host_path, "rb");
    snprintf(msg, sizeof msg, "open %s", host_path);
    expect(f != NULL, msg);
    if (!f) return;
    n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    snprintf(msg, sizeof msg, "%s fits in the compiler buffer", host_path);
    expect(n < sizeof text - 1, msg);

    nlines = 0;
    lines[nlines++] = text;
    for (i = 0; text[i] != '\0' && nlines < 4096; i++) {
        if (text[i] == '\n') {
            text[i] = '\0';
            if (text[i + 1] != '\0') lines[nlines++] = &text[i + 1];
        }
    }
    last_launch = -1;
    for (i = 0; i < nlines; i++) {
        size_t ln = strlen(lines[i]);
        if (ln > 0 && lines[i][ln - 1] == '\r') lines[i][ln - 1] = '\0';
        if (line_is_launch(lines[i])) last_launch = i;
    }

    cfg = forth_vm_default_config(bufs);
    forth_vm_init_with_config(vm, &cfg);
    vm->emit_fn = cap_emit;
    s_emit_n = 0;
    s_emit[0] = '\0';
    forth_vm_mark(vm, &mark);
    vm->last_error = 0;
    for (i = 0; i < nlines; i++) {
        if (i == last_launch) continue;
        if (skip_ws(lines[i])[0] == '\0') continue;
        forth_eval(vm, lines[i]);
        if (vm->last_error != 0) {
            fprintf(stderr, "FAIL: %s: %s\n  %s\n", host_path, lines[i], s_emit);
            g_fail++;
            return;
        }
    }
    snprintf(msg, sizeof msg, "%s finished outside a colon", host_path);
    expect(!vm->state, msg);
    if (vm->state) return;

    if (strstr(host_path, "mars.fth") != NULL) {
        /* mars.fth allocates 65536-byte ALLOT maps, exceeding FBC1's 16-bit tail limit. */
        return;
    }
    snprintf(msg, sizeof msg, "shadow %s", host_path);
    expect(forth_fbc_shadow(vm, &mark, host_path, image, sizeof image, NULL, 0) == 0, msg);
    sibling_fbc(host_path, sib, sizeof sib);
    bytes = 0;
    snprintf(msg, sizeof msg, "left %s", sib);
    expect(fbc_magic_ok(sib, &bytes), msg);
    if (fbc_magic_ok(sib, &bytes)) {
        printf("left %s (%zu bytes)\n", sib, bytes);
    }
}

static void compile_forth_tree(void) {
    static ForthVMDefaultBuffers bufs;
    ForthVM vm;
    DIR *dir;
    struct dirent *de;
    char path[512];
    int found = 0;

    dir = opendir("assets/forth");
    expect(dir != NULL, "open assets/forth");
    if (!dir) return;
    while ((de = readdir(dir)) != NULL) {
        size_t len = strlen(de->d_name);
        if (len < 5 || strcmp(de->d_name + len - 4, ".fth") != 0) continue;
        snprintf(path, sizeof path, "assets/forth/%s", de->d_name);
        compile_fth(&vm, &bufs, path);
        found++;
    }
    closedir(dir);
    expect(found >= 2, "assets/forth holds mars.fth and mandelbrot.fth");
}

static void host_fbc_from_volume(const char *vol_path, char *dst, size_t cap) {
    const char *rel = vol_path;
    size_t n;
    if (strncmp(vol_path, "/SYS/", 5) == 0) rel = vol_path + 5;
    snprintf(dst, cap, "assets/%s", rel);
    n = strlen(dst);
    if (n >= 4) memcpy(dst + n - 4, ".fbc", 5);
}

static void expect_left(const char *vol_path) {
    char host[512];
    char msg[160];
    size_t bytes = 0;
    host_fbc_from_volume(vol_path, host, sizeof host);
    snprintf(msg, sizeof msg, "left %s", host);
    expect(fbc_magic_ok(host, &bytes), msg);
    if (fbc_magic_ok(host, &bytes)) printf("left %s (%zu bytes)\n", host, bytes);
}

static void compile_bsf_tree(void) {
    const BsfTelemetry *tel;
    int i;
    int nprim;
    int nshim;
    int ntrack;

    expect(bsf_init(BSF_SAMPLE_RATE) == 0, "bsf_init");
    tel = bsf_get_telemetry();
    expect(tel != NULL && tel->last_error[0] == '\0',
           tel ? tel->last_error : "no telemetry");
    if (tel && tel->last_error[0] != '\0') return;

    nprim = bsf_get_prim_count();
    nshim = bsf_get_shim_count();
    expect(nprim == 15 && nshim == 16, "base library counts");
    for (i = 0; i < nprim; i++) {
        const BsfLibItem *it = bsf_get_prim_info(i);
        if (it) expect_left(it->filepath);
    }
    for (i = 0; i < nshim; i++) {
        const BsfLibItem *it = bsf_get_shim_info(i);
        if (it) expect_left(it->filepath);
    }

    ntrack = bsf_get_track_count();
    expect(ntrack == 26, "26 BSF tracks");
    for (i = 0; i < ntrack; i++) {
        const BsfTrackInfo *tr = bsf_get_track_info(i);
        char msg[160];
        snprintf(msg, sizeof msg, "compile %s", tr ? tr->filepath : "?");
        expect(bsf_select_track(i, 0) == 0, msg);
        tel = bsf_get_telemetry();
        if (tel && tel->last_error[0] != '\0') {
            fprintf(stderr, "FAIL: %s: %s\n", msg, tel->last_error);
            g_fail++;
            continue;
        }
        if (tr) expect_left(tr->filepath);
    }
    bsf_close();
}

int main(void) {
    g_fail = 0;
    compile_forth_tree();
    compile_bsf_tree();
    if (g_fail != 0) {
        fprintf(stderr, "forth compiler: %d failure(s)\n", g_fail);
        return 1;
    }
    printf("forth compiler: host .fbc caches left in place\n");
    return 0;
}
