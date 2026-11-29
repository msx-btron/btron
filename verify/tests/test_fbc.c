/*
 * B-System BTRON3 / T-FW — test_fbc.c
 * Compile a colon word, write FBC, list it, verify the body, and run
 * only the bytecode. forth_eval itself does not verify.
 */

#include <btron/forth_vm.h>
#include <stdio.h>
#include <string.h>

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
    expect(forth_fbc_save(&vm, &mark, image, sizeof image, &image_len) == 0, "save");
    expect(image_len > 12 && image[0] == 'F' && image[3] == '1', "magic");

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

    if (g_fail) {
        fprintf(stderr, "%d FBC checks failed\n", g_fail);
        return 1;
    }
    printf("FBC verifier, disassembler, and bytecode exec passed\n");
    return 0;
}
