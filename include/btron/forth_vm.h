/*
 * B-System BTRON3 / T-FW — forth_vm.h
 * Forth Virtual Machine & OpenFirmware Device-Tree API
 * Pure C99, adheres to NASA/JPL Power of Ten rules.
 */

#ifndef _BTRON_FORTH_VM_H_
#define _BTRON_FORTH_VM_H_

#include "forth_def.h"
#include <btron/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#if FORTH_ENABLE_DEVTREE
/* ── Device-Tree Types ──────────────────────────────────────────── */
typedef struct {
    char           key[FCODE_PROP_KEY_LEN];
    const uint8_t *val;
    uint16_t       len;
} FCodeProp;

typedef struct FCodeNode {
    char              name[FCODE_NODE_NAME_LEN];
    struct FCodeNode *parent;
    struct FCodeNode *peer;
    struct FCodeNode *child;
    uint8_t           num_props;
    FCodeProp         props[FCODE_MAX_PROPS];
    const uint8_t    *methods_fcode;
    uint16_t          methods_len;
} FCodeNode;
#endif

/* ── Caller-Supplied Static Backing Buffers ─────────────────────── */
typedef struct {
    forth_cell_t *dstack;
    uint16_t      dstack_cap;
    forth_cell_t *rstack;
    uint16_t      rstack_cap;
    forth_cell_t *cstack;
    uint16_t      cstack_cap;
    uint8_t      *arena;
    uint32_t      arena_cap;
    uint8_t      *ram;
    uint32_t      ram_cap;
    uint32_t     *user_xt;
    uint16_t      user_xt_cap;
#if FORTH_ENABLE_DEVTREE
    FCodeNode    *dev_nodes;
    uint16_t      dev_nodes_cap;
#endif
} ForthVMConfig;

typedef struct {
    FORTH_ALIGN64 forth_cell_t dstack[FORTH_STACK_MAX];
    FORTH_ALIGN64 forth_cell_t rstack[FORTH_RSTACK_MAX];
    FORTH_ALIGN64 forth_cell_t cstack[FORTH_STACK_MAX];
    FORTH_ALIGN64 uint8_t      arena[FORTH_ARENA_MAX];
    FORTH_ALIGN64 uint8_t      ram[FORTH_ARENA_MAX];
    uint32_t                   user_xt[FORTH_USER_TOK_MAX];
#if FORTH_ENABLE_DEVTREE
    FCodeNode                  dev_nodes[FORTH_DEV_MAX];
#endif
} ForthVMDefaultBuffers;

static inline ForthVMConfig forth_vm_default_config(ForthVMDefaultBuffers *buf) {
    ForthVMConfig cfg;
    cfg.dstack      = buf->dstack;
    cfg.dstack_cap  = FORTH_STACK_MAX;
    cfg.rstack      = buf->rstack;
    cfg.rstack_cap  = FORTH_RSTACK_MAX;
    cfg.cstack      = buf->cstack;
    cfg.cstack_cap  = FORTH_STACK_MAX;
    cfg.arena       = buf->arena;
    cfg.arena_cap   = FORTH_ARENA_MAX;
    cfg.ram         = buf->ram;
    cfg.ram_cap     = FORTH_ARENA_MAX;
    cfg.user_xt     = buf->user_xt;
    cfg.user_xt_cap = FORTH_USER_TOK_MAX;
#if FORTH_ENABLE_DEVTREE
    cfg.dev_nodes     = buf->dev_nodes;
    cfg.dev_nodes_cap = FORTH_DEV_MAX;
#endif
    return cfg;
}

/* ── Dictionary / Arena Watermark (O(1) Rewind) ─────────────────── */
typedef struct {
    forth_cell_t latest;
    forth_cell_t here;
    uint16_t     user_xt_count;
} ForthVMMark;

/* ── Forth Virtual Machine Context ──────────────────────────────── */
typedef struct ForthVM ForthVM;

typedef void (*ForthPrimFn)(ForthVM *vm);
typedef void (*ForthExtDispatchFn)(ForthVM *vm, uint8_t sub);

struct ForthVM {
    /* Caller-supplied backing slices (zero heap allocation) */
    forth_cell_t  *dstack;
    forth_cell_t  *rstack;
    forth_cell_t  *cstack;
    uint8_t       *arena;            /* Dictionary & compiled bytecode */
    uint8_t       *ram;              /* User addressable memory (optional) */
    uint32_t      *user_xt;          /* IEEE 1275 local tokens 0x800..0xFFF -> arena offset */
    uint32_t       arena_cap;
    uint32_t       ram_cap;
    uint16_t       dstack_cap;
    uint16_t       rstack_cap;
    uint16_t       cstack_cap;
    uint16_t       user_xt_cap;
    uint16_t       user_xt_count;

