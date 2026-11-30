/*
 * B-System BTRON3 — mx_forth.h
 * Mathematica front end. M-expressions lower to Forth source.
 * forth_eval compiles that source to IEEE 1275 FCode. There is no second VM.
 *
 * Phase 1 covers the three lessons in edu/Math.html, plus a surface sketch
 * whose GL words are spelled here and are not opcodes yet.
 *
 * The Notebook application is two windows. The Math Visualizer draws the
 * station and edits only the current part's expression. Part names and
 * the part count live in the BMF header, the same @PARTS / @PART lines a
 * BSF track uses. The eval window prints In[n] and Out[n]. A Plot,
 * Plot3D, or ParametricPlot from that window is posted to the visualizer.
 *
 * Reserved vendor band on prefix 0x06, after the window words and the atom
 * opcodes. These numbers are not in forth_def.h until the GL phase:
 *   0x40 viewport      0x41 clear-color   0x42 clear
 *   0x43 matrix-mode   0x44 load-identity 0x45 ortho
 *   0x46 frustum       0x47 translate     0x48 rotate
 *   0x49 scale         0x4A begin         0x4B end
 *   0x4C vertex        0x4D normal        0x4E color
 *   0x4F enable        0x50 disable       0x51 shade-model
 * A color cell is an integer 0..255. The opcode will scale it for gl_ops_t.
 * Plot3D is a compiler loop that emits vertex, not its own opcode.
 */
#ifndef _BTRON_MX_FORTH_H_
#define _BTRON_MX_FORTH_H_

#include <btron/forth_vm.h>
#include <stddef.h>
#include <stdint.h>

#define MX_MAX_NODES  256
#define MX_MAX_STMT   64
#define MX_NAME_ARENA 4096
#define MX_NAME       32
#define MX_ERR        160
#define MX_DEPTH      32
#define MX_FORTH_MAX  8192

typedef enum {
    MX_INT = 1,
    MX_SYM,
    MX_BLANK,
    MX_CALL,
    MX_SET,
    MX_SETD
} MxKind;

typedef struct MxNode {
    uint8_t kind;
    int16_t head;     /* call head, or SET/SETD left-hand side */
    int16_t child;    /* first argument, or SET/SETD right-hand side */
    int16_t next;     /* next sibling */
    int32_t ival;
    uint16_t name_off;
    uint8_t name_len;
} MxNode;

typedef struct MxProg {
    MxNode node[MX_MAX_NODES];
    int nnodes;
    int nstmt;
    int16_t stmt[MX_MAX_STMT];
    char names[MX_NAME_ARENA];
    int name_used;
    char err[MX_ERR];
} MxProg;

/* 0 on success, -1 on a syntax error. The message is in prog->err. */
int mx_parse(MxProg *prog, const char *src, size_t n);

/* Forth source, one statement per line group. 0 on success, -1 if a form
 * is outside this phase. The message is in prog->err. */
int mx_lower_forth(MxProg *prog, char *dst, size_t cap);

/* Lower, then forth_eval each line on vm. 0 on success, -1 on a lower
 * error or a Forth abort. GL words are not in the VM, so a surface
 * program fails here until the opcode phase. */
int mx_eval(ForthVM *vm, MxProg *prog);

#endif
