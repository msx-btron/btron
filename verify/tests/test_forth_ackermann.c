/*
 * Classical Ackermann on the POSIX Forth VM.
 * The host defaults are a 256-frame return stack and a 512-cell data
 * stack. This test mallocs a large arena and RAM heap and the widest
 * stacks the uint16 config fields allow, then checks closure depth.
 */

#include <btron/forth_vm.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ACK_HEAP_BYTES (64u * 1024u * 1024u)
#define ACK_STACK_CELLS 65535u
#define ACK_C2_MAX 20000

static int g_fail;
static char s_emit[256];
static size_t s_emit_n;
static char s_table[2048];
static size_t s_table_n;
static int s_tee;

static void expect(int cond, const char *msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        if (s_emit_n > 0) fprintf(stderr, "  vm: %s\n", s_emit);
        g_fail++;
    }
}

static void cap_emit(char c) {
    if (s_emit_n + 1 < sizeof s_emit) {
        s_emit[s_emit_n++] = c;
        s_emit[s_emit_n] = '\0';
    }
    if (!s_tee) return;
    if (s_table_n + 1 < sizeof s_table) {
        s_table[s_table_n++] = c;
        s_table[s_table_n] = '\0';
    }
    fputc(c, stdout);
}

static void clear_emit(void) {
    s_emit_n = 0;
    s_emit[0] = '\0';
}

static int64_t ack_u(int m, int n) {
    if (m == 0) return (int64_t)n + 1;
    if (m == 1) return (int64_t)n + 2;
    if (m == 2) return 2 * (int64_t)n + 3;
    if (m == 3 && n >= 0 && n < 61) return ((int64_t)1 << (n + 3)) - 3;
    return -1;
}

/* Call count of the definition in assets/forth/ackermann.fth. */
static int64_t ack_calls(int m, int n) {
    static int64_t c2[ACK_C2_MAX];
    static int ready;
    int64_t c3;
    int i;
    int arg;

    if (m == 0) return 1;
    if (m == 1) return 2 * (int64_t)n + 2;
    if (!ready) {
        c2[0] = 5;
        for (i = 1; i < ACK_C2_MAX; i++) {
            c2[i] = c2[i - 1] + 4 * (int64_t)i + 5;
        }
        ready = 1;
    }
    if (m == 2) {
        if (n < 0 || n >= ACK_C2_MAX) return -1;
        return c2[n];
    }
    if (m != 3 || n < 0 || n > 12) return -1;
    c3 = 1 + c2[1];
    for (i = 1; i <= n; i++) {
        arg = (int)(((int64_t)1 << ((i - 1) + 3)) - 3);
        if (arg < 0 || arg >= ACK_C2_MAX) return -1;
        c3 = 1 + c3 + c2[arg];
    }
    return c3;
}

/* Nested return frames of a top-level call. The root frame itself is
 * not pushed; RECURSE pushes one cell per nested entry. */
static int closure_frames(int m, int n) {
    int rel;
    int i;
    int a;
    int into2;
    int into3;

    if (m <= 0) return 0;
    if (m == 1) return n + 1;
    if (m == 2) return 2 * n + 3;
    if (m != 3 || n < 0 || n > 20) return -1;
    rel = 6;
    for (i = 1; i <= n; i++) {
        a = (int)(((int64_t)1 << ((i - 1) + 3)) - 3);
        into2 = 1 + (2 * a + 3);
        into3 = 1 + rel;
        rel = (into2 > into3) ? into2 : into3;
    }
    return rel;
}

static int load_fth(ForthVM *vm, const char *path) {
    FILE *f;
    char *text;
    size_t n;
    size_t cap;
    char *line;
    int rc;

    f = fopen(path, "rb");
    expect(f != NULL, "open assets/forth/ackermann.fth");
    if (!f) return -1;
    cap = 8192;
    text = (char *)malloc(cap);
    if (!text) {
        fclose(f);
        expect(0, "source buffer");
        return -1;
    }
    n = fread(text, 1, cap - 1, f);
    fclose(f);
    text[n] = '\0';
    expect(n > 0 && n < cap - 1, "ackermann.fth fits");
    clear_emit();
    vm->last_error = 0;
    line = text;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        {
            size_t ln = strlen(line);
            if (ln > 0 && line[ln - 1] == '\r') line[ln - 1] = '\0';
        }
        if (line[0] != '\0') {
            rc = forth_eval(vm, line);
            if (rc != 0 || vm->last_error != 0) {
                fprintf(stderr, "FAIL: compile: %s\n  vm: %s\n", line, s_emit);
                g_fail++;
                free(text);
                return -1;
            }
        }
        if (!nl) break;
        line = nl + 1;
    }
    expect(!vm->state, "ackermann.fth finished outside a colon");
    free(text);
    return g_fail ? -1 : 0;
}

