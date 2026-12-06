/*
 * B-System BTRON3 / T-FW — forth_disassembler.c
 * IEEE 1275 FCode stepper and text listing. No dictionary, no execution.
 * An integer literal prints as its mnemonic and a 0x field padded to the
 * operand width: b(lit).32 is 8 digits, b(lit).16 is 4, b(lit).8 is 2,
 * and b(lit).64 is 16.
 * String bytes print as "text". Valid UTF-8 is copied through, including
 * export names and import linkage. A tag-1 atom longer than 16 bytes
 * wraps on a character boundary. A LATOM or ATOM16 site prints the atom
 * it names, not the index. Opcode 0x10 lists as b(lit).32. Opcode 0x06 is the
 * vendor prefix; 0x06 0x10 is words. Unknown extensions keep the sub-byte.
 * Images are version 7. An export record is 11 bytes. In one word, calls,
 * b('), and in-body branches share digits in order of first target.
 * A branch names the instruction
 * it reaches (a function name, or exit) instead of the raw offset.
 * Keys 1..9 are the first nine. Key 0 is the tenth. The same target
 * keeps its digit. Any byte of that word follows the chosen jump.
 * The version row lists extension regions the bodies actually execute.
 * Memory and formatting go through src/rt/common/scalar.
 */

#include <btron/forth_vm.h>
#include <btron/bsf.h>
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

/* "b(lit) 0x00000090". digits is the operand width in hex places.
 * The magnitude of INT64_MIN is the unsigned wrap, not a negate. */
static int hex_operand(char *out, size_t cap, const char *mnem, int64_t v, int digits) {
    int wrote;
    if (!out || cap == 0 || !mnem || digits < 1 || digits > 16) return -1;
    if (v < 0) {
        uint64_t mag = (uint64_t)0 - (uint64_t)v;
        wrote = rt_snprintf(out, cap, "%s -0x%0*llX", mnem, digits,
                            (unsigned long long)mag);
    } else {
        wrote = rt_snprintf(out, cap, "%s 0x%0*llX", mnem, digits,
                            (unsigned long long)v);
    }
    return fits(wrote, cap) ? 0 : -1;
}

/* One UTF-8 scalar, or 0. ASCII, overlongs, and surrogates are rejected. */
static unsigned utf8_seq(const uint8_t *b, unsigned len) {
    unsigned need, i;
    uint32_t cp;
    uint8_t c;
    if (!b || len == 0u) return 0u;
    c = b[0];
    if (c < 0xC2u || c > 0xF4u) return 0u;
    if (c < 0xE0u) { need = 2u; cp = c & 0x1Fu; }
    else if (c < 0xF0u) { need = 3u; cp = c & 0x0Fu; }
    else { need = 4u; cp = c & 0x07u; }
    if (len < need) return 0u;
    for (i = 1u; i < need; i++) {
        if ((b[i] & 0xC0u) != 0x80u) return 0u;
        cp = (cp << 6) | (uint32_t)(b[i] & 0x3Fu);
    }
    if (need == 3u) {
        if (c == 0xE0u && b[1] < 0xA0u) return 0u;
        if (c == 0xEDu && b[1] >= 0xA0u) return 0u;
    } else if (need == 4u) {
        if (c == 0xF0u && b[1] < 0x90u) return 0u;
        if (c == 0xF4u && b[1] >= 0x90u) return 0u;
        if (cp > 0x10FFFFu) return 0u;
    }
    return need;
}

/* "text", with \\ and \" escaped. Valid UTF-8 is copied through.
 * A byte that is not printable ASCII and not a UTF-8 scalar is \xNN. */
static int quote_bytes(const uint8_t *b, uint8_t len, char *out, size_t cap) {
    size_t n = 0;
    unsigned i = 0;
    static const char hexd[] = "0123456789ABCDEF";
    if (!out || cap < 3 || (len > 0 && !b)) return -1;
    out[n++] = '"';
    while (i < len) {
        char esc[4];
        size_t k;
        unsigned seq = 1u;
        uint8_t c = b[i];
        if (c == '\\' || c == '"') {
            esc[0] = '\\';
            esc[1] = (char)c;
            k = 2;
        } else if (c >= 0x20 && c <= 0x7E) {
            esc[0] = (char)c;
            k = 1;
        } else if ((seq = utf8_seq(b + i, (unsigned)len - i)) >= 2u) {
            if (n + seq + 2u > cap) return -1;
            rt_memcpy_scalar(out + n, b + i, seq);
            n += seq;
            i += seq;
            continue;
        } else {
            esc[0] = '\\';
            esc[1] = 'x';
            esc[2] = hexd[c >> 4];
            esc[3] = hexd[c & 15];
            k = 4;
            seq = 1u;
        }
        if (n + k + 2u > cap) return -1;
        rt_memcpy_scalar(out + n, esc, k);
        n += k;
        i += seq;
    }
    out[n++] = '"';
    out[n] = '\0';
    return 0;
}

/* Known literal encodings: b(lit)+4 and vendor LIT64+8. */
static int literal_text(const uint8_t *b, uint8_t len, char *out, size_t cap) {
    if (!b || !out || cap == 0 || len == 0) return -1;
    if (len == 5 && b[0] == FORTH_TOK_BLIT)
        return hex_operand(out, cap, "b(lit).32", read_i32(b + 1), 8);
    if (len == 10 && b[0] == FORTH_TOK_PFX_VENDOR && b[1] == FORTH_VEND_LIT64)
        return hex_operand(out, cap, "b(lit).64", read_i64(b + 2), 16);
    return -1;
}

/* Unquoted atom text. Printable ASCII and UTF-8 pass through. */
static int symbol_text(const uint8_t *b, uint8_t len, char *out, size_t cap) {
    unsigned i = 0;
    if (!b || !out || cap == 0 || len == 0 || (size_t)len + 1u > cap) return -1;
    while (i < len) {
        unsigned seq;
        uint8_t c = b[i];
        if (c >= 0x20 && c <= 0x7E) seq = 1u;
        else if ((seq = utf8_seq(b + i, (unsigned)len - i)) >= 2u) {
        } else return -1;
        i += seq;
    }
    rt_memcpy_scalar(out, b, len);
    out[len] = '\0';
    return 0;
}

/* One tag-1 atom row: at most 16 bytes, on a UTF-8 boundary. */
static size_t tag1_row(const uint8_t *image, size_t rec, size_t rec_end, size_t at) {
    size_t str = rec + 2u;
    size_t budget;
    size_t limit;
    size_t q;
    if (!image || at >= rec_end) return 1u;
    budget = rec_end - at;
    if (budget > 16u) budget = 16u;
    limit = at + budget;
    q = at;
    while (q < limit) {
        unsigned n;
        if (q < str) { q++; continue; }
        n = utf8_seq(image + q, (unsigned)(rec_end - q));
        if (n < 2u) n = 1u;
        if (q + n > limit) break;
        q += n;
    }
    if (q <= at) return 1u;
    return q - at;
}

int forth_atom_format(const ForthAtom *atom, char *out, size_t cap) {
    char detail[96];
    int wrote;
    if (!atom || !out || cap == 0) return -1;
    out[0] = '\0';
    if (atom->tag == 2 && literal_text(atom->bytes, atom->len, detail, sizeof detail) == 0) {
        wrote = rt_snprintf(out, cap, "%s", detail);
    } else if (atom->tag == 1 && quote_bytes(atom->bytes, atom->len, out, cap) == 0) {
        return 0;
    } else {
        wrote = rt_snprintf(out, cap, "atom");
    }
    return fits(wrote, cap) ? 0 : -1;
}

/* Value of one atom. Numbers keep their mnemonic. Symbols are "text". */
static int atom_ref_text(const ForthAtom *atoms, uint16_t natoms, unsigned index,
                         char *out, size_t cap) {
    const ForthAtom *a;
    if (!atoms || index >= natoms || !out || cap == 0) return -1;
    a = &atoms[index];
    if (a->tag == 2 && literal_text(a->bytes, a->len, out, cap) == 0) return 0;
    if (a->tag == 1 && quote_bytes(a->bytes, a->len, out, cap) == 0) return 0;
    return -1;
}

/* One row per opcode. Step length and the mnemonic both come from here.
 * A future opcode or user extension is one new row; unknown bytes stay visible. */
typedef struct {
    uint8_t op;
    uint8_t form;
    const char *name;
} DisOp;

