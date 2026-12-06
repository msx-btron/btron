/*
 * B-System BTRON3 / T-FW — forth_verifier.c
 * One forward pass over a colon body. Every EXIT shares one data depth.
 * The return depth at each exit is 0. Joins at THEN, ENDCASE, and LOOP
 * must meet. forth_eval and the BSF sample loop do not call this.
 *
 * Scratch is static and single-threaded (8 KiB body cap). It is not
 * VM BSS and is only present in binaries that link this file.
 * Bytes move through src/rt/common/scalar.
 */

#include <btron/forth_vm.h>
#include <btron/bsf.h>
#include "forth_rt.h"

#define FORTH_USER_UNKNOWN ((int16_t)32767)

#define FORTH_VERIFY_MAX 8192
#define FORTH_FRAME_MAX  32
#define FORTH_ENDOF_MAX  32

enum {
    FR_IF = 1,
    FR_DO = 2,
    FR_OF = 3
};

typedef struct {
    uint8_t kind;
    uint8_t saw_else;
    uint8_t join_valid;
    size_t  target;
    int32_t post_d;
    int32_t post_r;
    int32_t join_d;
    int32_t join_r;
} Fr;

typedef struct {
    size_t  target;
    int32_t d;
    int32_t r;
    uint8_t used;
} Endof;

static uint8_t s_bound[FORTH_VERIFY_MAX];
static uint8_t s_seen[FORTH_VERIFY_MAX];
static int16_t s_seen_d[FORTH_VERIFY_MAX];
static int16_t s_seen_r[FORTH_VERIFY_MAX];

static int fail(char *err, size_t err_len, const char *msg) {
    if (err && err_len > 0) rt_strscpy(err, msg, err_len);
    return -1;
}

static int rel_target(const uint8_t *code, size_t len, size_t pc, size_t *tgt, int *back) {
    int16_t off;
    int32_t t;

    if (pc + 3 > len) return -1;
    off = (int16_t)(((uint16_t)code[pc + 1] << 8) | (uint16_t)code[pc + 2]);
    t = (int32_t)pc + 3 + (int32_t)off;
    if (t < 0 || (size_t)t > len) return -1;
    if ((size_t)t < len && !s_bound[(size_t)t]) return -1;
    *tgt = (size_t)t;
    *back = off < 0;
    return 0;
}

static const char *close_frames(Fr *fr, int *fp, size_t pc,
                                int32_t *d, int32_t *r, int *dead) {
    while (*fp >= 0 && fr[*fp].target == pc) {
        Fr *f = &fr[*fp];
        if (f->kind == FR_IF) {
            if (f->saw_else) {
                if (!*dead && f->join_valid) {
                    if (*d != f->join_d || *r != f->join_r) return "if/else join";
                } else if (*dead && f->join_valid) {
                    *d = f->join_d;
                    *r = f->join_r;
                    *dead = 0;
                }
            } else if (!*dead) {
                if (*d != f->post_d || *r != f->post_r) return "if/then join";
            } else {
                *d = f->post_d;
                *r = f->post_r;
                *dead = 0;
            }
        } else if (f->kind == FR_OF) {
            if (!f->saw_else) return "of without endof";
        } else if (f->kind == FR_DO) {
            if (!*dead) return "do fallthrough";
        }
        (*fp)--;
    }
    return 0;
}

static int push_frame(Fr *fr, int *fp, uint8_t kind, size_t target,
                      int32_t post_d, int32_t post_r) {
    Fr *f;
    if (*fp + 1 >= FORTH_FRAME_MAX) return -1;
    (*fp)++;
    f = &fr[*fp];
    f->kind = kind;
    f->saw_else = 0;
    f->join_valid = 0;
    f->target = target;
    f->post_d = post_d;
    f->post_r = post_r;
    f->join_d = 0;
    f->join_r = 0;
    return 0;
}

static int note_seen(size_t pc, int32_t d, int32_t r, char *err, size_t err_len) {
    if (d > 32767 || d < -32768 || r > 32767 || r < -32768) {
        return fail(err, err_len, "depth range");
    }
    if (s_seen[pc]) {
        if ((int32_t)s_seen_d[pc] != d || (int32_t)s_seen_r[pc] != r) {
            return fail(err, err_len, "rejoin");
        }
    } else {
        s_seen[pc] = 1;
        s_seen_d[pc] = (int16_t)d;
        s_seen_r[pc] = (int16_t)r;
    }
    return 0;
}