static int run_case(ForthVM *vm, int m, int n) {
    char line[64];
    char msg[128];
    int64_t want_u;
    int64_t want_c;
    int rc;

    want_u = ack_u(m, n);
    want_c = ack_calls(m, n);
    forth_vm_reset_stacks(vm);
    clear_emit();
    vm->max_steps = 0;
    rc = forth_eval(vm, "0 CALLCNT !");
    snprintf(msg, sizeof msg, "reset CALLCNT before A(%d,%d)", m, n);
    expect(rc == 0 && vm->last_error == 0, msg);
    if (g_fail) return -1;

    snprintf(line, sizeof line, "%d %d ACKERMANN", m, n);
    clear_emit();
    rc = forth_eval(vm, line);
    snprintf(msg, sizeof msg, "A(%d,%d) runs", m, n);
    expect(rc == 0 && vm->last_error == 0, msg);
    snprintf(msg, sizeof msg, "A(%d,%d) leaves one cell", m, n);
    expect(vm->dsp == 0, msg);
    if (vm->dsp == 0) {
        snprintf(msg, sizeof msg, "A(%d,%d) = %lld", m, n, (long long)want_u);
        expect((int64_t)vm->dstack[0] == want_u, msg);
    }
    clear_emit();
    rc = forth_eval(vm, "CALLCNT @");
    snprintf(msg, sizeof msg, "CALLCNT @ after A(%d,%d)", m, n);
    expect(rc == 0 && vm->dsp >= 0, msg);
    if (vm->dsp >= 0) {
        snprintf(msg, sizeof msg, "A(%d,%d) calls %lld", m, n, (long long)want_c);
        expect((int64_t)vm->dstack[vm->dsp] == want_c, msg);
    }
    if (!g_fail) {
        printf("  A(%d,%d) = %lld  calls %lld\n",
               m, n, (long long)want_u, (long long)want_c);
    }
    return g_fail ? -1 : 0;
}

static int init_big(ForthVM *vm, ForthVMConfig *cfg) {
    memset(cfg, 0, sizeof *cfg);
    cfg->dstack = (forth_cell_t *)malloc((size_t)ACK_STACK_CELLS * sizeof(forth_cell_t));
    cfg->rstack = (forth_cell_t *)malloc((size_t)ACK_STACK_CELLS * sizeof(forth_cell_t));
    cfg->cstack = (forth_cell_t *)malloc(256 * sizeof(forth_cell_t));
    cfg->arena = (uint8_t *)malloc(ACK_HEAP_BYTES);
    cfg->ram = (uint8_t *)malloc(ACK_HEAP_BYTES);
    cfg->user_xt = (uint32_t *)malloc(128 * sizeof(uint32_t));
    if (!cfg->dstack || !cfg->rstack || !cfg->cstack || !cfg->arena || !cfg->ram || !cfg->user_xt) {
        expect(0, "large POSIX heap allocation");
        return -1;
    }
    cfg->dstack_cap = (uint16_t)ACK_STACK_CELLS;
    cfg->rstack_cap = (uint16_t)ACK_STACK_CELLS;
    cfg->cstack_cap = 256;
    cfg->arena_cap = ACK_HEAP_BYTES;
    cfg->ram_cap = ACK_HEAP_BYTES;
    cfg->user_xt_cap = 128;
    forth_vm_init_with_config(vm, cfg);
    vm->emit_fn = cap_emit;
    expect(vm->arena_cap == ACK_HEAP_BYTES, "arena is the large heap");
    expect(vm->ram_cap == ACK_HEAP_BYTES, "variable RAM is the large heap");
    expect(vm->rstack_cap == ACK_STACK_CELLS, "return stack uses the uint16 maximum");
    expect(vm->dstack_cap == ACK_STACK_CELLS, "data stack uses the uint16 maximum");
    return g_fail ? -1 : 0;
}