static const DisOp k_op[] = {
    { FORTH_TOK_END, FORTH_DIS_BYTE, "end" },
    { FORTH_TOK_PFX_EXT1, FORTH_DIS_SUB, "ext1" },
    { FORTH_TOK_PFX_EXT2, FORTH_DIS_SUB, "ext2" },
    { FORTH_TOK_PFX_EXT3, FORTH_DIS_SUB, "ext3" },
    { FORTH_TOK_PFX_EXT4, FORTH_DIS_SUB, "ext4" },
    { FORTH_TOK_PFX_EXT5, FORTH_DIS_SUB, "ext5" },
    { FORTH_TOK_PFX_VENDOR, FORTH_DIS_SUB, "vendor" },
    { FORTH_TOK_PFX_BSF, FORTH_DIS_SUB, "bsf" },
    { FORTH_TOK_PFX_USER0, FORTH_DIS_USER, "user" },
    { 0x09, FORTH_DIS_USER, "user" },
    { 0x0A, FORTH_DIS_USER, "user" },
    { 0x0B, FORTH_DIS_USER, "user" },
    { 0x0C, FORTH_DIS_USER, "user" },
    { 0x0D, FORTH_DIS_USER, "user" },
    { 0x0E, FORTH_DIS_USER, "user" },
    { FORTH_TOK_PFX_USER7, FORTH_DIS_USER, "user" },
    { FORTH_TOK_BLIT, FORTH_DIS_LIT32, "b(lit).32" },
    { FORTH_TOK_BTICK, FORTH_DIS_TOK16, "b(')" },
    { FORTH_TOK_BQUOTE, FORTH_DIS_STR, "b(\")" },
    { FORTH_TOK_BBRANCH, FORTH_DIS_OFF16, "bbranch" },
    { FORTH_TOK_BQBRANCH, FORTH_DIS_OFF16, "b?branch" },
    { FORTH_TOK_BLOOP, FORTH_DIS_OFF16, "b(loop)" },
    { FORTH_TOK_BPLOOP, FORTH_DIS_OFF16, "b(+loop)" },
    { FORTH_TOK_BDO, FORTH_DIS_OFF16, "b(do)" },
    { FORTH_TOK_BQDO, FORTH_DIS_OFF16, "b(?do)" },
    { FORTH_TOK_I, FORTH_DIS_BYTE, "i" },
    { FORTH_TOK_J, FORTH_DIS_BYTE, "j" },
    { FORTH_TOK_BLEAVE, FORTH_DIS_BYTE, "b(leave)" },
    { FORTH_TOK_BOF, FORTH_DIS_OFF16, "b(of)" },
    { FORTH_TOK_EXECUTE, FORTH_DIS_BYTE, "execute" },
    { FORTH_TOK_PLUS, FORTH_DIS_BYTE, "+" },
    { FORTH_TOK_MINUS, FORTH_DIS_BYTE, "-" },
    { FORTH_TOK_MULT, FORTH_DIS_BYTE, "*" },
    { FORTH_TOK_DIV, FORTH_DIS_BYTE, "/" },
    { FORTH_TOK_MOD, FORTH_DIS_BYTE, "mod" },
    { FORTH_TOK_AND, FORTH_DIS_BYTE, "and" },
    { FORTH_TOK_OR, FORTH_DIS_BYTE, "or" },
    { FORTH_TOK_XOR, FORTH_DIS_BYTE, "xor" },
    { FORTH_TOK_INVERT, FORTH_DIS_BYTE, "invert" },
    { FORTH_TOK_LSHIFT, FORTH_DIS_BYTE, "lshift" },
    { FORTH_TOK_RSHIFT, FORTH_DIS_BYTE, "rshift" },
    { FORTH_TOK_ARSHIFT, FORTH_DIS_BYTE, ">>a" },
    { FORTH_TOK_SLASH_MOD, FORTH_DIS_BYTE, "/mod" },
    { FORTH_TOK_U_SLASH_MOD, FORTH_DIS_BYTE, "u/mod" },
    { FORTH_TOK_NEGATE, FORTH_DIS_BYTE, "negate" },
    { FORTH_TOK_ABS, FORTH_DIS_BYTE, "abs" },
    { FORTH_TOK_MIN, FORTH_DIS_BYTE, "min" },
    { FORTH_TOK_MAX, FORTH_DIS_BYTE, "max" },
    { FORTH_TOK_TO_R, FORTH_DIS_BYTE, ">r" },
    { FORTH_TOK_R_FROM, FORTH_DIS_BYTE, "r>" },
    { FORTH_TOK_R_FETCH, FORTH_DIS_BYTE, "r@" },
    { FORTH_TOK_EXIT, FORTH_DIS_BYTE, "exit" },
    { FORTH_TOK_ZERO_EQ, FORTH_DIS_BYTE, "0=" },
    { FORTH_TOK_ZERO_NEQ, FORTH_DIS_BYTE, "0<>" },
    { FORTH_TOK_ZERO_LT, FORTH_DIS_BYTE, "0<" },
    { FORTH_TOK_ZERO_LE, FORTH_DIS_BYTE, "0<=" },
    { FORTH_TOK_ZERO_GT, FORTH_DIS_BYTE, "0>" },
    { FORTH_TOK_ZERO_GE, FORTH_DIS_BYTE, "0>=" },
    { FORTH_TOK_LT, FORTH_DIS_BYTE, "<" },
    { FORTH_TOK_GT, FORTH_DIS_BYTE, ">" },
    { FORTH_TOK_EQ, FORTH_DIS_BYTE, "=" },
    { FORTH_TOK_NEQ, FORTH_DIS_BYTE, "<>" },
    { FORTH_TOK_U_GT, FORTH_DIS_BYTE, "u>" },
    { FORTH_TOK_U_LE, FORTH_DIS_BYTE, "u<=" },
    { FORTH_TOK_U_LT, FORTH_DIS_BYTE, "u<" },
    { FORTH_TOK_U_GE, FORTH_DIS_BYTE, "u>=" },
    { FORTH_TOK_GE, FORTH_DIS_BYTE, ">=" },
    { FORTH_TOK_LE, FORTH_DIS_BYTE, "<=" },
    { FORTH_TOK_BETWEEN, FORTH_DIS_BYTE, "between" },
    { FORTH_TOK_WITHIN, FORTH_DIS_BYTE, "within" },
    { FORTH_TOK_DROP, FORTH_DIS_BYTE, "drop" },
    { FORTH_TOK_DUP, FORTH_DIS_BYTE, "dup" },
    { FORTH_TOK_OVER, FORTH_DIS_BYTE, "over" },
    { FORTH_TOK_SWAP, FORTH_DIS_BYTE, "swap" },
    { FORTH_TOK_ROT, FORTH_DIS_BYTE, "rot" },
    { FORTH_TOK_MINUS_ROT, FORTH_DIS_BYTE, "-rot" },
    { FORTH_TOK_TUCK, FORTH_DIS_BYTE, "tuck" },
    { FORTH_TOK_NIP, FORTH_DIS_BYTE, "nip" },
    { FORTH_TOK_PICK, FORTH_DIS_BYTE, "pick" },
    { FORTH_TOK_ROLL, FORTH_DIS_BYTE, "roll" },
    { FORTH_TOK_QDUP, FORTH_DIS_BYTE, "?dup" },
    { FORTH_TOK_DEPTH, FORTH_DIS_BYTE, "depth" },
    { FORTH_TOK_TWO_DROP, FORTH_DIS_BYTE, "2drop" },
    { FORTH_TOK_TWO_DUP, FORTH_DIS_BYTE, "2dup" },
    { FORTH_TOK_TWO_OVER, FORTH_DIS_BYTE, "2over" },
    { FORTH_TOK_TWO_SWAP, FORTH_DIS_BYTE, "2swap" },
    { FORTH_TOK_TWO_ROT, FORTH_DIS_BYTE, "2rot" },
    { FORTH_TOK_TWO_DIV, FORTH_DIS_BYTE, "2/" },
    { FORTH_TOK_U_TWO_DIV, FORTH_DIS_BYTE, "u2/" },
    { FORTH_TOK_TWO_STAR, FORTH_DIS_BYTE, "2*" },
    { FORTH_TOK_CHAR_PLUS, FORTH_DIS_BYTE, "char+" },
    { FORTH_TOK_CELL_PLUS, FORTH_DIS_BYTE, "cell+" },
    { FORTH_TOK_CHARS, FORTH_DIS_BYTE, "chars" },
    { FORTH_TOK_CELLS, FORTH_DIS_BYTE, "cells" },
    { FORTH_TOK_FETCH, FORTH_DIS_BYTE, "@" },
    { FORTH_TOK_C_FETCH, FORTH_DIS_BYTE, "c@" },
    { FORTH_TOK_STORE, FORTH_DIS_BYTE, "!" },
    { FORTH_TOK_C_STORE, FORTH_DIS_BYTE, "c!" },
    { FORTH_TOK_PLUS_STORE, FORTH_DIS_BYTE, "+!" },
    { FORTH_TOK_EMIT, FORTH_DIS_BYTE, "emit" },
    { FORTH_TOK_TYPE, FORTH_DIS_BYTE, "type" },
    { FORTH_TOK_CR, FORTH_DIS_BYTE, "cr" },
    { FORTH_TOK_DOT, FORTH_DIS_BYTE, "." },
    { FORTH_TOK_CONST_M1, FORTH_DIS_BYTE, "-1" },
    { FORTH_TOK_CONST_0, FORTH_DIS_BYTE, "0" },
    { FORTH_TOK_CONST_1, FORTH_DIS_BYTE, "1" },
    { FORTH_TOK_CONST_2, FORTH_DIS_BYTE, "2" },
    { FORTH_TOK_CONST_3, FORTH_DIS_BYTE, "3" },
    { FORTH_TOK_CONST_BL, FORTH_DIS_BYTE, "bl" },
    { FORTH_TOK_HERE, FORTH_DIS_BYTE, "here" },
    { FORTH_TOK_ALLOT, FORTH_DIS_BYTE, "allot" },
    { FORTH_TOK_C_COMMA, FORTH_DIS_BYTE, "c," },
    { FORTH_TOK_COMMA, FORTH_DIS_BYTE, "," },
    { FORTH_TOK_BCASE, FORTH_DIS_BYTE, "b(case)" },
    { FORTH_TOK_BENDCASE, FORTH_DIS_BYTE, "b(endcase)" },
    { FORTH_TOK_BENDOF, FORTH_DIS_OFF16, "b(endof)" },
    { FORTH_TOK_START0, FORTH_DIS_HDR, "start0" },
    { FORTH_TOK_START1, FORTH_DIS_HDR, "start1" },
    { FORTH_TOK_START2, FORTH_DIS_HDR, "start2" },
    { FORTH_TOK_START4, FORTH_DIS_HDR, "start4" },
    { FORTH_TOK_LIT8, FORTH_DIS_LIT8, "b(lit).8" },
    { FORTH_TOK_LIT16, FORTH_DIS_LIT16, "b(lit).16" },
    { FORTH_TOK_END1, FORTH_DIS_BYTE, "end1" }
};

static const DisOp k_ext2[] = {
    { FORTH_EXT2_MY_SELF, FORTH_DIS_BYTE, "my-self" },
    { FORTH_EXT2_FIND_DEV, FORTH_DIS_BYTE, "find-device" },
    { FORTH_EXT2_PEER, FORTH_DIS_BYTE, "peer" },
    { FORTH_EXT2_CHILD, FORTH_DIS_BYTE, "child" },
    { FORTH_EXT2_PARENT, FORTH_DIS_BYTE, "parent" },
    { FORTH_EXT2_GET_PROP, FORTH_DIS_BYTE, "get-property" },
    { FORTH_EXT2_SET_PROP, FORTH_DIS_BYTE, "set-property" },
    { FORTH_EXT2_DEV_TREE, FORTH_DIS_BYTE, "dev-tree" },
    { FORTH_EXT2_PWD, FORTH_DIS_BYTE, "pwd" },
    { FORTH_EXT2_BYTE_LOAD, FORTH_DIS_BYTE, "byte-load" }
};

