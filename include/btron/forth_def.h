/*
 * B-System BTRON3 / T-FW — forth_def.h
 * ANS Forth-2012 Core Subset & IEEE 1275-1994 Standard FCode Definitions
 * Pure C99, adheres to NASA/JPL Power of Ten rules.
 */

#ifndef _BTRON_FORTH_DEF_H_
#define _BTRON_FORTH_DEF_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Conditional Feature Modules (Override via -DFORTH_ENABLE_...=0) ─ */
#ifndef FORTH_ENABLE_DEVTREE
    #define FORTH_ENABLE_DEVTREE 1
#endif
#ifndef FORTH_ENABLE_WINDOW
    #define FORTH_ENABLE_WINDOW  1
#endif
#ifndef FORTH_ENABLE_REPL
    #define FORTH_ENABLE_REPL    1
#endif
#ifndef FORTH_ENABLE_BSF
    #define FORTH_ENABLE_BSF     1
#endif

/* ── Multi-Tier Cell Width Abstraction ─────────────────────────── */
#if defined(FORTH_16BIT) || defined(TFW_Z80) || defined(__IA16__) || defined(__MSDOS__)
    typedef int16_t          forth_cell_t;
    typedef uint16_t         forth_ucell_t;
    #define FORTH_CELL_SIZE      2
    #define FORTH_CELL_SHIFT     1
    #define FORTH_STACK_MAX      128
    #define FORTH_RSTACK_MAX     64
    #define FORTH_ARENA_MAX      (16 * 1024)
    #define FORTH_TIB_MAX        256
    #define FORTH_DEV_MAX        64
    #define FORTH_USER_TOK_MAX   128
#elif defined(FORTH_32BIT) || defined(__arm__) || defined(__mips__) || defined(__i386__)
    typedef int32_t          forth_cell_t;
    typedef uint32_t         forth_ucell_t;
    #define FORTH_CELL_SIZE      4
    #define FORTH_CELL_SHIFT     2
    #define FORTH_STACK_MAX      512
    #define FORTH_RSTACK_MAX     256
    #define FORTH_ARENA_MAX      (128 * 1024)
    #define FORTH_TIB_MAX        1024
    #define FORTH_DEV_MAX        128
    #define FORTH_USER_TOK_MAX   512
#else
    /* Native 64-bit / default host architecture */
    typedef intptr_t         forth_cell_t;
    typedef uintptr_t        forth_ucell_t;
    #define FORTH_CELL_SIZE      ((int)sizeof(forth_cell_t))
    #define FORTH_CELL_SHIFT     ((sizeof(forth_cell_t) == 8) ? 3 : 2)
    #define FORTH_STACK_MAX      512
    #define FORTH_RSTACK_MAX     256
    #define FORTH_ARENA_MAX      (512 * 1024)
    #define FORTH_TIB_MAX        1024
    #define FORTH_DEV_MAX        256
    #define FORTH_USER_TOK_MAX   512
#endif

/* ── 64-Byte Cache Line Alignment ───────────────────────────────── */
#if defined(__GNUC__) || defined(__clang__)
    #define FORTH_ALIGN64    __attribute__((aligned(64)))
    #define FORTH_HOT        __attribute__((hot))
    #define FORTH_INLINE     inline __attribute__((always_inline))
#else
    #define FORTH_ALIGN64
    #define FORTH_HOT
    #define FORTH_INLINE     inline
#endif

/* ── IEEE 1275-1994 Standard 1-Byte FCode Tokens (0x00 - 0xFF) ──── */
enum ForthToken {
    /* 0x00: End of FCode program */
    FORTH_TOK_END          = 0x00, /* end0 */

    /* 0x01 - 0x0F: IEEE 1275 2-Byte Prefix Escape Tokens */
    FORTH_TOK_PFX_EXT1     = 0x01, /* 0x100..0x1FF standard extended */
    FORTH_TOK_PFX_EXT2     = 0x02, /* 0x200..0x2FF standard extended (devtree) */
    FORTH_TOK_PFX_EXT3     = 0x03, /* 0x300..0x3FF standard extended */
    FORTH_TOK_PFX_EXT4     = 0x04, /* 0x400..0x4FF standard extended */
    FORTH_TOK_PFX_EXT5     = 0x05, /* 0x500..0x5FF standard extended */
    FORTH_TOK_PFX_VENDOR   = 0x06, /* 0x600..0x6FF B-System vendor extensions */
    FORTH_TOK_PFX_BSF      = 0x07, /* 0x700..0x7FF BSF Q16.16/DSP extensions */
    FORTH_TOK_PFX_USER0    = 0x08, /* 0x800..0xFFF local/user FCode tokens */
    FORTH_TOK_PFX_USER7    = 0x0F,

