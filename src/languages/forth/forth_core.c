/*
 * B-System BTRON3 / T-FW — forth_core.c
 * Modular ANS Forth-2012 Core & IEEE 1275-1994 Standard FCode Engine
 * Pure C99, adheres to NASA/JPL Power of Ten rules.
 */

#include <btron/forth_vm.h>
#include <btron/libc_shim.h>

/* ── IEEE 1275 Big-Endian Encoding Helpers ──────────────────────── */
static FORTH_INLINE int16_t fcode_read_i16(const uint8_t *p) {
    return (int16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static FORTH_INLINE void fcode_write_i16(uint8_t *p, int16_t v) {
    uint16_t u = (uint16_t)v;
    p[0] = (uint8_t)((u >> 8) & 0xFF);
    p[1] = (uint8_t)(u & 0xFF);
}

static FORTH_INLINE int32_t fcode_read_i32(const uint8_t *p) {
    return (int32_t)(((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                     ((uint32_t)p[2] << 8)  |  (uint32_t)p[3]);
}

static FORTH_INLINE void fcode_write_i32(uint8_t *p, int32_t v) {
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)((u >> 24) & 0xFF);
    p[1] = (uint8_t)((u >> 16) & 0xFF);
    p[2] = (uint8_t)((u >> 8)  & 0xFF);
    p[3] = (uint8_t)(u & 0xFF);
}

static FORTH_INLINE int64_t fcode_read_i64(const uint8_t *p) {
    uint64_t hi = (uint32_t)fcode_read_i32(p);
    uint64_t lo = (uint32_t)fcode_read_i32(p + 4);
    return (int64_t)((hi << 32) | lo);
}

static FORTH_INLINE void fcode_write_i64(uint8_t *p, int64_t v) {
    uint64_t u = (uint64_t)v;
    fcode_write_i32(p,     (int32_t)(u >> 32));
    fcode_write_i32(p + 4, (int32_t)(u & 0xFFFFFFFFu));
}

/* ── Default I/O Callbacks ──────────────────────────────────────── */
static void default_emit(char c) {
#if BTRON_HOSTED || defined(FORTH_STANDALONE) || __STDC_HOSTED__
    putchar(c);
    fflush(stdout);
#else
    (void)c;
#endif
}

static int default_key(void) {
#if BTRON_HOSTED || defined(FORTH_STANDALONE) || __STDC_HOSTED__
    return getchar();
#else
    return -1;
#endif
}

static bool default_key_q(void) {
    return false;
}

#if FORTH_ENABLE_WINDOW
static forth_cell_t default_file_read(ForthVM *vm, forth_cell_t dst_addr, forth_cell_t max_bytes, const char *path) {
    if (!vm || !vm->ram || dst_addr < 0 || dst_addr + max_bytes > (forth_cell_t)vm->ram_cap || !path || !*path) return 0;
#if BTRON_HOSTED || defined(FORTH_STANDALONE) || __STDC_HOSTED__
    FILE *f = fopen(path, "rb");
    if (!f) {
        char buf[256];
        snprintf(buf, sizeof(buf), "assets/forth/%s", path);
        f = fopen(buf, "rb");
    }
    if (!f) {
        char buf[256];
        snprintf(buf, sizeof(buf), "SYS/%s", path);
        f = fopen(buf, "rb");
    }
    if (!f) return 0;
    size_t n = fread(&vm->ram[dst_addr], 1, (size_t)max_bytes, f);
    fclose(f);
    return (forth_cell_t)n;
#else
    (void)dst_addr; (void)max_bytes; (void)path;
    return 0;
#endif
}
#endif

static int forth_strncasecmp(const char *s1, const char *s2, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char c1 = s1[i];
        char c2 = s2[i];
        if (c1 >= 'a' && c1 <= 'z') c1 = (char)(c1 - 32);
        if (c2 >= 'a' && c2 <= 'z') c2 = (char)(c2 - 32);
        if (c1 != c2 || c1 == '\0') {
            return (int)((unsigned char)c1 - (unsigned char)c2);
        }
    }
    return 0;
}

#if FORTH_ENABLE_DEVTREE
static bool is_valid_dev_node(const ForthVM *vm, const FCodeNode *n) {
    if (!vm || !n || !vm->dev_nodes || vm->num_dev_nodes == 0) return false;
    return (n >= &vm->dev_nodes[0] && n < &vm->dev_nodes[vm->num_dev_nodes]);
}
#endif

/* ── Stack Access Helpers with TOS Caching ──────────────────────── */
void forth_push(ForthVM *vm, forth_cell_t val) {
    if (vm->dsp + 1 >= (forth_cell_t)vm->dstack_cap) {
        forth_abort(vm, "Data stack overflow");
        return;
    }
    vm->dstack[++vm->dsp] = val;
    vm->tos = val;
    vm->tos_valid = true;
}

forth_cell_t forth_pop(ForthVM *vm) {
    if (vm->dsp < 0) {
        forth_abort(vm, "Data stack underflow");
        return 0;
    }
    forth_cell_t val = vm->dstack[vm->dsp--];
    if (vm->dsp >= 0) {
        vm->tos = vm->dstack[vm->dsp];
        vm->tos_valid = true;
    } else {
        vm->tos_valid = false;
    }
    return val;
}

static void rpush(ForthVM *vm, forth_cell_t val) {
    if (vm->rsp + 1 >= (forth_cell_t)vm->rstack_cap) {
        forth_abort(vm, "Return stack overflow");
        return;
    }
    vm->rstack[++vm->rsp] = val;
}

static forth_cell_t rpop(ForthVM *vm) {
    if (vm->rsp < 0) {
        forth_abort(vm, "Return stack underflow");
        return 0;
    }
    return vm->rstack[vm->rsp--];
}

void forth_vm_reset_stacks(ForthVM *vm) {
    vm->dsp = -1;
    vm->rsp = -1;
    vm->tos_valid = false;
    vm->halted = false;
    vm->last_error = 0;
}

void forth_vm_mark(const ForthVM *vm, ForthVMMark *out) {
    if (!vm || !out) return;
    out->latest        = vm->latest;
    out->here          = vm->here;
    out->user_xt_count = vm->user_xt_count;
}

void forth_vm_rewind(ForthVM *vm, const ForthVMMark *mark) {
    if (!vm || !mark) return;
    vm->latest        = mark->latest;
    vm->here          = mark->here;
    vm->user_xt_count = mark->user_xt_count;
    vm->dsp           = -1;
    vm->rsp           = -1;
    vm->csp           = -1;
    vm->tos_valid     = false;
    vm->state         = false;
    vm->halted        = false;
    vm->last_error    = 0;
}

void forth_abort(ForthVM *vm, const char *msg) {
    vm->dsp = -1;
    vm->rsp = -1;
    vm->tos_valid = false;
    vm->state = false;
    vm->last_error = -1;
    if (msg && vm->emit_fn) {
        for (const char *p = msg; *p; p++) vm->emit_fn(*p);
        vm->emit_fn('\n');
    }
}

#if FORTH_ENABLE_REPL
void forth_words(ForthVM *vm) {
    if (!vm) return;
    forth_cell_t cur = vm->latest;
    int col = 0;
    while (cur != 0 && cur + (forth_cell_t)sizeof(forth_cell_t) < (forth_cell_t)vm->arena_cap) {
        forth_cell_t link = *(forth_cell_t *)&vm->arena[cur];
        forth_cell_t p = cur + (forth_cell_t)sizeof(forth_cell_t);
        uint8_t flen = vm->arena[p++];
        uint8_t wlen = flen & FORTH_LEN_MASK;
        if (!(flen & FORTH_FLAG_SMUDGE) && wlen > 0) {
            if (col + wlen + 1 > 72) {
                if (vm->emit_fn) vm->emit_fn('\n');
                col = 0;
            }
            for (uint8_t i = 0; i < wlen; i++) {
                if (vm->emit_fn) vm->emit_fn((char)vm->arena[p + i]);
            }
            if (vm->emit_fn) vm->emit_fn(' ');
            col += wlen + 1;
        }
        cur = link;
    }
    if (vm->emit_fn) vm->emit_fn('\n');
}

void forth_help(ForthVM *vm) {
    if (!vm || !vm->emit_fn) return;
    static const char help_msg[] =
        "T-FW OpenFirmware (IEEE 1275 FCode) / ANS Forth Engine\n"
        "Commands: WORDS DEV-TREE .S . BYE\n"
        "Stack:    DUP DROP SWAP OVER ROT -ROT TUCK NIP PICK ROLL ?DUP DEPTH >R R> R@\n"
        "Math:     + - * / MOD /MOD NEGATE ABS MIN MAX AND OR XOR INVERT LSHIFT RSHIFT 2* 2/\n"
        "Control:  IF ELSE THEN CASE OF ENDOF ENDCASE DO LOOP +LOOP I J BEGIN WHILE REPEAT UNTIL\n"
        "Memory:   @ ! C@ C! +! CELLS CELL+ CHARS CHAR+ HERE ALLOT , C, VARIABLE CONSTANT CREATE\n";
    for (const char *p = help_msg; *p; p++) {
        vm->emit_fn(*p);
    }
}
#endif

/* ── Dictionary Header & Compact Code Emission ──────────────────── */
static forth_cell_t align_cell(forth_cell_t offset) {
    forth_cell_t mask = (forth_cell_t)(FORTH_CELL_SIZE - 1);
    return (offset + mask) & ~mask;
}

static bool emit_u8(ForthVM *vm, uint8_t b) {
    if (vm->here >= (forth_cell_t)vm->arena_cap) {
        forth_abort(vm, "Arena overflow");
        return false;
    }
    vm->arena[vm->here++] = b;
    return true;
}

static bool emit_i16(ForthVM *vm, int16_t v) {
    if (vm->here + 2 > (forth_cell_t)vm->arena_cap) {
        forth_abort(vm, "Arena overflow");
        return false;
    }
    fcode_write_i16(&vm->arena[vm->here], v);
    vm->here += 2;
    return true;
}

static bool emit_literal(ForthVM *vm, forth_cell_t val) {
    if (val == -1) return emit_u8(vm, FORTH_TOK_CONST_M1);
    if (val == 0)  return emit_u8(vm, FORTH_TOK_CONST_0);
    if (val == 1)  return emit_u8(vm, FORTH_TOK_CONST_1);
    if (val == 2)  return emit_u8(vm, FORTH_TOK_CONST_2);
    if (val == 3)  return emit_u8(vm, FORTH_TOK_CONST_3);
    if (val == 32) return emit_u8(vm, FORTH_TOK_CONST_BL);
    if (val >= -128 && val <= 127) {
        if (vm->here + 3 > (forth_cell_t)vm->arena_cap) {
            forth_abort(vm, "Arena overflow");
            return false;
        }
        vm->arena[vm->here++] = FORTH_TOK_PFX_VENDOR;
        vm->arena[vm->here++] = FORTH_VEND_LIT8;
        vm->arena[vm->here++] = (uint8_t)(int8_t)val;
        return true;
    }
    if (val == (forth_cell_t)(int32_t)val) {
        if (vm->here + 5 > (forth_cell_t)vm->arena_cap) {
            forth_abort(vm, "Arena overflow");
            return false;
        }
        vm->arena[vm->here++] = FORTH_TOK_BLIT;
        fcode_write_i32(&vm->arena[vm->here], (int32_t)val);
        vm->here += 4;
        return true;
    }
    if (vm->here + 10 > (forth_cell_t)vm->arena_cap) {
        forth_abort(vm, "Arena overflow");
        return false;
    }
    vm->arena[vm->here++] = FORTH_TOK_PFX_VENDOR;
    vm->arena[vm->here++] = FORTH_VEND_LIT64;
    fcode_write_i64(&vm->arena[vm->here], (int64_t)val);
    vm->here += 8;
    return true;
}

static void dict_create_prim1(ForthVM *vm, const char *name, uint8_t tok, uint8_t flags) {
    uint8_t len = (uint8_t)strlen(name);
    if (len > 31) len = 31;

    forth_cell_t here = align_cell(vm->here);
    if (here + (forth_cell_t)sizeof(forth_cell_t) + 1 + len + FORTH_CELL_SIZE + 4 >= (forth_cell_t)vm->arena_cap) {
        forth_abort(vm, "Dictionary arena full");
        return;
    }
    *(forth_cell_t *)&vm->arena[here] = vm->latest;
    vm->latest = here;
    here += (forth_cell_t)sizeof(forth_cell_t);
    vm->arena[here++] = (uint8_t)((flags & ~(FORTH_LEN_MASK | FORTH_FLAG_TWO_BYTE)) | (len & FORTH_LEN_MASK));
    memcpy(&vm->arena[here], name, len);
    here += len;
    here = align_cell(here);
    vm->arena[here++] = tok;
    vm->arena[here++] = FORTH_TOK_EXIT;
    vm->here = here;
}

static void dict_create_prim2(ForthVM *vm, const char *name, uint8_t prefix, uint8_t sub, uint8_t flags) {
    uint8_t len = (uint8_t)strlen(name);
    if (len > 31) len = 31;

    forth_cell_t here = align_cell(vm->here);
    if (here + (forth_cell_t)sizeof(forth_cell_t) + 1 + len + FORTH_CELL_SIZE + 4 >= (forth_cell_t)vm->arena_cap) {
        forth_abort(vm, "Dictionary arena full");
        return;
    }
    *(forth_cell_t *)&vm->arena[here] = vm->latest;
    vm->latest = here;
    here += (forth_cell_t)sizeof(forth_cell_t);
    vm->arena[here++] = (uint8_t)(((flags | FORTH_FLAG_TWO_BYTE) & ~FORTH_LEN_MASK) | (len & FORTH_LEN_MASK));
    memcpy(&vm->arena[here], name, len);
    here += len;
    here = align_cell(here);
    vm->arena[here++] = prefix;
    vm->arena[here++] = sub;
    vm->arena[here++] = FORTH_TOK_EXIT;
    vm->here = here;
}

/* Create a user word header; assigns an IEEE 1275 local FCode token (0x800..0xFFF) if space permits */
static void dict_create_user(ForthVM *vm, const char *name, uint8_t flags) {
    uint8_t len = (uint8_t)strlen(name);
    if (len > 31) len = 31;

    forth_cell_t here = align_cell(vm->here);
    if (here + (forth_cell_t)sizeof(forth_cell_t) + 1 + len + FORTH_CELL_SIZE + 4 >= (forth_cell_t)vm->arena_cap) {
        forth_abort(vm, "Dictionary arena full");
        return;
    }
    *(forth_cell_t *)&vm->arena[here] = vm->latest;
    vm->latest = here;
    here += (forth_cell_t)sizeof(forth_cell_t);

    uint8_t hdr_flags = (uint8_t)(flags & ~(FORTH_LEN_MASK | FORTH_FLAG_TWO_BYTE));
    bool has_tok = (vm->user_xt != NULL && vm->user_xt_count < vm->user_xt_cap && vm->user_xt_count < 2048);
    if (has_tok) hdr_flags |= FORTH_FLAG_TWO_BYTE;

    vm->arena[here++] = (uint8_t)(hdr_flags | (len & FORTH_LEN_MASK));
    memcpy(&vm->arena[here], name, len);
    here += len;
    here = align_cell(here);

    if (has_tok) {
        uint16_t idx = vm->user_xt_count++;
        vm->arena[here++] = (uint8_t)(FORTH_TOK_PFX_USER0 + (idx >> 8));
        vm->arena[here++] = (uint8_t)(idx & 0xFF);
        vm->user_xt[idx] = (uint32_t)here; /* PFA starts right after 2-byte local token */
    } else {
        vm->arena[here++] = FORTH_TOK_END; /* Fallback marker: PFA = cfa + 1 */
    }
    vm->here = here;
}

static forth_cell_t dict_find(ForthVM *vm, const char *name, uint8_t len, uint8_t *out_flags, uint8_t *out_b0, uint8_t *out_b1) {
    forth_cell_t cur = vm->latest;
    while (cur != 0 && cur + (forth_cell_t)sizeof(forth_cell_t) < (forth_cell_t)vm->arena_cap) {
        forth_cell_t link = *(forth_cell_t *)&vm->arena[cur];
        forth_cell_t p = cur + (forth_cell_t)sizeof(forth_cell_t);
        uint8_t flen = vm->arena[p++];
        uint8_t wlen = flen & FORTH_LEN_MASK;

        if (!(flen & FORTH_FLAG_SMUDGE) && wlen == len &&
            forth_strncasecmp((const char *)&vm->arena[p], name, len) == 0) {
            if (out_flags) *out_flags = flen;
            p += wlen;
            p = align_cell(p);
            if (out_b0) *out_b0 = vm->arena[p];
            if (out_b1) *out_b1 = (flen & FORTH_FLAG_TWO_BYTE) ? vm->arena[p + 1] : 0;
            return p;
        }
        cur = link;
    }
    return 0;
}

void forth_register_prim1(ForthVM *vm, const char *name, uint8_t tok) {
    if (!vm || !name) return;
    dict_create_prim1(vm, name, tok, 0);
}

void forth_register_prim2(ForthVM *vm, const char *name, uint8_t prefix, uint8_t sub) {
    if (!vm || !name) return;
    dict_create_prim2(vm, name, prefix, sub, 0);
}

forth_cell_t forth_find_xt(ForthVM *vm, const char *name) {
    if (!vm || !name) return -1;
    size_t len = strlen(name);
    if (len == 0 || len > 31) return -1;
    uint8_t flags = 0, b0 = 0, b1 = 0;
    forth_cell_t cfa = dict_find(vm, name, (uint8_t)len, &flags, &b0, &b1);
    if (cfa == 0) return -1;
    if ((flags & FORTH_FLAG_TWO_BYTE) && b0 >= FORTH_TOK_PFX_USER0 && b0 <= FORTH_TOK_PFX_USER7) {
        return cfa + 2;
    }
    if (!(flags & FORTH_FLAG_TWO_BYTE) && b0 == FORTH_TOK_END) {
        return cfa + 1;
    }
    return cfa;
}

int forth_exec_xt(ForthVM *vm, forth_cell_t xt) {
    if (!vm || xt < 0 || xt >= (forth_cell_t)vm->arena_cap) return -1;
    vm->halted = false;
    vm->last_error = 0;
    return forth_eval_fcode(vm, &vm->arena[xt], (size_t)(vm->arena_cap - (uint32_t)xt));
}

/* ── Number Parser ──────────────────────────────────────────────── */
static bool parse_number(const ForthVM *vm, const char *str, forth_cell_t *out_val) {
    if (!str || !*str) return false;
    const char *p = str;
    int sign = 1;
    if (*p == '-') { sign = -1; p++; }
    else if (*p == '+') { p++; }
    if (!*p) return false;

    int base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
        if (!*p) return false;
        forth_ucell_t v = 0;
        while (*p) {
            int d = -1;
            if (*p >= '0' && *p <= '9') d = *p - '0';
            else if (*p >= 'a' && *p <= 'f') d = 10 + (*p - 'a');
            else if (*p >= 'A' && *p <= 'F') d = 10 + (*p - 'A');
            if (d < 0) return false;
            v = (v << 4) | (forth_ucell_t)d;
            p++;
        }
        *out_val = (sign < 0) ? -(forth_cell_t)v : (forth_cell_t)v;
        return true;
    }

    int64_t int_part = 0;
    bool has_digit = false;
    while (*p >= '0' && *p <= '9') {
        has_digit = true;
        int_part = int_part * 10 + (*p - '0');
        p++;
    }
    if (*p == '\0') {
        if (!has_digit) return false;
        *out_val = (sign < 0) ? (forth_cell_t)(-int_part) : (forth_cell_t)int_part;
        return true;
    }
#if FORTH_ENABLE_BSF
    if (vm && vm->bsf_fix16_mode && *p == '.') {
        p++;
        int64_t frac_num = 0;
        int64_t frac_den = 1;
        while (*p >= '0' && *p <= '9') {
            has_digit = true;
            if (frac_den < 1000000LL) {
                frac_num = frac_num * 10 + (*p - '0');
                frac_den *= 10;
            }
            p++;
        }
        if (*p != '\0' || !has_digit) return false;
        int64_t q = (int_part << 16) + ((frac_num << 16) + (frac_den / 2)) / frac_den;
        if (sign < 0) q = -q;
        *out_val = (forth_cell_t)(int32_t)q;
        return true;
    }
#else
    (void)vm;
#endif
    (void)base;
    return false;
}

/* ── Helper: Print signed integer via emit_fn ───────────────────── */
static void forth_emit_int(ForthVM *vm, forth_cell_t val) {
    if (!vm->emit_fn) return;
    char buf[32];
    snprintf(buf, sizeof(buf), "%ld ", (long)val);
    for (char *c = buf; *c; c++) vm->emit_fn(*c);
}

/* ── IEEE 1275 Extended (0x02) & Vendor (0x06) Sub-Token Helpers ── */
static void exec_ext2_sub(ForthVM *vm, uint8_t sub) {
    switch (sub) {
        case FORTH_EXT2_BYTE_LOAD: {
            forth_cell_t u = forth_pop(vm);
            forth_cell_t a = forth_pop(vm);
            if (a >= 0 && a + u <= (forth_cell_t)vm->arena_cap) {
                const uint8_t *saved_ip = vm->ip;
                const uint8_t *saved_lim = vm->ip_limit;
                forth_eval_fcode(vm, &vm->arena[a], (size_t)u);
                vm->ip = saved_ip;
                vm->ip_limit = saved_lim;
            }
            break;
        }
#if FORTH_ENABLE_DEVTREE
        case FORTH_EXT2_MY_SELF:
            forth_push(vm, (forth_cell_t)(uintptr_t)vm->active_node);
            break;
        case FORTH_EXT2_FIND_DEV: {
            forth_cell_t u = forth_pop(vm);
            forth_cell_t a = forth_pop(vm);
            char path[32];
            if (u >= 0 && (size_t)u < sizeof(path) && a >= 0 && a + u <= (forth_cell_t)vm->arena_cap) {
                memcpy(path, &vm->arena[a], (size_t)u);
                path[u] = '\0';
                forth_push(vm, (forth_cell_t)(uintptr_t)forth_dev_find(vm, path));
            } else {
                forth_push(vm, 0);
            }
            break;
        }
        case FORTH_EXT2_PEER:
            if (vm->dsp >= 0 && is_valid_dev_node(vm, (FCodeNode *)(uintptr_t)vm->tos)) {
                FCodeNode *n = (FCodeNode *)(uintptr_t)forth_pop(vm);
                forth_push(vm, (forth_cell_t)(uintptr_t)(n->peer));
            } else {
                forth_push(vm, 0);
            }
            break;
        case FORTH_EXT2_CHILD:
            if (vm->dsp >= 0 && is_valid_dev_node(vm, (FCodeNode *)(uintptr_t)vm->tos)) {
                FCodeNode *n = (FCodeNode *)(uintptr_t)forth_pop(vm);
                forth_push(vm, (forth_cell_t)(uintptr_t)(n->child));
            } else {
                forth_push(vm, 0);
            }
            break;
        case FORTH_EXT2_PARENT:
            if (vm->dsp >= 0 && is_valid_dev_node(vm, (FCodeNode *)(uintptr_t)vm->tos)) {
                FCodeNode *n = (FCodeNode *)(uintptr_t)forth_pop(vm);
                forth_push(vm, (forth_cell_t)(uintptr_t)(n->parent));
            } else {
                if (vm->active_node && vm->active_node->parent) {
                    vm->active_node = vm->active_node->parent;
                }
                if (vm->emit_fn) {
                    const char *name = (vm->active_node && vm->active_node->name[0]) ? vm->active_node->name : "/";
                    if (strcmp(name, "/") != 0) vm->emit_fn('/');
                    for (const char *c = name; *c; c++) vm->emit_fn(*c);
                    vm->emit_fn('\n');
                }
            }
            break;
        case FORTH_EXT2_GET_PROP: {
            FCodeNode *n = (FCodeNode *)(uintptr_t)forth_pop(vm);
            forth_cell_t plen = forth_pop(vm);
            forth_cell_t padr = forth_pop(vm);
            char key[16];
            if (n && plen >= 0 && (size_t)plen < sizeof(key) && padr >= 0 && padr + plen <= (forth_cell_t)vm->arena_cap) {
                memcpy(key, &vm->arena[padr], (size_t)plen);
                key[plen] = '\0';
                uint16_t vlen = 0;
                const void *val = forth_dev_get_prop(n, key, &vlen);
                if (val) {
                    forth_cell_t voffset = (forth_cell_t)((const uint8_t *)val - vm->arena);
                    forth_push(vm, voffset);
                    forth_push(vm, (forth_cell_t)vlen);
                    forth_push(vm, 0);
                } else {
                    forth_push(vm, -1);
                }
            } else {
                forth_push(vm, -1);
            }
            break;
        }
        case FORTH_EXT2_SET_PROP: {
            FCodeNode *n = (FCodeNode *)(uintptr_t)forth_pop(vm);
            forth_cell_t plen = forth_pop(vm);
            forth_cell_t padr = forth_pop(vm);
            forth_cell_t vlen = forth_pop(vm);
            forth_cell_t vadr = forth_pop(vm);
            char key[16];
            if (n && plen >= 0 && (size_t)plen < sizeof(key) && padr >= 0 && padr + plen <= (forth_cell_t)vm->arena_cap &&
                vadr >= 0 && vadr + vlen <= (forth_cell_t)vm->arena_cap) {
                memcpy(key, &vm->arena[padr], (size_t)plen);
                key[plen] = '\0';
                forth_push(vm, forth_dev_set_prop(n, key, &vm->arena[vadr], (uint16_t)vlen));
            } else {
                forth_push(vm, -1);
            }
            break;
        }
        case FORTH_EXT2_DEV_TREE:
            forth_dev_dump(vm);
            break;
        case FORTH_EXT2_PWD:
            if (vm->emit_fn) {
                const char *name = (vm->active_node && vm->active_node->name[0]) ? vm->active_node->name : "/";
                if (strcmp(name, "/") != 0) vm->emit_fn('/');
                for (const char *c = name; *c; c++) vm->emit_fn(*c);
                vm->emit_fn('\n');
            }
            break;
#endif
        default: {
            char errbuf[64];
            snprintf(errbuf, sizeof(errbuf), "Undefined FCode 0x02%02X", (unsigned int)sub);
            forth_abort(vm, errbuf);
            break;
        }
    }
}

static void exec_vendor_sub(ForthVM *vm, uint8_t sub) {
    switch (sub) {
        case FORTH_VEND_LIT8:
            if (vm->ip < vm->ip_limit) {
                forth_push(vm, (forth_cell_t)(int8_t)(*vm->ip++));
            }
            break;
        case FORTH_VEND_LIT64:
            if (vm->ip + 8 <= vm->ip_limit) {
                forth_push(vm, (forth_cell_t)fcode_read_i64(vm->ip));
                vm->ip += 8;
            }
            break;
        case FORTH_VEND_TWO_TO_R: {
            forth_cell_t b = forth_pop(vm);
            forth_cell_t a = forth_pop(vm);
            rpush(vm, a);
            rpush(vm, b);
            break;
        }
        case FORTH_VEND_TWO_R_FROM: {
            forth_cell_t b = rpop(vm);
            forth_cell_t a = rpop(vm);
            forth_push(vm, a);
            forth_push(vm, b);
            break;
        }
        case FORTH_VEND_KEY:
            forth_push(vm, vm->key_fn ? (forth_cell_t)vm->key_fn() : -1);
            break;
        case FORTH_VEND_KEY_Q:
            forth_push(vm, (vm->key_q_fn ? vm->key_q_fn() : true) ? -1 : 0);
            break;
        case FORTH_VEND_BYE:
            vm->halted = true;
            break;
#if FORTH_ENABLE_REPL
        case FORTH_VEND_WORDS:
            forth_words(vm);
            break;
        case FORTH_VEND_HELP:
            forth_help(vm);
            break;
        case FORTH_VEND_DOT_S:
            if (vm->emit_fn) {
                vm->emit_fn('<');
                char numbuf[24];
                snprintf(numbuf, sizeof(numbuf), "%d> ", (int)(vm->dsp + 1));
                for (char *c = numbuf; *c; c++) vm->emit_fn(*c);
                for (forth_cell_t i = 0; i <= vm->dsp; i++) {
                    forth_emit_int(vm, vm->dstack[i]);
                }
                vm->emit_fn('\n');
            }
            break;
#endif
#if FORTH_ENABLE_WINDOW
        case FORTH_VEND_RGB: {
            forth_cell_t b = forth_pop(vm);
            forth_cell_t g = forth_pop(vm);
            forth_cell_t r = forth_pop(vm);
            forth_cell_t col = (forth_cell_t)(0xFF000000u | (((uint32_t)r & 0xFFu) << 16) |
                                              (((uint32_t)g & 0xFFu) << 8) | ((uint32_t)b & 0xFFu));
            forth_push(vm, col);
            break;
        }
        case FORTH_VEND_WND_OPEN: {
            forth_cell_t h = forth_pop(vm);
            forth_cell_t w = forth_pop(vm);
            forth_push(vm, vm->wnd_open_fn ? vm->wnd_open_fn(vm, w, h) : 0);
            break;
        }
        case FORTH_VEND_WND_CLOSE: {
            forth_cell_t wnd = forth_pop(vm);
            if (vm->wnd_close_fn) vm->wnd_close_fn(vm, wnd);
            break;
        }
        case FORTH_VEND_WND_PIXEL: {
            forth_cell_t wnd = forth_pop(vm);
            forth_cell_t y   = forth_pop(vm);
            forth_cell_t x   = forth_pop(vm);
            forth_cell_t col = forth_pop(vm);
            if (vm->wnd_pixel_fn) vm->wnd_pixel_fn(vm, wnd, x, y, col);
            break;
        }
        case FORTH_VEND_WND_VLINE: {
            forth_cell_t wnd = forth_pop(vm);
            forth_cell_t x   = forth_pop(vm);
            forth_cell_t y2  = forth_pop(vm);
            forth_cell_t y1  = forth_pop(vm);
            forth_cell_t col = forth_pop(vm);
            if (vm->wnd_vline_fn) vm->wnd_vline_fn(vm, wnd, x, y1, y2, col);
            break;
        }
        case FORTH_VEND_WND_RECT: {
            forth_cell_t wnd = forth_pop(vm);
            forth_cell_t h   = forth_pop(vm);
            forth_cell_t w   = forth_pop(vm);
            forth_cell_t y   = forth_pop(vm);
            forth_cell_t x   = forth_pop(vm);
            forth_cell_t col = forth_pop(vm);
            if (vm->wnd_rect_fn) vm->wnd_rect_fn(vm, wnd, x, y, w, h, col);
            break;
        }
        case FORTH_VEND_WND_CLEAR: {
            forth_cell_t wnd = forth_pop(vm);
            forth_cell_t col = forth_pop(vm);
            if (vm->wnd_clear_fn) vm->wnd_clear_fn(vm, wnd, col);
            break;
        }
        case FORTH_VEND_WND_UPDATE: {
            forth_cell_t wnd = forth_pop(vm);
            if (vm->wnd_update_fn) vm->wnd_update_fn(vm, wnd);
            break;
        }
        case FORTH_VEND_WND_SIZE: {
            forth_cell_t wnd = forth_pop(vm);
            forth_cell_t out_w = 0, out_h = 0;
            if (vm->wnd_size_fn) vm->wnd_size_fn(vm, wnd, &out_w, &out_h);
            forth_push(vm, out_w);
            forth_push(vm, out_h);
            break;
        }
        case FORTH_VEND_INCLUDE: {
            forth_cell_t u = forth_pop(vm);
            forth_cell_t a = forth_pop(vm);
            if (vm->include_fn && a >= 0 && a + u <= (forth_cell_t)vm->arena_cap && u < 256) {
                char pbuf[256];
                memcpy(pbuf, &vm->arena[a], (size_t)u);
                pbuf[u] = '\0';
                vm->include_fn(vm, pbuf);
            }
            break;
        }
        case FORTH_VEND_WND_ON_PAINT: {
            forth_cell_t xt  = forth_pop(vm);
            forth_cell_t wnd = forth_pop(vm);
            if (vm->wnd_on_paint_fn) vm->wnd_on_paint_fn(vm, wnd, xt);
            break;
        }
        case FORTH_VEND_MS: {
            forth_cell_t ms = forth_pop(vm);
            if (vm->ms_fn) vm->ms_fn(vm, ms);
            break;
        }
        case FORTH_VEND_DISPLAY_Q: {
            bool has_disp = false;
#if FORTH_ENABLE_DEVTREE
            if (forth_dev_find(vm, "/devices/display") != NULL ||
                forth_dev_find(vm, "/display") != NULL ||
                forth_dev_find(vm, "display") != NULL ||
                forth_dev_find(vm, "/vdp") != NULL) {
                has_disp = true;
            }
#endif
            forth_push(vm, has_disp ? -1 : 0);
            break;
        }
        case FORTH_VEND_LOAD_FILE: {
            forth_cell_t path_u    = forth_pop(vm);
            forth_cell_t path_a    = forth_pop(vm);
            forth_cell_t max_bytes = forth_pop(vm);
            forth_cell_t dst_addr  = forth_pop(vm);
            char pbuf[256];
            if (path_a >= 0 && path_a + path_u <= (forth_cell_t)vm->arena_cap && path_u < 255) {
                memcpy(pbuf, &vm->arena[path_a], (size_t)path_u);
                pbuf[path_u] = '\0';
            } else {
                pbuf[0] = '\0';
            }
            forth_cell_t n = vm->file_read_fn ? vm->file_read_fn(vm, dst_addr, max_bytes, pbuf)
                                              : default_file_read(vm, dst_addr, max_bytes, pbuf);
            forth_push(vm, n);
            break;
        }
#endif
        default: {
            char errbuf[64];
            snprintf(errbuf, sizeof(errbuf), "Undefined FCode 0x06%02X", (unsigned int)sub);
            forth_abort(vm, errbuf);
            break;
        }
    }
}

/* ── Unified IEEE 1275 FCode Evaluator (Zero-Duplication Dispatch) ─ */
int forth_eval_fcode(ForthVM *vm, const uint8_t *stream, size_t len) {
    if (!vm || !stream || len == 0) return 0;

    vm->ip = stream;
    vm->ip_limit = stream + len;
    forth_cell_t base_rsp = vm->rsp;
    uint32_t steps = 0;
    uint32_t max_steps = vm->max_steps;

#if (defined(__GNUC__) || defined(__clang__)) && !defined(__CPPCHECK__)
    static const void *const dispatch_table[256] = {
        [FORTH_TOK_END]         = &&lbl_end,
        [FORTH_TOK_PFX_EXT2]    = &&lbl_pfx_ext2,
        [FORTH_TOK_PFX_VENDOR]  = &&lbl_pfx_vendor,
#if FORTH_ENABLE_BSF
        [FORTH_TOK_PFX_BSF]     = &&lbl_pfx_bsf,
#endif
        [0x08] = &&lbl_pfx_user, [0x09] = &&lbl_pfx_user,
        [0x0A] = &&lbl_pfx_user, [0x0B] = &&lbl_pfx_user,
        [0x0C] = &&lbl_pfx_user, [0x0D] = &&lbl_pfx_user,
        [0x0E] = &&lbl_pfx_user, [0x0F] = &&lbl_pfx_user,
        [FORTH_TOK_BLIT]        = &&lbl_blit,
        [FORTH_TOK_BBRANCH]     = &&lbl_bbranch,
        [FORTH_TOK_BQBRANCH]    = &&lbl_bqbranch,
        [FORTH_TOK_BLOOP]       = &&lbl_bloop,
        [FORTH_TOK_BPLOOP]      = &&lbl_bploop,
        [FORTH_TOK_BDO]         = &&lbl_bdo,
        [FORTH_TOK_I]           = &&lbl_i,
        [FORTH_TOK_J]           = &&lbl_j,
        [FORTH_TOK_BOF]         = &&lbl_bof,
        [FORTH_TOK_EXECUTE]     = &&lbl_execute,
        [FORTH_TOK_PLUS]        = &&lbl_plus,
        [FORTH_TOK_MINUS]       = &&lbl_minus,
        [FORTH_TOK_MULT]        = &&lbl_mult,
        [FORTH_TOK_DIV]         = &&lbl_div,
        [FORTH_TOK_MOD]         = &&lbl_mod,
        [FORTH_TOK_AND]         = &&lbl_and,
        [FORTH_TOK_OR]          = &&lbl_or,
        [FORTH_TOK_XOR]         = &&lbl_xor,
        [FORTH_TOK_INVERT]      = &&lbl_invert,
        [FORTH_TOK_LSHIFT]      = &&lbl_lshift,
        [FORTH_TOK_RSHIFT]      = &&lbl_rshift,
        [FORTH_TOK_ARSHIFT]     = &&lbl_arshift,
        [FORTH_TOK_SLASH_MOD]   = &&lbl_slash_mod,
        [FORTH_TOK_U_SLASH_MOD] = &&lbl_u_slash_mod,
        [FORTH_TOK_NEGATE]      = &&lbl_negate,
        [FORTH_TOK_ABS]         = &&lbl_abs,
        [FORTH_TOK_MIN]         = &&lbl_min,
        [FORTH_TOK_MAX]         = &&lbl_max,
        [FORTH_TOK_TO_R]        = &&lbl_to_r,
        [FORTH_TOK_R_FROM]      = &&lbl_r_from,
        [FORTH_TOK_R_FETCH]     = &&lbl_r_fetch,
        [FORTH_TOK_EXIT]        = &&lbl_exit,
        [FORTH_TOK_ZERO_EQ]     = &&lbl_zero_eq,
        [FORTH_TOK_ZERO_NEQ]    = &&lbl_zero_neq,
        [FORTH_TOK_ZERO_LT]     = &&lbl_zero_lt,
        [FORTH_TOK_ZERO_LE]     = &&lbl_zero_le,
        [FORTH_TOK_ZERO_GT]     = &&lbl_zero_gt,
        [FORTH_TOK_ZERO_GE]     = &&lbl_zero_ge,
        [FORTH_TOK_LT]          = &&lbl_lt,
        [FORTH_TOK_GT]          = &&lbl_gt,
        [FORTH_TOK_EQ]          = &&lbl_eq,
        [FORTH_TOK_NEQ]         = &&lbl_neq,
        [FORTH_TOK_U_GT]        = &&lbl_u_gt,
        [FORTH_TOK_U_LE]        = &&lbl_u_le,
        [FORTH_TOK_U_LT]        = &&lbl_u_lt,
        [FORTH_TOK_U_GE]        = &&lbl_u_ge,
        [FORTH_TOK_GE]          = &&lbl_ge,
        [FORTH_TOK_LE]          = &&lbl_le,
        [FORTH_TOK_BETWEEN]     = &&lbl_between,
        [FORTH_TOK_WITHIN]      = &&lbl_within,
        [FORTH_TOK_DROP]        = &&lbl_drop,
        [FORTH_TOK_DUP]         = &&lbl_dup,
        [FORTH_TOK_OVER]        = &&lbl_over,
        [FORTH_TOK_SWAP]        = &&lbl_swap,
        [FORTH_TOK_ROT]         = &&lbl_rot,
        [FORTH_TOK_MINUS_ROT]   = &&lbl_minus_rot,
        [FORTH_TOK_TUCK]        = &&lbl_tuck,
        [FORTH_TOK_NIP]         = &&lbl_nip,
        [FORTH_TOK_PICK]        = &&lbl_pick,
        [FORTH_TOK_ROLL]        = &&lbl_roll,
        [FORTH_TOK_QDUP]        = &&lbl_qdup,
        [FORTH_TOK_DEPTH]       = &&lbl_depth,
        [FORTH_TOK_TWO_DROP]    = &&lbl_two_drop,
        [FORTH_TOK_TWO_DUP]     = &&lbl_two_dup,
        [FORTH_TOK_TWO_OVER]    = &&lbl_two_over,
        [FORTH_TOK_TWO_SWAP]    = &&lbl_two_swap,
        [FORTH_TOK_TWO_ROT]     = &&lbl_two_rot,
        [FORTH_TOK_TWO_DIV]     = &&lbl_two_div,
        [FORTH_TOK_U_TWO_DIV]   = &&lbl_u_two_div,
        [FORTH_TOK_TWO_STAR]    = &&lbl_two_star,
        [FORTH_TOK_CHAR_PLUS]   = &&lbl_char_plus,
        [FORTH_TOK_CELL_PLUS]   = &&lbl_cell_plus,
        [FORTH_TOK_CHARS]       = &&lbl_chars,
        [FORTH_TOK_CELLS]       = &&lbl_cells,
        [FORTH_TOK_FETCH]       = &&lbl_fetch,
        [FORTH_TOK_C_FETCH]     = &&lbl_c_fetch,
        [FORTH_TOK_STORE]       = &&lbl_store,
        [FORTH_TOK_C_STORE]     = &&lbl_c_store,
        [FORTH_TOK_PLUS_STORE]  = &&lbl_plus_store,
        [FORTH_TOK_EMIT]        = &&lbl_emit,
        [FORTH_TOK_TYPE]        = &&lbl_type,
        [FORTH_TOK_CR]          = &&lbl_cr,
        [FORTH_TOK_DOT]         = &&lbl_dot,
        [FORTH_TOK_CONST_M1]    = &&lbl_const_m1,
        [FORTH_TOK_CONST_0]     = &&lbl_const_0,
        [FORTH_TOK_CONST_1]     = &&lbl_const_1,
        [FORTH_TOK_CONST_2]     = &&lbl_const_2,
        [FORTH_TOK_CONST_3]     = &&lbl_const_3,
        [FORTH_TOK_CONST_BL]    = &&lbl_const_bl,
        [FORTH_TOK_HERE]        = &&lbl_here,
        [FORTH_TOK_ALLOT]       = &&lbl_allot,
        [FORTH_TOK_C_COMMA]     = &&lbl_c_comma,
        [FORTH_TOK_COMMA]       = &&lbl_comma,
        [FORTH_TOK_BCASE]       = &&lbl_bcase,
        [FORTH_TOK_BENDCASE]    = &&lbl_bendcase,
        [FORTH_TOK_BENDOF]      = &&lbl_bbranch,
        [FORTH_TOK_START0]      = &&lbl_start_hdr,
        [FORTH_TOK_START1]      = &&lbl_start_hdr,
        [FORTH_TOK_START2]      = &&lbl_start_hdr,
        [FORTH_TOK_START4]      = &&lbl_start_hdr,
        [FORTH_TOK_END1]        = &&lbl_end,
    };
    uint8_t cur_tok = 0;
    #define OP_LABEL(tok, name) lbl_##name:
    #define OP_NEXT() do { \
        if (vm->ip >= vm->ip_limit || vm->halted) goto lbl_done; \
        if (max_steps != 0 && ++steps > max_steps) { \
            forth_abort(vm, "VM step limit exceeded"); \
            goto lbl_done; \
        } \
        cur_tok = *vm->ip++; \
        const void *target = dispatch_table[cur_tok]; \
        if (target) goto *target; \
        goto lbl_unknown; \
    } while (0)
    OP_NEXT();
#else
    #define OP_LABEL(tok, name) case (tok):
    #define OP_NEXT() break
    while (vm->ip < vm->ip_limit && !vm->halted) {
        if (max_steps != 0 && ++steps > max_steps) {
            forth_abort(vm, "VM step limit exceeded");
            goto lbl_done;
        }
        uint8_t cur_tok = *vm->ip++;
        switch (cur_tok) {
#endif

    /* ── 2-Byte Prefix Dispatch ─────────────────────────────────── */
    OP_LABEL(FORTH_TOK_PFX_EXT2, pfx_ext2) {
        if (vm->ip < vm->ip_limit) exec_ext2_sub(vm, *vm->ip++);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_PFX_VENDOR, pfx_vendor) {
        if (vm->ip < vm->ip_limit) exec_vendor_sub(vm, *vm->ip++);
        OP_NEXT();
    }
#if FORTH_ENABLE_BSF
    OP_LABEL(FORTH_TOK_PFX_BSF, pfx_bsf) {
        if (vm->ip < vm->ip_limit) {
            uint8_t sub = *vm->ip++;
            if (vm->ext7_dispatch) vm->ext7_dispatch(vm, sub);
            else forth_abort(vm, "No BSF extension handler bound");
        }
        OP_NEXT();
    }
#endif
#if !((defined(__GNUC__) || defined(__clang__)) && !defined(__CPPCHECK__))
    case 0x08: case 0x09: case 0x0A: case 0x0B:
    case 0x0C: case 0x0D: case 0x0E: case 0x0F:
#else
    lbl_pfx_user:
#endif
    {
        if (vm->ip < vm->ip_limit) {
            uint16_t idx = (uint16_t)(((uint16_t)(cur_tok - FORTH_TOK_PFX_USER0) << 8) | *vm->ip++);
            if (vm->user_xt && idx < vm->user_xt_count) {
                forth_cell_t xt = (forth_cell_t)vm->user_xt[idx];
                if (xt >= 0 && xt < (forth_cell_t)vm->arena_cap) {
                    forth_cell_t ret_ip = (forth_cell_t)(vm->ip - vm->arena);
                    rpush(vm, ret_ip);
                    vm->ip = &vm->arena[xt];
                    vm->ip_limit = vm->arena + vm->arena_cap;
                }
            } else {
                forth_abort(vm, "Invalid user FCode token");
            }
        }
        OP_NEXT();
    }

    /* ── IEEE 1275 FCode Program Header (start0..start4) ────────── */
#if !((defined(__GNUC__) || defined(__clang__)) && !defined(__CPPCHECK__))
    case FORTH_TOK_START0: case FORTH_TOK_START1:
    case FORTH_TOK_START2: case FORTH_TOK_START4:
#else
    lbl_start_hdr:
#endif
    {
        if (vm->ip + 7 <= vm->ip_limit) vm->ip += 7;
        OP_NEXT();
    }

    /* ── Literals & Control Flow ────────────────────────────────── */
    OP_LABEL(FORTH_TOK_BLIT, blit) {
        if (vm->ip + 4 <= vm->ip_limit) {
            forth_push(vm, (forth_cell_t)fcode_read_i32(vm->ip));
            vm->ip += 4;
        }
        OP_NEXT();
    }
#if !((defined(__GNUC__) || defined(__clang__)) && !defined(__CPPCHECK__))
    case FORTH_TOK_BENDOF:
#endif
    OP_LABEL(FORTH_TOK_BBRANCH, bbranch) {
        int16_t off = fcode_read_i16(vm->ip);
        vm->ip += 2 + off;
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_BQBRANCH, bqbranch) {
        int16_t off = fcode_read_i16(vm->ip);
        forth_cell_t cond = forth_pop(vm);
        vm->ip += (cond == 0) ? (2 + off) : 2;
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_BDO, bdo) {
        forth_cell_t start = forth_pop(vm);
        forth_cell_t limit = forth_pop(vm);
        rpush(vm, limit);
        rpush(vm, start);
        vm->ip += 2; /* skip IEEE 1275 end-of-loop offset */
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_BLOOP, bloop) {
        int16_t off = fcode_read_i16(vm->ip);
        if (vm->rsp >= 1) {
            forth_cell_t idx = vm->rstack[vm->rsp] + 1;
            forth_cell_t limit = vm->rstack[vm->rsp - 1];
            if (idx < limit) {
                vm->rstack[vm->rsp] = idx;
                vm->ip += 2 + off;
            } else {
                vm->rsp -= 2;
                vm->ip += 2;
            }
        } else {
            vm->ip += 2;
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_BPLOOP, bploop) {
        int16_t off = fcode_read_i16(vm->ip);
        forth_cell_t step = forth_pop(vm);
        if (vm->rsp >= 1) {
            forth_cell_t idx = vm->rstack[vm->rsp] + step;
            forth_cell_t limit = vm->rstack[vm->rsp - 1];
            bool cont = (step >= 0) ? (idx < limit) : (idx >= limit);
            if (cont) {
                vm->rstack[vm->rsp] = idx;
                vm->ip += 2 + off;
            } else {
                vm->rsp -= 2;
                vm->ip += 2;
            }
        } else {
            vm->ip += 2;
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_I, i) {
        forth_push(vm, (vm->rsp >= 0) ? vm->rstack[vm->rsp] : 0);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_J, j) {
        forth_push(vm, (vm->rsp >= 2) ? vm->rstack[vm->rsp - 2] : 0);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_BCASE, bcase) {
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_BOF, bof) {
        int16_t off = fcode_read_i16(vm->ip);
        forth_cell_t test = forth_pop(vm);
        if (vm->dsp >= 0 && vm->tos == test) {
            forth_pop(vm); /* matched: drop selector and enter OF body */
            vm->ip += 2;
        } else {
            vm->ip += 2 + off; /* not matched: keep selector and branch */
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_BENDCASE, bendcase) {
        forth_pop(vm); /* drop unmatched selector */
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_EXECUTE, execute) {
        forth_cell_t xt = forth_pop(vm);
        if (xt >= 0 && xt < (forth_cell_t)vm->arena_cap) {
            forth_cell_t ret_ip = (forth_cell_t)(vm->ip - vm->arena);
            rpush(vm, ret_ip);
            vm->ip = &vm->arena[xt];
            vm->ip_limit = vm->arena + vm->arena_cap;
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_EXIT, exit) {
        if (vm->rsp <= base_rsp) goto lbl_done;
        forth_cell_t ret_ip = rpop(vm);
        if (ret_ip >= 0 && ret_ip < (forth_cell_t)vm->arena_cap) {
            vm->ip = &vm->arena[ret_ip];
            OP_NEXT();
        }
        goto lbl_done;
    }

    /* ── Arithmetic & Logic ─────────────────────────────────────── */
    OP_LABEL(FORTH_TOK_PLUS, plus) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, a + b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_MINUS, minus) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, a - b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_MULT, mult) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, a * b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_DIV, div) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        if (b != 0) forth_push(vm, a / b);
        else forth_abort(vm, "Division by zero");
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_MOD, mod) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        if (b != 0) forth_push(vm, a % b);
        else forth_abort(vm, "Modulo by zero");
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_SLASH_MOD, slash_mod) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        if (b != 0) {
            forth_push(vm, a % b);
            forth_push(vm, a / b);
        } else {
            forth_abort(vm, "Division by zero");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_U_SLASH_MOD, u_slash_mod) {
        forth_ucell_t b = (forth_ucell_t)forth_pop(vm);
        forth_ucell_t a = (forth_ucell_t)forth_pop(vm);
        if (b != 0) {
            forth_push(vm, (forth_cell_t)(a % b));
            forth_push(vm, (forth_cell_t)(a / b));
        } else {
            forth_abort(vm, "Division by zero");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_AND, and) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, a & b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_OR, or) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, a | b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_XOR, xor) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, a ^ b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_INVERT, invert) {
        forth_push(vm, ~forth_pop(vm));
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_LSHIFT, lshift) {
        forth_ucell_t u = (forth_ucell_t)forth_pop(vm);
        forth_ucell_t x = (forth_ucell_t)forth_pop(vm);
        forth_push(vm, (forth_cell_t)(x << u));
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_RSHIFT, rshift) {
        forth_ucell_t u = (forth_ucell_t)forth_pop(vm);
        forth_ucell_t x = (forth_ucell_t)forth_pop(vm);
        forth_push(vm, (forth_cell_t)(x >> u));
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_ARSHIFT, arshift) {
        forth_ucell_t u = (forth_ucell_t)forth_pop(vm);
        forth_cell_t x = forth_pop(vm);
        forth_push(vm, x >> u);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_NEGATE, negate) {
        forth_push(vm, -forth_pop(vm));
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_ABS, abs) {
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, (a < 0) ? -a : a);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_MIN, min) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, (a < b) ? a : b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_MAX, max) {
        forth_cell_t b = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        forth_push(vm, (a > b) ? a : b);
        OP_NEXT();
    }

    /* ── Return Stack ───────────────────────────────────────────── */
    OP_LABEL(FORTH_TOK_TO_R, to_r) {
        rpush(vm, forth_pop(vm));
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_R_FROM, r_from) {
        forth_push(vm, rpop(vm));
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_R_FETCH, r_fetch) {
        if (vm->rsp >= 0) forth_push(vm, vm->rstack[vm->rsp]);
        else forth_abort(vm, "Return stack underflow in R@");
        OP_NEXT();
    }

    /* ── Comparisons ────────────────────────────────────────────── */
    OP_LABEL(FORTH_TOK_ZERO_EQ, zero_eq)   { forth_push(vm, (forth_pop(vm) == 0) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_ZERO_NEQ, zero_neq) { forth_push(vm, (forth_pop(vm) != 0) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_ZERO_LT, zero_lt)   { forth_push(vm, (forth_pop(vm) <  0) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_ZERO_LE, zero_le)   { forth_push(vm, (forth_pop(vm) <= 0) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_ZERO_GT, zero_gt)   { forth_push(vm, (forth_pop(vm) >  0) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_ZERO_GE, zero_ge)   { forth_push(vm, (forth_pop(vm) >= 0) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_LT, lt)   { forth_cell_t b = forth_pop(vm), a = forth_pop(vm); forth_push(vm, (a <  b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_GT, gt)   { forth_cell_t b = forth_pop(vm), a = forth_pop(vm); forth_push(vm, (a >  b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_EQ, eq)   { forth_cell_t b = forth_pop(vm), a = forth_pop(vm); forth_push(vm, (a == b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_NEQ, neq) { forth_cell_t b = forth_pop(vm), a = forth_pop(vm); forth_push(vm, (a != b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_GE, ge)   { forth_cell_t b = forth_pop(vm), a = forth_pop(vm); forth_push(vm, (a >= b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_LE, le)   { forth_cell_t b = forth_pop(vm), a = forth_pop(vm); forth_push(vm, (a <= b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_U_GT, u_gt) { forth_ucell_t b = (forth_ucell_t)forth_pop(vm), a = (forth_ucell_t)forth_pop(vm); forth_push(vm, (a >  b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_U_LE, u_le) { forth_ucell_t b = (forth_ucell_t)forth_pop(vm), a = (forth_ucell_t)forth_pop(vm); forth_push(vm, (a <= b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_U_LT, u_lt) { forth_ucell_t b = (forth_ucell_t)forth_pop(vm), a = (forth_ucell_t)forth_pop(vm); forth_push(vm, (a <  b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_U_GE, u_ge) { forth_ucell_t b = (forth_ucell_t)forth_pop(vm), a = (forth_ucell_t)forth_pop(vm); forth_push(vm, (a >= b) ? -1 : 0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_BETWEEN, between) {
        forth_cell_t hi = forth_pop(vm), lo = forth_pop(vm), n = forth_pop(vm);
        forth_push(vm, (n >= lo && n <= hi) ? -1 : 0);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_WITHIN, within) {
        forth_ucell_t hi = (forth_ucell_t)forth_pop(vm), lo = (forth_ucell_t)forth_pop(vm), n = (forth_ucell_t)forth_pop(vm);
        forth_push(vm, ((n - lo) < (hi - lo)) ? -1 : 0);
        OP_NEXT();
    }

    /* ── Stack Manipulation & Shifts ────────────────────────────── */
    OP_LABEL(FORTH_TOK_DROP, drop) { forth_pop(vm); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_DUP, dup) {
        if (vm->dsp >= 0) forth_push(vm, vm->tos);
        else forth_abort(vm, "Stack underflow in DUP");
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_OVER, over) {
        if (vm->dsp >= 1) forth_push(vm, vm->dstack[vm->dsp - 1]);
        else forth_abort(vm, "Stack underflow in OVER");
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_SWAP, swap) {
        forth_cell_t b = forth_pop(vm), a = forth_pop(vm);
        forth_push(vm, b); forth_push(vm, a);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_ROT, rot) {
        forth_cell_t c = forth_pop(vm), b = forth_pop(vm), a = forth_pop(vm);
        forth_push(vm, b); forth_push(vm, c); forth_push(vm, a);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_MINUS_ROT, minus_rot) {
        forth_cell_t c = forth_pop(vm), b = forth_pop(vm), a = forth_pop(vm);
        forth_push(vm, c); forth_push(vm, a); forth_push(vm, b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_TUCK, tuck) {
        forth_cell_t b = forth_pop(vm), a = forth_pop(vm);
        forth_push(vm, b); forth_push(vm, a); forth_push(vm, b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_NIP, nip) {
        forth_cell_t b = forth_pop(vm);
        forth_pop(vm);
        forth_push(vm, b);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_PICK, pick) {
        forth_cell_t n = forth_pop(vm);
        if (n >= 0 && n <= vm->dsp) forth_push(vm, vm->dstack[vm->dsp - n]);
        else forth_abort(vm, "Stack underflow in PICK");
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_ROLL, roll) {
        forth_cell_t n = forth_pop(vm);
        if (n >= 0 && n <= vm->dsp) {
            forth_cell_t idx = vm->dsp - n;
            forth_cell_t val = vm->dstack[idx];
            for (forth_cell_t k = idx; k < vm->dsp; k++) vm->dstack[k] = vm->dstack[k + 1];
            vm->dstack[vm->dsp] = val;
            vm->tos = val;
        } else {
            forth_abort(vm, "Stack underflow in ROLL");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_QDUP, qdup) {
        if (vm->dsp >= 0 && vm->tos != 0) forth_push(vm, vm->tos);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_DEPTH, depth) {
        forth_push(vm, vm->dsp + 1);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_TWO_DROP, two_drop) {
        forth_pop(vm); forth_pop(vm);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_TWO_DUP, two_dup) {
        if (vm->dsp >= 1) {
            forth_cell_t a = vm->dstack[vm->dsp - 1], b = vm->dstack[vm->dsp];
            forth_push(vm, a); forth_push(vm, b);
        } else {
            forth_abort(vm, "Stack underflow in 2DUP");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_TWO_OVER, two_over) {
        if (vm->dsp >= 3) {
            forth_cell_t a = vm->dstack[vm->dsp - 3], b = vm->dstack[vm->dsp - 2];
            forth_push(vm, a); forth_push(vm, b);
        } else {
            forth_abort(vm, "Stack underflow in 2OVER");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_TWO_SWAP, two_swap) {
        if (vm->dsp >= 3) {
            forth_cell_t d = forth_pop(vm), c = forth_pop(vm), b = forth_pop(vm), a = forth_pop(vm);
            forth_push(vm, c); forth_push(vm, d); forth_push(vm, a); forth_push(vm, b);
        } else {
            forth_abort(vm, "Stack underflow in 2SWAP");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_TWO_ROT, two_rot) {
        if (vm->dsp >= 5) {
            forth_cell_t f = forth_pop(vm), e = forth_pop(vm), d = forth_pop(vm);
            forth_cell_t c = forth_pop(vm), b = forth_pop(vm), a = forth_pop(vm);
            forth_push(vm, c); forth_push(vm, d); forth_push(vm, e);
            forth_push(vm, f); forth_push(vm, a); forth_push(vm, b);
        } else {
            forth_abort(vm, "Stack underflow in 2ROT");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_TWO_DIV, two_div)     { forth_push(vm, forth_pop(vm) >> 1); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_U_TWO_DIV, u_two_div) { forth_push(vm, (forth_cell_t)((forth_ucell_t)forth_pop(vm) >> 1)); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_TWO_STAR, two_star)   { forth_push(vm, forth_pop(vm) << 1); OP_NEXT(); }

    /* ── Address Arithmetic & Memory ────────────────────────────── */
    OP_LABEL(FORTH_TOK_CHAR_PLUS, char_plus) { forth_push(vm, forth_pop(vm) + 1); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_CELL_PLUS, cell_plus) { forth_push(vm, forth_pop(vm) + FORTH_CELL_SIZE); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_CHARS, chars)         { OP_NEXT(); }
    OP_LABEL(FORTH_TOK_CELLS, cells)         { forth_push(vm, forth_pop(vm) * FORTH_CELL_SIZE); OP_NEXT(); }

    OP_LABEL(FORTH_TOK_FETCH, fetch) {
        forth_cell_t addr = forth_pop(vm);
        if (vm->ram && addr >= 0 && addr + (forth_cell_t)sizeof(forth_cell_t) <= (forth_cell_t)vm->ram_cap) {
            forth_push(vm, *(forth_cell_t *)&vm->ram[addr]);
        } else {
            forth_abort(vm, "Memory access violation in @");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_STORE, store) {
        forth_cell_t addr = forth_pop(vm);
        forth_cell_t val  = forth_pop(vm);
        if (vm->ram && addr >= 0 && addr + (forth_cell_t)sizeof(forth_cell_t) <= (forth_cell_t)vm->ram_cap) {
            *(forth_cell_t *)&vm->ram[addr] = val;
        } else {
            forth_abort(vm, "Memory access violation in !");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_C_FETCH, c_fetch) {
        forth_cell_t addr = forth_pop(vm);
        if (vm->ram && addr >= 0 && addr < (forth_cell_t)vm->ram_cap) {
            forth_push(vm, (forth_cell_t)vm->ram[addr]);
        } else {
            forth_abort(vm, "Memory access violation in C@");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_C_STORE, c_store) {
        forth_cell_t addr = forth_pop(vm);
        forth_cell_t val  = forth_pop(vm);
        if (vm->ram && addr >= 0 && addr < (forth_cell_t)vm->ram_cap) {
            vm->ram[addr] = (uint8_t)val;
        } else {
            forth_abort(vm, "Memory access violation in C!");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_PLUS_STORE, plus_store) {
        forth_cell_t addr = forth_pop(vm);
        forth_cell_t n    = forth_pop(vm);
        if (vm->ram && addr >= 0 && addr + (forth_cell_t)sizeof(forth_cell_t) <= (forth_cell_t)vm->ram_cap) {
            *(forth_cell_t *)&vm->ram[addr] += n;
        } else {
            forth_abort(vm, "Memory access violation in +!");
        }
        OP_NEXT();
    }

    /* ── Output, Constants, Dictionary ──────────────────────────── */
    OP_LABEL(FORTH_TOK_EMIT, emit) {
        forth_cell_t c = forth_pop(vm);
        if (vm->emit_fn) vm->emit_fn((char)c);
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_TYPE, type) {
        forth_cell_t u = forth_pop(vm);
        forth_cell_t a = forth_pop(vm);
        if (vm->emit_fn && a >= 0 && a + u <= (forth_cell_t)vm->arena_cap) {
            for (forth_cell_t i = 0; i < u; i++) vm->emit_fn((char)vm->arena[a + i]);
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_CR, cr) {
        if (vm->emit_fn) vm->emit_fn('\n');
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_DOT, dot) {
        forth_emit_int(vm, forth_pop(vm));
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_CONST_M1, const_m1) { forth_push(vm, -1); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_CONST_0,  const_0)  { forth_push(vm,  0); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_CONST_1,  const_1)  { forth_push(vm,  1); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_CONST_2,  const_2)  { forth_push(vm,  2); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_CONST_3,  const_3)  { forth_push(vm,  3); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_CONST_BL, const_bl) { forth_push(vm, 32); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_HERE, here) { forth_push(vm, vm->here); OP_NEXT(); }
    OP_LABEL(FORTH_TOK_ALLOT, allot) {
        forth_cell_t n = forth_pop(vm);
        if (vm->here + n <= (forth_cell_t)vm->arena_cap) vm->here += n;
        else forth_abort(vm, "Arena allotment overflow");
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_COMMA, comma) {
        forth_cell_t val = forth_pop(vm);
        vm->here = align_cell(vm->here);
        if (vm->here + (forth_cell_t)sizeof(forth_cell_t) <= (forth_cell_t)vm->arena_cap) {
            memcpy(&vm->arena[vm->here], &val, sizeof(forth_cell_t));
            if (vm->ram && vm->here + (forth_cell_t)sizeof(forth_cell_t) <= (forth_cell_t)vm->ram_cap) {
                memcpy(&vm->ram[vm->here], &val, sizeof(forth_cell_t));
            }
            vm->here += (forth_cell_t)sizeof(forth_cell_t);
        } else {
            forth_abort(vm, "Arena overflow in ,");
        }
        OP_NEXT();
    }
    OP_LABEL(FORTH_TOK_C_COMMA, c_comma) {
        forth_cell_t val = forth_pop(vm);
        if (vm->here < (forth_cell_t)vm->arena_cap) {
            vm->arena[vm->here] = (uint8_t)val;
            if (vm->ram && vm->here < (forth_cell_t)vm->ram_cap) {
                vm->ram[vm->here] = (uint8_t)val;
            }
            vm->here++;
        } else {
            forth_abort(vm, "Arena overflow in C,");
        }
        OP_NEXT();
    }

#if (defined(__GNUC__) || defined(__clang__)) && !defined(__CPPCHECK__)
lbl_unknown: {
    char errbuf[64];
    snprintf(errbuf, sizeof(errbuf), "Undefined FCode token 0x%02X", (unsigned int)cur_tok);
    forth_abort(vm, errbuf);
    goto lbl_done;
}
lbl_end:
lbl_done:
    #undef OP_LABEL
    #undef OP_NEXT
    return vm->last_error;
#else
            case FORTH_TOK_END:
            case FORTH_TOK_END1:
                goto lbl_done;
            default: {
                char errbuf[64];
                snprintf(errbuf, sizeof(errbuf), "Undefined FCode token 0x%02X", (unsigned int)cur_tok);
                forth_abort(vm, errbuf);
                goto lbl_done;
            }
        }
    }
lbl_done:
    #undef OP_LABEL
    #undef OP_NEXT
    return vm->last_error;
#endif
}

/* ── Outer Interpreter & Compiler ───────────────────────────────── */
static int forth_eval_internal(ForthVM *vm, const char *line) {
    if (!vm || !line) return 0;
    vm->halted = false;
    const char *p = line;

    while (*p && !vm->halted) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;

        const char *start = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
        size_t tok_len = (size_t)(p - start);
        if (tok_len == 0) break;

        char tok[32];
        if (tok_len >= sizeof(tok)) tok_len = sizeof(tok) - 1;
        memcpy(tok, start, tok_len);
        tok[tok_len] = '\0';

        /* Comments: \ (line) and ( ... ) */
        if (tok_len == 1 && tok[0] == '\\') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (tok_len == 1 && tok[0] == '(') {
            while (*p && *p != ')') p++;
            if (*p == ')') p++;
            continue;
        }

        /* Colon definition */
        if (strcmp(tok, ":") == 0) {
            while (*p == ' ' || *p == '\t') p++;
            const char *wstart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            size_t wlen = (size_t)(p - wstart);
            if (wlen > 0) {
                char wname[32];
                if (wlen >= sizeof(wname)) wlen = sizeof(wname) - 1;
                memcpy(wname, wstart, wlen);
                wname[wlen] = '\0';
                dict_create_user(vm, wname, FORTH_FLAG_SMUDGE);
                vm->state = true;
                vm->csp = -1;
            }
            continue;
        }

        if (strcmp(tok, ";") == 0) {
            emit_u8(vm, FORTH_TOK_EXIT);
            if (vm->latest > 0) {
                vm->arena[vm->latest + sizeof(forth_cell_t)] &= (uint8_t)~FORTH_FLAG_SMUDGE;
            }
            vm->state = false;
            continue;
        }

        /* VARIABLE <name> */
        if (!vm->state && tok_len == 8 && forth_strncasecmp(tok, "variable", 8) == 0) {
            while (*p == ' ' || *p == '\t') p++;
            const char *wstart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            size_t wlen = (size_t)(p - wstart);
            if (wlen > 0) {
                char vname[32];
                if (wlen >= sizeof(vname)) wlen = sizeof(vname) - 1;
                memcpy(vname, wstart, wlen);
                vname[wlen] = '\0';
                vm->here = align_cell(vm->here);
                forth_cell_t var_addr = vm->here;
                vm->here += (forth_cell_t)sizeof(forth_cell_t);
                if (vm->here < (forth_cell_t)vm->arena_cap) {
                    memset(&vm->arena[var_addr], 0, sizeof(forth_cell_t));
                    if (vm->ram && var_addr + (forth_cell_t)sizeof(forth_cell_t) <= (forth_cell_t)vm->ram_cap) {
                        memset(&vm->ram[var_addr], 0, sizeof(forth_cell_t));
                    }
                    dict_create_user(vm, vname, 0);
                    emit_literal(vm, var_addr);
                    emit_u8(vm, FORTH_TOK_EXIT);
                } else {
                    forth_abort(vm, "Arena overflow defining variable");
                }
            }
            continue;
        }

        /* <val> CONSTANT <name> */
        if (!vm->state && tok_len == 8 && forth_strncasecmp(tok, "constant", 8) == 0) {
            forth_cell_t cval = forth_pop(vm);
            while (*p == ' ' || *p == '\t') p++;
            const char *wstart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            size_t wlen = (size_t)(p - wstart);
            if (wlen > 0) {
                char cname[32];
                if (wlen >= sizeof(cname)) wlen = sizeof(cname) - 1;
                memcpy(cname, wstart, wlen);
                cname[wlen] = '\0';
                dict_create_user(vm, cname, 0);
                emit_literal(vm, cval);
                emit_u8(vm, FORTH_TOK_EXIT);
            }
            continue;
        }

        /* CREATE <name> */
        if (!vm->state && tok_len == 6 && forth_strncasecmp(tok, "create", 6) == 0) {
            while (*p == ' ' || *p == '\t') p++;
            const char *wstart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            size_t wlen = (size_t)(p - wstart);
            if (wlen > 0) {
                char cname[32];
                if (wlen >= sizeof(cname)) wlen = sizeof(cname) - 1;
                memcpy(cname, wstart, wlen);
                cname[wlen] = '\0';
                dict_create_user(vm, cname, 0);
                if (vm->here + 10 < (forth_cell_t)vm->arena_cap) {
                    emit_u8(vm, FORTH_TOK_BLIT);
                    forth_cell_t patch_addr = vm->here;
                    vm->here += 4;
                    emit_u8(vm, FORTH_TOK_EXIT);
                    vm->here = align_cell(vm->here);
                    fcode_write_i32(&vm->arena[patch_addr], (int32_t)vm->here);
                } else {
                    forth_abort(vm, "Arena overflow defining create");
                }
            }
            continue;
        }

        /* include <path> (core, works in headless/BSF builds too) */
        if (!vm->state && tok_len == 7 && forth_strncasecmp(tok, "include", 7) == 0) {
            while (*p == ' ' || *p == '\t') p++;
            const char *pstart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            size_t plen = (size_t)(p - pstart);
            if (plen > 0) {
                char path[128];
                if (plen >= sizeof(path)) plen = sizeof(path) - 1;
                memcpy(path, pstart, plen);
                path[plen] = '\0';
                if (vm->include_fn) {
                    if (vm->include_fn(vm, path) != 0) return -1;
                }
            }
            continue;
        }

#if FORTH_ENABLE_WINDOW
        /* <addr> <max_bytes> LOAD-FILE <path> */
        if (!vm->state && tok_len == 9 && forth_strncasecmp(tok, "load-file", 9) == 0) {
            forth_cell_t max_bytes = forth_pop(vm);
            forth_cell_t dst_addr  = forth_pop(vm);
            while (*p == ' ' || *p == '\t') p++;
            const char *pstart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            size_t plen = (size_t)(p - pstart);
            forth_cell_t n = 0;
            if (plen > 0) {
                char path[128];
                if (plen >= sizeof(path)) plen = sizeof(path) - 1;
                memcpy(path, pstart, plen);
                path[plen] = '\0';
                n = vm->file_read_fn ? vm->file_read_fn(vm, dst_addr, max_bytes, path)
                                     : default_file_read(vm, dst_addr, max_bytes, path);
            }
            forth_push(vm, n);
            continue;
        }
#endif

        /* Compiler Control Flow Structures */
        if (vm->state) {
            if (tok_len == 7 && forth_strncasecmp(tok, "RECURSE", 7) == 0) {
                if (vm->latest > 0) {
                    forth_cell_t p = vm->latest + (forth_cell_t)sizeof(forth_cell_t);
                    uint8_t flen = vm->arena[p++];
                    p = align_cell(p + (flen & FORTH_LEN_MASK));
                    if (flen & FORTH_FLAG_TWO_BYTE) {
                        emit_u8(vm, vm->arena[p]);
                        emit_u8(vm, vm->arena[p + 1]);
                    } else {
                        emit_literal(vm, p + 1);
                        emit_u8(vm, FORTH_TOK_EXECUTE);
                    }
                }
                continue;
            }
            if (tok_len == 2 && forth_strncasecmp(tok, "IF", 2) == 0) {
                if (vm->csp + 1 < (int16_t)vm->cstack_cap && emit_u8(vm, FORTH_TOK_BQBRANCH)) {
                    vm->cstack[++vm->csp] = vm->here;
                    emit_i16(vm, 0);
                }
                continue;
            }
            if (tok_len == 4 && forth_strncasecmp(tok, "ELSE", 4) == 0) {
                if (vm->csp >= 0 && emit_u8(vm, FORTH_TOK_BBRANCH)) {
                    forth_cell_t if_addr = vm->cstack[vm->csp];
                    vm->cstack[vm->csp] = vm->here;
                    emit_i16(vm, 0);
                    fcode_write_i16(&vm->arena[if_addr], (int16_t)(vm->here - (if_addr + 2)));
                }
                continue;
            }
            if (tok_len == 4 && forth_strncasecmp(tok, "THEN", 4) == 0) {
                if (vm->csp >= 0) {
                    forth_cell_t orig_addr = vm->cstack[vm->csp--];
                    fcode_write_i16(&vm->arena[orig_addr], (int16_t)(vm->here - (orig_addr + 2)));
                }
                continue;
            }
            if (tok_len == 4 && forth_strncasecmp(tok, "CASE", 4) == 0) {
                if (vm->csp + 1 < (int16_t)vm->cstack_cap) {
                    vm->cstack[++vm->csp] = -1; /* CASE sentinel */
                }
                continue;
            }
            if (tok_len == 2 && forth_strncasecmp(tok, "OF", 2) == 0) {
                if (vm->csp + 1 < (int16_t)vm->cstack_cap && emit_u8(vm, FORTH_TOK_BOF)) {
                    vm->cstack[++vm->csp] = vm->here;
                    emit_i16(vm, 0);
                }
                continue;
            }
            if (tok_len == 5 && forth_strncasecmp(tok, "ENDOF", 5) == 0) {
                if (vm->csp >= 0 && emit_u8(vm, FORTH_TOK_BENDOF)) {
                    forth_cell_t of_addr = vm->cstack[vm->csp];
                    vm->cstack[vm->csp] = vm->here;
                    emit_i16(vm, 0);
                    fcode_write_i16(&vm->arena[of_addr], (int16_t)(vm->here - (of_addr + 2)));
                }
                continue;
            }
            if (tok_len == 7 && forth_strncasecmp(tok, "ENDCASE", 7) == 0) {
                emit_u8(vm, FORTH_TOK_BENDCASE);
                while (vm->csp >= 0) {
                    forth_cell_t addr = vm->cstack[vm->csp--];
                    if (addr < 0) break; /* CASE sentinel */
                    fcode_write_i16(&vm->arena[addr], (int16_t)(vm->here - (addr + 2)));
                }
                continue;
            }
            if (tok_len == 5 && forth_strncasecmp(tok, "BEGIN", 5) == 0) {
                if (vm->csp + 1 < (int16_t)vm->cstack_cap) vm->cstack[++vm->csp] = vm->here;
                continue;
            }
            if (tok_len == 5 && forth_strncasecmp(tok, "WHILE", 5) == 0) {
                if (vm->csp + 1 < (int16_t)vm->cstack_cap && emit_u8(vm, FORTH_TOK_BQBRANCH)) {
                    vm->cstack[++vm->csp] = vm->here;
                    emit_i16(vm, 0);
                }
                continue;
            }
            if (tok_len == 6 && forth_strncasecmp(tok, "REPEAT", 6) == 0) {
                if (vm->csp >= 1 && emit_u8(vm, FORTH_TOK_BBRANCH)) {
                    forth_cell_t while_addr = vm->cstack[vm->csp--];
                    forth_cell_t begin_addr = vm->cstack[vm->csp--];
                    emit_i16(vm, (int16_t)(begin_addr - (vm->here + 2)));
                    fcode_write_i16(&vm->arena[while_addr], (int16_t)(vm->here - (while_addr + 2)));
                }
                continue;
            }
            if (tok_len == 5 && forth_strncasecmp(tok, "UNTIL", 5) == 0) {
                if (vm->csp >= 0 && emit_u8(vm, FORTH_TOK_BQBRANCH)) {
                    forth_cell_t begin_addr = vm->cstack[vm->csp--];
                    emit_i16(vm, (int16_t)(begin_addr - (vm->here + 2)));
                }
                continue;
            }
            if (tok_len == 5 && forth_strncasecmp(tok, "AGAIN", 5) == 0) {
                if (vm->csp >= 0 && emit_u8(vm, FORTH_TOK_BBRANCH)) {
                    forth_cell_t begin_addr = vm->cstack[vm->csp--];
                    emit_i16(vm, (int16_t)(begin_addr - (vm->here + 2)));
                }
                continue;
            }
            if (tok_len == 2 && forth_strncasecmp(tok, "DO", 2) == 0) {
                if (vm->csp + 1 < (int16_t)vm->cstack_cap && emit_u8(vm, FORTH_TOK_BDO)) {
                    forth_cell_t do_off_pos = vm->here;
                    emit_i16(vm, 0);
                    vm->cstack[++vm->csp] = do_off_pos;
                }
                continue;
            }
            if ((tok_len == 4 && forth_strncasecmp(tok, "LOOP", 4) == 0) ||
                (tok_len == 5 && forth_strncasecmp(tok, "+LOOP", 5) == 0)) {
                uint8_t op = (tok_len == 5) ? FORTH_TOK_BPLOOP : FORTH_TOK_BLOOP;
                if (vm->csp >= 0 && emit_u8(vm, op)) {
                    forth_cell_t do_off_pos = vm->cstack[vm->csp--];
                    forth_cell_t loop_body = do_off_pos + 2;
                    emit_i16(vm, (int16_t)(loop_body - (vm->here + 2)));
                    fcode_write_i16(&vm->arena[do_off_pos], (int16_t)(vm->here - loop_body));
                }
                continue;
            }
        }

#if FORTH_ENABLE_DEVTREE
        /* OpenFirmware device-tree navigation: 'dev <path>' or 'cd <path>' */
        if (!vm->state && ((tok_len == 3 && forth_strncasecmp(tok, "dev", 3) == 0) ||
                           (tok_len == 2 && forth_strncasecmp(tok, "cd", 2) == 0))) {
            while (*p == ' ' || *p == '\t') p++;
            const char *pstart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            size_t plen = (size_t)(p - pstart);
            if (plen > 0) {
                char path[64];
                if (plen >= sizeof(path)) plen = sizeof(path) - 1;
                memcpy(path, pstart, plen);
                path[plen] = '\0';
                if (strcmp(path, "..") == 0) {
                    if (vm->active_node && vm->active_node->parent) {
                        vm->active_node = vm->active_node->parent;
                    }
                } else {
                    FCodeNode *node = forth_dev_find(vm, path);
                    if (node) {
                        vm->active_node = node;
                    } else {
                        char errmsg[96];
                        snprintf(errmsg, sizeof(errmsg), "? device '%s' not found", path);
                        forth_abort(vm, errmsg);
                        return -1;
                    }
                }
            }
            continue;
        }
#endif

        /* Tick operator: ' <name> pushes execution token (xt) */
        if (tok_len == 1 && tok[0] == '\'') {
            while (*p == ' ' || *p == '\t') p++;
            const char *wstart = p;
            while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            size_t wlen = (size_t)(p - wstart);
            if (wlen > 0) {
                uint8_t tflags = 0, b0 = 0, b1 = 0;
                forth_cell_t tcfa = dict_find(vm, wstart, (uint8_t)wlen, &tflags, &b0, &b1);
                if (tcfa != 0) {
                    forth_cell_t xt = tcfa;
                    if ((tflags & FORTH_FLAG_TWO_BYTE) && b0 >= FORTH_TOK_PFX_USER0 && b0 <= FORTH_TOK_PFX_USER7) {
                        xt = tcfa + 2;
                    } else if (!(tflags & FORTH_FLAG_TWO_BYTE) && b0 == FORTH_TOK_END) {
                        xt = tcfa + 1;
                    }
                    if (vm->state) emit_literal(vm, xt);
                    else forth_push(vm, xt);
                } else {
                    forth_abort(vm, "? word not found for tick");
                    return -1;
                }
            }
            continue;
        }

        /* Dictionary lookup */
        uint8_t flags = 0, b0 = 0, b1 = 0;
        forth_cell_t cfa = dict_find(vm, tok, (uint8_t)tok_len, &flags, &b0, &b1);

        if (cfa != 0) {
            bool is_imm  = (flags & FORTH_FLAG_IMMEDIATE) != 0;
            bool is_two  = (flags & FORTH_FLAG_TWO_BYTE) != 0;
            bool is_user_tok = is_two && (b0 >= FORTH_TOK_PFX_USER0 && b0 <= FORTH_TOK_PFX_USER7);
            bool is_user_fb  = !is_two && (b0 == FORTH_TOK_END);

            if (vm->state && !is_imm) {
                if (is_user_fb) {
                    emit_literal(vm, cfa + 1);
                    emit_u8(vm, FORTH_TOK_EXECUTE);
                } else if (is_two) {
                    emit_u8(vm, b0);
                    emit_u8(vm, b1);
                } else {
                    emit_u8(vm, b0);
                }
            } else {
                if (is_user_tok) {
                    forth_cell_t pfa = cfa + 2;
                    forth_eval_fcode(vm, &vm->arena[pfa], (size_t)(vm->here - pfa));
                } else if (is_user_fb) {
                    forth_cell_t pfa = cfa + 1;
                    forth_eval_fcode(vm, &vm->arena[pfa], (size_t)(vm->here - pfa));
                } else if (is_two) {
                    uint8_t pair[2] = { b0, b1 };
                    forth_eval_fcode(vm, pair, 2);
                } else {
                    forth_eval_fcode(vm, &b0, 1);
                }
            }
            continue;
        }

        /* Literal number */
        forth_cell_t num = 0;
        if (parse_number(vm, tok, &num)) {
            if (vm->state) emit_literal(vm, num);
            else forth_push(vm, num);
            continue;
        }

        /* Unknown word */
        char errmsg[64];
        snprintf(errmsg, sizeof(errmsg), "? %s", tok);
        forth_abort(vm, errmsg);
        return -1;
    }

    return vm->last_error;
}

int forth_eval(ForthVM *vm, const char *line) {
    if (!vm || !line) return 0;
    if (vm->eval_depth >= 8) return -1;
    vm->eval_depth++;
    int res = forth_eval_internal(vm, line);
    vm->eval_depth--;
    return res;
}

/* ── VM Initialization ──────────────────────────────────────────── */
void forth_vm_init_with_config(ForthVM *vm, const ForthVMConfig *cfg) {
    if (!vm || !cfg || !cfg->arena || cfg->arena_cap < 64 || !cfg->dstack || !cfg->rstack || !cfg->cstack) {
        return;
    }
    memset(vm, 0, sizeof(*vm));

    vm->dstack      = cfg->dstack;
    vm->dstack_cap  = cfg->dstack_cap;
    vm->rstack      = cfg->rstack;
    vm->rstack_cap  = cfg->rstack_cap;
    vm->cstack      = cfg->cstack;
    vm->cstack_cap  = cfg->cstack_cap;
    vm->arena       = cfg->arena;
    vm->arena_cap   = cfg->arena_cap;
    vm->ram         = cfg->ram;
    vm->ram_cap     = cfg->ram_cap;
    vm->user_xt     = cfg->user_xt;
    vm->user_xt_cap = cfg->user_xt_cap;
#if FORTH_ENABLE_DEVTREE
    vm->dev_nodes     = cfg->dev_nodes;
    vm->dev_nodes_cap = cfg->dev_nodes_cap;
#endif

    memset(vm->arena, 0, vm->arena_cap);
    if (vm->ram && vm->ram_cap > 0) memset(vm->ram, 0, vm->ram_cap);

    vm->dsp = -1;
    vm->rsp = -1;
    vm->csp = -1;
    vm->here = (forth_cell_t)sizeof(forth_cell_t);

    vm->emit_fn = default_emit;
    vm->key_fn = default_key;
    vm->key_q_fn = default_key_q;

    /* Core Stack Manipulation (IEEE 1275 1-byte FCode) */
    dict_create_prim1(vm, "DROP",    FORTH_TOK_DROP,      0);
    dict_create_prim1(vm, "DUP",     FORTH_TOK_DUP,       0);
    dict_create_prim1(vm, "OVER",    FORTH_TOK_OVER,      0);
    dict_create_prim1(vm, "SWAP",    FORTH_TOK_SWAP,      0);
    dict_create_prim1(vm, "ROT",     FORTH_TOK_ROT,       0);
    dict_create_prim1(vm, "-ROT",    FORTH_TOK_MINUS_ROT, 0);
    dict_create_prim1(vm, "TUCK",    FORTH_TOK_TUCK,      0);
    dict_create_prim1(vm, "NIP",     FORTH_TOK_NIP,       0);
    dict_create_prim1(vm, "PICK",    FORTH_TOK_PICK,      0);
    dict_create_prim1(vm, "ROLL",    FORTH_TOK_ROLL,      0);
    dict_create_prim1(vm, "?DUP",    FORTH_TOK_QDUP,      0);
    dict_create_prim1(vm, "DEPTH",   FORTH_TOK_DEPTH,     0);
    dict_create_prim1(vm, "2DROP",   FORTH_TOK_TWO_DROP,  0);
    dict_create_prim1(vm, "2DUP",    FORTH_TOK_TWO_DUP,   0);
    dict_create_prim1(vm, "2OVER",   FORTH_TOK_TWO_OVER,  0);
    dict_create_prim1(vm, "2SWAP",   FORTH_TOK_TWO_SWAP,  0);
    dict_create_prim1(vm, "2ROT",    FORTH_TOK_TWO_ROT,   0);
    dict_create_prim1(vm, ">R",      FORTH_TOK_TO_R,      0);
    dict_create_prim1(vm, "R>",      FORTH_TOK_R_FROM,    0);
    dict_create_prim1(vm, "R@",      FORTH_TOK_R_FETCH,   0);
    dict_create_prim2(vm, "2>R",     FORTH_TOK_PFX_VENDOR, FORTH_VEND_TWO_TO_R,   0);
    dict_create_prim2(vm, "2R>",     FORTH_TOK_PFX_VENDOR, FORTH_VEND_TWO_R_FROM, 0);

    /* Core Arithmetic, Bitwise & Shifts */
    dict_create_prim1(vm, "+",       FORTH_TOK_PLUS,        0);
    dict_create_prim1(vm, "-",       FORTH_TOK_MINUS,       0);
    dict_create_prim1(vm, "*",       FORTH_TOK_MULT,        0);
    dict_create_prim1(vm, "/",       FORTH_TOK_DIV,         0);
    dict_create_prim1(vm, "MOD",     FORTH_TOK_MOD,         0);
    dict_create_prim1(vm, "/MOD",    FORTH_TOK_SLASH_MOD,   0);
    dict_create_prim1(vm, "U/MOD",   FORTH_TOK_U_SLASH_MOD, 0);
    dict_create_prim1(vm, "NEGATE",  FORTH_TOK_NEGATE,      0);
    dict_create_prim1(vm, "ABS",     FORTH_TOK_ABS,         0);
    dict_create_prim1(vm, "MIN",     FORTH_TOK_MIN,         0);
    dict_create_prim1(vm, "MAX",     FORTH_TOK_MAX,         0);
    dict_create_prim1(vm, "AND",     FORTH_TOK_AND,         0);
    dict_create_prim1(vm, "OR",      FORTH_TOK_OR,          0);
    dict_create_prim1(vm, "XOR",     FORTH_TOK_XOR,         0);
    dict_create_prim1(vm, "INVERT",  FORTH_TOK_INVERT,      0);
    dict_create_prim1(vm, "LSHIFT",  FORTH_TOK_LSHIFT,      0);
    dict_create_prim1(vm, "RSHIFT",  FORTH_TOK_RSHIFT,      0);
    dict_create_prim1(vm, ">>A",     FORTH_TOK_ARSHIFT,     0);
    dict_create_prim1(vm, "2/",      FORTH_TOK_TWO_DIV,     0);
    dict_create_prim1(vm, "U2/",     FORTH_TOK_U_TWO_DIV,   0);
    dict_create_prim1(vm, "2*",      FORTH_TOK_TWO_STAR,    0);

    /* Comparisons & Constants */
    dict_create_prim1(vm, "0=",      FORTH_TOK_ZERO_EQ,  0);
    dict_create_prim1(vm, "0<>",     FORTH_TOK_ZERO_NEQ, 0);
    dict_create_prim1(vm, "0<",      FORTH_TOK_ZERO_LT,  0);
    dict_create_prim1(vm, "0<=",     FORTH_TOK_ZERO_LE,  0);
    dict_create_prim1(vm, "0>",      FORTH_TOK_ZERO_GT,  0);
    dict_create_prim1(vm, "0>=",     FORTH_TOK_ZERO_GE,  0);
    dict_create_prim1(vm, "<",       FORTH_TOK_LT,       0);
    dict_create_prim1(vm, ">",       FORTH_TOK_GT,       0);
    dict_create_prim1(vm, "=",       FORTH_TOK_EQ,       0);
    dict_create_prim1(vm, "<>",      FORTH_TOK_NEQ,      0);
    dict_create_prim1(vm, "<=",      FORTH_TOK_LE,       0);
    dict_create_prim1(vm, ">=",      FORTH_TOK_GE,       0);
    dict_create_prim1(vm, "U<",      FORTH_TOK_U_LT,     0);
    dict_create_prim1(vm, "U>",      FORTH_TOK_U_GT,     0);
    dict_create_prim1(vm, "U<=",     FORTH_TOK_U_LE,     0);
    dict_create_prim1(vm, "U>=",     FORTH_TOK_U_GE,     0);
    dict_create_prim1(vm, "BETWEEN", FORTH_TOK_BETWEEN,  0);
    dict_create_prim1(vm, "WITHIN",  FORTH_TOK_WITHIN,   0);
    dict_create_prim1(vm, "TRUE",    FORTH_TOK_CONST_M1, 0);
    dict_create_prim1(vm, "FALSE",   FORTH_TOK_CONST_0,  0);
    dict_create_prim1(vm, "BL",      FORTH_TOK_CONST_BL, 0);

    /* Memory & Arena */
    dict_create_prim1(vm, "@",       FORTH_TOK_FETCH,      0);
    dict_create_prim1(vm, "!",       FORTH_TOK_STORE,      0);
    dict_create_prim1(vm, "C@",      FORTH_TOK_C_FETCH,    0);
    dict_create_prim1(vm, "C!",      FORTH_TOK_C_STORE,    0);
    dict_create_prim1(vm, "+!",      FORTH_TOK_PLUS_STORE, 0);
    dict_create_prim1(vm, "CELLS",   FORTH_TOK_CELLS,      0);
    dict_create_prim1(vm, "CELL+",   FORTH_TOK_CELL_PLUS,  0);
    dict_create_prim1(vm, "CHARS",   FORTH_TOK_CHARS,      0);
    dict_create_prim1(vm, "CHAR+",   FORTH_TOK_CHAR_PLUS,  0);
    dict_create_prim1(vm, "HERE",    FORTH_TOK_HERE,       0);
    dict_create_prim1(vm, "ALLOT",   FORTH_TOK_ALLOT,      0);
    dict_create_prim1(vm, ",",       FORTH_TOK_COMMA,      0);
    dict_create_prim1(vm, "C,",      FORTH_TOK_C_COMMA,    0);

    /* Control & I/O */
    dict_create_prim1(vm, "EXECUTE",   FORTH_TOK_EXECUTE, 0);
    dict_create_prim1(vm, "EXIT",      FORTH_TOK_EXIT,    0);
    dict_create_prim1(vm, "I",         FORTH_TOK_I,       0);
    dict_create_prim1(vm, "J",         FORTH_TOK_J,       0);
    dict_create_prim1(vm, "EMIT",      FORTH_TOK_EMIT,    0);
    dict_create_prim1(vm, "TYPE",      FORTH_TOK_TYPE,    0);
    dict_create_prim1(vm, "CR",        FORTH_TOK_CR,      0);
    dict_create_prim2(vm, "KEY",       FORTH_TOK_PFX_VENDOR, FORTH_VEND_KEY,       0);
    dict_create_prim2(vm, "KEY?",      FORTH_TOK_PFX_VENDOR, FORTH_VEND_KEY_Q,     0);
    dict_create_prim2(vm, "BYE",       FORTH_TOK_PFX_VENDOR, FORTH_VEND_BYE,       0);
    dict_create_prim2(vm, "byte-load", FORTH_TOK_PFX_EXT2,   FORTH_EXT2_BYTE_LOAD, 0);

#if FORTH_ENABLE_REPL
    dict_create_prim1(vm, ".",         FORTH_TOK_DOT,        0);
    dict_create_prim2(vm, ".S",        FORTH_TOK_PFX_VENDOR, FORTH_VEND_DOT_S, 0);
    dict_create_prim2(vm, "WORDS",     FORTH_TOK_PFX_VENDOR, FORTH_VEND_WORDS, 0);
    dict_create_prim2(vm, "HELP",      FORTH_TOK_PFX_VENDOR, FORTH_VEND_HELP,  0);
    dict_create_prim2(vm, "?",         FORTH_TOK_PFX_VENDOR, FORTH_VEND_HELP,  0);
    dict_create_prim2(vm, "INFO",      FORTH_TOK_PFX_VENDOR, FORTH_VEND_HELP,  0);
#endif

#if FORTH_ENABLE_WINDOW
    dict_create_prim2(vm, "RGB",          FORTH_TOK_PFX_VENDOR, FORTH_VEND_RGB,          0);
    dict_create_prim2(vm, "WND-OPEN",     FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_OPEN,     0);
    dict_create_prim2(vm, "WND-CLOSE",    FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_CLOSE,    0);
    dict_create_prim2(vm, "WND-PIXEL",    FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_PIXEL,    0);
    dict_create_prim2(vm, "WND-VLINE",    FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_VLINE,    0);
    dict_create_prim2(vm, "WND-RECT",     FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_RECT,     0);
    dict_create_prim2(vm, "WND-CLEAR",    FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_CLEAR,    0);
    dict_create_prim2(vm, "WND-UPDATE",   FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_UPDATE,   0);
    dict_create_prim2(vm, "WND-SIZE",     FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_SIZE,     0);
    dict_create_prim2(vm, "WND-ON-PAINT", FORTH_TOK_PFX_VENDOR, FORTH_VEND_WND_ON_PAINT, 0);
    dict_create_prim2(vm, "MS",           FORTH_TOK_PFX_VENDOR, FORTH_VEND_MS,           0);
    dict_create_prim2(vm, "DISPLAY?",     FORTH_TOK_PFX_VENDOR, FORTH_VEND_DISPLAY_Q,    0);
    dict_create_prim2(vm, "LOAD-FILE",    FORTH_TOK_PFX_VENDOR, FORTH_VEND_LOAD_FILE,    0);
    dict_create_prim2(vm, "INCLUDE",      FORTH_TOK_PFX_VENDOR, FORTH_VEND_INCLUDE,      0);
#endif

#if FORTH_ENABLE_DEVTREE
    dict_create_prim2(vm, "DEV-TREE",     FORTH_TOK_PFX_EXT2, FORTH_EXT2_DEV_TREE, 0);
    dict_create_prim2(vm, "LS",           FORTH_TOK_PFX_EXT2, FORTH_EXT2_DEV_TREE, 0);
    dict_create_prim2(vm, "PWD",          FORTH_TOK_PFX_EXT2, FORTH_EXT2_PWD,      0);
    dict_create_prim2(vm, "find-device",  FORTH_TOK_PFX_EXT2, FORTH_EXT2_FIND_DEV, 0);
    dict_create_prim2(vm, "peer",         FORTH_TOK_PFX_EXT2, FORTH_EXT2_PEER,     0);
    dict_create_prim2(vm, "child",        FORTH_TOK_PFX_EXT2, FORTH_EXT2_CHILD,    0);
    dict_create_prim2(vm, "parent",       FORTH_TOK_PFX_EXT2, FORTH_EXT2_PARENT,   0);
    dict_create_prim2(vm, "get-property", FORTH_TOK_PFX_EXT2, FORTH_EXT2_GET_PROP, 0);
    dict_create_prim2(vm, "set-property", FORTH_TOK_PFX_EXT2, FORTH_EXT2_SET_PROP, 0);
    dict_create_prim2(vm, "my-self",      FORTH_TOK_PFX_EXT2, FORTH_EXT2_MY_SELF,  0);

    if (vm->dev_nodes && vm->dev_nodes_cap > 0) {
        vm->active_node = forth_dev_create(vm, "/", NULL);
    }
#endif
}