static int simple_effect(uint8_t op, int *dd, int *rd) {
    *dd = 0;
    *rd = 0;
    switch (op) {
    case FORTH_TOK_CONST_M1: case FORTH_TOK_CONST_0: case FORTH_TOK_CONST_1:
    case FORTH_TOK_CONST_2: case FORTH_TOK_CONST_3: case FORTH_TOK_CONST_BL:
    case FORTH_TOK_I: case FORTH_TOK_J: case FORTH_TOK_BLIT:
    case FORTH_TOK_LIT8: case FORTH_TOK_LIT16:
    case FORTH_TOK_DUP: case FORTH_TOK_OVER: case FORTH_TOK_TUCK:
    case FORTH_TOK_DEPTH: case FORTH_TOK_R_FETCH: case FORTH_TOK_HERE:
        *dd = 1;
        return 0;
    case FORTH_TOK_TWO_DUP: case FORTH_TOK_TWO_OVER:
        *dd = 2;
        return 0;
    case FORTH_TOK_PLUS: case FORTH_TOK_MINUS: case FORTH_TOK_MULT:
    case FORTH_TOK_DIV: case FORTH_TOK_MOD: case FORTH_TOK_AND:
    case FORTH_TOK_OR: case FORTH_TOK_XOR: case FORTH_TOK_LSHIFT:
    case FORTH_TOK_RSHIFT: case FORTH_TOK_ARSHIFT: case FORTH_TOK_MIN:
    case FORTH_TOK_MAX: case FORTH_TOK_LT: case FORTH_TOK_GT:
    case FORTH_TOK_EQ: case FORTH_TOK_NEQ: case FORTH_TOK_U_GT:
    case FORTH_TOK_U_LE: case FORTH_TOK_U_LT: case FORTH_TOK_U_GE:
    case FORTH_TOK_GE: case FORTH_TOK_LE:
    case FORTH_TOK_DROP: case FORTH_TOK_NIP: case FORTH_TOK_EMIT:
    case FORTH_TOK_DOT: case FORTH_TOK_ALLOT: case FORTH_TOK_C_COMMA:
    case FORTH_TOK_COMMA:
        *dd = -1;
        return 0;
    case FORTH_TOK_TO_R:
        *dd = -1;
        *rd = 1;
        return 0;
    case FORTH_TOK_R_FROM:
        *dd = 1;
        *rd = -1;
        return 0;
    case FORTH_TOK_STORE: case FORTH_TOK_C_STORE: case FORTH_TOK_PLUS_STORE:
    case FORTH_TOK_TYPE: case FORTH_TOK_TWO_DROP:
    case FORTH_TOK_BETWEEN: case FORTH_TOK_WITHIN:
        *dd = -2;
        return 0;
    case FORTH_TOK_INVERT: case FORTH_TOK_NEGATE: case FORTH_TOK_ABS:
    case FORTH_TOK_TWO_DIV: case FORTH_TOK_U_TWO_DIV: case FORTH_TOK_TWO_STAR:
    case FORTH_TOK_CHAR_PLUS: case FORTH_TOK_CELL_PLUS:
    case FORTH_TOK_CHARS: case FORTH_TOK_CELLS:
    case FORTH_TOK_FETCH: case FORTH_TOK_C_FETCH:
    case FORTH_TOK_ZERO_EQ: case FORTH_TOK_ZERO_NEQ: case FORTH_TOK_ZERO_LT:
    case FORTH_TOK_ZERO_LE: case FORTH_TOK_ZERO_GT: case FORTH_TOK_ZERO_GE:
    case FORTH_TOK_SWAP: case FORTH_TOK_ROT: case FORTH_TOK_MINUS_ROT:
    case FORTH_TOK_PICK: case FORTH_TOK_ROLL:
    case FORTH_TOK_TWO_SWAP: case FORTH_TOK_TWO_ROT:
    case FORTH_TOK_SLASH_MOD: case FORTH_TOK_U_SLASH_MOD:
    case FORTH_TOK_CR: case FORTH_TOK_BCASE:
        return 0;
    default:
        return -1;
    }
}

