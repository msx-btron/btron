/*
 * B-System BTRON3 / T-FW — test_fbc.c
 * Compile a colon word, write FBC, list it, verify the body, and run
 * only the bytecode. forth_eval itself does not verify.
 */

#include <btron/forth_vm.h>
#include <btron/bsf.h>
#include <btron/core.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Shell cwd for forthc --folder .  vol.c is not linked into this harness. */
char g_cwd_path[128];

void clu_cmd_forth(const char *args, ShellOutputFn out, void *ud);
void clu_cmd_forthc(const char *args, ShellOutputFn out, void *ud);
void clu_cmd_forthdis(const char *args, ShellOutputFn out, void *ud);
void clu_cmd_forthv(const char *args, ShellOutputFn out, void *ud);

#define SHELL_LINES 48
#define SHELL_LINE  192

typedef struct {
    char lines[SHELL_LINES][SHELL_LINE];
    int n;
} ShellCap;

static void shell_out(const char *line, COLOR col, void *ud) {
    ShellCap *cap = (ShellCap *)ud;
    (void)col;
    if (!cap || !line || cap->n >= SHELL_LINES) return;
    snprintf(cap->lines[cap->n], SHELL_LINE, "%s", line);
    cap->n++;
}

static int shell_has(const ShellCap *cap, const char *frag) {
    int i;
    if (!cap || !frag) return 0;
    for (i = 0; i < cap->n; i++) {
        if (strstr(cap->lines[i], frag) != NULL) return 1;
    }
    return 0;
}

static void shell_dump(const ShellCap *cap) {
    int i;
    for (i = 0; i < cap->n; i++) fprintf(stderr, "  shell: %s\n", cap->lines[i]);
}

static int g_fail;

static void expect(int cond, const char *msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        g_fail++;
    }
}

static void init_vm(ForthVM *vm, ForthVMDefaultBuffers *buf) {
    ForthVMConfig cfg = forth_vm_default_config(buf);
    forth_vm_init_with_config(vm, &cfg);
}

static int verify_latest(ForthVM *vm, const char *name, char *err, size_t err_len) {
    forth_cell_t xt = forth_find_xt(vm, name);
    if (xt < 0 || xt > vm->here) return -1;
    return forth_verify_body(vm->arena + xt, (size_t)(vm->here - xt), err, err_len);
}

static void define_ok(ForthVM *vm, const char *src) {
    int rc = forth_eval(vm, src);
    expect(rc == 0 && !vm->state, src);
}