    /* 0x10 - 0x1D: Literals, Branches, Loops, Execution */
    FORTH_TOK_BLIT         = 0x10, /* b(lit): 4-byte BE signed 32-bit literal */
    FORTH_TOK_BTICK        = 0x11, /* b('): 2-byte BE token */
    FORTH_TOK_BQUOTE       = 0x12, /* b("): counted string */
    FORTH_TOK_BBRANCH      = 0x13, /* bbranch: 2-byte BE signed rel offset */
    FORTH_TOK_BQBRANCH     = 0x14, /* b?branch: 2-byte BE signed rel offset */
    FORTH_TOK_BLOOP        = 0x15, /* b(loop): 2-byte BE signed rel offset */
    FORTH_TOK_BPLOOP       = 0x16, /* b(+loop): 2-byte BE signed rel offset */
    FORTH_TOK_BDO          = 0x17, /* b(do): 2-byte BE signed rel offset */
    FORTH_TOK_BQDO         = 0x18, /* b(?do): 2-byte BE signed rel offset */
    FORTH_TOK_I            = 0x19, /* i */
    FORTH_TOK_J            = 0x1A, /* j */
    FORTH_TOK_BLEAVE       = 0x1B, /* b(leave) */
    FORTH_TOK_BOF          = 0x1C, /* b(of): 2-byte BE signed rel offset */
    FORTH_TOK_EXECUTE      = 0x1D, /* execute */

    /* 0x1E - 0x2F: Arithmetic & Bitwise Logic */
    FORTH_TOK_PLUS         = 0x1E, /* + */
    FORTH_TOK_MINUS        = 0x1F, /* - */
    FORTH_TOK_MULT         = 0x20, /* * */
    FORTH_TOK_DIV          = 0x21, /* / */
    FORTH_TOK_MOD          = 0x22, /* mod */
    FORTH_TOK_AND          = 0x23, /* and */
    FORTH_TOK_OR           = 0x24, /* or */
    FORTH_TOK_XOR          = 0x25, /* xor */
    FORTH_TOK_INVERT       = 0x26, /* invert */
    FORTH_TOK_LSHIFT       = 0x27, /* lshift */
    FORTH_TOK_RSHIFT       = 0x28, /* rshift */
    FORTH_TOK_ARSHIFT      = 0x29, /* >>a */
    FORTH_TOK_SLASH_MOD    = 0x2A, /* /mod */
    FORTH_TOK_U_SLASH_MOD  = 0x2B, /* u/mod */
    FORTH_TOK_NEGATE       = 0x2C, /* negate */
    FORTH_TOK_ABS          = 0x2D, /* abs */
    FORTH_TOK_MIN          = 0x2E, /* min */
    FORTH_TOK_MAX          = 0x2F, /* max */

    /* 0x30 - 0x33: Return Stack & Exit */
    FORTH_TOK_TO_R         = 0x30, /* >r */
    FORTH_TOK_R_FROM       = 0x31, /* r> */
    FORTH_TOK_R_FETCH      = 0x32, /* r@ */
    FORTH_TOK_EXIT         = 0x33, /* exit */

    /* 0x34 - 0x45: Comparisons */
    FORTH_TOK_ZERO_EQ      = 0x34, /* 0= */
    FORTH_TOK_ZERO_NEQ     = 0x35, /* 0<> */
    FORTH_TOK_ZERO_LT      = 0x36, /* 0< */
    FORTH_TOK_ZERO_LE      = 0x37, /* 0<= */
    FORTH_TOK_ZERO_GT      = 0x38, /* 0> */
    FORTH_TOK_ZERO_GE      = 0x39, /* 0>= */
    FORTH_TOK_LT           = 0x3A, /* < */
    FORTH_TOK_GT           = 0x3B, /* > */
    FORTH_TOK_EQ           = 0x3C, /* = */
    FORTH_TOK_NEQ          = 0x3D, /* <> */
    FORTH_TOK_U_GT         = 0x3E, /* u> */
    FORTH_TOK_U_LE         = 0x3F, /* u<= */
    FORTH_TOK_U_LT         = 0x40, /* u< */
    FORTH_TOK_U_GE         = 0x41, /* u>= */
    FORTH_TOK_GE           = 0x42, /* >= */
    FORTH_TOK_LE           = 0x43, /* <= */
    FORTH_TOK_BETWEEN      = 0x44, /* between */
    FORTH_TOK_WITHIN       = 0x45, /* within */

