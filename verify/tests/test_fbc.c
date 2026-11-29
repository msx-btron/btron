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
    expect(forth_fbc_save(&vm, &mark, image, sizeof image, &image_len, NULL, 0) == 0, "save");
    expect(image_len >= 18 && image[0] == 'F' && image[3] == '1' && image[4] == 3, "magic v3");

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
                                     NULL, 0, 0, &depth) == 0, "blit exit verifies");
        expect(depth == 1, "blit exit depth is 1");
        depth = -99;
        expect(forth_verify_body_env(clamp_w, sizeof clamp_w, err, sizeof err,
                                     NULL, 0, 0, &depth) == 0, "clamp phrase verifies");
        expect(depth == 0, "clamp pops three and pushes one");
        expect(forth_verify_body(call_n, sizeof call_n, err, sizeof err) != 0,
               "user token without a map is rejected");
        expect(strstr(err, "user token") != NULL, "unmapped user token reports user token");
        depth = -99;
        expect(forth_verify_body_env(call_n, sizeof call_n, err, sizeof err,
                                     known, 5, 1, &depth) == 0,
               "user token inside the image verifies");
        expect(depth == 1, "in-image call keeps the callee depth");
        expect(forth_verify_body_env(call_n, sizeof call_n, err, sizeof err,
                                     known, 5, 0, &depth) != 0,
               "forward user token is rejected");
        expect(strstr(err, "user token") != NULL, "forward user token reports user token");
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
        expect(image_len >= 18 && image[4] == 3, "variable image is v3");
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
        expect(nr >= 5 && mag[0] == 'F' && mag[3] == '1' && mag[4] == 3, "shell image is v3");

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

    if (g_fail) {
        fprintf(stderr, "%d FBC checks failed\n", g_fail);
        return 1;
    }
    printf("FBC verifier, disassembler, and bytecode exec passed\n");
    return 0;
}
