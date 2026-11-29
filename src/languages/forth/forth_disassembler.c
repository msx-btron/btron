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

/* Mnemonic only. The address and the newline belong to the full listing. */
static int format_insn(const uint8_t *code, size_t i, size_t next,
                       const ForthAtom *atoms, uint16_t natoms,
                       char *out, size_t cap) {
    uint8_t op;
    const char *name;
    int wrote;

    if (!out || cap == 0) return -1;
    out[0] = '\0';
    op = code[i];
    name = op_name(op);
    if (op == FORTH_TOK_PFX_VENDOR && i + 2 < next &&
        code[i + 1] == FORTH_VEND_LIT8) {
        wrote = rt_snprintf(out, cap, "lit8 %d", (int)(int8_t)code[i + 2]);
    } else if (op == FORTH_TOK_PFX_VENDOR && next >= i + 10 &&
               code[i + 1] == FORTH_VEND_LIT64) {
        wrote = rt_snprintf(out, cap, "lit64 %lld", (long long)read_i64(code + i + 2));
    } else if (op == FORTH_TOK_PFX_VENDOR && next >= i + 3 &&
               code[i + 1] == FORTH_VEND_LATOM) {
        char detail[80];
        unsigned ai = code[i + 2];
        if (atom_ref_text(atoms, natoms, ai, detail, sizeof detail) == 0) {
            wrote = rt_snprintf(out, cap, "lit-atom %u  %s", ai, detail);
        } else {
            wrote = rt_snprintf(out, cap, "lit-atom %u", ai);
        }
    } else if (op == FORTH_TOK_BLIT && next >= i + 5) {
        wrote = rt_snprintf(out, cap, "b(lit) %ld", (long)read_i32(code + i + 1));
    } else if (op == FORTH_TOK_BBRANCH || op == FORTH_TOK_BQBRANCH ||
               op == FORTH_TOK_BLOOP || op == FORTH_TOK_BPLOOP ||
               op == FORTH_TOK_BDO || op == FORTH_TOK_BQDO ||
               op == FORTH_TOK_BOF || op == FORTH_TOK_BENDOF) {
        wrote = rt_snprintf(out, cap, "%s %d", name ? name : "branch",
                            (int)read_i16(code + i + 1));
    } else if (op >= FORTH_TOK_PFX_USER0 && op <= FORTH_TOK_PFX_USER7 &&
               next >= i + 2) {
        wrote = rt_snprintf(out, cap, "user %02x%02x",
                            (unsigned)op, (unsigned)code[i + 1]);
    } else if (op == FORTH_TOK_BQUOTE && next >= i + 2) {
        wrote = rt_snprintf(out, cap, "b(\") %u", (unsigned)code[i + 1]);
    } else if (((op >= FORTH_TOK_PFX_EXT1 && op <= FORTH_TOK_PFX_EXT5) ||
                op == FORTH_TOK_PFX_BSF) && next >= i + 2) {
        wrote = rt_snprintf(out, cap, "pfx %02x %02x",
                            (unsigned)op, (unsigned)code[i + 1]);
    } else if (name) {
        wrote = rt_snprintf(out, cap, "%s", name);
    } else {
        wrote = rt_snprintf(out, cap, "token %02x", (unsigned)op);
    }
    return fits(wrote, cap) ? 0 : -1;
}

int forth_disassemble_one(const uint8_t *code, size_t len, size_t i,
                          const ForthAtom *atoms, uint16_t natoms,
                          char *out, size_t cap, size_t *out_len) {
    int is_exit = 0;
    size_t next;

    if (!out || cap == 0 || !out_len) return -1;
    if (!code || i >= len) return -1;
    next = forth_fcode_step(code, len, i, &is_exit);
    (void)is_exit;
    if (next == 0 || next <= i || next > len) return -1;
    if (format_insn(code, i, next, atoms, natoms, out, cap) != 0) return -1;
    *out_len = next - i;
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
        char mnem[128];

        next = forth_fcode_step(code, len, i, &is_exit);
        (void)is_exit;
        if (next == 0 || next <= i) return -1;
        if (format_insn(code, i, next, atoms, natoms, mnem, sizeof mnem) != 0) return -1;
        if (emit_text(out, cap, &used, "%04x  %s\n", (unsigned)i, mnem) != 0) return -1;
        i = next;
    }
    return 0;
}

int forth_disassemble(const uint8_t *code, size_t len, char *out, size_t cap) {
    return forth_disassemble_atoms(code, len, NULL, 0, out, cap);
}

/* Version-4 container. Same bounds the loader accepts. Cell size is not
 * checked: this viewer does not execute the image. */