    /* Stack pointers and cached TOS */
    forth_cell_t   dsp;              /* Data stack index (-1 = empty) */
    forth_cell_t   rsp;              /* Return stack index (-1 = empty) */
    forth_cell_t   tos;              /* Top of stack register-cached */
    bool           tos_valid;

    /* Execution state */
    const uint8_t *ip;               /* Instruction pointer */
    const uint8_t *ip_limit;         /* Bounded execution limit */
    uint32_t       max_steps;        /* Optional step cap per exec (0 = unlimited) */
    bool           halted;
    uint8_t        eval_depth;       /* Nested eval/INCLUDE guard (max 8) */
    bool           state;            /* 0 = interpret, 1 = compile */
    forth_cell_t   latest;           /* Offset to latest dictionary header */
    forth_cell_t   here;             /* Compilation pointer in arena */
    int16_t        csp;              /* Compiler control stack pointer */

#if FORTH_ENABLE_BSF
    /* BSF Fixed-Point & Pluggable Vendor 0x07 Extension */
    bool               bsf_fix16_mode; /* Parse decimals as Q16.16 fixed-point */
    ForthExtDispatchFn ext7_dispatch;  /* Handler for IEEE 1275 0x700..0x7FF */
    void              *user_data;      /* Opaque extension context */
#endif

#if FORTH_ENABLE_DEVTREE
    /* OpenFirmware Device Tree */
    FCodeNode     *dev_nodes;
    uint16_t       dev_nodes_cap;
    uint16_t       num_dev_nodes;
    FCodeNode     *active_node;
#endif

    /* Core I/O & Include Callback Hooks */
    void         (*emit_fn)(char c);
    int          (*key_fn)(void);
    bool         (*key_q_fn)(void);
    int          (*include_fn)(ForthVM *vm, const char *path);

#if FORTH_ENABLE_WINDOW
    /* Window, File & Graphics Callback Hooks */
    forth_cell_t (*wnd_open_fn)(ForthVM *vm, forth_cell_t w, forth_cell_t h);
    void         (*wnd_close_fn)(ForthVM *vm, forth_cell_t wnd);
    void         (*wnd_pixel_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t x, forth_cell_t y, forth_cell_t col);
    void         (*wnd_vline_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t x, forth_cell_t y1, forth_cell_t y2, forth_cell_t col);
    void         (*wnd_rect_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t x, forth_cell_t y, forth_cell_t w, forth_cell_t h, forth_cell_t col);
    void         (*wnd_clear_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t col);
    void         (*wnd_update_fn)(ForthVM *vm, forth_cell_t wnd);
    void         (*wnd_size_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t *out_w, forth_cell_t *out_h);
    void         (*wnd_on_paint_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t xt);
    void         (*ms_fn)(ForthVM *vm, forth_cell_t ms);
    forth_cell_t (*file_read_fn)(ForthVM *vm, forth_cell_t dst_addr, forth_cell_t max_bytes, const char *path);

    /* Cabinet, Async File Copy & Volume Integrity Automation Hooks */
    forth_cell_t (*cab_open_fn)(ForthVM *vm, const char *dir_path);
    void         (*cab_place_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t x, forth_cell_t y, forth_cell_t w, forth_cell_t h);
    forth_cell_t (*cab_count_fn)(ForthVM *vm, forth_cell_t wnd);
    forth_cell_t (*cab_item_size_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t idx);
    void         (*cab_sel_clear_fn)(ForthVM *vm, forth_cell_t wnd);
    void         (*cab_sel_add_fn)(ForthVM *vm, forth_cell_t wnd, forth_cell_t idx);
    forth_cell_t (*cab_copy_sel_fn)(ForthVM *vm, forth_cell_t wnd, const char *dst_dir);
    void         (*copy_status_fn)(ForthVM *vm, forth_cell_t *out_active, forth_cell_t *out_errs);
    void         (*vol_info_fn)(ForthVM *vm, const char *vol_name, forth_cell_t *out_free_kb, forth_cell_t *out_total_kb);
    forth_cell_t (*vol_check_fn)(ForthVM *vm, const char *vol_name);
    forth_cell_t (*vol_clean_fn)(ForthVM *vm, const char *dir_path);
#endif

    /* Error and status */
    int            last_error;

    /* Arena offset of a mapped FBC section, or -1 when it is not mapped.
     * FAR adds (window << 16) + offset to this base. A normal load expands
     * FAR back to a near token, so these stay -1 unless a compact stream
     * is executed directly. */
    forth_cell_t   seg_base[FORTH_FBC_SEC_N];
};

/* ── Engine API ─────────────────────────────────────────────────── */
void        forth_vm_init_with_config(ForthVM *vm, const ForthVMConfig *cfg);