static const DisOp k_vendor[] = {
    { FORTH_VEND_LIT8, FORTH_DIS_LIT8, "b(lit).8" },
    { FORTH_VEND_LIT64, FORTH_DIS_LIT64, "b(lit).64" },
    { FORTH_VEND_TWO_TO_R, FORTH_DIS_BYTE, "2>r" },
    { FORTH_VEND_TWO_R_FROM, FORTH_DIS_BYTE, "2r>" },
    { FORTH_VEND_KEY, FORTH_DIS_BYTE, "key" },
    { FORTH_VEND_KEY_Q, FORTH_DIS_BYTE, "key?" },
    { FORTH_VEND_BYE, FORTH_DIS_BYTE, "bye" },
    { FORTH_VEND_LIT16, FORTH_DIS_LIT16, "b(lit).16" },
    { FORTH_VEND_WORDS, FORTH_DIS_BYTE, "words" },
    { FORTH_VEND_HELP, FORTH_DIS_BYTE, "help" },
    { FORTH_VEND_DOT_S, FORTH_DIS_BYTE, ".s" },
    { FORTH_VEND_WND_OPEN, FORTH_DIS_BYTE, "wnd-open" },
    { FORTH_VEND_WND_CLOSE, FORTH_DIS_BYTE, "wnd-close" },
    { FORTH_VEND_WND_PIXEL, FORTH_DIS_BYTE, "wnd-pixel" },
    { FORTH_VEND_WND_VLINE, FORTH_DIS_BYTE, "wnd-vline" },
    { FORTH_VEND_WND_RECT, FORTH_DIS_BYTE, "wnd-rect" },
    { FORTH_VEND_WND_CLEAR, FORTH_DIS_BYTE, "wnd-clear" },
    { FORTH_VEND_WND_UPDATE, FORTH_DIS_BYTE, "wnd-update" },
    { FORTH_VEND_WND_SIZE, FORTH_DIS_BYTE, "wnd-size" },
    { FORTH_VEND_RGB, FORTH_DIS_BYTE, "rgb" },
    { FORTH_VEND_INCLUDE, FORTH_DIS_BYTE, "include" },
    { FORTH_VEND_WND_ON_PAINT, FORTH_DIS_BYTE, "wnd-on-paint" },
    { FORTH_VEND_MS, FORTH_DIS_BYTE, "ms" },
    { FORTH_VEND_DISPLAY_Q, FORTH_DIS_BYTE, "display?" },
    { FORTH_VEND_LOAD_FILE, FORTH_DIS_BYTE, "load-file" },
    { FORTH_VEND_LATOM, FORTH_DIS_ATOM8, 0 },
    { FORTH_VEND_FAR, FORTH_DIS_FAR, "far" },
    { FORTH_VEND_ATOM16, FORTH_DIS_ATOM16, 0 },
    { FORTH_VEND_CAB_OPEN, FORTH_DIS_BYTE, "cab-open" },
    { FORTH_VEND_CAB_PLACE, FORTH_DIS_BYTE, "cab-place" },
    { FORTH_VEND_CAB_COUNT, FORTH_DIS_BYTE, "cab-count" },
    { FORTH_VEND_CAB_ITEM_SIZE, FORTH_DIS_BYTE, "cab-item-size" },
    { FORTH_VEND_CAB_SEL_CLEAR, FORTH_DIS_BYTE, "cab-sel-clear" },
    { FORTH_VEND_CAB_SEL_ADD, FORTH_DIS_BYTE, "cab-sel-add" },
    { FORTH_VEND_CAB_COPY_SEL, FORTH_DIS_BYTE, "cab-copy-sel" },
    { FORTH_VEND_COPY_STATUS, FORTH_DIS_BYTE, "copy-status" },
    { FORTH_VEND_VOL_INFO, FORTH_DIS_BYTE, "vol-info" },
    { FORTH_VEND_VOL_CHECK, FORTH_DIS_BYTE, "vol-check" },
    { FORTH_VEND_VOL_CLEAN, FORTH_DIS_BYTE, "vol-clean" }
};

static const DisOp k_bsf[] = {
    { BSF_SUB_FMUL, FORTH_DIS_BYTE, "f*" },
    { BSF_SUB_FDIV, FORTH_DIS_BYTE, "f/" },
    { BSF_SUB_IDIV, FORTH_DIS_BYTE, "i/" },
    { BSF_SUB_STAR_SLASH, FORTH_DIS_BYTE, "*/" },
    { BSF_SUB_FMOD, FORTH_DIS_BYTE, "fmod" },
    { BSF_SUB_IMOD, FORTH_DIS_BYTE, "imod" },
    { BSF_SUB_CLAMP, FORTH_DIS_BYTE, "clamp" },
    { BSF_SUB_CLAMP01, FORTH_DIS_BYTE, "clamp01" },
    { BSF_SUB_SMOOTHSTEP, FORTH_DIS_BYTE, "smoothstep" },
    { BSF_SUB_LSHIFT32, FORTH_DIS_BYTE, "lshift" },
    { BSF_SUB_RSHIFT32, FORTH_DIS_BYTE, "rshift" },
    { BSF_SUB_F16, FORTH_DIS_BYTE, "f16" },
    { BSF_SUB_TO_INT, FORTH_DIS_BYTE, ">int" },
    { BSF_SUB_QUIET, FORTH_DIS_BYTE, "quiet" },
    { BSF_SUB_PI, FORTH_DIS_BYTE, "pi" },
    { BSF_SUB_2PI, FORTH_DIS_BYTE, "2pi" },
    { BSF_SUB_SIN, FORTH_DIS_BYTE, "sin" },
    { BSF_SUB_COS, FORTH_DIS_BYTE, "cos" },
    { BSF_SUB_EXP, FORTH_DIS_BYTE, "exp" },
    { BSF_SUB_LOG2, FORTH_DIS_BYTE, "log2" },
    { BSF_SUB_POW2, FORTH_DIS_BYTE, "pow2" },
    { BSF_SUB_TANH, FORTH_DIS_BYTE, "tanh" },
    { BSF_SUB_FRAC, FORTH_DIS_BYTE, "frac" },
    { BSF_SUB_FLOOR, FORTH_DIS_BYTE, "floor" },
    { BSF_SUB_BIT, FORTH_DIS_BYTE, "bit" },
    { BSF_SUB_DIGIT, FORTH_DIS_BYTE, "digit" },
    { BSF_SUB_DIAT, FORTH_DIS_BYTE, "diat" },
    { BSF_SUB_HZ_TO_Y, FORTH_DIS_BYTE, "hz>y" },
    { BSF_SUB_Y_TO_HZ, FORTH_DIS_BYTE, "y>hz" },
    { BSF_SUB_NOTE_TO_Y, FORTH_DIS_BYTE, "note>y" },
    { BSF_SUB_SAT, FORTH_DIS_BYTE, "sat" },
    { BSF_SUB_EV_SEG, FORTH_DIS_BYTE, "ev-seg" },
    { BSF_SUB_EV_RESET, FORTH_DIS_BYTE, "ev-reset" },
    { BSF_SUB_EV, FORTH_DIS_BYTE, "ev" },
    { BSF_SUB_EV_SLIDE, FORTH_DIS_BYTE, "ev-slide" },
    { BSF_SUB_EV_MIDI, FORTH_DIS_BYTE, "ev-midi" },
    { BSF_SUB_EV_FETCH, FORTH_DIS_BYTE, "ev@" },
    { BSF_SUB_VOICE_SET, FORTH_DIS_BYTE, "voice-set" },
    { BSF_SUB_VOICE_FREQ, FORTH_DIS_BYTE, "voice-freq!" },
    { BSF_SUB_VOICE_MODE, FORTH_DIS_BYTE, "voice-mode!" },
    { BSF_SUB_VOICE_AMP, FORTH_DIS_BYTE, "voice-amp!" },
    { BSF_SUB_VOICE_PAN, FORTH_DIS_BYTE, "voice-pan!" },
    { BSF_SUB_VOICE_ON, FORTH_DIS_BYTE, "voice-on" },
    { BSF_SUB_VOICE_OFF, FORTH_DIS_BYTE, "voice-off" },
    { BSF_SUB_VOICE_FILTER, FORTH_DIS_BYTE, "voice-filter!" },
    { BSF_SUB_VOICE_FM, FORTH_DIS_BYTE, "voice-fm!" },
    { BSF_SUB_VOICE_SAT, FORTH_DIS_BYTE, "voice-sat!" },
    { BSF_SUB_VOICE_LFO, FORTH_DIS_BYTE, "voice-lfo!" },
    { BSF_SUB_VOICE_AM, FORTH_DIS_BYTE, "voice-am!" },
    { BSF_SUB_REVERB, FORTH_DIS_BYTE, "reverb!" },
    { BSF_SUB_ECHO, FORTH_DIS_BYTE, "echo!" },
    { BSF_SUB_VECHO, FORTH_DIS_BYTE, "vecho!" },
    { BSF_SUB_VOICES_N, FORTH_DIS_BYTE, "voices-n!" },
    { BSF_SUB_Y_OUT, FORTH_DIS_BYTE, "y-out" },
    { BSF_SUB_X_FETCH, FORTH_DIS_BYTE, "x@" },
    { BSF_SUB_PART_FETCH, FORTH_DIS_BYTE, "part@" },
    { BSF_SUB_SAMPLES_FETCH, FORTH_DIS_BYTE, "samples@" }
};

static const DisOp *dis_find(const DisOp *t, unsigned n, uint8_t op) {
    unsigned i;
    for (i = 0; i < n; i++) if (t[i].op == op) return &t[i];
    return 0;
}

static const DisOp *subs_for(uint8_t prefix, unsigned *n) {
    if (prefix == FORTH_TOK_PFX_EXT2) {
        *n = (unsigned)(sizeof k_ext2 / sizeof k_ext2[0]);
        return k_ext2;
    }
    if (prefix == FORTH_TOK_PFX_VENDOR) {
        *n = (unsigned)(sizeof k_vendor / sizeof k_vendor[0]);
        return k_vendor;
    }
    if (prefix == FORTH_TOK_PFX_BSF) {
        *n = (unsigned)(sizeof k_bsf / sizeof k_bsf[0]);
        return k_bsf;
    }
    *n = 0;
    return 0;
}

static size_t sub_extra(int form) {
    if (form == FORTH_DIS_LIT8 || form == FORTH_DIS_ATOM8) return 1;
    if (form == FORTH_DIS_LIT16 || form == FORTH_DIS_ATOM16) return 2;
    if (form == FORTH_DIS_LIT64) return 8;
    if (form == FORTH_DIS_FAR) return 3;
    return 0;
}