static int vendor_effect(uint8_t sub, int *dd, int *rd) {
    *dd = 0;
    *rd = 0;
    switch (sub) {
    case FORTH_VEND_LIT8:
    case FORTH_VEND_LIT16:
    case FORTH_VEND_LIT64:
    case FORTH_VEND_LATOM:
    case FORTH_VEND_ATOM16:
    case FORTH_VEND_KEY:
    case FORTH_VEND_KEY_Q:
    case FORTH_VEND_DISPLAY_Q:
        *dd = 1;
        return 0;
    case FORTH_VEND_TWO_TO_R:
        *dd = -2;
        *rd = 2;
        return 0;
    case FORTH_VEND_TWO_R_FROM:
        *dd = 2;
        *rd = -2;
        return 0;
    case FORTH_VEND_BYE:
    case FORTH_VEND_WORDS:
    case FORTH_VEND_HELP:
    case FORTH_VEND_DOT_S:
        return 0;
    case FORTH_VEND_RGB:
    case FORTH_VEND_WND_CLEAR:
    case FORTH_VEND_WND_ON_PAINT:
    case FORTH_VEND_INCLUDE:
        *dd = -2;
        return 0;
    case FORTH_VEND_WND_OPEN:
    case FORTH_VEND_WND_CLOSE:
    case FORTH_VEND_WND_UPDATE:
    case FORTH_VEND_MS:
        *dd = -1;
        return 0;
    case FORTH_VEND_WND_PIXEL:
        *dd = -4;
        return 0;
    case FORTH_VEND_WND_VLINE:
        *dd = -5;
        return 0;
    case FORTH_VEND_WND_RECT:
        *dd = -6;
        return 0;
    case FORTH_VEND_WND_SIZE:
        *dd = 1;
        return 0;
    case FORTH_VEND_LOAD_FILE:
        *dd = -3;
        return 0;
    case FORTH_VEND_CAB_COUNT:
    case FORTH_VEND_VOL_INFO:
        *dd = 0;
        return 0;
    case FORTH_VEND_CAB_OPEN:
    case FORTH_VEND_CAB_ITEM_SIZE:
    case FORTH_VEND_CAB_SEL_CLEAR:
    case FORTH_VEND_VOL_CHECK:
    case FORTH_VEND_VOL_CLEAN:
        *dd = -1;
        return 0;
    case FORTH_VEND_CAB_SEL_ADD:
    case FORTH_VEND_CAB_COPY_SEL:
        *dd = -2;
        return 0;
    case FORTH_VEND_CAB_PLACE:
        *dd = -5;
        return 0;
    case FORTH_VEND_COPY_STATUS:
        *dd = 2;
        return 0;
    default:
        return -1;
    }
}

