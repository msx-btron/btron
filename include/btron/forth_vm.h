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
#endif

    /* Error and status */
    int            last_error;
};

/* ── Engine API ─────────────────────────────────────────────────── */
void        forth_vm_init_with_config(ForthVM *vm, const ForthVMConfig *cfg);
void        forth_vm_reset_stacks(ForthVM *vm);
void        forth_vm_mark(const ForthVM *vm, ForthVMMark *out);
void        forth_vm_rewind(ForthVM *vm, const ForthVMMark *mark);
int         forth_eval(ForthVM *vm, const char *line);
int         forth_eval_fcode(ForthVM *vm, const uint8_t *stream, size_t len);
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