size_t forth_fcode_step(const uint8_t *code, size_t len, size_t i, int *is_exit) {
    const DisOp *op;
    if (is_exit) *is_exit = 0;
    if (!code || i >= len) return 0;
    op = dis_find(k_op, (unsigned)(sizeof k_op / sizeof k_op[0]), code[i]);
    if (!op) return i + 1;
    if (op->op == FORTH_TOK_EXIT && is_exit) *is_exit = 1;
    if (op->form == FORTH_DIS_BYTE) return i + 1;
    if (op->form == FORTH_DIS_OFF16 || op->form == FORTH_DIS_TOK16) {
        if (i + 3 > len) return 0;
        return i + 3;
    }
    if (op->form == FORTH_DIS_LIT8) {
        if (i + 2 > len) return 0;
        return i + 2;
    }
    if (op->form == FORTH_DIS_LIT16) {
        if (i + 3 > len) return 0;
        return i + 3;
    }
    if (op->form == FORTH_DIS_LIT32) {
        if (i + 5 > len) return 0;
        return i + 5;
    }
    if (op->form == FORTH_DIS_STR) {
        uint8_t count;
        if (i + 1 >= len) return 0;
        count = code[i + 1];
        if (i + 2u + (size_t)count > len) return 0;
        return i + 2u + (size_t)count;
    }
    if (op->form == FORTH_DIS_HDR) {
        if (i + 8 > len) return 0;
        return i + 8;
    }
    if (op->form == FORTH_DIS_USER) {
        if (i + 2 > len) return 0;
        return i + 2;
    }
    if (op->form == FORTH_DIS_SUB) {
        const DisOp *table;
        const DisOp *sub;
        unsigned ntable = 0;
        size_t extra;
        if (i + 2 > len) return 0;
        table = subs_for(code[i], &ntable);
        sub = table ? dis_find(table, ntable, code[i + 1]) : 0;
        extra = sub ? sub_extra(sub->form) : 0;
        if (i + 2 + extra > len) return 0;
        return i + 2 + extra;
    }
    return i + 1;
}

int forth_disasm_op(unsigned index, uint8_t *op, const char **name, int *form) {
    if (index >= (unsigned)(sizeof k_op / sizeof k_op[0])) return -1;
    if (op) *op = k_op[index].op;
    if (name) *name = k_op[index].name;
    if (form) *form = k_op[index].form;
    return 0;
}

