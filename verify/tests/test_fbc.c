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
        expect(strstr(text, "literal b(lit) 400") != NULL, "atom text is b(lit) 400");
        expect(forth_disassemble_atoms(ref, sizeof ref, &atom, 1, listing, sizeof listing) == 0,
               "disassemble atom reference");
        expect(strstr(listing, "lit-atom 0") != NULL && strstr(listing, "b(lit) 400") != NULL,
               "reference shows the literal");
    }
    expect(forth_fbc_save(&vm, &mark, image, sizeof image, &image_len, NULL, 0) == 0, "save");
    expect(image_len >= 22 && image[0] == 'F' && image[3] == '1' && image[4] == 4, "magic v4");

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
        expect(image_len >= 22 && image[4] == 4, "variable image is v4");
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
        expect(nr >= 5 && mag[0] == 'F' && mag[3] == '1' && mag[4] == 4, "shell image is v4");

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

    /* Four copies of one b(lit) share an atom. Load expands it back. */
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
        define_ok(&src, ": SUM4 400 400 400 400 + + + ;");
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
            if (!shell_has(&cap, "b(lit) 400")) shell_dump(&cap);
            expect(shell_has(&cap, "atoms"), "forthdis prints the atom table");
            expect(shell_has(&cap, "literal b(lit) 400"), "forthdis lists the literal atom");
            expect(shell_has(&cap, "lit-atom") && shell_has(&cap, "b(lit) 400"),
                   "forthdis shows the literal at the reference");
            expect(shell_has(&cap, "SUM4"), "forthdis names SUM4");
            remove(sum_path);
        }
        entry[0] = '\0';
        expect(forth_fbc_load(&dst, image, image_len, entry, sizeof entry) == 0, "load atom image");
        xt = forth_find_xt(&dst, "SUM4");
        expect(xt >= 0 && forth_exec_xt(&dst, xt) == 0, "exec SUM4");
        expect(dst.dsp == 0 && dst.dstack[0] == 1600, "400 four times is 1600");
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
        if (!shell_has(&cap, "symbol")) shell_dump(&cap);
        expect(shell_has(&cap, "atoms"), "forthdis prints import atoms");
        expect(shell_has(&cap, lib_path), "forthdis shows the module atom");
        expect(shell_has(&cap, "symbol LIB"), "forthdis shows the word atom");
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
        FILE *fp = fopen("assets/forth/ackermann.fbc", "rb");
        uint8_t img[512];
        size_t n = 0;
        size_t at = 0;
        int saw_word = 0;
        int saw_dup = 0;
        expect(fp != NULL, "open ackermann.fbc");
        if (fp) {
            n = fread(img, 1, sizeof img, fp);
            fclose(fp);
        }
        expect(n >= 22 && img[0] == 'F' && img[4] == 4, "ackermann.fbc is FBC1 v4");
        while (at < n) {
            char line[128];
            size_t step = 0;
            if (forth_disassemble_at(img, n, at, line, sizeof line, &step) != 0 ||
                step == 0 || at + step > n) {
                expect(0, "ackermann rows cover the file");
                break;
            }
            if (strstr(line, "word ACKERMANN") != NULL) saw_word = 1;
            if (strcmp(line, "dup") == 0) saw_dup = 1;
            at += step;
        }
        expect(at == n, "ackermann rows cover the file");
        expect(saw_word && saw_dup, "ackermann listing names the word and dup");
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
            expect(nr >= 5 && mag[0] == 'F' && mag[3] == '1' && mag[4] == 4,
                   i == 0 ? "b_ok.fbc is v4" : "c_ok.fbc is v4");
        }
        sf = fopen(files[6], "rb");
        expect(sf == NULL, "unterminated source writes no image");
        if (sf) fclose(sf);
        g_cwd_path[0] = '\0';
        for (i = 0; i < 7; i++) remove(files[i]);
        rmdir(dir);
    }

    if (g_fail) {
        fprintf(stderr, "%d FBC checks failed\n", g_fail);
        return 1;
    }
    printf("FBC verifier, disassembler, and bytecode exec passed\n");
    return 0;
}