#define FBC_VIEW_HDR     22u
#define FBC_VIEW_VER     4u
#define FBC_VIEW_WORDS   64u
#define FBC_VIEW_ATOMS   128u
#define FBC_VIEW_IMPORTS 64u

static uint16_t read_u16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t read_u32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int write_text(char *out, size_t cap, const char *fmt, ...) {
    va_list ap;
    int wrote;
    va_start(ap, fmt);
    wrote = rt_vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return fits(wrote, cap) ? 0 : -1;
}

static int magic_fbc(const uint8_t *image, size_t len) {
    return image && len >= 4 &&
           image[0] == 'F' && image[1] == 'B' && image[2] == 'C' && image[3] == '1';
}

static int header_row(const uint8_t *image, size_t at, char *out, size_t cap, size_t *out_len) {
    static const size_t ends[10] = { 4, 5, 6, 8, 10, 12, 16, 18, 20, 22 };
    int field;
    uint16_t entry;

    for (field = 0; field < 10; field++) {
        if (at >= ends[field]) continue;
        *out_len = ends[field] - at;
        switch (field) {
        case 0: return write_text(out, cap, "FBC1");
        case 1: return write_text(out, cap, "version %u", (unsigned)image[4]);
        case 2: return write_text(out, cap, "cell %u", (unsigned)image[5]);
        case 3: return write_text(out, cap, "words %u", (unsigned)read_u16(image + 6));
        case 4:
            entry = read_u16(image + 8);
            if (entry == 0xFFFFu) return write_text(out, cap, "entry none");
            return write_text(out, cap, "entry %u", (unsigned)entry);
        case 5: return write_text(out, cap, "prelude %u", (unsigned)read_u16(image + 10));
        case 6: return write_text(out, cap, "lead %lu", (unsigned long)read_u32(image + 12));
        case 7: return write_text(out, cap, "user-base %u", (unsigned)read_u16(image + 16));
        case 8: return write_text(out, cap, "atoms %u", (unsigned)read_u16(image + 18));
        default: return write_text(out, cap, "imports %u", (unsigned)read_u16(image + 20));
        }
    }
    return -1;
}

typedef struct {
    size_t off;
    uint8_t tag;
    uint8_t len;
} FbcViewAtom;

static int copy_symbol(const uint8_t *image, const FbcViewAtom *atom, char *dst, size_t cap) {
    if (!atom || atom->tag != 1) return -1;
    return symbol_text(image + atom->off, atom->len, dst, cap);
}

