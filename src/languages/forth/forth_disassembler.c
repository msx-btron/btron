/*
 * B-System BTRON3 / T-FW — forth_disassembler.c
 * IEEE 1275 FCode stepper and text listing. No dictionary, no execution.
 * A LATOM site prints the literal from the image atom table.
 * Memory and formatting go through src/rt/common/scalar.
 */

#include <btron/forth_vm.h>
#include "forth_rt.h"

#include <stdarg.h>

static int16_t read_i16(const uint8_t *p) {
    return (int16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static int32_t read_i32(const uint8_t *p) {
    return (int32_t)(((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                     ((uint32_t)p[2] << 8) | (uint32_t)p[3]);
}

static int64_t read_i64(const uint8_t *p) {
    uint64_t hi = (uint32_t)read_i32(p);
    uint64_t lo = (uint32_t)read_i32(p + 4);
    return (int64_t)((hi << 32) | lo);
}

static int fits(int wrote, size_t cap) {
    return wrote >= 0 && (size_t)wrote < cap;
}

/* Known literal encodings: b(lit)+4 and vendor LIT64+8. */
static int literal_text(const uint8_t *b, uint8_t len, char *out, size_t cap) {
    int wrote;
    if (!b || !out || cap == 0 || len == 0) return -1;
    if (len == 5 && b[0] == FORTH_TOK_BLIT) {
        wrote = rt_snprintf(out, cap, "b(lit) %ld", (long)read_i32(b + 1));
        return fits(wrote, cap) ? 0 : -1;
    }
    if (len == 10 && b[0] == FORTH_TOK_PFX_VENDOR && b[1] == FORTH_VEND_LIT64) {
        wrote = rt_snprintf(out, cap, "lit64 %lld", (long long)read_i64(b + 2));
        return fits(wrote, cap) ? 0 : -1;
    }
    return -1;
}

static int symbol_text(const uint8_t *b, uint8_t len, char *out, size_t cap) {
    uint8_t i;
    if (!b || !out || cap == 0 || len == 0 || (size_t)len + 1 > cap) return -1;
    for (i = 0; i < len; i++) {
        if (b[i] < 0x20 || b[i] > 0x7E) return -1;
        out[i] = (char)b[i];
    }
    out[len] = '\0';
    return 0;
}

int forth_atom_format(const ForthAtom *atom, char *out, size_t cap) {
    char detail[96];
    int wrote;
    if (!atom || !out || cap == 0) return -1;
    out[0] = '\0';
    if (atom->tag == 2 && literal_text(atom->bytes, atom->len, detail, sizeof detail) == 0) {
        wrote = rt_snprintf(out, cap, "literal %s", detail);
    } else if (atom->tag == 1 && symbol_text(atom->bytes, atom->len, detail, sizeof detail) == 0) {
        wrote = rt_snprintf(out, cap, "symbol %s", detail);
    } else {
        wrote = rt_snprintf(out, cap, "atom");
    }
    return fits(wrote, cap) ? 0 : -1;
}

/* Detail shown after a LATOM opcode. Literals print their value. */
static int atom_ref_text(const ForthAtom *atoms, uint16_t natoms, unsigned index,
                         char *out, size_t cap) {
    const ForthAtom *a;
    if (!atoms || index >= natoms || !out || cap == 0) return -1;
    a = &atoms[index];
    if (a->tag == 2 && literal_text(a->bytes, a->len, out, cap) == 0) return 0;
    if (a->tag == 1 && symbol_text(a->bytes, a->len, out, cap) == 0) return 0;
    return -1;
}

size_t forth_fcode_step(const uint8_t *code, size_t len, size_t i, int *is_exit) {
    uint8_t op;
    size_t n;

    if (is_exit) *is_exit = 0;
    if (!code || i >= len) return 0;
    op = code[i];
    n = i + 1;
    if (op == FORTH_TOK_EXIT) {
        if (is_exit) *is_exit = 1;
        return n;
    }
    if (op == FORTH_TOK_BLIT) {
        if (n + 4 > len) return 0;
        return n + 4;
    }
    if (op == FORTH_TOK_BTICK) {
        if (n + 2 > len) return 0;
        return n + 2;
    }
    if (op == FORTH_TOK_BQUOTE) {
        uint8_t count;
        if (n >= len) return 0;
        count = code[n];
        if (n + 1u + (size_t)count > len) return 0;
        return n + 1u + (size_t)count;
    }
    if ((op >= FORTH_TOK_PFX_EXT1 && op <= FORTH_TOK_PFX_EXT5) ||
        op == FORTH_TOK_PFX_BSF ||
        (op >= FORTH_TOK_PFX_USER0 && op <= FORTH_TOK_PFX_USER7)) {
        if (n >= len) return 0;
        return n + 1;
    }
    if (op == FORTH_TOK_PFX_VENDOR) {
        uint8_t sub;
        if (n >= len) return 0;
        sub = code[n];
        n += 1;
        if (sub == FORTH_VEND_LIT8) {
            if (n >= len) return 0;
            return n + 1;
        }
        if (sub == FORTH_VEND_LIT64) {
            if (n + 8 > len) return 0;
            return n + 8;
        }
        if (sub == FORTH_VEND_LATOM) {
            if (n >= len) return 0;
            return n + 1;
        }
        return n;
    }
    if (op == FORTH_TOK_BBRANCH || op == FORTH_TOK_BQBRANCH ||
        op == FORTH_TOK_BLOOP || op == FORTH_TOK_BPLOOP ||
        op == FORTH_TOK_BDO || op == FORTH_TOK_BQDO ||
        op == FORTH_TOK_BOF || op == FORTH_TOK_BENDOF) {
        if (n + 2 > len) return 0;
        return n + 2;
    }
    if (op == FORTH_TOK_START0 || op == FORTH_TOK_START1 ||
        op == FORTH_TOK_START2 || op == FORTH_TOK_START4) {
        if (n + 7 > len) return 0;
        return n + 7;
    }
    return n;
}

static const char *op_name(uint8_t op) {
    switch (op) {
    case FORTH_TOK_END: return "end";
    case FORTH_TOK_BLIT: return "b(lit)";
    case FORTH_TOK_BTICK: return "b(')";
    case FORTH_TOK_BQUOTE: return "b(\")";
    case FORTH_TOK_BBRANCH: return "bbranch";
    case FORTH_TOK_BQBRANCH: return "b?branch";
    case FORTH_TOK_BLOOP: return "b(loop)";
    case FORTH_TOK_BPLOOP: return "b(+loop)";
    case FORTH_TOK_BDO: return "b(do)";
    case FORTH_TOK_BQDO: return "b(?do)";
    case FORTH_TOK_I: return "i";
    case FORTH_TOK_J: return "j";
    case FORTH_TOK_BLEAVE: return "b(leave)";
    case FORTH_TOK_BOF: return "b(of)";
    case FORTH_TOK_EXECUTE: return "execute";
    case FORTH_TOK_PLUS: return "+";
    case FORTH_TOK_MINUS: return "-";
    case FORTH_TOK_MULT: return "*";
    case FORTH_TOK_DIV: return "/";
    case FORTH_TOK_MOD: return "mod";
    case FORTH_TOK_AND: return "and";
    case FORTH_TOK_OR: return "or";
    case FORTH_TOK_XOR: return "xor";
    case FORTH_TOK_INVERT: return "invert";
    case FORTH_TOK_LSHIFT: return "lshift";
    case FORTH_TOK_RSHIFT: return "rshift";
    case FORTH_TOK_NEGATE: return "negate";
    case FORTH_TOK_ABS: return "abs";
    case FORTH_TOK_MIN: return "min";
    case FORTH_TOK_MAX: return "max";
    case FORTH_TOK_TO_R: return ">r";
    case FORTH_TOK_R_FROM: return "r>";
    case FORTH_TOK_R_FETCH: return "r@";
    case FORTH_TOK_EXIT: return "exit";
    case FORTH_TOK_ZERO_EQ: return "0=";
    case FORTH_TOK_EQ: return "=";
    case FORTH_TOK_DROP: return "drop";
    case FORTH_TOK_DUP: return "dup";
    case FORTH_TOK_OVER: return "over";
    case FORTH_TOK_SWAP: return "swap";
    case FORTH_TOK_ROT: return "rot";
    case FORTH_TOK_FETCH: return "@";
    case FORTH_TOK_STORE: return "!";
    case FORTH_TOK_CONST_M1: return "-1";
    case FORTH_TOK_CONST_0: return "0";
    case FORTH_TOK_CONST_1: return "1";
    case FORTH_TOK_CONST_2: return "2";
    case FORTH_TOK_CONST_3: return "3";
    case FORTH_TOK_CONST_BL: return "bl";
    case FORTH_TOK_BCASE: return "b(case)";
    case FORTH_TOK_BENDCASE: return "b(endcase)";
    case FORTH_TOK_BENDOF: return "b(endof)";
    default: return 0;
    }
}

static int emit_text(char *out, size_t cap, size_t *used, const char *fmt, ...) {
    char line[128];
    va_list ap;
    int wrote;
    size_t len;

    va_start(ap, fmt);
    wrote = rt_vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (wrote < 0) return -1;
    len = (size_t)wrote;
    if (len >= sizeof line) len = sizeof line - 1;
    if (*used + len + 1 > cap) return -1;
    rt_memcpy_scalar(out + *used, line, len);
    *used += len;
    out[*used] = '\0';
    return 0;
}

int forth_disassemble_atoms(const uint8_t *code, size_t len,
                            const ForthAtom *atoms, uint16_t natoms,
                            char *out, size_t cap) {
    size_t i = 0;
    size_t used = 0;

    if (!out || cap == 0) return -1;
    out[0] = '\0';
    if (!code && len != 0) return -1;
    while (i < len) {
        int is_exit = 0;
        size_t next;
        uint8_t op;
        const char *name;
        int rc;

        next = forth_fcode_step(code, len, i, &is_exit);
        if (next == 0 || next <= i) return -1;
        op = code[i];
        name = op_name(op);
        if (op == FORTH_TOK_PFX_VENDOR && i + 2 < next &&
            code[i + 1] == FORTH_VEND_LIT8) {
            rc = emit_text(out, cap, &used, "%04x  lit8 %d\n",
                           (unsigned)i, (int)(int8_t)code[i + 2]);
        } else if (op == FORTH_TOK_PFX_VENDOR && next >= i + 3 &&
                   code[i + 1] == FORTH_VEND_LATOM) {
            char detail[80];
            unsigned ai = code[i + 2];
            if (atom_ref_text(atoms, natoms, ai, detail, sizeof detail) == 0) {
                rc = emit_text(out, cap, &used, "%04x  lit-atom %u  %s\n",
                               (unsigned)i, ai, detail);
            } else {
                rc = emit_text(out, cap, &used, "%04x  lit-atom %u\n",
                               (unsigned)i, ai);
            }
        } else if (op == FORTH_TOK_BLIT && next >= i + 5) {
            rc = emit_text(out, cap, &used, "%04x  b(lit) %ld\n",
                           (unsigned)i, (long)read_i32(code + i + 1));
        } else if (op == FORTH_TOK_BBRANCH || op == FORTH_TOK_BQBRANCH ||
                   op == FORTH_TOK_BLOOP || op == FORTH_TOK_BPLOOP ||
                   op == FORTH_TOK_BDO || op == FORTH_TOK_BQDO ||
                   op == FORTH_TOK_BOF || op == FORTH_TOK_BENDOF) {
            rc = emit_text(out, cap, &used, "%04x  %s %d\n",
                           (unsigned)i, name ? name : "branch",
                           (int)read_i16(code + i + 1));
        } else if (op >= FORTH_TOK_PFX_USER0 && op <= FORTH_TOK_PFX_USER7 &&
                   next >= i + 2) {
            rc = emit_text(out, cap, &used, "%04x  user %02x%02x\n",
                           (unsigned)i, (unsigned)op, (unsigned)code[i + 1]);
        } else if (name) {
            rc = emit_text(out, cap, &used, "%04x  %s\n", (unsigned)i, name);
        } else {
            rc = emit_text(out, cap, &used, "%04x  token %02x\n",
                           (unsigned)i, (unsigned)op);
        }
        if (rc != 0) return -1;
        i = next;
        (void)is_exit;
    }
    return 0;
}

int forth_disassemble(const uint8_t *code, size_t len, char *out, size_t cap) {
    return forth_disassemble_atoms(code, len, NULL, 0, out, cap);
}