static void put_be32(uint8_t *p, unsigned long v) {
    p[0] = (uint8_t)((v >> 24) & 0xFF);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

static int mnem_is(const char *line, const char *mnem) {
    size_t n = 0;
    if (!line || !mnem) return 0;
    while (mnem[n] != '\0') {
        if (line[n] != mnem[n]) return 0;
        n++;
    }
    return line[n] == '\0' || line[n] == ' ';
}

static int same_tok(const char *tok, size_t n, const char *name) {
    size_t i;
    if (!name) return 0;
    for (i = 0; i < n; i++) {
        char a = tok[i];
        char b = name[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return name[n] == '\0';
}

static int known_mnem(const char *tok, size_t n) {
    static const uint8_t pfx[3] = { 0x02, 0x06, 0x07 };
    unsigned i;
    unsigned p;
    for (i = 0; ; i++) {
        const char *name = 0;
        if (forth_disasm_op(i, 0, &name, 0) != 0) break;
        if (same_tok(tok, n, name)) return 1;
    }
    for (p = 0; p < 3; p++) {
        for (i = 0; ; i++) {
            const char *name = 0;
            if (forth_disasm_sub(pfx[p], i, 0, &name, 0) != 0) break;
            if (same_tok(tok, n, name)) return 1;
        }
    }
    return 0;
}

static int lines_have(char lines[][48], int nlines, const char *mnem) {
    int i;
    for (i = 0; i < nlines; i++) if (mnem_is(lines[i], mnem)) return 1;
    return 0;
}

/* Colon source against the body just compiled. A number is the one-byte
 * constant -1 0 1 2 3 bl, or mnemonic plus 0x padded to the operand width.
 * A source word that names an opcode must appear. IF/THEN/DO and user-word
 * calls are not one opcode, so they are skipped. `;` is the closing EXIT. */
static void expect_source(ForthVM *vm, const char *src) {
    const char *p;
    char name[32];
    char want[48];
    char lines[48][48];
    size_t nlen = 0;
    size_t i = 0;
    int nlines = 0;
    forth_cell_t xt;
    const uint8_t *code;
    size_t len;
    p = src;
    while (*p && *p != ':') p++;
    if (*p == ':') p++;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    while (*p && *p != ' ' && *p != '\t' && *p != '\n' && nlen + 1 < sizeof name)
        name[nlen++] = *p++;
    name[nlen] = '\0';
    xt = forth_find_xt(vm, name);
    if (xt < 0 || xt > vm->here) {
        expect(0, "source word is defined");
        return;
    }
    code = vm->arena + xt;
    len = (size_t)(vm->here - xt);
    while (i < len && nlines < 48) {
        size_t step = 0;
        if (forth_disassemble_one(code, len, i, NULL, 0, lines[nlines], 48, &step) != 0 ||
            step == 0) {
            expect(0, "source body disassembles");
            return;
        }
        i += step;
        nlines++;
    }
    while (*p) {
        size_t n = 0;
        int64_t val = 0;
        int neg = 0;
        size_t k;
        while (*p == ' ' || *p == '\t' || *p == '\n') p++;
        if (*p == '\0') break;
        if (*p == '\\') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (*p == '(') {
            while (*p && *p != ')') p++;
            if (*p == ')') p++;
            continue;
        }
        while (p[n] && p[n] != ' ' && p[n] != '\t' && p[n] != '\n' && p[n] != '(') n++;
        if (n == 1 && p[0] == ';') {
            expect(lines_have(lines, nlines, "exit"), "semicolon is exit");
            p += n;
            continue;
        }
        if (n >= sizeof want) { p += n; continue; }
        memcpy(want, p, n);
        want[n] = '\0';
        k = 0;
        if (want[0] == '-' && n > 1) { neg = 1; k = 1; }
        if (k < n && want[k] >= '0' && want[k] <= '9') {
            int digits = 1;
            val = 0;
            for (; k < n; k++) {
                if (want[k] < '0' || want[k] > '9') { digits = 0; break; }
                val = val * 10 + (want[k] - '0');
            }
            if (digits) {
                char shown[48];
                const char *text;
                if (neg) val = -val;
                if (val == -1) text = "-1";
                else if (val == 0) text = "0";
                else if (val == 1) text = "1";
                else if (val == 2) text = "2";
                else if (val == 3) text = "3";
                else if (val == 32) text = "bl";
                else {
                    int digits = 2;
                    const char *opname = "b(lit).8";
                    if (val < -128 || val > 127) {
                        if (val < -32768 || val > 32767) {
                            if (val < (-2147483647LL - 1) || val > 2147483647LL) {
                                opname = "b(lit).64";
                                digits = 16;
                            } else {
                                opname = "b(lit).32";
                                digits = 8;
                            }
                        } else {
                            opname = "b(lit).16";
                            digits = 4;
                        }
                    }
                    if (val < 0) {
                        uint64_t mag = (uint64_t)0 - (uint64_t)val;
                        snprintf(shown, sizeof shown, "%s -0x%0*llX", opname, digits,
                                 (unsigned long long)mag);
                    } else {
                        snprintf(shown, sizeof shown, "%s 0x%0*llX", opname, digits,
                                 (unsigned long long)val);
                    }
                    text = shown;
                }
                if (!lines_have(lines, nlines, text)) {
                    fprintf(stderr, "FAIL: %s source number %s missing\n", name, text);
                    g_fail++;
                }
                p += n;
                continue;
            }
        }
        if (known_mnem(want, n)) {
            int hit = 0;
            int row;
            for (row = 0; row < nlines; row++) {
                size_t m = 0;
                while (lines[row][m] && lines[row][m] != ' ') m++;
                if (m == n && same_tok(lines[row], m, want)) hit = 1;
            }
            if (!hit) {
                fprintf(stderr, "FAIL: %s source '%s' missing in disassembly\n", name, want);
                g_fail++;
            }
        }
        p += n;
    }
}

static void check_one(const uint8_t *b, size_t need, const char *expect_line, const char *msg) {
    char line[80];
    size_t step = 0;
    line[0] = '\0';
    if (forth_disassemble_one(b, need, 0, NULL, 0, line, sizeof line, &step) != 0 ||
        step != need || strcmp(line, expect_line) != 0) {
        fprintf(stderr, "FAIL: %s -> '%s' step %lu\n", msg, line, (unsigned long)step);
        g_fail++;
    }
}

/* Every table row disassembles. Adding a row extends this check. */
static void check_opcode_table(void) {
    unsigned i;
    uint8_t words[2] = { FORTH_TOK_PFX_VENDOR, FORTH_VEND_WORDS };
    uint8_t blit[5] = { FORTH_TOK_BLIT, 0x00, 0x00, 0x00, 0x10 };
    uint8_t imod[2] = { FORTH_TOK_PFX_BSF, BSF_SUB_IMOD };
    uint8_t unk[2] = { FORTH_TOK_PFX_VENDOR, 0xFE };
    uint8_t bare[1] = { 0x5A };
    check_one(words, 2, "words", "06 10 is words");
    check_one(blit, 5, "b(lit).32 0x00000010", "opcode 10 is b(lit).32");
    check_one(imod, 2, "imod", "07 06 is imod");
    check_one(unk, 2, "vendor fe", "unknown vendor sub keeps both bytes");
    check_one(bare, 1, "token 5a", "unknown opcode stays one byte");
    for (i = 0; ; i++) {
        uint8_t op = 0;
        const char *name = 0;
        int form = 0;
        uint8_t b[16];
        char line[80];
        size_t step = 0;
        size_t need = 1;
        if (forth_disasm_op(i, &op, &name, &form) != 0) break;
        memset(b, 0, sizeof b);
        b[0] = op;
        if (form == FORTH_DIS_OFF16 || form == FORTH_DIS_TOK16) need = 3;
        else if (form == FORTH_DIS_LIT8) { b[1] = 4; need = 2; }
        else if (form == FORTH_DIS_LIT16) { b[1] = 0x01; b[2] = 0x90; need = 3; }
        else if (form == FORTH_DIS_LIT32) { b[4] = 0x10; need = 5; }
        else if (form == FORTH_DIS_STR) { b[1] = 1; b[2] = 'Z'; need = 3; }
        else if (form == FORTH_DIS_HDR) need = 8;
        else if (form == FORTH_DIS_SUB) { b[1] = 0xFE; need = 2; }
        else if (form == FORTH_DIS_USER) { b[1] = 0x11; need = 2; }
        if (forth_disassemble_one(b, need, 0, NULL, 0, line, sizeof line, &step) != 0 ||
            step != need) {
            fprintf(stderr, "FAIL: opcode %02x does not step\n", op);
            g_fail++;
            continue;
        }
        if (form == FORTH_DIS_LIT8) {
            if (strcmp(line, "b(lit).8 0x04") != 0) {
                fprintf(stderr, "FAIL: lit8 opcode %02x -> '%s'\n", op, line);
                g_fail++;
            }
        } else if (form == FORTH_DIS_LIT16) {
            if (strcmp(line, "b(lit).16 0x0190") != 0) {
                fprintf(stderr, "FAIL: lit16 opcode %02x -> '%s'\n", op, line);
                g_fail++;
            }
        } else if (form == FORTH_DIS_LIT32) {
            if (strcmp(line, "b(lit).32 0x00000010") != 0) {
                fprintf(stderr, "FAIL: literal opcode %02x -> '%s'\n", op, line);
                g_fail++;
            }
        } else if (form == FORTH_DIS_STR) {
            if (strcmp(line, "\"Z\"") != 0) {
                fprintf(stderr, "FAIL: string opcode -> '%s'\n", line);
                g_fail++;
            }
        } else if (form == FORTH_DIS_SUB || form == FORTH_DIS_OFF16 || form == FORTH_DIS_TOK16) {
            if (!mnem_is(line, name) || (form == FORTH_DIS_SUB && strstr(line, "fe") == NULL)) {
                fprintf(stderr, "FAIL: opcode %02x -> '%s'\n", op, line);
                g_fail++;
            }
        } else if (form == FORTH_DIS_USER) {
            if (strncmp(line, "user ", 5) != 0) {
                fprintf(stderr, "FAIL: user opcode -> '%s'\n", line);
                g_fail++;
            }
        } else if (strcmp(line, name) != 0) {
            fprintf(stderr, "FAIL: opcode %02x -> '%s'\n", op, line);
            g_fail++;
        }
    }
    for (i = 0; ; i++) {
        uint8_t sub = 0;
        const char *name = 0;
        int form = 0;
        uint8_t b[16];
        char line[80];
        size_t step = 0;
        size_t need = 2;
        if (forth_disasm_sub(FORTH_TOK_PFX_VENDOR, i, &sub, &name, &form) != 0) break;
        memset(b, 0, sizeof b);
        b[0] = FORTH_TOK_PFX_VENDOR;
        b[1] = sub;
        if (form == FORTH_DIS_LIT8) { b[2] = 4; need = 3; }
        else if (form == FORTH_DIS_LIT16) { b[2] = 0x01; b[3] = 0x90; need = 4; }
        else if (form == FORTH_DIS_LIT64) { b[9] = 1; need = 10; }
        else if (form == FORTH_DIS_ATOM8) { need = 3; }
        else if (form == FORTH_DIS_ATOM16) { need = 4; }
        else if (form == FORTH_DIS_FAR) { need = 5; }
        if (forth_disassemble_one(b, need, 0, NULL, 0, line, sizeof line, &step) != 0 ||
            step != need) {
            fprintf(stderr, "FAIL: vendor %02x does not step\n", sub);
            g_fail++;
            continue;
        }
        if (form == FORTH_DIS_LIT8 && strcmp(line, "b(lit).8 0x04") != 0) {
            fprintf(stderr, "FAIL: lit8 -> '%s'\n", line);
            g_fail++;
        } else if (form == FORTH_DIS_LIT16 && strcmp(line, "b(lit).16 0x0190") != 0) {
            fprintf(stderr, "FAIL: lit16 -> '%s'\n", line);
            g_fail++;
        } else if (form == FORTH_DIS_LIT64 && strcmp(line, "b(lit).64 0x0000000000000001") != 0) {
            fprintf(stderr, "FAIL: lit64 -> '%s'\n", line);
            g_fail++;
        }
        else if (form == FORTH_DIS_ATOM8 && strcmp(line, "lit-atom 0") != 0) g_fail++;
        else if (form == FORTH_DIS_ATOM16 && strcmp(line, "atom16 0") != 0) g_fail++;
        else if (form == FORTH_DIS_FAR && strncmp(line, "far ", 4) != 0) g_fail++;
        else if (form == FORTH_DIS_BYTE && strcmp(line, name) != 0) {
            fprintf(stderr, "FAIL: vendor %02x -> '%s'\n", sub, line);
            g_fail++;
        }
    }
    for (i = 0; ; i++) {
        uint8_t sub = 0;
        const char *name = 0;
        int form = 0;
        uint8_t b[4];
        char line[80];
        size_t step = 0;
        if (forth_disasm_sub(FORTH_TOK_PFX_BSF, i, &sub, &name, &form) != 0) break;
        b[0] = FORTH_TOK_PFX_BSF;
        b[1] = sub;
        if (forth_disassemble_one(b, 2, 0, NULL, 0, line, sizeof line, &step) != 0 ||
            step != 2 || strcmp(line, name) != 0) {
            fprintf(stderr, "FAIL: bsf %02x -> '%s'\n", sub, line);
            g_fail++;
        }
    }
    for (i = 0; ; i++) {
        uint8_t sub = 0;
        const char *name = 0;
        int form = 0;
        uint8_t b[4];
        char line[80];
        size_t step = 0;
        if (forth_disasm_sub(FORTH_TOK_PFX_EXT2, i, &sub, &name, &form) != 0) break;
        b[0] = FORTH_TOK_PFX_EXT2;
        b[1] = sub;
        if (forth_disassemble_one(b, 2, 0, NULL, 0, line, sizeof line, &step) != 0 ||
            step != 2 || strcmp(line, name) != 0) {
            fprintf(stderr, "FAIL: ext2 %02x -> '%s'\n", sub, line);
            g_fail++;
        }
    }
}

int main(void) {
    static ForthVMDefaultBuffers buf_a;
    static ForthVMDefaultBuffers buf_b;
    ForthVM vm;
    ForthVM fresh;
    ForthVMMark mark;
    uint8_t image[4096];
    size_t image_len = 0;
    char listing[1024];
    char err[80];
    char entry[32];
    forth_cell_t xt;
    const uint8_t trunc[] = { FORTH_TOK_BLIT, 0x00 };

    g_fail = 0;
    init_vm(&vm, &buf_a);
    forth_vm_mark(&vm, &mark);

    define_ok(&vm, ": SQUARE DUP * ;");
    expect(verify_latest(&vm, "SQUARE", err, sizeof err) == 0, "SQUARE verifies");
    xt = forth_find_xt(&vm, "SQUARE");
    expect(forth_disassemble(vm.arena + xt, (size_t)(vm.here - xt),
                             listing, sizeof listing) == 0, "disassemble");
    expect(strstr(listing, "dup") != NULL && strstr(listing, "exit") != NULL,
           "listing names dup and exit");
    {
        ForthAtom atom;
        uint8_t lit[5] = { FORTH_TOK_BLIT, 0x00, 0x00, 0x01, 0x90 };
        uint8_t ref[3] = { FORTH_TOK_PFX_VENDOR, FORTH_VEND_LATOM, 0 };
        char text[64];
        atom.tag = 2;
        atom.len = 5;
        atom.bytes = lit;
        expect(forth_atom_format(&atom, text, sizeof text) == 0, "format literal atom");
        expect(strcmp(text, "b(lit).32 0x00000190") == 0, "atom text is b(lit).32 0x00000190");
        expect(forth_disassemble_atoms(ref, sizeof ref, &atom, 1, listing, sizeof listing) == 0,
               "disassemble atom reference");
        expect(strstr(listing, "b(lit).32 0x00000190") != NULL && strstr(listing, "lit-atom") == NULL,
               "reference shows the literal");
    }
    expect(forth_fbc_save(&vm, &mark, image, sizeof image, &image_len, NULL, 0) == 0, "save");
    expect(image_len >= 22 && image[0] == 'F' && image[3] == '1' && image[4] == FORTH_FBC_VERSION, "magic v7");

    init_vm(&fresh, &buf_b);
    entry[0] = '\0';
    expect(forth_fbc_load(&fresh, image, image_len, entry, sizeof entry) == 0, "load");
    expect(strcmp(entry, "SQUARE") == 0, "entry name");
    xt = forth_find_xt(&fresh, "SQUARE");
    expect(xt >= 0, "loaded xt");
    forth_push(&fresh, 7);
    expect(forth_exec_xt(&fresh, xt) == 0, "exec bytecode");
    expect(fresh.dsp == 0 && fresh.dstack[0] == 49, "7 squared is 49");

    define_ok(&vm, ": EMPTY ;");
    expect(verify_latest(&vm, "EMPTY", err, sizeof err) == 0, "EMPTY verifies");

    define_ok(&vm, ": BAD 1 IF DROP THEN ;");
    expect(verify_latest(&vm, "BAD", err, sizeof err) != 0, "BAD is rejected");
    expect(strstr(err, "join") != NULL, "BAD reports a join");

    define_ok(&vm, ": BAL 1 IF DROP ELSE DROP THEN ;");
    expect(verify_latest(&vm, "BAL", err, sizeof err) == 0, "BAL verifies");

    define_ok(&vm, ": SUM 0 5 0 DO I + LOOP ;");
    expect(verify_latest(&vm, "SUM", err, sizeof err) == 0, "SUM verifies");
    forth_vm_reset_stacks(&vm);
    xt = forth_find_xt(&vm, "SUM");
    expect(forth_exec_xt(&vm, xt) == 0 && vm.dsp == 0 && vm.dstack[0] == 10, "SUM is 10");

    define_ok(&vm, ": INC 0 BEGIN 1 + DUP 3 = UNTIL DROP ;");
    expect(verify_latest(&vm, "INC", err, sizeof err) == 0, "INC verifies");
    forth_vm_reset_stacks(&vm);
    xt = forth_find_xt(&vm, "INC");
    expect(forth_exec_xt(&vm, xt) == 0 && vm.dsp == -1, "INC leaves the stack empty");

    define_ok(&vm, ": W 1 BEGIN DUP WHILE 1 - REPEAT DROP ;");
    expect(verify_latest(&vm, "W", err, sizeof err) == 0, "WHILE/REPEAT verifies");

    define_ok(&vm, ": BADU BEGIN 1 + UNTIL ;");
    expect(verify_latest(&vm, "BADU", err, sizeof err) != 0, "BADU is rejected");

    define_ok(&vm, ": BADDO 5 0 DO DROP LOOP ;");
    expect(verify_latest(&vm, "BADDO", err, sizeof err) != 0, "BADDO is rejected");

    define_ok(&vm, ": PICK1 CASE 1 OF 10 ENDOF 0 SWAP ENDCASE ;");
    expect(verify_latest(&vm, "PICK1", err, sizeof err) == 0, "PICK1 verifies");
    forth_vm_reset_stacks(&vm);
    forth_push(&vm, 1);
    xt = forth_find_xt(&vm, "PICK1");
    expect(forth_exec_xt(&vm, xt) == 0 && vm.dsp == 0 && vm.dstack[0] == 10, "PICK1 of 1 is 10");
    forth_vm_reset_stacks(&vm);
    forth_push(&vm, 2);
    expect(forth_exec_xt(&vm, xt) == 0 && vm.dsp == 0 && vm.dstack[0] == 0, "PICK1 default is 0");

    define_ok(&vm, ": Q CASE 1 OF 10 ENDOF ENDCASE ;");
    expect(verify_latest(&vm, "Q", err, sizeof err) != 0, "Q endcase is rejected");
    expect(strstr(err, "endcase") != NULL, "Q reports endcase");

    define_ok(&vm, ": DSQUARE SQUARE DUP * ;");
    expect(verify_latest(&vm, "DSQUARE", err, sizeof err) != 0, "user token is rejected");
    expect(strstr(err, "user token") != NULL, "DSQUARE reports user token");
    forth_vm_reset_stacks(&vm);
    forth_push(&vm, 7);
    xt = forth_find_xt(&vm, "DSQUARE");
    expect(forth_exec_xt(&vm, xt) == 0 && vm.dsp == 0 && vm.dstack[0] == 2401,
           "DSQUARE still runs");

    expect(forth_verify_body(trunc, sizeof trunc, err, sizeof err) != 0, "truncated blit");
    expect(strstr(err, "truncated") != NULL, "truncated blit reports truncated");

    /* Effects come from the bytecode alone. No .fth or .bsf is opened. */
    {
        const uint8_t phrase[] = {
            FORTH_TOK_PFX_BSF, (uint8_t)BSF_SUB_EV_RESET,
            FORTH_TOK_DUP,
            FORTH_TOK_BLIT, 0x00, 0x00, 0x00, 0x00,
            FORTH_TOK_BLIT, 0x00, 0x00, 0x00, 60,
            FORTH_TOK_BLIT, 0x00, 0x00, 0x00, 0x01,
            FORTH_TOK_PFX_BSF, (uint8_t)BSF_SUB_EV_MIDI,
            FORTH_TOK_DROP,
            FORTH_TOK_PFX_BSF, (uint8_t)BSF_SUB_EV_FETCH,
            FORTH_TOK_EXIT
        };
        const uint8_t bad_sub[] = {
            FORTH_TOK_PFX_BSF, 0x80, FORTH_TOK_EXIT
        };
        const uint8_t blit_exit[] = {
            FORTH_TOK_BLIT, 0x00, 0x00, 0x00, 0x07, FORTH_TOK_EXIT
        };
        const uint8_t clamp_w[] = {
            FORTH_TOK_BLIT, 0x00, 0x00, 0x00, 0x01,
            FORTH_TOK_BLIT, 0x00, 0x00, 0x00, 0x02,
            FORTH_TOK_BLIT, 0x00, 0x00, 0x00, 0x03,
            FORTH_TOK_PFX_BSF, (uint8_t)BSF_SUB_CLAMP,
            FORTH_TOK_DROP,
            FORTH_TOK_EXIT
        };
        const uint8_t call_n[] = {
            FORTH_TOK_PFX_USER0, 0x05,
            FORTH_TOK_FETCH,
            FORTH_TOK_EXIT
        };
        int16_t known[1];
        int32_t depth;
        known[0] = 1;
        expect(forth_verify_body(phrase, sizeof phrase, err, sizeof err) == 0,
               "bsf phrase verifies from bytecode");
        expect(forth_verify_body(bad_sub, sizeof bad_sub, err, sizeof err) != 0,
               "unknown bsf sub is rejected");
        expect(strstr(err, "bsf token") != NULL, "unknown bsf sub reports bsf token");
        depth = -99;
        expect(forth_verify_body_env(blit_exit, sizeof blit_exit, err, sizeof err,
                                     NULL, 0, 0, NULL, 0, &depth) == 0, "blit exit verifies");
        expect(depth == 1, "blit exit depth is 1");
        depth = -99;
        expect(forth_verify_body_env(clamp_w, sizeof clamp_w, err, sizeof err,
                                     NULL, 0, 0, NULL, 0, &depth) == 0, "clamp phrase verifies");
        expect(depth == 0, "clamp pops three and pushes one");
        expect(forth_verify_body(call_n, sizeof call_n, err, sizeof err) != 0,
               "user token without a map is rejected");
        expect(strstr(err, "user token") != NULL, "unmapped user token reports user token");
        depth = -99;
        expect(forth_verify_body_env(call_n, sizeof call_n, err, sizeof err,
                                     known, 5, 1, NULL, 0, &depth) == 0,
               "user token inside the image verifies");
        expect(depth == 1, "in-image call keeps the callee depth");
        expect(forth_verify_body_env(call_n, sizeof call_n, err, sizeof err,
                                     known, 5, 0, NULL, 0, &depth) != 0,
               "forward user token is rejected");
        expect(strstr(err, "user token") != NULL, "forward user token reports user token");
        {
            ForthTokFx fx;
            fx.token = 5;
            fx.depth = 1;
            depth = -99;
            expect(forth_verify_body_env(call_n, sizeof call_n, err, sizeof err,
                                         NULL, 0, 0, &fx, 1, &depth) == 0,
                   "external token uses the import effect");
            expect(depth == 1, "external call keeps the imported depth");
        }
    }

    /* VARIABLE cells live in the lead gap. A cold load must hit the same address. */
    {
        static ForthVMDefaultBuffers buf_var_a;
        static ForthVMDefaultBuffers buf_var_b;
        ForthVM src;
        ForthVM dst;
        ForthVMMark vmark;
        char boot[32];
        const char *prelude = "99\n";
        uint8_t oldv[18];

        init_vm(&src, &buf_var_a);
        init_vm(&dst, &buf_var_b);
        forth_vm_mark(&src, &vmark);
        define_ok(&src, "VARIABLE N");
        define_ok(&src, ": SET 7 N ! ;");
        define_ok(&src, ": GET N @ ;");
        image_len = 0;
        expect(forth_fbc_save(&src, &vmark, image, sizeof image, &image_len,
                              prelude, strlen(prelude)) == 0, "save variable image");
        expect(forth_fbc_prelude(image, image_len, boot, sizeof boot) == 0, "read prelude");
        expect(strcmp(boot, prelude) == 0, "prelude is 99");
        entry[0] = '\0';
        expect(forth_fbc_load(&dst, image, image_len, entry, sizeof entry) == 0, "load variables");
        expect(strcmp(entry, "GET") == 0, "newest word is GET");
        xt = forth_find_xt(&dst, "SET");
        expect(xt >= 0 && forth_exec_xt(&dst, xt) == 0, "exec SET");
        xt = forth_find_xt(&dst, "GET");
        expect(xt >= 0 && forth_exec_xt(&dst, xt) == 0, "exec GET");
        expect(dst.dsp == 0 && dst.dstack[0] == 7, "loaded N is 7");
        expect(image_len >= 22 && image[4] == FORTH_FBC_VERSION, "variable image is v7");
        expect(((unsigned)image[16] << 8 | image[17]) != 0xFFFF, "user base is recorded");

        /* forthv reads this image only. GET calls N, which is in the same image. */
        {
            static ShellCap vcap;
            const char *vp = "/tmp/btron-fth-var.fbc";
            FILE *vf = fopen(vp, "wb");
            expect(vf != NULL, "write variable image");
            if (vf) {
                expect(fwrite(image, 1, image_len, vf) == image_len, "variable image bytes");
                fclose(vf);
            }
            vcap.n = 0;
            clu_cmd_forthv(vp, shell_out, &vcap);
            if (!shell_has(&vcap, "0 rejected")) shell_dump(&vcap);
            expect(shell_has(&vcap, "N  ok"), "forthv accepts N from the image");
            expect(shell_has(&vcap, "SET  ok"), "forthv accepts SET from the image");
            expect(shell_has(&vcap, "GET  ok"), "forthv resolves GET inside the image");
            expect(shell_has(&vcap, "0 rejected"), "variable image has no rejects");
            remove(vp);
        }

        memset(oldv, 0, sizeof oldv);
        oldv[0] = 'F';
        oldv[1] = 'B';
        oldv[2] = 'C';
        oldv[3] = '1';
        oldv[4] = 2;
        oldv[5] = (uint8_t)FORTH_CELL_SIZE;
        expect(forth_fbc_load(&dst, oldv, sizeof oldv, entry, sizeof entry) != 0,
               "version 2 image is refused");
        oldv[4] = 3;
        expect(forth_fbc_load(&dst, oldv, sizeof oldv, entry, sizeof entry) != 0,
               "version 3 image is refused");
    }

    /* Shell: forthc writes the .fbc, forth runs it, source is refused. */
    {
        static ShellCap cap;
        const char *src_path = "/tmp/btron-fth-cmd.fth";
        const char *img_path = "/tmp/btron-fth-cmd.fbc";
        FILE *sf;
        FILE *img;
        unsigned char mag[8];
        size_t nr;

        sf = fopen(src_path, "w");
        expect(sf != NULL, "write shell source");
        if (sf) {
            fputs(": ANSWER 6 . ;\n", sf);
            fclose(sf);
        }
        cap.n = 0;
        clu_cmd_forthc(src_path, shell_out, &cap);
        if (!shell_has(&cap, "wrote")) shell_dump(&cap);
        expect(shell_has(&cap, "wrote"), "forthc wrote the image");
        expect(shell_has(&cap, "ANSWER"), "forthc names the entry");
        img = fopen(img_path, "rb");
        expect(img != NULL, "sibling .fbc exists");
        nr = 0;
        if (img) {
            nr = fread(mag, 1, sizeof mag, img);
            fclose(img);
        }
        expect(nr >= 5 && mag[0] == 'F' && mag[3] == '1' && mag[4] == FORTH_FBC_VERSION, "shell image is v7");

        cap.n = 0;
        clu_cmd_forthv(img_path, shell_out, &cap);
        if (!shell_has(&cap, "0 rejected")) shell_dump(&cap);
        expect(shell_has(&cap, "ANSWER") && shell_has(&cap, "ok"), "forthv accepts ANSWER");
        expect(shell_has(&cap, "0 rejected"), "forthv rejects nothing");

        cap.n = 0;
        clu_cmd_forthdis(img_path, shell_out, &cap);
        if (!shell_has(&cap, "exit")) shell_dump(&cap);
        expect(shell_has(&cap, "ANSWER") && shell_has(&cap, "exit"), "forthdis lists ANSWER");

        cap.n = 0;
        clu_cmd_forth(img_path, shell_out, &cap);
        if (!shell_has(&cap, "6 ")) shell_dump(&cap);
        expect(shell_has(&cap, "6 "), "forth runs the image");

        cap.n = 0;
        clu_cmd_forth(src_path, shell_out, &cap);
        if (!shell_has(&cap, "forthc")) shell_dump(&cap);
        expect(shell_has(&cap, "forthc"), "forth refuses source");

        cap.n = 0;
        clu_cmd_forthv(src_path, shell_out, &cap);
        if (!shell_has(&cap, "usage")) shell_dump(&cap);
        expect(shell_has(&cap, "usage"), "forthv refuses .fth");
        expect(!shell_has(&cap, "ANSWER"), "forthv does not read the .fth");

        cap.n = 0;
        clu_cmd_forthv("/tmp/btron-fth-cmd.bsf", shell_out, &cap);
        if (!shell_has(&cap, "usage")) shell_dump(&cap);
        expect(shell_has(&cap, "usage"), "forthv refuses .bsf");
        expect(!shell_has(&cap, "cannot open"), "forthv does not open a .bsf");

        cap.n = 0;
        clu_cmd_forth("", shell_out, &cap);
        expect(shell_has(&cap, "Forth"), "bare forth is the interpreter");

        remove(src_path);
        remove(img_path);
    }

    /* Four copies of one b(lit) share an atom. 400 is lit16 and stays inline. */
    {
        static ForthVMDefaultBuffers buf_lit_a;
        static ForthVMDefaultBuffers buf_lit_b;
        ForthVM src;
        ForthVM dst;
        ForthVMMark lmark;
        size_t i;
        int saw_atom = 0;
        init_vm(&src, &buf_lit_a);
        init_vm(&dst, &buf_lit_b);
        forth_vm_mark(&src, &lmark);
        define_ok(&src, ": SUM4 100000 100000 100000 100000 + + + ;");
        image_len = 0;
        expect(forth_fbc_save(&src, &lmark, image, sizeof image, &image_len, NULL, 0) == 0,
               "save repeated literal");
        for (i = 0; i + 2 < image_len; i++) {
            if (image[i] == FORTH_TOK_PFX_VENDOR && image[i + 1] == FORTH_VEND_LATOM) saw_atom = 1;
        }
        expect(saw_atom, "repeated b(lit) is an atom");
        {
            static ShellCap cap;
            const char *sum_path = "/tmp/btron-fth-sum4.fbc";
            FILE *sf = fopen(sum_path, "wb");
            expect(sf != NULL, "write sum4 image");
            if (sf) {
                expect(fwrite(image, 1, image_len, sf) == image_len, "sum4 image bytes");
                fclose(sf);
            }
            cap.n = 0;
            clu_cmd_forthdis(sum_path, shell_out, &cap);
            if (!shell_has(&cap, "b(lit).32 0x000186A0")) shell_dump(&cap);
            expect(shell_has(&cap, "atoms"), "forthdis prints the atom table");
            expect(shell_has(&cap, "b(lit).32 0x000186A0"), "forthdis lists the literal atom");
            expect(!shell_has(&cap, "lit-atom"),
                   "forthdis shows the literal at the reference");
            expect(shell_has(&cap, "SUM4"), "forthdis names SUM4");
            remove(sum_path);
        }
        entry[0] = '\0';
        expect(forth_fbc_load(&dst, image, image_len, entry, sizeof entry) == 0, "load atom image");
        xt = forth_find_xt(&dst, "SUM4");
        expect(xt >= 0 && forth_exec_xt(&dst, xt) == 0, "exec SUM4");
        expect(dst.dsp == 0 && dst.dstack[0] == 400000, "100000 four times is 400000");
    }

    /* The import record names the other .fbc. forthv does not open source. */
    {
        static ForthVMDefaultBuffers buf_lib;
        static ShellCap cap;
        ForthVM src;
        ForthVMMark mark0;
        ForthVMMark mark1;
        const char *lib_path = "/tmp/btron-fth-lib.fbc";
        const char *app_path = "/tmp/btron-fth-app.fbc";
        FILE *f;
        uint16_t base;
        uint16_t nwords;
        init_vm(&src, &buf_lib);
        forth_fbc_reset_modules();
        forth_vm_mark(&src, &mark0);
        define_ok(&src, ": LIB 3 ;");
        image_len = 0;
        expect(forth_fbc_save(&src, &mark0, image, sizeof image, &image_len, NULL, 0) == 0,
               "save lib image");
        f = fopen(lib_path, "wb");
        expect(f != NULL, "write lib image");
        if (f) {
            expect(fwrite(image, 1, image_len, f) == image_len, "lib image bytes");
            fclose(f);
        }
        base = (uint16_t)(((unsigned)image[16] << 8) | image[17]);
        nwords = (uint16_t)(((unsigned)image[6] << 8) | image[7]);
        forth_fbc_note_module(base, nwords, lib_path);
        forth_vm_mark(&src, &mark1);
        define_ok(&src, ": APP LIB ;");
        image_len = 0;
        expect(forth_fbc_save(&src, &mark1, image, sizeof image, &image_len, NULL, 0) == 0,
               "save app image");
        f = fopen(app_path, "wb");
        expect(f != NULL, "write app image");
        if (f) {
            expect(fwrite(image, 1, image_len, f) == image_len, "app image bytes");
            fclose(f);
        }
        cap.n = 0;
        clu_cmd_forthv(app_path, shell_out, &cap);
        if (!shell_has(&cap, "0 rejected")) shell_dump(&cap);
        expect(shell_has(&cap, "LIB"), "forthv names the external word");
        expect(shell_has(&cap, lib_path), "forthv names the external module");
        expect(shell_has(&cap, "APP  ok"), "forthv accepts the caller");
        expect(shell_has(&cap, "0 rejected"), "external graph has no rejects");
        expect(!shell_has(&cap, ".fth") && !shell_has(&cap, ".bsf"), "forthv stays on .fbc");
        cap.n = 0;
        clu_cmd_forthdis(app_path, shell_out, &cap);
        if (!shell_has(&cap, "\"LIB\"")) shell_dump(&cap);
        expect(shell_has(&cap, "atoms"), "forthdis prints import atoms");
        expect(shell_has(&cap, lib_path), "forthdis shows the module atom");
        expect(shell_has(&cap, "\"LIB\""), "forthdis shows the word atom");
        {
            uint16_t app_words = (uint16_t)(((unsigned)image[6] << 8) | image[7]);
            uint16_t app_imps = (uint16_t)(((unsigned)image[20] << 8) | image[21]);
            unsigned long head_off = ((unsigned long)image[22] << 24) | ((unsigned long)image[23] << 16) |
                                     ((unsigned long)image[24] << 8) | image[25];
            unsigned long head_len = ((unsigned long)image[26] << 24) | ((unsigned long)image[27] << 16) |
                                     ((unsigned long)image[28] << 8) | image[29];
            unsigned long list_off = ((unsigned long)image[30] << 24) | ((unsigned long)image[31] << 16) |
                                     ((unsigned long)image[32] << 8) | image[33];
            char row[128];
            size_t istep = 0;
            expect(app_imps >= 1, "app has an import");
            expect(head_off == 54, "exports start after the directory");
            expect(head_len == (unsigned long)app_words * FORTH_FBC_HEAD_REC +
                              (unsigned long)app_imps * 6ul,
                   "imports follow the export records");
            expect(list_off == head_off + head_len, "list follows the linkage");
            expect(forth_disassemble_at(image, image_len,
                                        (size_t)head_off + (size_t)app_words * FORTH_FBC_HEAD_REC,
                                        row, sizeof row, &istep) == 0 &&
                   strstr(row, ".head import") != NULL && strstr(row, "LIB") != NULL,
                   "import sits under the exports");
        }
        remove(lib_path);
        remove(app_path);
    }

    {
        uint8_t raw[2] = { FORTH_TOK_DUP, FORTH_TOK_EXIT };
        uint8_t bad[6] = { 'F', 'B', 'C', '1', 3, 0x00 };
        char line[128];
        size_t step = 0;
        size_t at;
        expect(forth_disassemble_one(raw, 2, 0, NULL, 0, line, sizeof line, &step) == 0 &&
               step == 1 && strcmp(line, "dup") == 0, "one instruction is dup");
        expect(forth_disassemble_at(raw, 2, 1, line, sizeof line, &step) == 0 &&
               step == 1 && strcmp(line, "exit") == 0, "raw stream steps to exit");
        expect(forth_disassemble_at(bad, sizeof bad, 0, line, sizeof line, &step) == 0 &&
               step == 4 && strcmp(line, "FBC1") == 0, "old FBC1 still names the magic");
        expect(forth_disassemble_at(bad, sizeof bad, 4, line, sizeof line, &step) == 0 &&
               step == 1 && strcmp(line, "version 3") == 0, "old FBC1 shows its version");
        at = 0;
        expect(forth_disassemble_at(image, image_len, 0, line, sizeof line, &step) == 0 &&
               step == 4 && strcmp(line, "FBC1") == 0, "saved image starts at FBC1");
        while (at < image_len) {
            if (forth_disassemble_at(image, image_len, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > image_len) {
                expect(0, "saved image rows cover the file");
                break;
            }
            at += step;
        }
        expect(at == image_len, "saved image rows cover the file");
    }
    {
        static ForthVMDefaultBuffers buf_ack;
        ForthVM src;
        ForthVMMark amark;
        uint8_t img[2048];
        size_t n = 0;
        size_t at = 0;
        int saw_word = 0;
        int saw_dup = 0;
        int saw_tail = 0;
        init_vm(&src, &buf_ack);
        forth_vm_mark(&src, &amark);
        define_ok(&src, ": ACKERMANN DUP ;");
        expect(forth_fbc_save(&src, &amark, img, sizeof img, &n, NULL, 0) == 0,
               "save ACKERMANN");
        expect(n >= 54 && img[0] == 'F' && img[4] == FORTH_FBC_VERSION, "ACKERMANN image is v7");
        while (at < n) {
            char line[128];
            size_t step = 0;
            if (forth_disassemble_at(img, n, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > n) {
                expect(0, "ackermann rows cover the file");
                break;
            }
            if (strstr(line, "ACKERMANN") != NULL) saw_word = 1;
            if (strcmp(line, "dup") == 0) saw_dup = 1;
            if (strncmp(line, "tail", 4) == 0) saw_tail = 1;
            at += step;
        }
        expect(at == n, "ackermann rows cover the file");
        expect(saw_word && saw_dup, "ackermann listing names the word and dup");
        expect(!saw_tail, "ackermann has no tail row");
    }
    {
        static ForthVMDefaultBuffers buf_kk;
        ForthVM src;
        ForthVMMark kmark;
        uint8_t img[2048];
        size_t n = 0;
        size_t at = 0;
        int saw_word = 0;
        int saw_exit = 0;
        int saw_tail = 0;
        init_vm(&src, &buf_kk);
        forth_vm_mark(&src, &kmark);
        define_ok(&src, ": KK 100000 ;");
        expect(forth_fbc_save(&src, &kmark, img, sizeof img, &n, NULL, 0) == 0, "save KK");
        while (at < n) {
            char line[128];
            size_t step = 0;
            if (forth_disassemble_at(img, n, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > n) {
                expect(0, "constant word rows cover the file");
                break;
            }
            if (strcmp(line, "KK    b(lit).32 0x000186A0") == 0) saw_word = 1;
            if (strcmp(line, "exit") == 0) saw_exit = 1;
            if (strncmp(line, "tail", 4) == 0) saw_tail = 1;
            at += step;
        }
        expect(at == n, "constant word rows cover the file");
        expect(saw_word && !saw_exit && !saw_tail, "constant word is one b(lit) row");
    }

    /* forthc --folder . compiles every source and keeps going after a failure. */
    {
        static ShellCap cap;
        const char *dir = "/tmp/btron-forth-folder";
        const char *files[] = {
            "/tmp/btron-forth-folder/a_open.fth",
            "/tmp/btron-forth-folder/b_ok.fth",
            "/tmp/btron-forth-folder/c_ok.fth",
            "/tmp/btron-forth-folder/skip.txt",
            "/tmp/btron-forth-folder/b_ok.fbc",
            "/tmp/btron-forth-folder/c_ok.fbc",
            "/tmp/btron-forth-folder/a_open.fbc"
        };
        FILE *sf;
        int i;
        unsigned char mag[8];
        mkdir(dir, 0755);
        sf = fopen(files[0], "w");
        if (sf) { fputs(": NOEND 1\n", sf); fclose(sf); }
        sf = fopen(files[1], "w");
        if (sf) { fputs(": PONG 2 ;\n", sf); fclose(sf); }
        sf = fopen(files[2], "w");
        if (sf) { fputs(": PING 1 ;\n", sf); fclose(sf); }
        sf = fopen(files[3], "w");
        if (sf) { fputs("not forth\n", sf); fclose(sf); }
        remove(files[4]);
        remove(files[5]);
        remove(files[6]);
        snprintf(g_cwd_path, sizeof(g_cwd_path), "%s", dir);
        cap.n = 0;
        clu_cmd_forthc("--folder .", shell_out, &cap);
        if (!shell_has(&cap, "PING") || !shell_has(&cap, "unterminated")) shell_dump(&cap);
        expect(shell_has(&cap, "PING"), "folder compile names PING");
        expect(shell_has(&cap, "PONG"), "folder compile names PONG");
        expect(shell_has(&cap, "unterminated"), "folder compile reports the open colon");
        expect(shell_has(&cap, "2 compiled, 1 failed"), "folder compile continues after a failure");
        for (i = 0; i < 2; i++) {
            FILE *img = fopen(files[4 + i], "rb");
            size_t nr = 0;
            expect(img != NULL, i == 0 ? "b_ok.fbc exists" : "c_ok.fbc exists");
            if (img) {
                nr = fread(mag, 1, sizeof mag, img);
                fclose(img);
            }
            expect(nr >= 5 && mag[0] == 'F' && mag[3] == '1' && mag[4] == FORTH_FBC_VERSION,
                   i == 0 ? "b_ok.fbc is v7" : "c_ok.fbc is v7");
        }
        sf = fopen(files[6], "rb");
        expect(sf == NULL, "unterminated source writes no image");
        if (sf) fclose(sf);
        g_cwd_path[0] = '\0';
        for (i = 0; i < 7; i++) remove(files[i]);
        rmdir(dir);
    }

    /* 400 fits in a signed 16-bit literal and is not interned. */
    {
        static ForthVMDefaultBuffers buf_n16;
        ForthVM src;
        char listing[256];
        init_vm(&src, &buf_n16);
        define_ok(&src, ": N16 400 ;");
        xt = forth_find_xt(&src, "N16");
        expect(xt >= 0 && forth_disassemble(src.arena + xt, (size_t)(src.here - xt),
                                            listing, sizeof listing) == 0, "disassemble N16");
        expect(strstr(listing, "b(lit).16 0x0190") != NULL, "400 is b(lit).16 0x0190");
        expect(src.arena[xt] == FORTH_TOK_LIT16, "400 is the 3-byte literal");
        define_ok(&src, ": T6 6 ;");
        xt = forth_find_xt(&src, "T6");
        expect(xt >= 0 && src.arena[xt] == FORTH_TOK_LIT8 && src.arena[xt + 1] == 6,
               "6 is the 2-byte literal");
        expect(forth_exec_xt(&src, xt) == 0 && src.dsp == 0 && src.dstack[0] == 6, "T6 yields 6");
        {
            uint8_t legacy[3] = { FORTH_TOK_PFX_VENDOR, FORTH_VEND_LIT8, 4 };
            size_t step = 0;
            expect(forth_disassemble_one(legacy, 3, 0, NULL, 0, listing, sizeof listing, &step) == 0 &&
                   step == 3 && strcmp(listing, "b(lit).8 0x04") == 0,
                   "legacy vendor lit8 still lists");
        }
    }

    /* A same-window call stays a 2-byte token. Digit 1 follows it. */
    {
        static ForthVMDefaultBuffers buf_link;
        ForthVM src;
        ForthVMMark lmark;
        size_t at = 0;
        int saw_head = 0, saw_list = 0, saw_data = 0, saw_code = 0, saw_call = 0;
        init_vm(&src, &buf_link);
        forth_vm_mark(&src, &lmark);
        define_ok(&src, ": PING 1 ;");
        define_ok(&src, ": PONG PING ;");
        image_len = 0;
        expect(forth_fbc_save(&src, &lmark, image, sizeof image, &image_len, NULL, 0) == 0,
               "save PING PONG");
        expect(image_len >= 54 && image[4] == FORTH_FBC_VERSION, "PING image is v7");
        while (at < image_len) {
            char line[128];
            size_t step = 0;
            if (forth_disassemble_at(image, image_len, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > image_len) {
                expect(0, "PING rows cover the file");
                break;
            }
            if (strstr(line, ".head off") != NULL) saw_head = 1;
            if (strstr(line, ".list off") != NULL) saw_list = 1;
            if (strstr(line, ".data off") != NULL) saw_data = 1;
            if (strstr(line, ".code off") != NULL) saw_code = 1;
            if (strcmp(line, "call PING (1)") == 0) {
                size_t target = 0;
                char dest[64];
                size_t dstep = 0;
                saw_call = 1;
                expect(step == 2, "near call is 2 bytes");
                expect(image[at] != 'P' && image[at + 1] != 'I', "call bytes are not the name");
                expect(forth_fbc_follow(image, image_len, at, 1, &target) == 0, "follow PING");
                expect(target < at, "PING entry is before the call");
                expect(forth_fbc_region(image, image_len, target) == FORTH_FBC_RGN_ENTRY,
                       "PING entry region");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "1") == 0, "follow lands on 1");
            }
            at += step;
        }
        expect(at == image_len, "PING rows cover the file");
        expect(saw_head && saw_list && saw_data && saw_code, "directory names the sections");
        expect(saw_call, "PONG calls PING");
    }

    /* A branch names the instruction it reaches. Digits follow that table. */
    {
        static ForthVMDefaultBuffers buf_br;
        ForthVM src;
        ForthVMMark lmark;
        size_t at = 0;
        int saw_if = 0, saw_else = 0, saw_ping = 0, saw_pong = 0;
        init_vm(&src, &buf_br);
        forth_vm_mark(&src, &lmark);
        define_ok(&src, ": PING 1 ;");
        define_ok(&src, ": PONG 2 ;");
        define_ok(&src, ": BR IF PING ELSE PONG THEN ;");
        image_len = 0;
        expect(forth_fbc_save(&src, &lmark, image, sizeof image, &image_len, NULL, 0) == 0,
               "save BR");
        while (at < image_len) {
            char line[128];
            size_t step = 0;
            if (forth_disassemble_at(image, image_len, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > image_len) {
                expect(0, "BR rows cover the file");
                break;
            }
            if (strcmp(line, "b?branch PONG (1)") == 0) {
                size_t target = 0;
                char dest[64];
                size_t dstep = 0;
                saw_if = 1;
                expect(forth_fbc_follow(image, image_len, at, 1, &target) == 0, "digit 1");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "call PONG (4)") == 0, "digit 1 lands on call PONG");
                expect(forth_fbc_follow(image, image_len, at, 3, &target) == 0, "digit 3");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "exit") == 0, "digit 3 lands on exit");
            }
            if (strcmp(line, "bbranch exit (3)") == 0) saw_else = 1;
            if (strcmp(line, "call PING (2)") == 0) saw_ping = 1;
            if (strcmp(line, "call PONG (4)") == 0) saw_pong = 1;
            at += step;
        }
        expect(at == image_len, "BR rows cover the file");
        expect(saw_if && saw_else && saw_ping && saw_pong, "BR names PING, PONG, and exit");
    }

    /* FAR executes inside the arena. The callee is not inside the caller stream. */
    {
        static ForthVMDefaultBuffers buf_far;
        ForthVM vmf;
        forth_cell_t here;
        uint8_t *p;
        init_vm(&vmf, &buf_far);
        here = vmf.here;
        expect((uint32_t)here + 10u <= vmf.arena_cap, "arena holds the far pair");
        p = &vmf.arena[here];
        p[0] = FORTH_TOK_PFX_VENDOR;
        p[1] = FORTH_VEND_FAR;
        p[2] = (uint8_t)FORTH_FBC_SEC_LIST;
        p[3] = 0;
        p[4] = 8;
        p[5] = FORTH_TOK_END;
        p[8] = FORTH_TOK_CONST_1;
        p[9] = FORTH_TOK_EXIT;
        vmf.seg_base[FORTH_FBC_SEC_LIST] = here;
        expect(forth_eval_fcode(&vmf, p, 6) == 0, "far call returns");
        expect(vmf.dsp == 0 && vmf.dstack[0] == 1, "far callee pushes 1");
    }

    /* ATOM16 expands even when the index fits in a byte. */
    {
        static ForthVMDefaultBuffers buf_a16;
        ForthVM vm16;
        uint8_t img[80];
        uint8_t raw[4] = { FORTH_TOK_PFX_VENDOR, FORTH_VEND_ATOM16, 0x01, 0x02 };
        char line[64];
        size_t step = 0;
        char entry16[32];
        memset(img, 0, sizeof img);
        img[0] = 'F'; img[1] = 'B'; img[2] = 'C'; img[3] = '1';
        img[4] = FORTH_FBC_VERSION;
        img[5] = (uint8_t)FORTH_CELL_SIZE;
        img[6] = 0; img[7] = 1;
        img[18] = 0; img[19] = 2;
        put_be32(img + 22, 54); put_be32(img + 26, 11);
        put_be32(img + 30, 65); put_be32(img + 34, 5);
        put_be32(img + 38, 70); put_be32(img + 42, 10);
        put_be32(img + 46, 80); put_be32(img + 50, 0);
        img[54 + 6] = 5;
        img[54 + 8] = 6;
        img[65] = FORTH_TOK_PFX_VENDOR;
        img[66] = FORTH_VEND_ATOM16;
        img[67] = 0;
        img[68] = 1;
        img[69] = FORTH_TOK_EXIT;
        img[70] = 1; img[71] = 1; img[72] = 'A';
        img[73] = 2; img[74] = 5;
        img[75] = FORTH_TOK_BLIT;
        img[76] = 0; img[77] = 0; img[78] = 0; img[79] = 9;
        init_vm(&vm16, &buf_a16);
        entry16[0] = '\0';
        expect(forth_fbc_load(&vm16, img, sizeof img, entry16, sizeof entry16) == 0,
               "load ATOM16 image");
        expect(strcmp(entry16, "A") == 0, "ATOM16 entry is A");
        xt = forth_find_xt(&vm16, "A");
        expect(xt >= 0 && forth_exec_xt(&vm16, xt) == 0, "exec A");
        expect(vm16.dsp == 0 && vm16.dstack[0] == 9, "ATOM16 expands to 9");
        expect(forth_disassemble_at(raw, sizeof raw, 0, line, sizeof line, &step) == 0 &&
               step == 4 && strcmp(line, "atom16 258") == 0, "atom16 258");
    }

    /* TWO lives in the next 64K window and far-calls ONE. */
    {
        static uint8_t farimg[65628];
        static ForthVMDefaultBuffers buf_win;
        ForthVM vmw;
        char entryw[32];
        size_t at = 0;
        size_t last_row = 0;
        int saw_far = 0;
        memset(farimg, 0, sizeof farimg);
        farimg[0] = 'F'; farimg[1] = 'B'; farimg[2] = 'C'; farimg[3] = '1';
        farimg[4] = FORTH_FBC_VERSION;
        farimg[5] = (uint8_t)FORTH_CELL_SIZE;
        farimg[7] = 2;
        farimg[9] = 1;
        farimg[19] = 2;
        put_be32(farimg + 22, 54); put_be32(farimg + 26, 22);
        put_be32(farimg + 30, 76); put_be32(farimg + 34, 65542ul);
        put_be32(farimg + 38, 65618ul); put_be32(farimg + 42, 10);
        put_be32(farimg + 46, 65628ul); put_be32(farimg + 50, 0);
        farimg[54 + 6] = 2;
        farimg[54 + 8] = 2;
        farimg[65 + 1] = 1;
        farimg[65 + 2] = 1;
        farimg[65 + 6] = 6;
        farimg[65 + 8] = 3;
        farimg[76] = FORTH_TOK_CONST_1;
        farimg[77] = FORTH_TOK_EXIT;
        farimg[65612] = FORTH_TOK_PFX_VENDOR;
        farimg[65613] = FORTH_VEND_FAR;
        farimg[65614] = (uint8_t)FORTH_FBC_SEC_LIST;
        farimg[65615] = 0;
        farimg[65616] = 0;
        farimg[65617] = FORTH_TOK_EXIT;
        farimg[65618] = 1; farimg[65619] = 3;
        farimg[65620] = 'O'; farimg[65621] = 'N'; farimg[65622] = 'E';
        farimg[65623] = 1; farimg[65624] = 3;
        farimg[65625] = 'T'; farimg[65626] = 'W'; farimg[65627] = 'O';
        while (at < sizeof farimg) {
            char line[128];
            size_t step = 0;
            if (forth_disassemble_at(farimg, sizeof farimg, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > sizeof farimg) {
                expect(0, "window rows cover the file");
                break;
            }
            {
                size_t aligned = 0;
                size_t prev = 0;
                expect(forth_disassemble_move(farimg, sizeof farimg, at, 0, 0, &aligned) == 0 &&
                       aligned == at, "far row start");
                if (at > 0)
                    expect(forth_disassemble_move(farimg, sizeof farimg, at, -1, 0, &prev) == 0 &&
                           prev == last_row, "far previous row");
                last_row = at;
            }
            if (strcmp(line, "far call ONE (1)") == 0) {
                size_t target = 0;
                char dest[64];
                size_t dstep = 0;
                saw_far = 1;
                expect(forth_fbc_follow(farimg, sizeof farimg, at, 1, &target) == 0, "follow ONE");
                expect(forth_disassemble_at(farimg, sizeof farimg, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "1") == 0, "ONE starts with 1");
            }
            at += step;
        }
        expect(at == sizeof farimg, "window rows cover the file");
        {
            size_t end_row = 0;
            expect(forth_disassemble_move(farimg, sizeof farimg, 0, 0, 1, &end_row) == 0 &&
                   end_row == last_row, "far last row");
        }
        expect(saw_far, "TWO far-calls ONE");
        init_vm(&vmw, &buf_win);
        entryw[0] = '\0';
        expect(forth_fbc_load(&vmw, farimg, sizeof farimg, entryw, sizeof entryw) == 0,
               "load two-window image");
        expect(strcmp(entryw, "TWO") == 0, "entry is TWO");
        xt = forth_find_xt(&vmw, "TWO");
        expect(xt >= 0 && forth_exec_xt(&vmw, xt) == 0, "exec TWO");
        expect(vmw.dsp == 0 && vmw.dstack[0] == 1, "far ONE pushes 1");
    }

    {
        static ForthVMDefaultBuffers buf_old;
        ForthVM vma;
        uint8_t old[22];
        char entrya[32];
        memset(old, 0, sizeof old);
        old[0] = 'F'; old[1] = 'B'; old[2] = 'C'; old[3] = '1';
        old[4] = 1;
        old[5] = (uint8_t)FORTH_CELL_SIZE;
        init_vm(&vma, &buf_old);
        entrya[0] = '\0';
        expect(forth_fbc_load(&vma, old, sizeof old, entrya, sizeof entrya) != 0,
               "a different version is refused");
    }

    {
        uint8_t img[106];
        uint8_t quote[4] = { FORTH_TOK_BQUOTE, 2, 0xC3, 0xA9 };
        uint8_t bad[3] = { FORTH_TOK_BQUOTE, 1, 0xFF };
        char line[160];
        size_t step = 0;
        size_t at = 0;
        size_t row = 0;
        int i;
        memset(img, 0, sizeof img);
        img[0] = 'F'; img[1] = 'B'; img[2] = 'C'; img[3] = '1';
        img[4] = FORTH_FBC_VERSION;
        img[5] = (uint8_t)FORTH_CELL_SIZE;
        img[7] = 1;
        img[19] = 4;
        img[21] = 1;
        put_be32(img + 22, 54); put_be32(img + 26, 17);
        put_be32(img + 30, 71); put_be32(img + 34, 1);
        put_be32(img + 38, 72); put_be32(img + 42, 34);
        put_be32(img + 46, 106); put_be32(img + 50, 0);
        img[54 + 6] = 1;
        img[54 + 8] = 1;
        img[66] = 7;
        img[68] = 1;
        img[70] = 2;
        img[71] = FORTH_TOK_EXIT;
        img[72] = 1; img[73] = 2; img[74] = 0xC3; img[75] = 0xA9;
        img[76] = 1; img[77] = 2; img[78] = 0xCE; img[79] = 0xBB;
        img[80] = 1; img[81] = 3; img[82] = 0xE5; img[83] = 0x90; img[84] = 0x8D;
        img[85] = 1; img[86] = 19;
        for (i = 0; i < 12; i++) img[87 + i] = 'B';
        img[99] = 0xE5; img[100] = 0x90; img[101] = 0x8D;
        img[102] = 'T'; img[103] = 'A'; img[104] = 'I'; img[105] = 'L';
        expect(forth_disassemble_one(quote, sizeof quote, 0, NULL, 0, line, sizeof line, &step) == 0 &&
               step == 4 && strcmp(line, "\"\xC3\xA9\"") == 0, "b(\") is utf-8");
        expect(forth_disassemble_one(bad, sizeof bad, 0, NULL, 0, line, sizeof line, &step) == 0 &&
               strcmp(line, "\"\\xFF\"") == 0, "invalid utf-8 stays escaped");
        expect(forth_disassemble_at(img, sizeof img, 54, line, sizeof line, &step) == 0 &&
               strstr(line, "\xC3\xA9") != NULL, "export name is utf-8");
        expect(forth_disassemble_at(img, sizeof img, 65, line, sizeof line, &step) == 0 &&
               strstr(line, ".head import") != NULL &&
               strstr(line, "\xCE\xBB") != NULL &&
               strstr(line, "\xE5\x90\x8D") != NULL, "import linkage is utf-8");
        expect(forth_disassemble_at(img, sizeof img, 85, line, sizeof line, &step) == 0 &&
               step == 14 && strstr(line, "BBBBBBBBBBBB") != NULL &&
               strstr(line, "\xE5\x90\x8D") == NULL, "string atom wraps before a character");
        expect(forth_disassemble_at(img, sizeof img, 99, line, sizeof line, &step) == 0 &&
               step == 7 && strstr(line, "\xE5\x90\x8D") != NULL &&
               strstr(line, "TAIL") != NULL, "wrapped atom continues in utf-8");
        expect(forth_disassemble_move(img, sizeof img, 86, 0, 0, &row) == 0 && row == 85,
               "mid-atom cursor uses the row start");
        expect(forth_disassemble_move(img, sizeof img, 85, 1, 0, &row) == 0 && row == 99,
               "next wrapped row");
        while (at < sizeof img) {
            size_t next = 0;
            if (forth_disassemble_at(img, sizeof img, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > sizeof img) {
                expect(0, "utf-8 image rows cover the file");
                break;
            }
            expect(forth_disassemble_move(img, sizeof img, at, 0, 0, &row) == 0 && row == at,
                   "utf-8 row start");
            if (at + step >= sizeof img) break;
            expect(forth_disassemble_move(img, sizeof img, at, 1, 0, &next) == 0 &&
                   next == at + step, "utf-8 next row");
            at += step;
        }
        expect(at + step == sizeof img, "utf-8 image rows cover the file");
        expect(forth_disassemble_move(img, sizeof img, 0, 0, 1, &row) == 0 && row == at,
               "utf-8 last row");
    }

    check_opcode_table();
    init_vm(&vm, &buf_a);
    define_ok(&vm, ": T DUP SWAP KEY + ;");
    expect_source(&vm, ": T DUP SWAP KEY + ;");
    define_ok(&vm, ": N 100000 6 -5 ;");
    expect_source(&vm, ": N 100000 6 -5 ;");
    define_ok(&vm, ": C 1 ;");
    expect_source(&vm, ": C 1 ;");
    {
        ForthVMMark mark;
        uint8_t image[4096];
        size_t image_len = 0;
        char line[128];
        size_t step = 0;
        init_vm(&vm, &buf_a);
        forth_vm_mark(&vm, &mark);
        define_ok(&vm, ": PLAIN DUP ;");
        expect(forth_fbc_save(&vm, &mark, image, sizeof image, &image_len, NULL, 0) == 0,
               "save plain word");
        expect(forth_disassemble_at(image, image_len, 4, line, sizeof line, &step) == 0 &&
               strstr(line, "version 7") != NULL && strstr(line, "regions") == NULL,
               "plain word lists no extension region");
        forth_vm_mark(&vm, &mark);
        define_ok(&vm, ": USEKEY KEY ;");
        image_len = 0;
        expect(forth_fbc_save(&vm, &mark, image, sizeof image, &image_len, NULL, 0) == 0,
               "save key word");
        expect(forth_disassemble_at(image, image_len, 4, line, sizeof line, &step) == 0 &&
               strstr(line, "regions vendor") != NULL,
               "key lists the vendor region");
        forth_vm_mark(&vm, &mark);
        define_ok(&vm, ": PING 1 ;");
        define_ok(&vm, ": PONG PING ;");
        image_len = 0;
        expect(forth_fbc_save(&vm, &mark, image, sizeof image, &image_len, NULL, 0) == 0,
               "save user call");
        expect(forth_disassemble_at(image, image_len, 4, line, sizeof line, &step) == 0 &&
               strstr(line, "regions user") != NULL,
               "a user call lists the user region");
    }
    {
        ForthVMMark mark;
        uint8_t image[4096];
        size_t image_len = 0;
        size_t at = 0;
        int saw_ping = 0;
        int saw_pong = 0;
        init_vm(&vm, &buf_a);
        forth_vm_mark(&vm, &mark);
        define_ok(&vm, ": PING 1 ;");
        define_ok(&vm, ": PONG 2 ;");
        define_ok(&vm, ": BOTH PING PONG PING ;");
        expect(forth_fbc_save(&vm, &mark, image, sizeof image, &image_len, NULL, 0) == 0,
               "save two callees");
        while (at < image_len) {
            char line[128];
            size_t step = 0;
            if (forth_disassemble_at(image, image_len, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > image_len) {
                expect(0, "BOTH rows cover the file");
                break;
            }
            if (strcmp(line, "call PING (1)") == 0) {
                size_t target = 0;
                char dest[64];
                size_t dstep = 0;
                saw_ping++;
                expect(forth_fbc_follow(image, image_len, at, 1, &target) == 0, "digit 1 is PING");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "1") == 0, "digit 1 lands on 1");
                expect(forth_fbc_follow(image, image_len, at, 2, &target) == 0, "digit 2 from PING call");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "2") == 0, "digit 2 lands on 2");
            }
            if (strcmp(line, "call PONG (2)") == 0) {
                size_t target = 0;
                char dest[64];
                size_t dstep = 0;
                saw_pong++;
                expect(forth_fbc_follow(image, image_len, at, 2, &target) == 0, "digit 2 is PONG");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "2") == 0, "digit 2 lands on 2");
                expect(forth_fbc_follow(image, image_len, at, 1, &target) == 0, "digit 1 from PONG call");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "1") == 0, "digit 1 lands on 1");
            }
            if (strcmp(line, "1") == 0) {
                size_t target = 0;
                expect(forth_fbc_follow(image, image_len, at, 2, &target) != 0,
                       "PING has no second jump");
            }
            if (strstr(line, ".head") != NULL && strstr(line, "BOTH") != NULL) {
                size_t target = 0;
                char dest[64];
                size_t dstep = 0;
                expect(forth_fbc_follow(image, image_len, at, 1, &target) == 0, "head digit 1");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "1") == 0, "head digit 1 lands on 1");
                expect(forth_fbc_follow(image, image_len, at, 2, &target) == 0, "head digit 2");
                expect(forth_disassemble_at(image, image_len, target, dest, sizeof dest, &dstep) == 0 &&
                       strcmp(dest, "2") == 0, "head digit 2 lands on 2");
            }
            at += step;
        }
        expect(saw_ping == 2 && saw_pong == 1, "PING is (1) and PONG is (2)");
    }

    if (g_fail) {
        fprintf(stderr, "%d FBC checks failed\n", g_fail);
        return 1;
    }
    printf("FBC verifier, disassembler, and bytecode exec passed\n");
    return 0;
}