static void free_cfg(ForthVMConfig *cfg) {
    free(cfg->dstack);
    free(cfg->rstack);
    free(cfg->cstack);
    free(cfg->arena);
    free(cfg->ram);
    free(cfg->user_xt);
}

static double seconds_since(const struct timespec *t0) {
    struct timespec t1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    return (double)(t1.tv_sec - t0->tv_sec) + (double)(t1.tv_nsec - t0->tv_nsec) / 1e9;
}

int main(void) {
    ForthVM vm;
    ForthVMConfig cfg;
    ForthVM small;
    struct timespec t0;
    int frames;
    int rc;
    static const int sanity[][2] = {
        {0, 0}, {1, 1}, {2, 2}, {3, 1}, {3, 4}, {3, 6}
    };
    size_t i;

    printf("Ackermann closure on a %u MiB POSIX heap\n", ACK_HEAP_BYTES / (1024u * 1024u));
    printf("Forth source table (m n u calls):\n");
    fflush(stdout);
    memset(&cfg, 0, sizeof cfg);
    if (init_big(&vm, &cfg) != 0) {
        free_cfg(&cfg);
        return 1;
    }
    s_table_n = 0;
    s_table[0] = '\0';
    s_tee = 1;
    if (load_fth(&vm, "assets/forth/ackermann.fth") != 0) {
        free_cfg(&cfg);
        return 1;
    }
    s_tee = 0;
    fflush(stdout);
    expect(strstr(s_table, "0 0 1 1") != NULL, "Forth prints A(0,0) = 1");
    expect(strstr(s_table, "1 1 3 4") != NULL, "Forth prints A(1,1) = 3");
    expect(strstr(s_table, "2 2 7 27") != NULL, "Forth prints A(2,2) = 7");
    expect(strstr(s_table, "3 4 125 10307") != NULL, "Forth prints A(3,4) = 125");
    if (g_fail) {
        free_cfg(&cfg);
        return 1;
    }

    frames = closure_frames(3, 6);
    expect(frames == 510, "A(3,6) closure is 510 frames");
    expect(frames > FORTH_RSTACK_MAX, "A(3,6) is deeper than the default return stack");
    expect(FORTH_STACK_MAX < (2 * frames - 2), "A(3,6) data depth exceeds the default data stack");

    printf("POSIX test values:\n");
    for (i = 0; i < sizeof sanity / sizeof sanity[0]; i++) {
        if (run_case(&vm, sanity[i][0], sanity[i][1]) != 0) {
            free_cfg(&cfg);
            return 1;
        }
    }

    /* The default buffers must refuse the same word the large heap accepts. */
    forth_vm_init(&small);
    small.emit_fn = cap_emit;
    if (load_fth(&small, "assets/forth/ackermann.fth") != 0) {
        free_cfg(&cfg);
        return 1;
    }
    forth_vm_reset_stacks(&small);
    clear_emit();
    small.max_steps = 20000000u;
    rc = forth_eval(&small, "0 CALLCNT !");
    expect(rc == 0, "reset CALLCNT on the default VM");
    clear_emit();
    rc = forth_eval(&small, "3 6 ACKERMANN");
    expect(rc != 0, "default stacks reject A(3,6)");
    expect(strstr(s_emit, "overflow") != NULL, "default stacks report overflow");
    if (g_fail) {
        free_cfg(&cfg);
        return 1;
    }

    frames = closure_frames(3, 10);
    expect(frames == 8190, "A(3,10) closure is 8190 frames");
    printf("  A(3,10) closure %d frames\n", frames);
    fflush(stdout);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (run_case(&vm, 3, 10) != 0) {
        free_cfg(&cfg);
        return 1;
    }
    printf("  A(3,10) finished in %.2fs, heap %u MiB, rstack %u\n",
           seconds_since(&t0), ACK_HEAP_BYTES / (1024u * 1024u), (unsigned)vm.rstack_cap);

    free_cfg(&cfg);
    if (g_fail) return 1;
    printf("Ackermann closure tests passed\n");
    return 0;
}