int forth_disasm_sub(uint8_t prefix, unsigned index, uint8_t *sub,
                     const char **name, int *form) {
    const DisOp *t;
    unsigned n = 0;
    t = subs_for(prefix, &n);
    if (!t || index >= n) return -1;
    if (sub) *sub = t[index].op;
    if (name) *name = t[index].name;
    if (form) *form = t[index].form;
    return 0;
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

/* A prefix plus its sub-opcode. An unknown sub keeps both bytes visible. */
static int format_sub(const uint8_t *code, size_t i, size_t next, const DisOp *pfx,
                      const ForthAtom *atoms, uint16_t natoms, char *out, size_t cap) {
    const DisOp *table;
    const DisOp *sub;
    unsigned ntable = 0;
    uint8_t sb;
    int wrote;
    if (i + 2 > next) return -1;
    sb = code[i + 1];
    table = subs_for(code[i], &ntable);
    sub = table ? dis_find(table, ntable, sb) : 0;
    if (sub && sub->form == FORTH_DIS_LIT8 && next >= i + 3)
        return hex_operand(out, cap, sub->name ? sub->name : "b(lit).8",
                           (int8_t)code[i + 2], 2);
    if (sub && sub->form == FORTH_DIS_LIT16 && next >= i + 4)
        return hex_operand(out, cap, sub->name ? sub->name : "b(lit).16",
                           read_i16(code + i + 2), 4);
    if (sub && sub->form == FORTH_DIS_LIT64 && next >= i + 10)
        return hex_operand(out, cap, sub->name ? sub->name : "b(lit).64",
                           read_i64(code + i + 2), 16);
    if (sub && sub->form == FORTH_DIS_ATOM8 && next >= i + 3) {
        char detail[80];
        unsigned ai = code[i + 2];
        if (atom_ref_text(atoms, natoms, ai, detail, sizeof detail) == 0)
            wrote = rt_snprintf(out, cap, "%s", detail);
        else
            wrote = rt_snprintf(out, cap, "lit-atom %u", ai);
        return fits(wrote, cap) ? 0 : -1;
    }
    if (sub && sub->form == FORTH_DIS_ATOM16 && next >= i + 4) {
        char detail[80];
        unsigned ai = ((unsigned)code[i + 2] << 8) | code[i + 3];
        if (atom_ref_text(atoms, natoms, ai, detail, sizeof detail) == 0)
            wrote = rt_snprintf(out, cap, "%s", detail);
        else
            wrote = rt_snprintf(out, cap, "atom16 %u", ai);
        return fits(wrote, cap) ? 0 : -1;
    }
    if (sub && sub->form == FORTH_DIS_FAR && next >= i + 5) {
        static const char *sec_nm[4] = { "head", "list", "data", "code" };
        unsigned seg = code[i + 2];
        unsigned off = ((unsigned)code[i + 3] << 8) | code[i + 4];
        wrote = rt_snprintf(out, cap, "far %s %u:%04x",
                            sec_nm[seg & 3u], seg >> 2, off);
        return fits(wrote, cap) ? 0 : -1;
    }
    if (sub && sub->name) {
        wrote = rt_snprintf(out, cap, "%s", sub->name);
        return fits(wrote, cap) ? 0 : -1;
    }
    wrote = rt_snprintf(out, cap, "%s %02x", pfx && pfx->name ? pfx->name : "pfx", (unsigned)sb);
    return fits(wrote, cap) ? 0 : -1;
}

/* Mnemonic only. The address and the newline belong to the full listing. */
static int format_insn(const uint8_t *code, size_t i, size_t next,
                       const ForthAtom *atoms, uint16_t natoms,
                       char *out, size_t cap) {
    const DisOp *info;
    uint8_t op;
    int wrote;

    if (!out || cap == 0) return -1;
    out[0] = '\0';
    op = code[i];
    info = dis_find(k_op, (unsigned)(sizeof k_op / sizeof k_op[0]), op);
    if (!info) {
        wrote = rt_snprintf(out, cap, "token %02x", (unsigned)op);
        return fits(wrote, cap) ? 0 : -1;
    }
    if (info->form == FORTH_DIS_LIT8 && next >= i + 2)
        return hex_operand(out, cap, info->name ? info->name : "b(lit).8",
                           (int8_t)code[i + 1], 2);
    if (info->form == FORTH_DIS_LIT16 && next >= i + 3)
        return hex_operand(out, cap, info->name ? info->name : "b(lit).16",
                           read_i16(code + i + 1), 4);
    if (info->form == FORTH_DIS_LIT32 && next >= i + 5)
        return hex_operand(out, cap, info->name ? info->name : "b(lit).32",
                           read_i32(code + i + 1), 8);
    if (info->form == FORTH_DIS_OFF16 && next >= i + 3) {
        wrote = rt_snprintf(out, cap, "%s %d", info->name, (int)read_i16(code + i + 1));
        return fits(wrote, cap) ? 0 : -1;
    }
    if (info->form == FORTH_DIS_TOK16 && next >= i + 3) {
        unsigned tok = ((unsigned)code[i + 1] << 8) | code[i + 2];
        wrote = rt_snprintf(out, cap, "%s %04x", info->name, tok);
        return fits(wrote, cap) ? 0 : -1;
    }
    if (info->form == FORTH_DIS_STR && next >= i + 2) {
        uint8_t count = code[i + 1];
        if (i + 2u + (size_t)count <= next &&
            quote_bytes(code + i + 2, count, out, cap) == 0) return 0;
        wrote = rt_snprintf(out, cap, "b(\") %u", (unsigned)count);
        return fits(wrote, cap) ? 0 : -1;
    }
    if (info->form == FORTH_DIS_USER && next >= i + 2) {
        wrote = rt_snprintf(out, cap, "user %02x%02x", (unsigned)op, (unsigned)code[i + 1]);
        return fits(wrote, cap) ? 0 : -1;
    }
    if (info->form == FORTH_DIS_SUB)
        return format_sub(code, i, next, info, atoms, natoms, out, cap);
    wrote = rt_snprintf(out, cap, "%s", info->name ? info->name : "token");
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

static void fbc_region_text(const uint8_t *image, size_t len, char *out, size_t cap);

static int header_row(const uint8_t *image, size_t len, size_t at,
                      char *out, size_t cap, size_t *out_len) {
    static const size_t ends[10] = { 4, 5, 6, 8, 10, 12, 16, 18, 20, 22 };
    int field;
    uint16_t entry;

    for (field = 0; field < 10; field++) {
        if (at >= ends[field]) continue;
        *out_len = ends[field] - at;
        switch (field) {
        case 0: return write_text(out, cap, "FBC1");
        case 1: {
            char regs[64];
            fbc_region_text(image, len, regs, sizeof regs);
            if (regs[0] != '\0')
                return write_text(out, cap, "version %u  regions %s",
                                  (unsigned)image[4], regs);
            return write_text(out, cap, "version %u", (unsigned)image[4]);
        }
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


static int is_cf_branch(uint8_t op) {
    return op == FORTH_TOK_BBRANCH || op == FORTH_TOK_BQBRANCH ||
           op == FORTH_TOK_BLOOP || op == FORTH_TOK_BPLOOP ||
           op == FORTH_TOK_BDO || op == FORTH_TOK_BQDO ||
           op == FORTH_TOK_BOF || op == FORTH_TOK_BENDOF;
}

/* File offset of an in-body branch. -1 when the target leaves the body. */
static int branch_file(const uint8_t *code, size_t comp, size_t ip, size_t next,
                       size_t body_at, size_t *dest) {
    int16_t rel;
    int32_t d;
    if (!code || next < ip + 3) return -1;
    rel = read_i16(code + ip + 1);
    d = (int32_t)next + (int32_t)rel;
    if (d < 0 || (size_t)d >= comp) return -1;
    if (dest) *dest = body_at + (size_t)d;
    return 0;
}

/* 1..9 print as themselves. 10 prints as 0, the tenth key. */
static char jump_char(int dig) {
    if (dig >= 1 && dig <= 9) return (char)('0' + dig);
    if (dig == 10) return '0';
    return 0;
}

/* Append " (N)" for a digit that fits. No digit leaves the mnemonic alone. */
static void mark_jump(char *out, size_t cap, int dig, size_t dest,
                      size_t *link_at, int *has_link) {
    char extra[5];
    char ch;
    size_t n = 0;
    ch = jump_char(dig);
    if (!out || ch == 0) return;
    extra[0] = ' ';
    extra[1] = '(';
    extra[2] = ch;
    extra[3] = ')';
    extra[4] = '\0';
    while (out[n] != '\0') n++;
    if (n + 5 > cap) return;
    rt_memcpy_scalar(out + n, extra, 4);
    out[n + 4] = '\0';
    if (has_link) *has_link = dig;
    if (link_at) *link_at = dest;
}

/* Inline literal opcodes. A bare constant token such as 1 is not one of these. */
static int fbc_is_lit_op(const uint8_t *code, size_t i, size_t next) {
    uint8_t op = code[i];
    if (op == FORTH_TOK_LIT8) return next == i + 2;
    if (op == FORTH_TOK_LIT16) return next == i + 3;
    if (op == FORTH_TOK_BLIT) return next == i + 5;
    if (op != FORTH_TOK_PFX_VENDOR || next < i + 2) return 0;
    if (code[i + 1] == FORTH_VEND_LIT8) return next == i + 3;
    if (code[i + 1] == FORTH_VEND_LIT16) return next == i + 4;
    if (code[i + 1] == FORTH_VEND_LIT64) return next == i + 10;
    if (code[i + 1] == FORTH_VEND_LATOM) return next == i + 3;
    if (code[i + 1] == FORTH_VEND_ATOM16) return next == i + 4;
    return 0;
}

/* One literal and a final EXIT. The whole word can be one table row. */
static int fbc_lit_exit(const uint8_t *body, size_t comp) {
    int is_exit = 0;
    size_t n1;
    size_t n2;
    if (!body || comp < 2) return 0;
    n1 = forth_fcode_step(body, comp, 0, &is_exit);
    if (is_exit || n1 == 0 || n1 >= comp || !fbc_is_lit_op(body, 0, n1)) return 0;
    is_exit = 0;
    n2 = forth_fcode_step(body, comp, n1, &is_exit);
    return is_exit && n2 == comp;
}

/* First ten distinct jump targets in one body. Same target, same digit.
 * Digits 1..9 print as (1)..(9). The tenth prints as (0), the 0 key. */
static int link_slot(size_t *seen, int *n, size_t dest) {
    int i;
    for (i = 0; i < *n; i++) if (seen[i] == dest) return i + 1;
    if (*n >= 10) return 0;
    seen[*n] = dest;
    *n += 1;
    return *n;
}

static int digit_of(const size_t *seen, int n, size_t dest) {
    int i;
    for (i = 0; i < n; i++) if (seen[i] == dest) return i + 1;
    return 0;
}

static int take_which(const size_t *seen, int n, int which, size_t *target) {
    if (which < 1 || which > n) return -1;
    if (target) *target = seen[which - 1];
    return 0;
}


static int write_text(char *out, size_t cap, const char *fmt, ...);

/* Name stays. (1)..(9) and (0) are the ten keys. Past that, the name has no digit. */
static void write_call(char *out, size_t cap, int far, const char *nm, int dig,
                       size_t dest, size_t *link_at, int *has_link) {
    int rc;
    char ch = jump_char(dig);
    if (ch != 0)
        rc = far ? write_text(out, cap, "far call %s (%c)", nm, ch)
                 : write_text(out, cap, "call %s (%c)", nm, ch);
    else
        rc = far ? write_text(out, cap, "far call %s", nm)
                 : write_text(out, cap, "call %s", nm);
    if (rc != 0 || ch == 0) return;
    if (has_link) *has_link = dig;
    if (link_at) *link_at = dest;
}


/* One atom record inside a packed table. Index is the 8-bit or 16-bit opcode field. */
static int fbc_atom_index(const uint8_t *image, size_t atom_at, size_t atom_end,
                          unsigned index, uint8_t *tag, uint8_t *alen, size_t *data_at) {
    size_t o = atom_at;
    unsigned i = 0;
    if (!image || atom_at > atom_end) return -1;
    while (o + 2 <= atom_end) {
        uint8_t t = image[o];
        uint8_t n = image[o + 1];
        size_t rec = o + 2u + (size_t)n;
        if ((t != 1 && t != 2) || n == 0 || rec > atom_end) return -1;
        if (i == index) {
            if (tag) *tag = t;
            if (alen) *alen = n;
            if (data_at) *data_at = o + 2;
            return 0;
        }
        o = rec;
        i++;
        if (i > 65535u) return -1;
    }
    return -1;
}

typedef struct {
    uint32_t off[4];
    uint32_t len[4];
    uint16_t nwords;
    uint16_t natoms;
    uint16_t nimports;
    uint16_t boot;
    uint16_t user_base;
    size_t atom_at;
    size_t atom_end;
    size_t imp_at;
} FbcMap;

static int fbc_map(const uint8_t *image, size_t len, FbcMap *m) {
    uint32_t cursor;
    uint16_t s;
    uint16_t i;
    size_t o;
    size_t data_end;
    if (!image || !m || len < 54 || image[4] != FORTH_FBC_VERSION) return -1;
    m->nwords = read_u16(image + 6);
    m->boot = read_u16(image + 10);
    m->user_base = read_u16(image + 16);
    m->natoms = read_u16(image + 18);
    m->nimports = read_u16(image + 20);
    if (m->nwords > FBC_VIEW_WORDS || m->nimports > FBC_VIEW_IMPORTS) return -1;
    if (m->nwords > 0) {
        uint32_t last = (uint32_t)m->user_base + (uint32_t)m->nwords - 1u;
        if (m->user_base == 0xFFFF || last > 0xFFFFu) return -1;
    }
    cursor = 54;
    for (s = 0; s < 4; s++) {
        size_t d = 22u + (size_t)s * 8u;
        m->off[s] = read_u32(image + d);
        m->len[s] = read_u32(image + d + 4);
        if (m->off[s] != cursor) return -1;
        if (m->len[s] > len || m->off[s] > len - m->len[s]) return -1;
        cursor += m->len[s];
    }
    if ((size_t)cursor != len) return -1;
    if (m->len[FORTH_FBC_SEC_CODE] != m->boot) return -1;
    if (m->len[FORTH_FBC_SEC_HEAD] !=
        (uint32_t)m->nwords * FORTH_FBC_HEAD_REC + (uint32_t)m->nimports * 6u) return -1;
    o = m->off[FORTH_FBC_SEC_DATA];
    data_end = o + m->len[FORTH_FBC_SEC_DATA];
    m->atom_at = o;
    for (i = 0; i < m->natoms; i++) {
        uint8_t n;
        if (o + 2 > data_end) return -1;
        n = image[o + 1];
        if ((image[o] != 1 && image[o] != 2) || n == 0 || o + 2u + (size_t)n > data_end) return -1;
        o += 2u + (size_t)n;
    }
    if (o - m->atom_at > FORTH_FBC_ATOM_SPACE) return -1;
    if (o != data_end) return -1;
    m->atom_end = o;
    m->imp_at = m->off[FORTH_FBC_SEC_HEAD] + (size_t)m->nwords * FORTH_FBC_HEAD_REC;
    if (m->imp_at + (size_t)m->nimports * 6u !=
        m->off[FORTH_FBC_SEC_HEAD] + m->len[FORTH_FBC_SEC_HEAD]) return -1;
    return 0;
}

/* Extension prefixes actually executed. Payloads of literals are not opcodes. */
static void scan_stream(const uint8_t *p, size_t n, unsigned *mask) {
    size_t i = 0;
    size_t steps = 0;
    if (!p || !mask) return;
    while (i < n && steps < n) {
        int is_exit = 0;
        size_t next = forth_fcode_step(p, n, i, &is_exit);
        uint8_t op;
        (void)is_exit;
        if (next == 0 || next <= i || next > n) break;
        op = p[i];
        if (op >= FORTH_TOK_PFX_EXT1 && op <= FORTH_TOK_PFX_BSF)
            *mask |= 1u << (op - FORTH_TOK_PFX_EXT1);
        else if (op >= FORTH_TOK_PFX_USER0 && op <= FORTH_TOK_PFX_USER7)
            *mask |= 1u << 7;
        i = next;
        steps++;
    }
}


static void fbc_region_text(const uint8_t *image, size_t len, char *out, size_t cap) {
    static const char *reg_name[8] = {
        "ext1", "ext2", "ext3", "ext4", "ext5", "vendor", "bsf", "user"
    };
    unsigned mask = 0;
    unsigned b;
    size_t n = 0;
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!image || len < FBC_VIEW_HDR) return;
    if (image[4] == FORTH_FBC_VERSION) {
        FbcMap m;
        if (fbc_map(image, len, &m) != 0) return;
        scan_stream(image + m.off[FORTH_FBC_SEC_LIST], m.len[FORTH_FBC_SEC_LIST], &mask);
        scan_stream(image + m.off[FORTH_FBC_SEC_CODE], m.len[FORTH_FBC_SEC_CODE], &mask);
    }
    for (b = 0; b < 8; b++) {
        const char *nm;
        size_t k = 0;
        if ((mask & (1u << b)) == 0) continue;
        nm = reg_name[b];
        while (nm[k] != '\0') k++;
        if (n != 0) {
            if (n + 1 >= cap) break;
            out[n++] = ' ';
        }
        if (n + k >= cap) break;
        rt_memcpy_scalar(out + n, nm, k);
        n += k;
    }
    out[n] = '\0';
}

static int fbc_head_get(const uint8_t *image, const FbcMap *m, uint16_t i,
                        uint16_t *name_atom, uint16_t *token,
                        uint8_t *seg, uint16_t *loff, uint16_t *comp,
                        uint16_t *raw, uint32_t *tail) {
    size_t p;
    uint32_t tok;
    if (!image || !m || i >= m->nwords) return -1;
    tok = (uint32_t)m->user_base + (uint32_t)i;
    if (m->user_base == 0xFFFF || tok > 0xFFFFu) return -1;
    p = m->off[FORTH_FBC_SEC_HEAD] + (size_t)i * FORTH_FBC_HEAD_REC;
    if (name_atom) *name_atom = read_u16(image + p);
    if (token) *token = (uint16_t)tok;
    if (seg) *seg = image[p + 2];
    if (loff) *loff = read_u16(image + p + 3);
    if (comp) *comp = read_u16(image + p + 5);
    if (raw) *raw = read_u16(image + p + 7);
    if (tail) *tail = read_u32(image + p + 9);
    return 0;
}

static int fbc_sym_at(const uint8_t *image, const FbcMap *m, unsigned ai,
                      char *dst, size_t cap) {
    uint8_t tag;
    uint8_t n;
    size_t data;
    if (fbc_atom_index(image, m->atom_at, m->atom_end, ai, &tag, &n, &data) != 0) return -1;
    if (tag != 1) return -1;
    return symbol_text(image + data, n, dst, cap);
}

static int fbc_list_file(const FbcMap *m, uint8_t seg, uint16_t loff, uint16_t comp,
                         size_t *file_at) {
    uint32_t rel = ((uint32_t)seg << 16) + (uint32_t)loff;
    uint32_t list_len = m->len[FORTH_FBC_SEC_LIST];
    if ((uint32_t)comp > list_len || rel > list_len - (uint32_t)comp) return -1;
    if (file_at) *file_at = (size_t)m->off[FORTH_FBC_SEC_LIST] + (size_t)rel;
    return 0;
}

static int fbc_by_token(const uint8_t *image, const FbcMap *m, uint16_t tok,
                           char *name, size_t name_cap, size_t *body_at) {
    uint16_t i;
    for (i = 0; i < m->nwords; i++) {
        uint16_t name_atom, token, comp, loff;
        uint8_t seg;
        size_t body;
        if (fbc_head_get(image, m, i, &name_atom, &token, &seg, &loff, &comp, NULL, NULL) != 0) return -1;
        if (token != tok) continue;
        if (fbc_sym_at(image, m, name_atom, name, name_cap) != 0) return -1;
        if (fbc_list_file(m, seg, loff, comp, &body) != 0) return -1;
        if (body_at) *body_at = body;
        return 0;
    }
    return -1;
}

static int fbc_by_far(const uint8_t *image, const FbcMap *m, uint8_t win, uint16_t loff,
                         char *name, size_t name_cap, size_t *body_at) {
    uint16_t i;
    for (i = 0; i < m->nwords; i++) {
        uint16_t name_atom, comp, off;
        uint8_t seg;
        size_t body;
        if (fbc_head_get(image, m, i, &name_atom, NULL, &seg, &off, &comp, NULL, NULL) != 0) return -1;
        if (seg != win || off != loff) continue;
        if (fbc_sym_at(image, m, name_atom, name, name_cap) != 0) return -1;
        if (fbc_list_file(m, seg, off, comp, &body) != 0) return -1;
        if (body_at) *body_at = body;
        return 0;
    }
    return -1;
}

/* Name of the instruction at body[ip]: a resolved call, exit, or the mnemonic. */
static int insn_label(const uint8_t *image, const FbcMap *m,
                      const uint8_t *body, size_t comp, size_t ip,
                      char *out, size_t cap) {
    size_t next;
    uint8_t op;
    const DisOp *info;
    if (!body || !out || cap == 0 || ip >= comp) return -1;
    next = forth_fcode_step(body, comp, ip, 0);
    if (next == 0 || next <= ip || next > comp) return -1;
    op = body[ip];
    if (op >= FORTH_TOK_PFX_USER0 && op <= FORTH_TOK_PFX_USER7 && next >= ip + 2) {
        uint16_t tok = (uint16_t)(((uint16_t)(op - FORTH_TOK_PFX_USER0) << 8) | body[ip + 1]);
        if (image && m && fbc_by_token(image, m, tok, out, cap, 0) == 0) return 0;
    } else if (op == FORTH_TOK_PFX_VENDOR && next >= ip + 5 &&
               body[ip + 1] == FORTH_VEND_FAR) {
        unsigned segb = body[ip + 2];
        unsigned sec = segb & 3u;
        unsigned win = segb >> 2;
        unsigned off = ((unsigned)body[ip + 3] << 8) | body[ip + 4];
        if (sec == FORTH_FBC_SEC_LIST && image && m &&
            fbc_by_far(image, m, (uint8_t)win, (uint16_t)off, out, cap, 0) == 0)
            return 0;
    } else if (op == FORTH_TOK_BTICK && next >= ip + 3) {
        uint16_t tok = read_u16(body + ip + 1);
        if (image && m && fbc_by_token(image, m, tok, out, cap, 0) == 0) return 0;
    }
    if (op == FORTH_TOK_EXIT) return write_text(out, cap, "exit");
    info = dis_find(k_op, (unsigned)(sizeof k_op / sizeof k_op[0]), op);
    return write_text(out, cap, "%s", info && info->name ? info->name : "token");
}

/* Calls, far calls, b('), and in-body branches. seen holds at most ten targets. */
static int fbc_jumps(const uint8_t *image, const FbcMap *m,
                    const uint8_t *body, size_t comp, size_t body_at,
                    size_t *seen) {
    int n = 0;
    size_t ip = 0;
    size_t steps = 0;
    if (!image || !m || !body || !seen) return 0;
    while (ip < comp && steps < comp) {
        size_t next = forth_fcode_step(body, comp, ip, 0);
        char nm[32];
        size_t d = 0;
        int have = 0;
        if (next == 0 || next <= ip || next > comp) break;
        if (body[ip] >= FORTH_TOK_PFX_USER0 && body[ip] <= FORTH_TOK_PFX_USER7 &&
            next >= ip + 2) {
            uint16_t tok = (uint16_t)(((uint16_t)(body[ip] - FORTH_TOK_PFX_USER0) << 8) |
                                      body[ip + 1]);
            if (fbc_by_token(image, m, tok, nm, sizeof nm, &d) == 0) have = 1;
        } else if (body[ip] == FORTH_TOK_PFX_VENDOR && next >= ip + 5 &&
                   body[ip + 1] == FORTH_VEND_FAR) {
            unsigned segb = body[ip + 2];
            unsigned sec = segb & 3u;
            unsigned win = segb >> 2;
            unsigned off = ((unsigned)body[ip + 3] << 8) | body[ip + 4];
            if (sec == FORTH_FBC_SEC_LIST &&
                fbc_by_far(image, m, (uint8_t)win, (uint16_t)off,
                              nm, sizeof nm, &d) == 0) have = 1;
        } else if (body[ip] == FORTH_TOK_BTICK && next >= ip + 3) {
            uint16_t tok = read_u16(body + ip + 1);
            if (fbc_by_token(image, m, tok, nm, sizeof nm, &d) == 0) have = 1;
        } else if (is_cf_branch(body[ip]) &&
                   branch_file(body, comp, ip, next, body_at, &d) == 0) {
            have = 1;
        }
        if (have) (void)link_slot(seen, &n, d);
        ip = next;
        steps++;
    }
    return n;
}

static void fbc_overlay_atom(const uint8_t *image, const FbcMap *m, unsigned ai, int wide,
                             char *out, size_t cap) {
    uint8_t tag;
    uint8_t n;
    size_t data;
    char detail[96];
    int ok = 0;
    if (fbc_atom_index(image, m->atom_at, m->atom_end, ai, &tag, &n, &data) != 0) return;
    if (tag == 2 && literal_text(image + data, n, detail, sizeof detail) == 0) ok = 1;
    else if (tag == 1 && quote_bytes(image + data, n, detail, sizeof detail) == 0) ok = 1;
    if (!ok) return;
    (void)wide;
    (void)ai;
    (void)write_text(out, cap, "%s", detail);
}

static int fbc_span_body(const uint8_t *image, size_t len, size_t at,
                       char *out, size_t cap, size_t *out_len,
                       int *kind, size_t *link_at, int *has_link) {
    FbcMap m;
    static const char *sec_nm[4] = { "head", "list", "data", "code" };
    if (has_link) *has_link = 0;
    if (link_at) *link_at = 0;
    if (kind) *kind = FORTH_FBC_RGN_OTHER;
    if (at < FBC_VIEW_HDR) {
        if (kind) *kind = FORTH_FBC_RGN_HEADER;
        return header_row(image, len, at, out, cap, out_len);
    }
    if (fbc_map(image, len, &m) != 0) return -1;
    if (at < 54) {
        unsigned sec = (unsigned)((at - 22u) / 8u);
        size_t rec = 22u + (size_t)sec * 8u;
        if (sec > 3) return -1;
        *out_len = (rec + 8u) - at;
        if (kind) *kind = FORTH_FBC_RGN_HEADER;
        return write_text(out, cap, ".%s off %lu len %lu", sec_nm[sec],
                          (unsigned long)m.off[sec], (unsigned long)m.len[sec]);
    }
    if (m.len[FORTH_FBC_SEC_HEAD] > 0 &&
        at >= m.off[FORTH_FBC_SEC_HEAD] &&
        at < m.off[FORTH_FBC_SEC_HEAD] + m.len[FORTH_FBC_SEC_HEAD]) {
        size_t exp_end = m.off[FORTH_FBC_SEC_HEAD] + (size_t)m.nwords * FORTH_FBC_HEAD_REC;
        size_t head_end = m.off[FORTH_FBC_SEC_HEAD] + m.len[FORTH_FBC_SEC_HEAD];
        size_t rel;
        size_t rec;
        if (at >= exp_end) {
            uint16_t tok, ma, na;
            char mod[96];
            char name[40];
            rel = at - m.imp_at;
            rec = m.imp_at + (rel / 6u) * 6u;
            if (rec < m.imp_at || rec + 6u > head_end) return -1;
            tok = read_u16(image + rec);
            ma = read_u16(image + rec + 2);
            na = read_u16(image + rec + 4);
            *out_len = (rec + 6u) - at;
            if (kind) *kind = FORTH_FBC_RGN_IMPORT;
            if (fbc_sym_at(image, &m, ma, mod, sizeof mod) == 0 &&
                fbc_sym_at(image, &m, na, name, sizeof name) == 0) {
                return write_text(out, cap, ".head import %u %s %s", (unsigned)tok, mod, name);
            }
            return write_text(out, cap, ".head import %u", (unsigned)tok);
        }
        rel = at - m.off[FORTH_FBC_SEC_HEAD];
        rec = m.off[FORTH_FBC_SEC_HEAD] + (rel / FORTH_FBC_HEAD_REC) * FORTH_FBC_HEAD_REC;
        {
        uint16_t i = (uint16_t)(rel / FORTH_FBC_HEAD_REC);
        uint16_t name_atom, token, comp, raw, loff;
        uint32_t tail;
        uint8_t seg;
        char name[32];
        *out_len = (rec + FORTH_FBC_HEAD_REC) - at;
        if (kind) *kind = FORTH_FBC_RGN_EXPORT;
        if (fbc_head_get(image, &m, i, &name_atom, &token, &seg, &loff, &comp, &raw, &tail) != 0)
            return -1;
        if (fbc_sym_at(image, &m, name_atom, name, sizeof name) != 0) {
            name[0] = '?';
            name[1] = '\0';
        }
        if (tail != 0) {
            return write_text(out, cap,
                              ".head export %s token %04x list %u:%04x comp %u raw %u tail %u",
                              name, (unsigned)token, (unsigned)seg, (unsigned)loff,
                              (unsigned)comp, (unsigned)raw, (unsigned)tail);
        }
        return write_text(out, cap,
                          ".head export %s token %04x list %u:%04x comp %u raw %u",
                          name, (unsigned)token, (unsigned)seg, (unsigned)loff,
                          (unsigned)comp, (unsigned)raw);
        }
    }
    if (m.len[FORTH_FBC_SEC_LIST] > 0 &&
        at >= m.off[FORTH_FBC_SEC_LIST] &&
        at < m.off[FORTH_FBC_SEC_LIST] + m.len[FORTH_FBC_SEC_LIST]) {
        size_t cursor = m.off[FORTH_FBC_SEC_LIST];
        size_t end = cursor + m.len[FORTH_FBC_SEC_LIST];
        uint16_t w;
        for (w = 0; w < m.nwords; w++) {
            uint16_t comp, loff, name_atom;
            uint8_t seg;
            size_t body;
            if (fbc_head_get(image, &m, w, &name_atom, NULL, &seg, &loff, &comp, NULL, NULL) != 0)
                return -1;
            if (comp == 0 || fbc_list_file(&m, seg, loff, comp, &body) != 0) return -1;
            if (body < cursor || body + (size_t)comp > end) return -1;
            if (at < body) {
                size_t n = body - at;
                if (n > 65535u) n = 65535u;
                *out_len = n;
                if (kind) *kind = FORTH_FBC_RGN_BODY;
                return write_text(out, cap, ".list pad");
            }
            if (at < body + (size_t)comp) {
                size_t ip = 0;
                size_t steps = 0;
                if (fbc_lit_exit(image + body, (size_t)comp)) {
                    char nm[32];
                    char val[96];
                    size_t insn_len = 0;
                    uint8_t op = image[body];
                    if (fbc_sym_at(image, &m, name_atom, nm, sizeof nm) != 0) {
                        nm[0] = '?';
                        nm[1] = '\0';
                    }
                    if (forth_disassemble_one(image + body, comp, 0, NULL, 0,
                                              val, sizeof val, &insn_len) != 0) return -1;
                    if (op == FORTH_TOK_PFX_VENDOR && insn_len >= 3 &&
                        image[body + 1] == FORTH_VEND_LATOM) {
                        fbc_overlay_atom(image, &m, image[body + 2], 0, val, sizeof val);
                    } else if (op == FORTH_TOK_PFX_VENDOR && insn_len >= 4 &&
                               image[body + 1] == FORTH_VEND_ATOM16) {
                        unsigned ai = ((unsigned)image[body + 2] << 8) | image[body + 3];
                        fbc_overlay_atom(image, &m, ai, 1, val, sizeof val);
                    }
                    *out_len = (body + (size_t)comp) - at;
                    if (kind) *kind = FORTH_FBC_RGN_ENTRY;
                    return write_text(out, cap, "%s    %s", nm, val);
                }
                while (ip < (size_t)comp && steps < (size_t)comp) {
                    int is_exit = 0;
                    size_t next = forth_fcode_step(image + body, comp, ip, &is_exit);
                    size_t insn_len = 0;
                    (void)is_exit;
                    if (next == 0 || next <= ip || next > (size_t)comp) return -1;
                    if (at < body + next) {
                        uint8_t op = image[body + ip];
                        if (forth_disassemble_one(image + body, comp, ip, NULL, 0,
                                                  out, cap, &insn_len) != 0) return -1;
                        *out_len = (body + next) - at;
                        if (kind) *kind = (ip == 0) ? FORTH_FBC_RGN_ENTRY : FORTH_FBC_RGN_BODY;
                        if (op >= FORTH_TOK_PFX_USER0 && op <= FORTH_TOK_PFX_USER7 && next >= ip + 2) {
                            char nm[32];
                            size_t destb = 0;
                            uint16_t tok = (uint16_t)(((uint16_t)(op - FORTH_TOK_PFX_USER0) << 8) |
                                                      image[body + ip + 1]);
                            if (fbc_by_token(image, &m, tok, nm, sizeof nm, &destb) == 0) {
                                size_t seen[10];
                                int nj = fbc_jumps(image, &m, image + body, comp, body, seen);
                                write_call(out, cap, 0, nm, digit_of(seen, nj, destb),
                                           destb, link_at, has_link);
                            }
                        } else if (op == FORTH_TOK_PFX_VENDOR && next >= ip + 5 &&
                                   image[body + ip + 1] == FORTH_VEND_FAR) {
                            unsigned segb = image[body + ip + 2];
                            unsigned sec = segb & 3u;
                            unsigned win = segb >> 2;
                            unsigned off = ((unsigned)image[body + ip + 3] << 8) |
                                           image[body + ip + 4];
                            char nm[32];
                            size_t destb = 0;
                            if (sec == FORTH_FBC_SEC_LIST &&
                                fbc_by_far(image, &m, (uint8_t)win, (uint16_t)off,
                                              nm, sizeof nm, &destb) == 0) {
                                size_t seen[10];
                                int nj = fbc_jumps(image, &m, image + body, comp, body, seen);
                                write_call(out, cap, 1, nm, digit_of(seen, nj, destb),
                                           destb, link_at, has_link);
                            }
                        } else if (op == FORTH_TOK_PFX_VENDOR && next >= ip + 3 &&
                                   image[body + ip + 1] == FORTH_VEND_LATOM) {
                            fbc_overlay_atom(image, &m, image[body + ip + 2], 0, out, cap);
                        } else if (op == FORTH_TOK_PFX_VENDOR && next >= ip + 4 &&
                                   image[body + ip + 1] == FORTH_VEND_ATOM16) {
                            unsigned ai = ((unsigned)image[body + ip + 2] << 8) |
                                          image[body + ip + 3];
                            fbc_overlay_atom(image, &m, ai, 1, out, cap);
                        } else if (op == FORTH_TOK_BTICK && next >= ip + 3) {
                            uint16_t tok = read_u16(image + body + ip + 1);
                            char nm[32];
                            size_t destb = 0;
                            if (fbc_by_token(image, &m, tok, nm, sizeof nm, &destb) == 0) {
                                size_t seen[10];
                                int nj = fbc_jumps(image, &m, image + body, comp, body, seen);
                                (void)write_text(out, cap, "b(') %s", nm);
                                mark_jump(out, cap, digit_of(seen, nj, destb),
                                          destb, link_at, has_link);
                            }
                        } else if (is_cf_branch(op)) {
                            size_t destb = 0;
                            if (branch_file(image + body, comp, ip, next, body, &destb) == 0) {
                                size_t seen[10];
                                int nj = fbc_jumps(image, &m, image + body, comp, body, seen);
                                char label[64];
                                const DisOp *info = dis_find(k_op,
                                    (unsigned)(sizeof k_op / sizeof k_op[0]), op);
                                const char *mn = info && info->name ? info->name : "bbranch";
                                if (destb >= body &&
                                    insn_label(image, &m, image + body, comp, destb - body,
                                               label, sizeof label) == 0)
                                    (void)write_text(out, cap, "%s %s", mn, label);
                                mark_jump(out, cap, digit_of(seen, nj, destb),
                                          destb, link_at, has_link);
                            }
                        }
                        return 0;
                    }
                    ip = next;
                    steps++;
                }
                return -1;
            }
            cursor = body + (size_t)comp;
        }
        if (at < end) {
            size_t n = end - at;
            if (n > 65535u) n = 65535u;
            *out_len = n;
            if (kind) *kind = FORTH_FBC_RGN_BODY;
            return write_text(out, cap, ".list pad");
        }
        return -1;
    }
    if (m.len[FORTH_FBC_SEC_DATA] > 0 &&
        at >= m.off[FORTH_FBC_SEC_DATA] &&
        at < m.off[FORTH_FBC_SEC_DATA] + m.len[FORTH_FBC_SEC_DATA]) {
        if (at < m.atom_end) {
            size_t o = m.atom_at;
            unsigned i = 0;
            while (o + 2 <= m.atom_end) {
                uint8_t t = image[o];
                uint8_t n = image[o + 1];
                size_t rec = o + 2u + (size_t)n;
                ForthAtom one;
                char detail[96];
                if (rec > m.atom_end) return -1;
                if (at < rec) {
                    size_t span = rec - at;
                    if (t == 1) span = tag1_row(image, o, rec, at);
                    *out_len = span;
                    if (kind) *kind = FORTH_FBC_RGN_ATOM;
                    if (t == 1) {
                        size_t str = o + 2u;
                        size_t a = at > str ? at : str;
                        size_t b = at + span;
                        char quoted[96];
                        if (b > rec) b = rec;
                        if (a < b && b - a <= 255u &&
                            quote_bytes(image + a, (uint8_t)(b - a),
                                        quoted, sizeof quoted) == 0)
                            return write_text(out, cap, ".data atom %u %s", i, quoted);
                        return write_text(out, cap, ".data atom %u", i);
                    }
                    one.tag = t;
                    one.len = n;
                    one.bytes = image + o + 2;
                    if (forth_atom_format(&one, detail, sizeof detail) != 0) {
                        detail[0] = '\0';
                        (void)rt_snprintf(detail, sizeof detail, "atom");
                    }
                    return write_text(out, cap, ".data atom %u %s", i, detail);
                }
                o = rec;
                i++;
            }
            return -1;
        }
        return -1;
    }
    if (m.boot > 0 &&
        at >= m.off[FORTH_FBC_SEC_CODE] &&
        at < m.off[FORTH_FBC_SEC_CODE] + m.len[FORTH_FBC_SEC_CODE]) {
        size_t o = m.off[FORTH_FBC_SEC_CODE];
        size_t bend = o + m.boot;
        size_t p;
        for (p = o; p < bend; p++) {
            int last = (p + 1u == bend);
            if (image[p] != '\n' && !last) continue;
            if (at < p + 1u) {
                char shown[49];
                size_t n = 0;
                size_t s;
                size_t from = at;
                while (from > o && image[from - 1u] != '\n') from--;
                for (s = from; s <= p && n + 1u < sizeof shown; s++) {
                    uint8_t ch = image[s];
                    if (ch == '\n' || ch == '\r') break;
                    shown[n++] = (ch >= 0x20 && ch <= 0x7E) ? (char)ch : '.';
                }
                shown[n] = '\0';
                *out_len = (p + 1u) - at;
                if (*out_len > 65535u) *out_len = 65535u;
                if (kind) *kind = FORTH_FBC_RGN_CODE;
                return write_text(out, cap, ".code prelude %s", shown);
            }
        }
    }
    return -1;
}

static int fbc_span(const uint8_t *image, size_t len, size_t at,
                    char *out, size_t cap, size_t *out_len,
                    int *kind, size_t *link_at, int *has_link) {
    if (!image || len < FBC_VIEW_HDR || image[4] != FORTH_FBC_VERSION) return -1;
    return fbc_span_body(image, len, at, out, cap, out_len, kind, link_at, has_link);
}

int forth_disassemble_at(const uint8_t *image, size_t len, size_t at,
                         char *out, size_t cap, size_t *out_len) {
    if (!image || !out || cap == 0 || !out_len || at >= len) return -1;
    out[0] = '\0';
    if (magic_fbc(image, len)) {
        if (len >= FBC_VIEW_HDR && image[4] == FORTH_FBC_VERSION) {
            if (fbc_span(image, len, at, out, cap, out_len, NULL, NULL, NULL) == 0) return 0;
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

int forth_fbc_region(const uint8_t *image, size_t len, size_t at) {
    char tmp[256];
    size_t n = 0;
    int kind = FORTH_FBC_RGN_OTHER;
    if (!image || at >= len) return -1;
    if (!magic_fbc(image, len) || len < FBC_VIEW_HDR || image[4] != FORTH_FBC_VERSION)
        return FORTH_FBC_RGN_OTHER;
    if (fbc_span(image, len, at, tmp, sizeof tmp, &n, &kind, NULL, NULL) != 0)
        return FORTH_FBC_RGN_OTHER;
    return kind;
}

/* The word that contains `at`. A head record uses that word's list body.
 * A byte inside the list body uses that body. Anywhere else has no jumps. */
static int fbc_follow_at(const uint8_t *image, size_t len, size_t at, int which, size_t *target) {
    FbcMap m;
    uint16_t w;
    if (fbc_map(image, len, &m) != 0) return -1;
    if (m.len[FORTH_FBC_SEC_HEAD] > 0 &&
        at >= m.off[FORTH_FBC_SEC_HEAD] &&
        at < m.off[FORTH_FBC_SEC_HEAD] + (size_t)m.nwords * FORTH_FBC_HEAD_REC) {
        size_t rel = at - m.off[FORTH_FBC_SEC_HEAD];
        uint16_t i = (uint16_t)(rel / FORTH_FBC_HEAD_REC);
        uint16_t comp = 0;
        uint16_t loff = 0;
        uint8_t seg = 0;
        size_t body = 0;
        size_t seen[10];
        int nj;
        if (fbc_head_get(image, &m, i, NULL, NULL, &seg, &loff, &comp, NULL, NULL) != 0) return -1;
        if (comp == 0 || fbc_list_file(&m, seg, loff, comp, &body) != 0) return -1;
        nj = fbc_jumps(image, &m, image + body, comp, body, seen);
        return take_which(seen, nj, which, target);
    }
    for (w = 0; w < m.nwords; w++) {
        uint16_t comp = 0;
        uint16_t loff = 0;
        uint8_t seg = 0;
        size_t body = 0;
        if (fbc_head_get(image, &m, w, NULL, NULL, &seg, &loff, &comp, NULL, NULL) != 0) return -1;
        if (fbc_list_file(&m, seg, loff, comp, &body) != 0) return -1;
        if (at >= body && at < body + (size_t)comp) {
            size_t seen[10];
            int nj = fbc_jumps(image, &m, image + body, comp, body, seen);
            return take_which(seen, nj, which, target);
        }
    }
    return -1;
}

int forth_fbc_follow(const uint8_t *image, size_t len, size_t at, int which, size_t *target) {
    if (!image || !target || which < 1 || which > 10 || at >= len) return -1;
    if (!magic_fbc(image, len) || len < FBC_VIEW_HDR || image[4] != FORTH_FBC_VERSION) return -1;
    return fbc_follow_at(image, len, at, which, target);
}

/* One forward pass over editor rows. No jump table and no listing text. */
enum { ROW_FIND = 0, ROW_SEEK = 1, ROW_LAST = 2 };

typedef struct {
    size_t target;
    int mode;
    int want;
    int index;
    size_t result;
    int hit;
} RowWalk;

static int walk_take(RowWalk *w, size_t start, size_t n, size_t len) {
    if (!w || n == 0u || start >= len) return 0;
    if (n > len - start) n = len - start;
    if (w->mode == ROW_LAST) {
        w->result = start;
        w->hit = 1;
        w->index++;
        return 0;
    }
    if (w->mode == ROW_SEEK) {
        w->result = start;
        w->hit = 1;
        if (w->index == w->want) return 1;
        w->index++;
        return 0;
    }
    if (w->target >= start && w->target < start + n) {
        w->result = start;
        w->hit = 1;
        return 1;
    }
    w->index++;
    return 0;
}

static int walk_bytes(RowWalk *w, size_t from, size_t until, size_t len) {
    while (from < until && from < len) {
        if (walk_take(w, from, 1u, len)) return 1;
        from++;
    }
    return 0;
}

static int walk_pad(RowWalk *w, size_t *cursor, size_t until, size_t len) {
    while (cursor && *cursor < until) {
        size_t n = until - *cursor;
        if (n > 65535u) n = 65535u;
        if (walk_take(w, *cursor, n, len)) return 1;
        *cursor += n;
    }
    return 0;
}

static int walk_plain(const uint8_t *image, size_t len, RowWalk *w) {
    size_t pos = 0;
    if (magic_fbc(image, len) && image[4] != FORTH_FBC_VERSION) {
        if (len >= 4u) {
            if (walk_take(w, 0u, 4u, len)) return 1;
            pos = 4u;
        }
        return walk_bytes(w, pos, len, len);
    }
    if (magic_fbc(image, len)) return walk_bytes(w, 0u, len, len);
    while (pos < len) {
        size_t next = forth_fcode_step(image, len, pos, 0);
        size_t n = 1u;
        if (next > pos && next <= len) n = next - pos;
        if (walk_take(w, pos, n, len)) return 1;
        pos += n;
    }
    return 0;
}

static int walk_image(const uint8_t *image, size_t len, const FbcMap *m, RowWalk *w) {
    static const size_t hdr_end[10] = { 4, 5, 6, 8, 10, 12, 16, 18, 20, 22 };
    size_t prev = 0;
    size_t pos;
    size_t exp_end;
    size_t head_end;
    size_t list_end;
    size_t cursor;
    unsigned field;
    uint16_t wi;
    int s;
    for (field = 0; field < 10u; field++) {
        if (walk_take(w, prev, hdr_end[field] - prev, len)) return 1;
        prev = hdr_end[field];
    }
    for (s = 0; s < 4; s++) {
        size_t at = 22u + (size_t)s * 8u;
        if (walk_take(w, at, 8u, len)) return 1;
    }
    pos = m->off[FORTH_FBC_SEC_HEAD];
    exp_end = pos + (size_t)m->nwords * FORTH_FBC_HEAD_REC;
    head_end = pos + m->len[FORTH_FBC_SEC_HEAD];
    while (pos + FORTH_FBC_HEAD_REC <= exp_end) {
        if (walk_take(w, pos, FORTH_FBC_HEAD_REC, len)) return 1;
        pos += FORTH_FBC_HEAD_REC;
    }
    while (pos + 6u <= head_end) {
        if (walk_take(w, pos, 6u, len)) return 1;
        pos += 6u;
    }
    cursor = m->off[FORTH_FBC_SEC_LIST];
    list_end = cursor + m->len[FORTH_FBC_SEC_LIST];
    for (wi = 0; wi < m->nwords && cursor < list_end; wi++) {
        uint16_t comp = 0;
        uint16_t loff = 0;
        uint8_t seg = 0;
        size_t body = 0;
        size_t ip;
        if (fbc_head_get(image, m, wi, NULL, NULL, &seg, &loff, &comp, NULL, NULL) != 0 ||
            comp == 0 || fbc_list_file(m, seg, loff, comp, &body) != 0 ||
            body < cursor || body + (size_t)comp > list_end) {
            if (walk_bytes(w, cursor, list_end, len)) return 1;
            cursor = list_end;
            break;
        }
        if (walk_pad(w, &cursor, body, len)) return 1;
        if (fbc_lit_exit(image + body, (size_t)comp)) {
            if (walk_take(w, body, (size_t)comp, len)) return 1;
            cursor = body + (size_t)comp;
            continue;
        }
        ip = 0;
        while (ip < (size_t)comp) {
            size_t next = forth_fcode_step(image + body, (size_t)comp, ip, 0);
            size_t n = 1u;
            if (next > ip && next <= (size_t)comp) n = next - ip;
            else next = ip + 1u;
            if (walk_take(w, body + ip, n, len)) return 1;
            ip = next;
        }
        cursor = body + (size_t)comp;
    }
    if (walk_pad(w, &cursor, list_end, len)) return 1;
    pos = m->atom_at;
    while (pos + 2u <= m->atom_end) {
        uint8_t t = image[pos];
        uint8_t n = image[pos + 1];
        size_t rec = pos + 2u + (size_t)n;
        size_t atom;
        if ((t != 1 && t != 2) || n == 0 || rec > m->atom_end) break;
        atom = pos;
        if (t == 1) {
            while (pos < rec) {
                size_t span = tag1_row(image, atom, rec, pos);
                if (walk_take(w, pos, span, len)) return 1;
                pos += span;
            }
        } else {
            if (walk_take(w, pos, rec - pos, len)) return 1;
            pos = rec;
        }
    }
    if (pos < m->atom_end && walk_bytes(w, pos, m->atom_end, len)) return 1;
    if (m->boot > 0u) {
        size_t o = m->off[FORTH_FBC_SEC_CODE];
        size_t bend = o + m->boot;
        size_t p = o;
        while (p < bend) {
            size_t start = p;
            size_t n;
            while (p + 1u < bend && image[p] != '\n') p++;
            n = (p + 1u) - start;
            while (n > 0u) {
                size_t piece = n > 65535u ? 65535u : n;
                if (walk_take(w, start, piece, len)) return 1;
                start += piece;
                n -= piece;
            }
            p++;
        }
    }
    return 0;
}

int forth_disassemble_move(const uint8_t *image, size_t len, size_t at,
                           int delta, int to_end, size_t *out_at) {
    RowWalk w;
    FbcMap map;
    int mapped;
    if (!image || !out_at || len == 0u) return -1;
    if (at >= len) at = len - 1u;
    w.target = at;
    w.mode = to_end ? ROW_LAST : ROW_FIND;
    w.want = 0;
    w.index = 0;
    w.result = 0;
    w.hit = 0;
    mapped = magic_fbc(image, len) && len >= 54u && image[4] == FORTH_FBC_VERSION &&
             fbc_map(image, len, &map) == 0;
    if (mapped) (void)walk_image(image, len, &map, &w);
    else (void)walk_plain(image, len, &w);
    if (!w.hit) return -1;
    if (to_end || delta == 0) {
        *out_at = w.result;
        return 0;
    }
    if (delta < 0 && w.index + delta <= 0) {
        *out_at = 0;
        return 0;
    }
    w.want = w.index + delta;
    w.mode = ROW_SEEK;
    w.index = 0;
    w.hit = 0;
    w.result = 0;
    if (mapped) (void)walk_image(image, len, &map, &w);
    else (void)walk_plain(image, len, &w);
    if (!w.hit) return -1;
    *out_at = w.result;
    return 0;
}