static inline void forth_vm_init(ForthVM *vm) {
    static ForthVMDefaultBuffers buf;
    ForthVMConfig cfg = forth_vm_default_config(&buf);
    forth_vm_init_with_config(vm, &cfg);
}
void        forth_vm_reset_stacks(ForthVM *vm);
void        forth_vm_mark(const ForthVM *vm, ForthVMMark *out);
void        forth_vm_rewind(ForthVM *vm, const ForthVMMark *mark);
int         forth_eval(ForthVM *vm, const char *line);
int         forth_eval_fcode(ForthVM *vm, const uint8_t *stream, size_t len);

/* Dictionary emission used by the source front end. The VM does not parse text. */
forth_cell_t align_cell(forth_cell_t offset);
bool         emit_u8(ForthVM *vm, uint8_t b);
bool         emit_i16(ForthVM *vm, int16_t v);
bool         emit_literal(ForthVM *vm, forth_cell_t val);
void         dict_create_user(ForthVM *vm, const char *name, uint8_t flags);
forth_cell_t dict_find(ForthVM *vm, const char *name, uint8_t len,
                       uint8_t *out_flags, uint8_t *out_b0, uint8_t *out_b1);
bool         parse_number(const ForthVM *vm, const char *str, forth_cell_t *out_val);
int          forth_strncasecmp(const char *s1, const char *s2, size_t n);
void         forth_fcode_write_i16(uint8_t *p, int16_t v);
void         forth_fcode_write_i32(uint8_t *p, int32_t v);
#if FORTH_ENABLE_WINDOW
forth_cell_t default_file_read(ForthVM *vm, forth_cell_t dst_addr, forth_cell_t max_bytes, const char *path);
#endif

/* One FCode instruction. Returns the index of the next opcode, or 0 on a truncated stream.
 * *is_exit is set when the opcode is EXIT (end of a colon body). */
size_t       forth_fcode_step(const uint8_t *code, size_t len, size_t i, int *is_exit);

/* Operand shape of one disassembler table row. A new opcode is one row. */
enum {
    FORTH_DIS_BYTE = 1,
    FORTH_DIS_OFF16,
    FORTH_DIS_LIT32,
    FORTH_DIS_TOK16,
    FORTH_DIS_STR,
    FORTH_DIS_HDR,
    FORTH_DIS_SUB,
    FORTH_DIS_USER,
    FORTH_DIS_LIT8,
    FORTH_DIS_LIT16,
    FORTH_DIS_LIT64,
    FORTH_DIS_ATOM8,
    FORTH_DIS_ATOM16,
    FORTH_DIS_FAR
};

/* Walk the primary opcode table, then each extension prefix. -1 past the end.
 * name may be NULL when the row prints a value instead of a mnemonic. */
int          forth_disasm_op(unsigned index, uint8_t *op, const char **name, int *form);
int          forth_disasm_sub(uint8_t prefix, unsigned index, uint8_t *sub,
                              const char **name, int *form);

/* One FBC atom. Tag 1 is a symbol. Tag 2 is a literal instruction. */
typedef struct {
    uint8_t tag;
    uint8_t len;
    const uint8_t *bytes;
} ForthAtom;

/* Write "0x…" for a numeric atom and "\"text\"" for a symbol atom. */
int          forth_atom_format(const ForthAtom *atom, char *out, size_t cap);
int          forth_disassemble(const uint8_t *code, size_t len, char *out, size_t cap);
/* Same listing. A LATOM or ATOM16 instruction prints the atom's value. */
int          forth_disassemble_atoms(const uint8_t *code, size_t len,
                                     const ForthAtom *atoms, uint16_t natoms,
                                     char *out, size_t cap);
/* One instruction at code[i]. No address and no newline.
 * *out_len is the byte length. atoms may be NULL. 0 on success. */
int          forth_disassemble_one(const uint8_t *code, size_t len, size_t i,
                                   const ForthAtom *atoms, uint16_t natoms,
                                   char *out, size_t cap, size_t *out_len);
/* One editor row at file offset `at`. A version 7 FBC1 image yields one
 * field, atom, import, head, instruction, or prelude line. Any other
 * version is not listed as a container. Export records and the import
 * records that follow them are the .head section, before .list. An export
 * record is 11 bytes. The version row names the extension regions the
 * bodies actually use. A word whose body is one literal and EXIT is one
 * row, "NAME    b(lit).32 0x…". Calls, b('), and in-body branches in that
 * word share digits in encounter order, "(1)" through "(9)" and "(0)" for
 * the tenth target. A branch names the instruction it reaches. Any other
 * buffer is one FCode instruction.
 * A tag-1 string atom is UTF-8 and wraps every 16 bytes on a character
 * boundary. Export and import names are that same UTF-8 text.
 * *out_len is at least 1. */
int          forth_disassemble_at(const uint8_t *image, size_t len, size_t at,
                                  char *out, size_t cap, size_t *out_len);