/* Stack effect of one prefix-0x07 sub-opcode. The bytes are already in the image. */
static int bsf_effect(uint8_t sub, int *dd, int *rd) {
    *dd = 0;
    *rd = 0;
    switch (sub) {
    case BSF_SUB_FMUL: case BSF_SUB_FDIV: case BSF_SUB_IDIV:
    case BSF_SUB_FMOD: case BSF_SUB_IMOD:
    case BSF_SUB_LSHIFT32: case BSF_SUB_RSHIFT32:
    case BSF_SUB_BIT: case BSF_SUB_DIGIT: case BSF_SUB_SAT:
    case BSF_SUB_REVERB: case BSF_SUB_VOICES_N: case BSF_SUB_Y_OUT:
    case BSF_SUB_VOICE_ON: case BSF_SUB_VOICE_OFF:
        *dd = -1;
        return 0;
    case BSF_SUB_STAR_SLASH:
    case BSF_SUB_CLAMP:
    case BSF_SUB_VOICE_FREQ: case BSF_SUB_VOICE_MODE:
    case BSF_SUB_VOICE_AMP: case BSF_SUB_VOICE_PAN: case BSF_SUB_VOICE_SAT:
        *dd = -2;
        return 0;
    case BSF_SUB_VOICE_SET: case BSF_SUB_VOICE_FM:
    case BSF_SUB_VOICE_LFO: case BSF_SUB_VOICE_AM:
    case BSF_SUB_ECHO:
        *dd = -3;
        return 0;
    case BSF_SUB_EV_SEG: case BSF_SUB_EV: case BSF_SUB_EV_MIDI:
    case BSF_SUB_VOICE_FILTER: case BSF_SUB_VECHO:
        *dd = -4;
        return 0;
    case BSF_SUB_EV_SLIDE:
        *dd = -5;
        return 0;
    case BSF_SUB_F16: case BSF_SUB_TO_INT:
    case BSF_SUB_SIN: case BSF_SUB_COS: case BSF_SUB_EXP:
    case BSF_SUB_LOG2: case BSF_SUB_POW2: case BSF_SUB_TANH:
    case BSF_SUB_FRAC: case BSF_SUB_FLOOR: case BSF_SUB_DIAT:
    case BSF_SUB_HZ_TO_Y: case BSF_SUB_Y_TO_HZ: case BSF_SUB_NOTE_TO_Y:
    case BSF_SUB_CLAMP01: case BSF_SUB_SMOOTHSTEP:
    case BSF_SUB_EV_RESET:
        return 0;
    case BSF_SUB_QUIET: case BSF_SUB_PI: case BSF_SUB_2PI:
    case BSF_SUB_EV_FETCH:
    case BSF_SUB_X_FETCH: case BSF_SUB_PART_FETCH: case BSF_SUB_SAMPLES_FETCH:
        *dd = 1;
        return 0;
    default:
        return -1;
    }
}

static int apply_delta(int32_t *d, int32_t *r, int dd, int rd, char *err, size_t err_len) {
    *d += dd;
    *r += rd;
    if (*r < 0) return fail(err, err_len, "return underflow");
    return 0;
}