/* 0 when `at` falls in a described span. -1 when the container is truncated. */
static int fbc_view(const uint8_t *image, size_t len, size_t at,
                    char *out, size_t cap, size_t *out_len) {
    FbcViewAtom atoms[FBC_VIEW_ATOMS];
    uint16_t natoms, nimports, nwords, boot_len, i;
    size_t o;

    if (at < FBC_VIEW_HDR) return header_row(image, at, out, cap, out_len);
    natoms = read_u16(image + 18);
    nimports = read_u16(image + 20);
    nwords = read_u16(image + 6);
    boot_len = read_u16(image + 10);
    if (natoms > FBC_VIEW_ATOMS || nimports > FBC_VIEW_IMPORTS || nwords > FBC_VIEW_WORDS)
        return -1;
    o = FBC_VIEW_HDR;
    for (i = 0; i < natoms; i++) {
        uint8_t tag, alen;
        size_t begin;
        if (o + 2 > len) return -1;
        tag = image[o];
        alen = image[o + 1];
        if ((tag != 1 && tag != 2) || alen == 0 || o + 2u + (size_t)alen > len) return -1;
        begin = o;
        atoms[i].off = o + 2;
        atoms[i].tag = tag;
        atoms[i].len = alen;
        o += 2u + (size_t)alen;
        if (at < o) {
            ForthAtom one;
            char detail[96];
            one.tag = tag;
            one.len = alen;
            one.bytes = image + begin + 2;
            if (forth_atom_format(&one, detail, sizeof detail) != 0) {
                detail[0] = '\0';
                (void)rt_snprintf(detail, sizeof detail, "atom");
            }
            *out_len = o - at;
            return write_text(out, cap, "atom %u %s", (unsigned)i, detail);
        }
    }
    for (i = 0; i < nimports; i++) {
        uint16_t tok, ma, na;
        if (o + 6 > len) return -1;
        tok = read_u16(image + o);
        ma = read_u16(image + o + 2);
        na = read_u16(image + o + 4);
        if (ma >= natoms || na >= natoms) return -1;
        if (atoms[ma].tag != 1 || atoms[na].tag != 1) return -1;
        if (at < o + 6) {
            char mod[40];
            char name[40];
            *out_len = (o + 6) - at;
            if (copy_symbol(image, &atoms[ma], mod, sizeof mod) == 0 &&
                copy_symbol(image, &atoms[na], name, sizeof name) == 0) {
                return write_text(out, cap, "import %u %s %s", (unsigned)tok, mod, name);
            }
            return write_text(out, cap, "import %u", (unsigned)tok);
        }
        o += 6;
    }
    for (i = 0; i < nwords; i++) {
        uint8_t namelen, k;
        uint16_t comp, raw;
        size_t name_at, body_at, tail_at;
        char name[32];
        int name_ok;
        if (o >= len) return -1;
        namelen = image[o];
        if (namelen < 1 || namelen > 31 || o + 1u + (size_t)namelen + 4u > len) return -1;
        name_at = o;
        name_ok = 1;
        for (k = 0; k < namelen; k++) {
            uint8_t ch = image[name_at + 1u + k];
            if (ch < 0x20 || ch > 0x7E) name_ok = 0;
            name[k] = (char)ch;
        }
        name[namelen] = '\0';
        if (!name_ok) {
            name[0] = '?';
            name[1] = '\0';
        }
        o += 1u + (size_t)namelen;
        comp = read_u16(image + o);
        raw = read_u16(image + o + 2);
        o += 4;
        if (comp == 0 || raw == 0 || o + (size_t)comp + 4u > len) return -1;
        body_at = o;
        tail_at = o + (size_t)comp;
        o = tail_at + 4u;
        if (at < body_at) {
            *out_len = body_at - at;
            return write_text(out, cap, "word %s  comp %u raw %u",
                              name, (unsigned)comp, (unsigned)raw);
        }
        if (at < tail_at) {
            ForthAtom view[FBC_VIEW_ATOMS];
            size_t ip = 0;
            size_t steps = 0;
            uint16_t ai;
            for (ai = 0; ai < natoms; ai++) {
                view[ai].tag = atoms[ai].tag;
                view[ai].len = atoms[ai].len;
                view[ai].bytes = image + atoms[ai].off;
            }
            while (ip < (size_t)comp && steps < (size_t)comp) {
                int is_exit = 0;
                size_t next = forth_fcode_step(image + body_at, comp, ip, &is_exit);
                size_t insn_len = 0;
                (void)is_exit;
                if (next == 0 || next <= ip || next > (size_t)comp) return -1;
                if (at < body_at + next) {
                    if (forth_disassemble_one(image + body_at, comp, ip, view, natoms,
                                              out, cap, &insn_len) != 0) return -1;
                    *out_len = (body_at + next) - at;
                    return 0;
                }
                ip = next;
                steps++;
            }
            return -1;
        }
        if (at < o) {
            *out_len = o - at;
            return write_text(out, cap, "tail %lu", (unsigned long)read_u32(image + tail_at));
        }
    }
    if (o > len || o + (size_t)boot_len != len) {
        if (at < len) {
            *out_len = 1;
            return write_text(out, cap, "byte %02X", (unsigned)image[at]);
        }
        return -1;
    }
    if (boot_len == 0) return -1;
    {
        size_t p;
        for (p = o; p < o + (size_t)boot_len; p++) {
            int last = (p + 1u == o + (size_t)boot_len);
            if (image[p] != '\n' && !last) continue;
            if (at < p + 1u) {
                char shown[49];
                size_t n = 0;
                size_t s;
                size_t from = at;
                /* Show the line text. A cursor in the middle still names the line. */
                while (from > o && image[from - 1u] != '\n') from--;
                for (s = from; s <= p && n + 1u < sizeof shown; s++) {
                    uint8_t ch = image[s];
                    if (ch == '\n' || ch == '\r') break;
                    shown[n++] = (ch >= 0x20 && ch <= 0x7E) ? (char)ch : '.';
                }
                shown[n] = '\0';
                *out_len = (p + 1u) - at;
                return write_text(out, cap, "prelude %s", shown);
            }
        }
    }
    return -1;
}

int forth_disassemble_at(const uint8_t *image, size_t len, size_t at,
                         char *out, size_t cap, size_t *out_len) {
    if (!image || !out || cap == 0 || !out_len || at >= len) return -1;
    out[0] = '\0';
    if (magic_fbc(image, len)) {
        if (len >= FBC_VIEW_HDR && image[4] == FBC_VIEW_VER) {
            if (fbc_view(image, len, at, out, cap, out_len) == 0) return 0;
        } else if (at < 4) {
            *out_len = 4u - at;
            return write_text(out, cap, "FBC1");
        } else if (at == 4 && len > 4) {
            *out_len = 1;
            return write_text(out, cap, "version %u", (unsigned)image[4]);
        }
        *out_len = 1;
        return write_text(out, cap, "byte %02X", (unsigned)image[at]);
    }
    return forth_disassemble_one(image, len, at, NULL, 0, out, cap, out_len);
}