    /* 0x46 - 0x59: Stack Manipulation & Shifts */
    FORTH_TOK_DROP         = 0x46, /* drop */
    FORTH_TOK_DUP          = 0x47, /* dup */
    FORTH_TOK_OVER         = 0x48, /* over */
    FORTH_TOK_SWAP         = 0x49, /* swap */
    FORTH_TOK_ROT          = 0x4A, /* rot */
    FORTH_TOK_MINUS_ROT    = 0x4B, /* -rot */
    FORTH_TOK_TUCK         = 0x4C, /* tuck */
    FORTH_TOK_NIP          = 0x4D, /* nip */
    FORTH_TOK_PICK         = 0x4E, /* pick */
    FORTH_TOK_ROLL         = 0x4F, /* roll */
    FORTH_TOK_QDUP         = 0x50, /* ?dup */
    FORTH_TOK_DEPTH        = 0x51, /* depth */
    FORTH_TOK_TWO_DROP     = 0x52, /* 2drop */
    FORTH_TOK_TWO_DUP      = 0x53, /* 2dup */
    FORTH_TOK_TWO_OVER     = 0x54, /* 2over */
    FORTH_TOK_TWO_SWAP     = 0x55, /* 2swap */
    FORTH_TOK_TWO_ROT      = 0x56, /* 2rot */
    FORTH_TOK_TWO_DIV      = 0x57, /* 2/ */
    FORTH_TOK_U_TWO_DIV    = 0x58, /* u2/ */
    FORTH_TOK_TWO_STAR     = 0x59, /* 2* */

    /* 0x62 - 0x69: Address Arithmetic */
    FORTH_TOK_CHAR_PLUS    = 0x62, /* ca1+ / char+ */
    FORTH_TOK_CELL_PLUS    = 0x65, /* na1+ / cell+ */
    FORTH_TOK_CHARS        = 0x66, /* /c* / chars */
    FORTH_TOK_CELLS        = 0x69, /* /n* / cells */

    /* 0x6D - 0x76: Memory Access */
    FORTH_TOK_FETCH        = 0x6D, /* @ */
    FORTH_TOK_C_FETCH      = 0x71, /* c@ */
    FORTH_TOK_STORE        = 0x72, /* ! */
    FORTH_TOK_C_STORE      = 0x75, /* c! */
    FORTH_TOK_PLUS_STORE   = 0x76, /* +! */

    /* 0x8F - 0x9D: Terminal Output */
    FORTH_TOK_EMIT         = 0x8F, /* emit */
    FORTH_TOK_TYPE         = 0x90, /* type */
    FORTH_TOK_CR           = 0x92, /* cr */
    FORTH_TOK_DOT          = 0x9D, /* . */

    /* 0xA4 - 0xA9: Compact 1-Byte Standard Constants */
    FORTH_TOK_CONST_M1     = 0xA4, /* -1 */
    FORTH_TOK_CONST_0      = 0xA5, /* 0 */
    FORTH_TOK_CONST_1      = 0xA6, /* 1 */
    FORTH_TOK_CONST_2      = 0xA7, /* 2 */
    FORTH_TOK_CONST_3      = 0xA8, /* 3 */
    FORTH_TOK_CONST_BL     = 0xA9, /* bl (32) */

    /* 0xAD - 0xB2: Dictionary / Arena Compilation */
    FORTH_TOK_HERE         = 0xAD, /* here */
    FORTH_TOK_ALLOT        = 0xAE, /* allot */
    FORTH_TOK_C_COMMA      = 0xAF, /* c, */
    FORTH_TOK_COMMA        = 0xB2, /* , */

    /* 0xC4 - 0xC6: CASE / OF / ENDOF / ENDCASE */
    FORTH_TOK_BCASE        = 0xC4, /* b(case) */
    FORTH_TOK_BENDCASE     = 0xC5, /* b(endcase) */
    FORTH_TOK_BENDOF       = 0xC6, /* b(endof): 2-byte BE signed rel offset */