int forth_verify_body_env(const uint8_t *code, size_t len, char *err, size_t err_len,
                          const int16_t *user_d, uint16_t user_base, uint16_t user_n,
                          const ForthTokFx *fx, uint16_t fx_n, int32_t *out_d) {
    Fr fr[FORTH_FRAME_MAX];
    Endof ends[FORTH_ENDOF_MAX];
    int fp = -1;
    int nend = 0;
    int dead = 0;
    int have_exit = 0;
    int32_t d = 0;
    int32_t r = 0;
    int32_t exit_d = 0;
    size_t pc = 0;
    size_t i;
    const char *msg;

    if (err && err_len > 0) err[0] = '\0';
    if (!code || len == 0) return fail(err, err_len, "empty");
    if (len > FORTH_VERIFY_MAX) return fail(err, err_len, "body too long");

    rt_memset_scalar(s_bound, 0, len);
    rt_memset_scalar(s_seen, 0, len);
    i = 0;
    while (i < len) {
        int is_exit = 0;
        size_t n = forth_fcode_step(code, len, i, &is_exit);
        if (n == 0 || n <= i) return fail(err, err_len, "truncated");
        s_bound[i] = 1;
        i = n;
        (void)is_exit;
    }

    while (pc < len) {
        int is_exit = 0;
        size_t next;
        uint8_t op;
        size_t tgt = 0;
        int back = 0;

        msg = close_frames(fr, &fp, pc, &d, &r, &dead);
        if (msg) return fail(err, err_len, msg);
        if (!dead) {
            if (note_seen(pc, d, r, err, err_len) != 0) return -1;
        }
        next = forth_fcode_step(code, len, pc, &is_exit);
        if (next == 0 || next <= pc) return fail(err, err_len, "truncated");
        op = code[pc];

        if (dead) {
            if ((op == FORTH_TOK_BLOOP || op == FORTH_TOK_BPLOOP) &&
                fp >= 0 && fr[fp].kind == FR_DO) {
                fp--;
            } else if (op == FORTH_TOK_BBRANCH && fp >= 0 && fr[fp].kind == FR_IF &&
                       pc < fr[fp].target) {
                if (rel_target(code, len, pc, &tgt, &back) != 0) {
                    return fail(err, err_len, "branch target");
                }
                if (!back && fr[fp].target == next) {
                    fr[fp].saw_else = 1;
                    fr[fp].target = tgt;
                    d = fr[fp].post_d;
                    r = fr[fp].post_r;
                    dead = 0;
                }
            } else if (op == FORTH_TOK_BENDOF && fp >= 0 && fr[fp].kind == FR_OF &&
                       pc < fr[fp].target) {
                fr[fp].saw_else = 1;
                d = fr[fp].post_d;
                r = fr[fp].post_r;
                dead = 0;
            }
            pc = next;
            continue;
        }

        if (op == FORTH_TOK_EXIT || op == FORTH_TOK_END || op == FORTH_TOK_END1) {
            if (r != 0) return fail(err, err_len, "return depth");
            if (have_exit && d != exit_d) return fail(err, err_len, "exit depth");
            exit_d = d;
            have_exit = 1;
            dead = 1;
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_EXECUTE) return fail(err, err_len, "execute");
        if (op == FORTH_TOK_QDUP) return fail(err, err_len, "qdup");
        if (op == FORTH_TOK_PFX_BSF) {
            int dd = 0;
            int rd = 0;
            if (pc + 1 >= len) return fail(err, err_len, "truncated");
            if (bsf_effect(code[pc + 1], &dd, &rd) != 0) return fail(err, err_len, "bsf token");
            if (apply_delta(&d, &r, dd, rd, err, err_len) != 0) return -1;
            pc = next;
            continue;
        }
        if (op >= FORTH_TOK_PFX_USER0 && op <= FORTH_TOK_PFX_USER7) {
            uint16_t idx;
            uint16_t rel;
            if (pc + 1 >= len) return fail(err, err_len, "truncated");
            idx = (uint16_t)(((uint16_t)(op - FORTH_TOK_PFX_USER0) << 8) | code[pc + 1]);
            if (user_d && user_base != 0xFFFF && idx >= user_base) {
                rel = (uint16_t)(idx - user_base);
                if (rel < user_n && user_d[rel] != FORTH_USER_UNKNOWN) {
                    if (apply_delta(&d, &r, user_d[rel], 0, err, err_len) != 0) return -1;
                    pc = next;
                    continue;
                }
            }
            if (fx && fx_n > 0) {
                uint16_t k;
                int known = 0;
                for (k = 0; k < fx_n; k++) {
                    if (fx[k].token != idx) continue;
                    if (apply_delta(&d, &r, fx[k].depth, 0, err, err_len) != 0) return -1;
                    known = 1;
                    break;
                }
                if (known) {
                    pc = next;
                    continue;
                }
            }
            return fail(err, err_len, "user token");
        }
        if (op >= FORTH_TOK_PFX_EXT1 && op <= FORTH_TOK_PFX_EXT5) {
            return fail(err, err_len, "unknown token");
        }

        if (op == FORTH_TOK_BBRANCH || op == FORTH_TOK_BQBRANCH ||
            op == FORTH_TOK_BDO || op == FORTH_TOK_BQDO ||
            op == FORTH_TOK_BLOOP || op == FORTH_TOK_BPLOOP ||
            op == FORTH_TOK_BOF || op == FORTH_TOK_BENDOF) {
            if (rel_target(code, len, pc, &tgt, &back) != 0) {
                return fail(err, err_len, "branch target");
            }
        }

        if (op == FORTH_TOK_BQBRANCH) {
            d -= 1;
            if (back) {
                if (!s_seen[tgt] || (int32_t)s_seen_d[tgt] != d ||
                    (int32_t)s_seen_r[tgt] != r) {
                    return fail(err, err_len, "until");
                }
            } else if (push_frame(fr, &fp, FR_IF, tgt, d, r) != 0) {
                return fail(err, err_len, "control stack");
            }
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_BBRANCH || op == FORTH_TOK_BENDOF) {
            if (op == FORTH_TOK_BENDOF) {
                if (fp < 0 || fr[fp].kind != FR_OF) return fail(err, err_len, "endof");
                if (back) return fail(err, err_len, "endof direction");
                if (nend >= FORTH_ENDOF_MAX) return fail(err, err_len, "control stack");
                ends[nend].target = tgt;
                ends[nend].d = d;
                ends[nend].r = r;
                ends[nend].used = 0;
                nend++;
                fr[fp].saw_else = 1;
                d = fr[fp].post_d;
                r = fr[fp].post_r;
                pc = next;
                continue;
            }
            if (back) {
                if (!s_seen[tgt] || (int32_t)s_seen_d[tgt] != d ||
                    (int32_t)s_seen_r[tgt] != r) {
                    return fail(err, err_len, "again");
                }
                dead = 1;
                pc = next;
                continue;
            }
            if (fp >= 0 && fr[fp].kind == FR_IF && pc < fr[fp].target &&
                fr[fp].target == next) {
                fr[fp].join_d = d;
                fr[fp].join_r = r;
                fr[fp].join_valid = 1;
                fr[fp].saw_else = 1;
                fr[fp].target = tgt;
                d = fr[fp].post_d;
                r = fr[fp].post_r;
                pc = next;
                continue;
            }
            return fail(err, err_len, "unstructured branch");
        }
        if (op == FORTH_TOK_BDO || op == FORTH_TOK_BQDO) {
            d -= 2;
            r += 2;
            if (push_frame(fr, &fp, FR_DO, tgt, d, r) != 0) {
                return fail(err, err_len, "control stack");
            }
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_BLOOP || op == FORTH_TOK_BPLOOP) {
            if (fp < 0 || fr[fp].kind != FR_DO) return fail(err, err_len, "loop without do");
            if (op == FORTH_TOK_BPLOOP) d -= 1;
            if (d != fr[fp].post_d || r != fr[fp].post_r) {
                return fail(err, err_len, "loop depth");
            }
            if (!back || !s_seen[tgt] ||
                (int32_t)s_seen_d[tgt] != fr[fp].post_d ||
                (int32_t)s_seen_r[tgt] != fr[fp].post_r) {
                return fail(err, err_len, "loop depth");
            }
            r -= 2;
            if (r < 0) return fail(err, err_len, "return underflow");
            fp--;
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_BOF) {
            int32_t post_d = d - 1;
            int32_t body_d = d - 2;
            if (push_frame(fr, &fp, FR_OF, tgt, post_d, r) != 0) {
                return fail(err, err_len, "control stack");
            }
            d = body_d;
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_BENDCASE) {
            int ei;
            d -= 1;
            for (ei = 0; ei < nend; ei++) {
                if (!ends[ei].used && ends[ei].target == next) {
                    if (d != ends[ei].d || r != ends[ei].r) {
                        return fail(err, err_len, "endcase");
                    }
                    ends[ei].used = 1;
                }
            }
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_PFX_VENDOR) {
            int dd = 0;
            int rd = 0;
            if (pc + 1 >= len) return fail(err, err_len, "truncated");
            if (vendor_effect(code[pc + 1], &dd, &rd) != 0) {
                return fail(err, err_len, "unknown token");
            }
            if (apply_delta(&d, &r, dd, rd, err, err_len) != 0) return -1;
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_BTICK) {
            if (apply_delta(&d, &r, 1, 0, err, err_len) != 0) return -1;
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_BQUOTE) {
            if (apply_delta(&d, &r, 2, 0, err, err_len) != 0) return -1;
            pc = next;
            continue;
        }
        if (op == FORTH_TOK_BLEAVE) return fail(err, err_len, "leave");
        {
            int dd = 0;
            int rd = 0;
            if (simple_effect(op, &dd, &rd) != 0) {
                return fail(err, err_len, "unknown token");
            }
            if (apply_delta(&d, &r, dd, rd, err, err_len) != 0) return -1;
        }
        pc = next;
    }

    msg = close_frames(fr, &fp, len, &d, &r, &dead);
    if (msg) return fail(err, err_len, msg);
    if (fp >= 0) return fail(err, err_len, "unclosed");
    if (!dead) {
        if (r != 0) return fail(err, err_len, "return depth");
        if (have_exit && d != exit_d) return fail(err, err_len, "exit depth");
        have_exit = 1;
    }
    if (!have_exit) return fail(err, err_len, "no exit");
    for (i = 0; i < (size_t)nend; i++) {
        if (!ends[i].used) return fail(err, err_len, "endof target");
    }
    if (out_d) *out_d = exit_d;
    return 0;
}

int forth_verify_body(const uint8_t *code, size_t len, char *err, size_t err_len) {
    return forth_verify_body_env(code, len, err, err_len, NULL, 0, 0, NULL, 0, NULL);
}