/* Row start `delta` rows from the row containing `at`. Negative delta
 * stops at offset 0. Positive delta stops on the last row. `to_end`
 * selects that last row and ignores delta. No listing text and no jump
 * digits. *out_at is less than len. Returns 0, or -1 when len is 0. */
int          forth_disassemble_move(const uint8_t *image, size_t len, size_t at,
                                    int delta, int to_end, size_t *out_at);

/* Background of one FBC1 byte in the binary editor. */
enum {
    FORTH_FBC_RGN_OTHER = 0,
    FORTH_FBC_RGN_HEADER,
    FORTH_FBC_RGN_ATOM,
    FORTH_FBC_RGN_IMPORT,
    FORTH_FBC_RGN_EXPORT,
    FORTH_FBC_RGN_ENTRY,
    FORTH_FBC_RGN_BODY,
    FORTH_FBC_RGN_CODE
};

int          forth_fbc_region(const uint8_t *image, size_t len, size_t at);
/* which is 1..9, or 10 for key 0. The jump belongs to the word that contains
 * at, from any byte of that word. *target is the entry byte. Version 7 only. */
int          forth_fbc_follow(const uint8_t *image, size_t len, size_t at,
                              int which, size_t *target);

/* Known exit depth of one user token whose body lives in another image. */
typedef struct {
    uint16_t token;
    int16_t  depth;
} ForthTokFx;

/* One-pass colon-body check. Not called by forth_eval or the BSF sample loop.
 * It reads only the bytecode. user_d, when set, holds the net data effect of
 * words already verified in this same image, at tokens user_base .. user_base+user_n.
 * fx holds effects of tokens that belong to other images. A token in neither
 * table is rejected; the checker does not guess. */
int          forth_verify_body(const uint8_t *code, size_t len, char *err, size_t err_len);
int          forth_verify_body_env(const uint8_t *code, size_t len, char *err, size_t err_len,
                                   const int16_t *user_d, uint16_t user_base, uint16_t user_n,
                                   const ForthTokFx *fx, uint16_t fx_n, int32_t *out_d);

/* FBC1 image of user words defined after `since`. The writer emits
 * version 7: a prelude, the first user-token index, an atom table (module
 * paths, word names, and repeated literal instructions), and one import
 * per external user token. Import records follow the 11-byte export
 * records in .head. Any other version is refused. ANSI Forth source is
 * unchanged.
 * `boot` may be NULL. */
int          forth_fbc_save(const ForthVM *vm, const ForthVMMark *since,
                            uint8_t *dst, size_t cap, size_t *out_len,
                            const char *boot, size_t boot_len);
/* Spans of user tokens loaded from other modules before this image is saved.
 * forthc of a .fth and a B-Sound VM reset clear the table. */
void         forth_fbc_reset_modules(void);
void         forth_fbc_note_module(uint16_t base, uint16_t count, const char *path);
int          forth_fbc_load(ForthVM *vm, const uint8_t *src, size_t len,
                            char *entry, size_t entry_cap);
/* Copy the prelude text. An empty prelude writes a NUL and returns 0. */
int          forth_fbc_prelude(const uint8_t *src, size_t len, char *dst, size_t cap);
/* Store that image as a sibling .fbc. `image` is caller storage. 0 on success. */
int          forth_fbc_shadow(ForthVM *vm, const ForthVMMark *since, const char *path,
                              uint8_t *image, size_t image_cap,
                              const char *boot, size_t boot_len);
forth_cell_t forth_find_xt(ForthVM *vm, const char *name);
int         forth_exec_xt(ForthVM *vm, forth_cell_t xt);
void        forth_abort(ForthVM *vm, const char *msg);
void        forth_register_prim1(ForthVM *vm, const char *name, uint8_t tok);
void        forth_register_prim2(ForthVM *vm, const char *name, uint8_t prefix, uint8_t sub);

/* Stack primitives */
void        forth_push(ForthVM *vm, forth_cell_t val);
forth_cell_t forth_pop(ForthVM *vm);

#if FORTH_ENABLE_REPL
void        forth_words(ForthVM *vm);
void        forth_help(ForthVM *vm);
#endif

#if FORTH_ENABLE_DEVTREE
void        forth_dev_dump(ForthVM *vm);
FCodeNode*  forth_dev_create(ForthVM *vm, const char *name, FCodeNode *parent);
FCodeNode*  forth_dev_find(ForthVM *vm, const char *path);
int         forth_dev_set_prop(FCodeNode *node, const char *key, const void *val, uint16_t len);
const void* forth_dev_get_prop(FCodeNode *node, const char *key, uint16_t *out_len);
#endif

#ifdef __cplusplus
}
#endif

#endif /* _BTRON_FORTH_VM_H_ */