    /* 0xF0 - 0xF3: IEEE 1275 FCode Program Headers */
    FORTH_TOK_START0       = 0xF0,
    FORTH_TOK_START1       = 0xF1,
    FORTH_TOK_START2       = 0xF2,
    FORTH_TOK_START4       = 0xF3,

    /* 0xFF: End of FCode program */
    FORTH_TOK_END1         = 0xFF,
    FORTH_TOKEN_COUNT      = 256
};

/* ── IEEE 1275 Extended FCode Sub-Tokens (Prefix 0x02: 0x200..0x2FF) ─ */
enum ForthExt2SubToken {
    FORTH_EXT2_MY_SELF     = 0x03, /* 0x203: my-self */
    FORTH_EXT2_FIND_DEV    = 0x10, /* 0x210: find-device */
    FORTH_EXT2_PEER        = 0x11, /* 0x211: peer */
    FORTH_EXT2_CHILD       = 0x12, /* 0x212: child */
    FORTH_EXT2_PARENT      = 0x13, /* 0x213: parent */
    FORTH_EXT2_GET_PROP    = 0x14, /* 0x214: get-property */
    FORTH_EXT2_SET_PROP    = 0x15, /* 0x215: set-property */
    FORTH_EXT2_DEV_TREE    = 0x16, /* 0x216: dev-tree / ls */
    FORTH_EXT2_PWD         = 0x17, /* 0x217: pwd */
    FORTH_EXT2_BYTE_LOAD   = 0x3E  /* 0x23E: byte-load */
};

/* ── B-System Vendor FCode Sub-Tokens (Prefix 0x06: 0x600..0x6FF) ── */
enum ForthVendorSubToken {
    /* Compact literal & core extensions */
    FORTH_VEND_LIT8        = 0x01, /* 1-byte signed literal (3 B total) */
    FORTH_VEND_LIT64       = 0x02, /* 8-byte BE 64-bit literal */
    FORTH_VEND_TWO_TO_R    = 0x03, /* 2>r */
    FORTH_VEND_TWO_R_FROM  = 0x04, /* 2r> */
    FORTH_VEND_KEY         = 0x05, /* key */
    FORTH_VEND_KEY_Q       = 0x06, /* key? */
    FORTH_VEND_BYE         = 0x07, /* bye */

    /* Interactive REPL (FORTH_ENABLE_REPL) */
    FORTH_VEND_WORDS       = 0x10, /* words */
    FORTH_VEND_HELP        = 0x11, /* help */
    FORTH_VEND_DOT_S       = 0x12, /* .s */

    /* B-System Window, Graphics & File (FORTH_ENABLE_WINDOW) */
    FORTH_VEND_WND_OPEN    = 0x20,
    FORTH_VEND_WND_CLOSE   = 0x21,
    FORTH_VEND_WND_PIXEL   = 0x22,
    FORTH_VEND_WND_VLINE   = 0x23,
    FORTH_VEND_WND_RECT    = 0x24,
    FORTH_VEND_WND_CLEAR   = 0x25,
    FORTH_VEND_WND_UPDATE  = 0x26,
    FORTH_VEND_WND_SIZE    = 0x27,
    FORTH_VEND_RGB         = 0x28,
    FORTH_VEND_INCLUDE     = 0x29,
    FORTH_VEND_WND_ON_PAINT= 0x2A,
    FORTH_VEND_MS          = 0x2B,
    FORTH_VEND_DISPLAY_Q   = 0x2C,
    FORTH_VEND_LOAD_FILE   = 0x2D,
    FORTH_VEND_LATOM       = 0x2E  /* 3-byte ref: prefix, sub, atom index */
};

/* ── Dictionary Header Flags ────────────────────────────────────── */
#define FORTH_FLAG_IMMEDIATE 0x80
#define FORTH_FLAG_SMUDGE    0x40
#define FORTH_FLAG_TWO_BYTE  0x20  /* CFA is 2-byte FCode (prefix + sub) */
#define FORTH_LEN_MASK       0x1F

/* ── OpenFirmware Device-Tree Sizing ────────────────────────────── */
#define FCODE_MAX_PROPS      8
#define FCODE_PROP_KEY_LEN   16
#define FCODE_NODE_NAME_LEN  16

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_FORTH_DEF_H_ */
