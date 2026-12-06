/*
 * B-System BTRON3 / T-FW — forth_compiler.c
 * Forth source front end for the 32-bit FBC interpreter (clu forth).
 * Pure C99, adheres to NASA/JPL Power of Ten rules.
 */

#include <btron/forth_vm.h>
#include <btron/core.h>
#include <btron/itron.h>
#include <btron/wnd.h>
#include <btron/event.h>
#include <btron/file_copy.h>
#include <fs/vol_api.h>
#include <btron/libc_shim.h>
#include <time.h>
#if BTRON_HOSTED || defined(FORTH_STANDALONE)
#include <poll.h>
#endif
#include "vfs.h"
#include "forth_rt.h"
#if BTRON_HOSTED
#include <dirent.h>
#include <sys/stat.h>
#endif

/* vol.c owns the shell cwd with a strong symbol. This weak copy is what a
 * host tool links when vol.c is absent, so `.` still means /SYS. */
__attribute__((weak)) char g_cwd_path[128];

/* ── Source front end ─────────────────────────────────────────────
 * Text is parsed here and lowered to IEEE 1275 FCode in the arena.
 * forth_vm32.c executes only those bytes. Inside BTRON, forthc writes
 * the sibling .fbc and forth runs that image. A bare forth stays in
 * the interpreter. The cassette player loads a sibling .fbc first.
 */

static int forth_parse_internal(ForthVM *vm, const char *line) {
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

        /* IEEE 1275 / ANS Forth string literals: S" ..." and ." ..." */
        if (tok_len == 2 && tok[1] == '"' && (tok[0] == 'S' || tok[0] == 's' || tok[0] == '.')) {
            bool do_print = (tok[0] == '.');
            if (*p == ' ') p++;
            const char *sstart = p;
            while (*p && *p != '"' && *p != '\r' && *p != '\n') p++;
            size_t slen = (size_t)(p - sstart);
            if (*p == '"') p++;
            if (slen > 255) slen = 255;
            if (vm->state) {
                if (emit_u8(vm, FORTH_TOK_BQUOTE) && emit_u8(vm, (uint8_t)slen)) {
                    for (size_t si = 0; si < slen; si++) {
                        emit_u8(vm, (uint8_t)sstart[si]);
                    }
                    if (do_print) emit_u8(vm, FORTH_TOK_TYPE);
                }
            } else {
                if (do_print) {
                    if (vm->emit_fn) {
                        for (size_t si = 0; si < slen; si++) vm->emit_fn(sstart[si]);
                    }
                } else {
                    forth_cell_t saddr = vm->here;
                    if (saddr + (forth_cell_t)slen < (forth_cell_t)vm->arena_cap) {
                        memcpy(&vm->arena[saddr], sstart, slen);
                        vm->here += (forth_cell_t)slen;
                        forth_push(vm, saddr);
                        forth_push(vm, (forth_cell_t)slen);
                    }
                }
            }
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
                    forth_fcode_write_i32(&vm->arena[patch_addr], (int32_t)vm->here);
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
                    forth_fcode_write_i16(&vm->arena[if_addr], (int16_t)(vm->here - (if_addr + 2)));
                }
                continue;
            }
            if (tok_len == 4 && forth_strncasecmp(tok, "THEN", 4) == 0) {
                if (vm->csp >= 0) {
                    forth_cell_t orig_addr = vm->cstack[vm->csp--];
                    forth_fcode_write_i16(&vm->arena[orig_addr], (int16_t)(vm->here - (orig_addr + 2)));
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
                    forth_fcode_write_i16(&vm->arena[of_addr], (int16_t)(vm->here - (of_addr + 2)));
                }
                continue;
            }
            if (tok_len == 7 && forth_strncasecmp(tok, "ENDCASE", 7) == 0) {
                emit_u8(vm, FORTH_TOK_BENDCASE);
                while (vm->csp >= 0) {
                    forth_cell_t addr = vm->cstack[vm->csp--];
                    if (addr < 0) break; /* CASE sentinel */
                    forth_fcode_write_i16(&vm->arena[addr], (int16_t)(vm->here - (addr + 2)));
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
                    forth_fcode_write_i16(&vm->arena[while_addr], (int16_t)(vm->here - (while_addr + 2)));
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
                    forth_fcode_write_i16(&vm->arena[do_off_pos], (int16_t)(vm->here - loop_body));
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
    int res = forth_parse_internal(vm, line);
    vm->eval_depth--;
    return res;
}

/* ── FBC1 image ───────────────────────────────────────────────────
 * Big-endian. Magic FBC1. The writer emits version 7. Any other version
 * is refused. The 22-byte header is cell size, word count, entry index,
 * prelude length, the byte gap before the first header, user-token base,
 * atom count, and import count.
 * A section directory follows: .head .list .data .code.
 * The file order after the directory is .head, .list, .data, .code.
 * .head is the 11-byte export records and, immediately after them, the
 * import records. The token of word i is user_base + i. Names are tag-1
 * atoms. A call is a 16-bit near token, or a far instruction when the
 * callee's list window differs. An 8-bit atom opcode names indexes
 * 0..255. A 16-bit atom opcode names the rest of the 65535-byte atom table.
 * Load expands both back to the raw body and places the tail after it.
 * Absolute b(lit) addresses are not relocated.
 */

#define FORTH_FBC_MAX_WORDS 64
#define FORTH_FBC_HDR       22
#define FORTH_FBC_DIR       32
#define FBC_MOD_MAX         40
#define FBC_MOD_PATH        96
#define FBC_ATOM_MAX        FORTH_FBC_ATOM_MAX
#define FBC_ATOM_ARENA      FORTH_FBC_ATOM_SPACE
#define FBC_IMPORT_MAX      64
#define FBC_LIT_MAX         96
#define FBC_IMPORT_VIEW     64

static void fbc_put_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)((v >> 8) & 0xFF);
    p[1] = (uint8_t)(v & 0xFF);
}

static uint16_t fbc_get_u16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void fbc_put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFF);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

static uint32_t fbc_get_u32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static size_t fbc_body_len(const uint8_t *code, size_t limit) {
    size_t i = 0;
    while (i < limit) {
        int is_exit = 0;
        size_t n;
        if (code[i] == FORTH_TOK_END) break;
        n = forth_fcode_step(code, limit, i, &is_exit);
        if (n == 0 || n <= i) return 0;
        i = n;
        (void)is_exit;
    }
    return i;
}

typedef struct {
    forth_cell_t header;
    forth_cell_t pfa;
    uint32_t tail;
    uint8_t name[32];
    uint8_t namelen;
    uint8_t is_user;
    uint16_t raw_len;
    const uint8_t *body;
    uint16_t token;
    int32_t name_atom;
    uint8_t list_seg;
    uint8_t used_far;
    uint16_t list_off;
    uint16_t comp_len;
} FbcWord;

typedef struct {
    uint16_t base;
    uint16_t count;
    char path[FBC_MOD_PATH];
} FbcMod;

typedef struct {
    uint8_t bytes[10];
    uint8_t len;
    uint8_t count;
    int32_t atom;
} FbcLit;

static FbcMod s_mods[FBC_MOD_MAX];
static int s_nmods;
/* Packed atom table: tag, length, bytes. The whole table fits in 65535 bytes. */
static uint8_t s_atom_bytes[FBC_ATOM_ARENA];
static uint16_t s_natoms;
static size_t s_atom_used;
static uint16_t s_imp_tok[FBC_IMPORT_MAX];
static uint16_t s_imp_mod[FBC_IMPORT_MAX];
static uint16_t s_imp_name[FBC_IMPORT_MAX];
static uint16_t s_nimports;
static FbcLit s_lits[FBC_LIT_MAX];
static int s_nlits;
static uint8_t s_fbc_scratch[8192];

static int fbc_suffix(const char *s, size_t n, const char *ext) {
    size_t m = rt_strlen(ext);
    if (!s || n < m) return 0;
    return rt_memcmp_scalar(s + (n - m), ext, m) == 0;
}

static void fbc_norm_path(const char *src, char *dst, size_t cap) {
    const char *p;
    size_t n;
    size_t i;
    size_t dot;
    size_t slash;
    if (!dst || cap < 6) return;
    dst[0] = '\0';
    if (!src || src[0] == '\0') return;
    p = src;
    if (p[0] == '/' &&
        (p[1] == 'S' || p[1] == 's') &&
        (p[2] == 'Y' || p[2] == 'y') &&
        (p[3] == 'S' || p[3] == 's') &&
        p[4] == '/') {
        p += 5;
    } else if (rt_memcmp_scalar(p, "assets/", 7) == 0) {
        p += 7;
    }
    n = 0;
    while (p[n] != '\0' && n + 1 < cap) {
        dst[n] = p[n];
        n++;
    }
    dst[n] = '\0';
    if (n == 0) return;
    slash = 0;
    dot = n;
    for (i = 0; i < n; i++) {
        if (dst[i] == '/') slash = i + 1;
    }
    for (i = n; i > slash; i--) {
        if (dst[i - 1] == '.') {
            dot = i - 1;
            break;
        }
    }
    if (dot >= n) return;
    if (fbc_suffix(dst, n, ".fbc")) return;
    if (!(fbc_suffix(dst, n, ".fth") || fbc_suffix(dst, n, ".bsf") ||
          fbc_suffix(dst, n, ".brf") || fbc_suffix(dst, n, ".bmf") ||
          fbc_suffix(dst, n, ".ps") || fbc_suffix(dst, n, ".fcode"))) {
        return;
    }
    if (dot + 4 >= cap) {
        dst[0] = '\0';
        return;
    }
    dst[dot] = '.';
    dst[dot + 1] = 'f';
    dst[dot + 2] = 'b';
    dst[dot + 3] = 'c';
    dst[dot + 4] = '\0';
}

void forth_fbc_reset_modules(void) {
    s_nmods = 0;
}

void forth_fbc_note_module(uint16_t base, uint16_t count, const char *path) {
    char norm[FBC_MOD_PATH];
    int i;
    if (count == 0 || !path || path[0] == '\0') return;
    if (s_nmods >= FBC_MOD_MAX) return;
    fbc_norm_path(path, norm, sizeof norm);
    if (norm[0] == '\0') return;
    for (i = 0; i < s_nmods; i++) {
        if (s_mods[i].base == base && s_mods[i].count == count) return;
    }
    s_mods[s_nmods].base = base;
    s_mods[s_nmods].count = count;
    rt_strscpy(s_mods[s_nmods].path, norm, sizeof s_mods[s_nmods].path);
    s_nmods++;
}

static const char *fbc_mod_path(uint16_t tok) {
    int i;
    for (i = 0; i < s_nmods; i++) {
        if (tok >= s_mods[i].base &&
            (uint16_t)(tok - s_mods[i].base) < s_mods[i].count) {
            return s_mods[i].path;
        }
    }
    return NULL;
}

static void fbc_pool_reset(void) {
    s_natoms = 0;
    s_atom_used = 0;
    s_nimports = 0;
    s_nlits = 0;
}

static int fbc_atom_intern(uint8_t tag, const uint8_t *bytes, uint8_t len) {
    size_t o = 0;
    uint16_t i = 0;
    if (!bytes || len == 0 || tag == 0) return -1;
    while (i < s_natoms && o + 2 <= s_atom_used) {
        uint8_t t = s_atom_bytes[o];
        uint8_t n = s_atom_bytes[o + 1];
        if (n == 0 || o + 2u + n > s_atom_used) return -1;
        if (t == tag && n == len &&
            rt_memcmp_scalar(s_atom_bytes + o + 2, bytes, len) == 0) {
            return (int)i;
        }
        o += 2u + n;
        i++;
    }
    if (s_natoms >= FBC_ATOM_MAX) return -1;
    if (s_atom_used + 2u + (size_t)len > FBC_ATOM_ARENA) return -1;
    s_atom_bytes[s_atom_used] = tag;
    s_atom_bytes[s_atom_used + 1] = len;
    rt_memcpy_scalar(s_atom_bytes + s_atom_used + 2, bytes, len);
    s_atom_used += 2u + (size_t)len;
    return (int)s_natoms++;
}

static void fbc_lit_note(const uint8_t *bytes, uint8_t len) {
    int i;
    if (!bytes || len == 0 || len > 10) return;
    for (i = 0; i < s_nlits; i++) {
        if (s_lits[i].len == len &&
            rt_memcmp_scalar(s_lits[i].bytes, bytes, len) == 0) {
            if (s_lits[i].count < 255) s_lits[i].count++;
            return;
        }
    }
    if (s_nlits >= FBC_LIT_MAX) return;
    rt_memcpy_scalar(s_lits[s_nlits].bytes, bytes, len);
    s_lits[s_nlits].len = len;
    s_lits[s_nlits].count = 1;
    s_lits[s_nlits].atom = -1;
    s_nlits++;
}

static void fbc_commit_lits(void) {
    int i;
    for (i = 0; i < s_nlits; i++) {
        int pay = 0;
        s_lits[i].atom = -1;
        if (s_lits[i].len == 5 && s_lits[i].count >= 4) pay = 1;
        if (s_lits[i].len == 10 && s_lits[i].count >= 2) pay = 1;
        if (!pay) continue;
        s_lits[i].atom = (int16_t)fbc_atom_intern(2, s_lits[i].bytes, s_lits[i].len);
    }
}

static int fbc_lit_atom(const uint8_t *bytes, uint8_t len) {
    int i;
    for (i = 0; i < s_nlits; i++) {
        if (s_lits[i].atom < 0 || s_lits[i].len != len) continue;
        if (rt_memcmp_scalar(s_lits[i].bytes, bytes, len) == 0) return s_lits[i].atom;
    }
    return -1;
}

static void fbc_import_add(uint16_t tok, const char *mod, const char *name) {
    int mi;
    int ni;
    uint16_t i;
    size_t ml;
    size_t nl;
    if (!mod || !name) return;
    for (i = 0; i < s_nimports; i++) {
        if (s_imp_tok[i] == tok) return;
    }
    if (s_nimports >= FBC_IMPORT_MAX) return;
    ml = rt_strlen(mod);
    nl = rt_strlen(name);
    if (ml == 0 || ml > 255 || nl == 0 || nl > 31) return;
    mi = fbc_atom_intern(1, (const uint8_t *)mod, (uint8_t)ml);
    ni = fbc_atom_intern(1, (const uint8_t *)name, (uint8_t)nl);
    if (mi < 0 || ni < 0) return;
    s_imp_tok[s_nimports] = tok;
    s_imp_mod[s_nimports] = (uint16_t)mi;
    s_imp_name[s_nimports] = (uint16_t)ni;
    s_nimports++;
}

static int fbc_name_for_token(const ForthVM *vm, uint16_t tok, char *dst, size_t cap) {
    forth_cell_t cur;
    if (!vm || !vm->arena || !dst || cap == 0) return -1;
    dst[0] = '\0';
    cur = vm->latest;
    while (cur > 0 && (uint32_t)cur + (uint32_t)sizeof(forth_cell_t) < vm->arena_cap) {
        forth_cell_t link;
        forth_cell_t p;
        uint8_t flen;
        uint8_t wlen;
        const uint8_t *nstart;
        rt_memcpy_scalar(&link, &vm->arena[cur], sizeof link);
        p = cur + (forth_cell_t)sizeof(forth_cell_t);
        flen = vm->arena[p++];
        wlen = (uint8_t)(flen & FORTH_LEN_MASK);
        if ((uint32_t)p + wlen >= vm->arena_cap) return -1;
        nstart = &vm->arena[p];
        p += wlen;
        p = align_cell(p);
        if ((uint32_t)p >= vm->arena_cap) {
            cur = link;
            continue;
        }
        if (!(flen & FORTH_FLAG_SMUDGE) && wlen > 0 && (flen & FORTH_FLAG_TWO_BYTE) &&
            (uint32_t)p + 2 <= vm->arena_cap &&
            vm->arena[p] >= FORTH_TOK_PFX_USER0 && vm->arena[p] <= FORTH_TOK_PFX_USER7) {
            uint16_t got = (uint16_t)(((uint16_t)(vm->arena[p] - FORTH_TOK_PFX_USER0) << 8) |
                                      vm->arena[p + 1]);
            if (got == tok) {
                size_t copy = wlen;
                if (copy >= cap) copy = cap - 1;
                rt_memcpy_scalar(dst, nstart, copy);
                dst[copy] = '\0';
                return 0;
            }
        }
        cur = link;
    }
    return -1;
}

static void fbc_scan_body(const ForthVM *vm, const uint8_t *code, uint16_t len,
                          uint16_t user_base, uint16_t nuser) {
    size_t i = 0;
    if (!code || len == 0) return;
    while (i < len) {
        int is_exit = 0;
        size_t n = forth_fcode_step(code, len, i, &is_exit);
        if (n == 0 || n <= i) return;
        if (code[i] == FORTH_TOK_BLIT && n == i + 5) {
            fbc_lit_note(code + i, 5);
        } else if (code[i] == FORTH_TOK_PFX_VENDOR && n == i + 10 &&
                   code[i + 1] == FORTH_VEND_LIT64) {
            fbc_lit_note(code + i, 10);
        } else if (code[i] >= FORTH_TOK_PFX_USER0 && code[i] <= FORTH_TOK_PFX_USER7 &&
                   n >= i + 2) {
            uint16_t tok = (uint16_t)(((uint16_t)(code[i] - FORTH_TOK_PFX_USER0) << 8) |
                                      code[i + 1]);
            int in_image = (user_base != 0xFFFF && tok >= user_base &&
                            (uint16_t)(tok - user_base) < nuser);
            if (!in_image) {
                char wname[32];
                const char *mod = fbc_mod_path(tok);
                if (mod && fbc_name_for_token(vm, tok, wname, sizeof wname) == 0) {
                    fbc_import_add(tok, mod, wname);
                }
            }
        }
        i = n;
        (void)is_exit;
    }
}

static int fbc_word_by_token(const FbcWord *words, int n, uint16_t tok) {
    int i;
    for (i = 0; i < n; i++) {
        if (words[i].is_user && words[i].token == tok) return i;
    }
    return -1;
}

/* Encode one body into s_fbc_scratch. An atom index below 256 uses the 8-bit
 * opcode. A larger index uses the 16-bit opcode. A user call becomes FAR only
 * when the callee lives in another list window. */
static int fbc_encode_body(const FbcWord *words, int nwords, int self, int *used_far, uint16_t *nenc) {
    const uint8_t *raw;
    uint16_t raw_len;
    size_t i = 0;
    size_t o = 0;
    if (!words || !used_far || !nenc || self < 0 || self >= nwords) return -1;
    *used_far = 0;
    raw = words[self].body;
    raw_len = words[self].raw_len;
    if (!raw || raw_len == 0) return -1;
    if (raw_len > sizeof s_fbc_scratch) {
        *nenc = raw_len;
        return 0;
    }
    while (i < raw_len) {
        int is_exit = 0;
        size_t n = forth_fcode_step(raw, raw_len, i, &is_exit);
        int atom = -1;
        size_t k;
        (void)is_exit;
        if (n == 0 || n <= i || n > raw_len) return -1;
        if (raw[i] == FORTH_TOK_BLIT && n == i + 5) atom = fbc_lit_atom(raw + i, 5);
        else if (raw[i] == FORTH_TOK_PFX_VENDOR && n == i + 10 &&
                 raw[i + 1] == FORTH_VEND_LIT64) atom = fbc_lit_atom(raw + i, 10);
        if (atom >= 0 && atom <= 65534) {
            if (atom <= 255) {
                if (o + 3 > sizeof s_fbc_scratch) return -1;
                s_fbc_scratch[o++] = FORTH_TOK_PFX_VENDOR;
                s_fbc_scratch[o++] = (uint8_t)FORTH_VEND_ATOM8;
                s_fbc_scratch[o++] = (uint8_t)atom;
            } else {
                if (o + 4 > sizeof s_fbc_scratch) return -1;
                s_fbc_scratch[o++] = FORTH_TOK_PFX_VENDOR;
                s_fbc_scratch[o++] = (uint8_t)FORTH_VEND_ATOM16;
                s_fbc_scratch[o++] = (uint8_t)((atom >> 8) & 0xFF);
                s_fbc_scratch[o++] = (uint8_t)(atom & 0xFF);
            }
        } else if (raw[i] >= FORTH_TOK_PFX_USER0 && raw[i] <= FORTH_TOK_PFX_USER7 && n >= i + 2) {
            uint16_t tok = (uint16_t)(((uint16_t)(raw[i] - FORTH_TOK_PFX_USER0) << 8) | raw[i + 1]);
            int target = fbc_word_by_token(words, nwords, tok);
            if (target >= 0 && words[target].list_seg != words[self].list_seg) {
                uint8_t seg = (uint8_t)((words[target].list_seg << 2) | FORTH_FBC_SEC_LIST);
                if (o + 5 > sizeof s_fbc_scratch) return -1;
                s_fbc_scratch[o++] = FORTH_TOK_PFX_VENDOR;
                s_fbc_scratch[o++] = (uint8_t)FORTH_VEND_FAR;
                s_fbc_scratch[o++] = seg;
                s_fbc_scratch[o++] = (uint8_t)(words[target].list_off >> 8);
                s_fbc_scratch[o++] = (uint8_t)(words[target].list_off & 0xFF);
                *used_far = 1;
            } else {
                k = n - i;
                if (o + k > sizeof s_fbc_scratch) return -1;
                rt_memcpy_scalar(s_fbc_scratch + o, raw + i, k);
                o += k;
            }
        } else {
            k = n - i;
            if (o + k > sizeof s_fbc_scratch) return -1;
            rt_memcpy_scalar(s_fbc_scratch + o, raw + i, k);
            o += k;
        }
        i = n;
    }
    if (o == 0 || o > 65535u) return -1;
    *nenc = (uint16_t)o;
    return 0;
}

/* Lengths are measured from one snapshot of list_seg, then every word is placed.
 * The next pass sees the new windows. Eight passes is the cap. */
static int fbc_place(FbcWord *words, int n, uint32_t *list_len) {
    int iter;
    int i;
    if (list_len) *list_len = 0;
    for (iter = 0; iter < 8; iter++) {
        uint16_t lens[FORTH_FBC_MAX_WORDS];
        uint8_t fars[FORTH_FBC_MAX_WORDS];
        int changed = 0;
        uint32_t cursor = 0;
        for (i = 0; i < n; i++) {
            int used = 0;
            uint16_t nenc = 0;
            lens[i] = 0;
            fars[i] = 0;
            if (!words[i].is_user) continue;
            if (fbc_encode_body(words, n, i, &used, &nenc) != 0) return -1;
            if (nenc == 0) return -1;
            if (words[i].raw_len > sizeof s_fbc_scratch) {
                lens[i] = words[i].raw_len;
                fars[i] = 0;
            } else if (used || nenc < words[i].raw_len) {
                lens[i] = nenc;
                fars[i] = (uint8_t)(used ? 1 : 0);
            } else {
                lens[i] = words[i].raw_len;
                fars[i] = 0;
            }
        }
        for (i = 0; i < n; i++) {
            uint32_t mask;
            uint32_t room;
            uint32_t win;
            if (!words[i].is_user) continue;
            mask = FORTH_FBC_NEAR_WIN - 1u;
            room = FORTH_FBC_NEAR_WIN - (cursor & mask);
            if ((uint32_t)lens[i] > room) cursor = (cursor + mask) & ~mask;
            win = cursor >> 16;
            if (win > 63u) return -1;
            if (words[i].list_seg != (uint8_t)win ||
                words[i].list_off != (uint16_t)(cursor & 0xFFFFu) ||
                words[i].comp_len != lens[i] ||
                words[i].used_far != fars[i]) {
                changed = 1;
            }
            words[i].list_seg = (uint8_t)win;
            words[i].list_off = (uint16_t)(cursor & 0xFFFFu);
            words[i].comp_len = lens[i];
            words[i].used_far = fars[i];
            if (cursor + lens[i] < cursor) return -1;
            cursor += lens[i];
        }
        if (list_len) *list_len = cursor;
        if (!changed) return 0;
    }
    return -1;
}

int forth_fbc_save(const ForthVM *vm, const ForthVMMark *since,
                   uint8_t *dst, size_t cap, size_t *out_len,
                   const char *boot, size_t boot_len) {
    FbcWord words[FORTH_FBC_MAX_WORDS];
    forth_cell_t cur;
    forth_cell_t floor;
    int n = 0;
    int i;
    int emitted;
    int entry_index;
    uint32_t lead;
    uint16_t user_base;
    uint16_t seq;
    size_t o;

    if (out_len) *out_len = 0;
    if (!vm || !vm->arena || !since || !dst) return -1;
    floor = since->here;
    cur = vm->latest;
    while (cur >= floor && cur > 0 &&
           (uint32_t)cur + (uint32_t)sizeof(forth_cell_t) < vm->arena_cap) {
        forth_cell_t link;
        forth_cell_t p;
        uint8_t flen;
        uint8_t wlen;
        uint8_t b0;
        FbcWord *w;

        rt_memcpy_scalar(&link, &vm->arena[cur], sizeof link);
        p = cur + (forth_cell_t)sizeof(forth_cell_t);
        flen = vm->arena[p++];
        wlen = (uint8_t)(flen & FORTH_LEN_MASK);
        if ((uint32_t)p + wlen >= vm->arena_cap) return -1;
        if (n >= FORTH_FBC_MAX_WORDS) return -1;
        w = &words[n];
        w->header = cur;
        w->namelen = wlen;
        w->is_user = 0;
        w->pfa = 0;
        w->tail = 0;
        w->raw_len = 0;
        w->body = NULL;
        w->token = 0xFFFF;
        w->name_atom = -1;
        w->list_seg = 0;
        w->used_far = 0;
        w->list_off = 0;
        w->comp_len = 0;
        if (wlen > 0 && wlen <= 31) {
            rt_memcpy_scalar(w->name, &vm->arena[p], wlen);
            w->name[wlen] = '\0';
        } else {
            w->name[0] = '\0';
            w->namelen = 0;
        }
        p += wlen;
        p = align_cell(p);
        if ((uint32_t)p >= vm->arena_cap) return -1;
        b0 = vm->arena[p];
        if (!(flen & FORTH_FLAG_SMUDGE) && w->namelen > 0) {
            if ((flen & FORTH_FLAG_TWO_BYTE) &&
                b0 >= FORTH_TOK_PFX_USER0 && b0 <= FORTH_TOK_PFX_USER7 &&
                (uint32_t)p + 2 <= vm->arena_cap) {
                w->is_user = 1;
                w->pfa = p + 2;
            } else if (!(flen & FORTH_FLAG_TWO_BYTE) && b0 == FORTH_TOK_END &&
                       (uint32_t)p + 1 <= vm->arena_cap) {
                w->is_user = 1;
                w->pfa = p + 1;
            }
        }
        n++;
        cur = link;
    }

    for (i = 1; i < n; i++) {
        FbcWord key = words[i];
        int j = i;
        while (j > 0 && words[j - 1].header > key.header) {
            words[j] = words[j - 1];
            j--;
        }
        words[j] = key;
    }

    emitted = 0;
    entry_index = -1;
    lead = 0;
    user_base = 0xFFFF;
    seq = 0;
    for (i = 0; i < n; i++) {
        uint16_t tok = 0xFFFF;
        if (!words[i].is_user) continue;
        if (words[i].pfa >= 2) {
            uint8_t b0 = vm->arena[words[i].pfa - 2];
            uint8_t b1 = vm->arena[words[i].pfa - 1];
            if (b0 >= FORTH_TOK_PFX_USER0 && b0 <= FORTH_TOK_PFX_USER7) {
                tok = (uint16_t)(((uint16_t)(b0 - FORTH_TOK_PFX_USER0) << 8) | b1);
            }
        }
        words[i].token = tok;
        if (emitted == 0) {
            if (words[i].header < floor) return -1;
            if (tok == 0xFFFF) return -1;
            lead = (uint32_t)(words[i].header - floor);
            user_base = tok;
        } else if (user_base == 0xFFFF ||
                   (uint32_t)user_base + (uint32_t)seq > 0xFFFFu ||
                   tok != (uint16_t)((uint32_t)user_base + (uint32_t)seq)) {
            return -1;
        }
        seq++;
        entry_index = emitted;
        emitted++;
    }
    if (boot_len > 0 && !boot) return -1;
    if (boot_len > 65535) return -1;

    for (i = 0; i < n; i++) {
        forth_cell_t end;
        size_t blen;
        int j;
        if (!words[i].is_user) continue;
        end = vm->here;
        for (j = 0; j < n; j++) {
            if (words[j].is_user && words[j].header > words[i].pfa &&
                words[j].header < end) {
                end = words[j].header;
            }
        }
        if (end < words[i].pfa) return -1;
        if ((uint32_t)end > vm->arena_cap) return -1;
        blen = fbc_body_len(&vm->arena[words[i].pfa], (size_t)(end - words[i].pfa));
        if (blen == 0 || blen > 65535) return -1;
        if ((forth_cell_t)blen > end - words[i].pfa) return -1;
        words[i].raw_len = (uint16_t)blen;
        words[i].body = &vm->arena[words[i].pfa];
        words[i].tail = (uint32_t)(end - words[i].pfa - (forth_cell_t)blen);
    }

    fbc_pool_reset();
    for (i = 0; i < n; i++) {
        int ai;
        if (!words[i].is_user || words[i].namelen == 0) continue;
        ai = fbc_atom_intern(1, words[i].name, words[i].namelen);
        if (ai < 0) return -1;
        words[i].name_atom = ai;
    }
    for (i = 0; i < n; i++) {
        if (!words[i].is_user || !words[i].body) continue;
        fbc_scan_body(vm, words[i].body, words[i].raw_len, user_base, (uint16_t)emitted);
    }
    fbc_commit_lits();
    {
        uint32_t list_len = 0;
        uint32_t head_len;
        uint32_t data_len;
        uint32_t code_len;
        uint32_t sec_off[4];
        uint32_t sec_len[4];
        uint32_t file_len;
        int sec;
        if (fbc_place(words, n, &list_len) != 0) return -1;
        /* Exports, then the import records, still in .head and before .list. */
        head_len = (uint32_t)emitted * FORTH_FBC_HEAD_REC + (uint32_t)s_nimports * 6u;
        data_len = (uint32_t)s_atom_used;
        code_len = (uint32_t)boot_len;
        sec_off[0] = FORTH_FBC_HDR + FORTH_FBC_DIR;
        sec_len[0] = head_len;
        sec_off[1] = sec_off[0] + sec_len[0];
        sec_len[1] = list_len;
        sec_off[2] = sec_off[1] + sec_len[1];
        sec_len[2] = data_len;
        sec_off[3] = sec_off[2] + sec_len[2];
        sec_len[3] = code_len;
        file_len = sec_off[3] + sec_len[3];
        if (file_len < sec_off[3] || file_len > cap) return -1;
        if (cap < FORTH_FBC_HDR + FORTH_FBC_DIR) return -1;
        dst[0] = 'F';
        dst[1] = 'B';
        dst[2] = 'C';
        dst[3] = '1';
        dst[4] = FORTH_FBC_VERSION;
        dst[5] = (uint8_t)FORTH_CELL_SIZE;
        fbc_put_u16(dst + 6, (uint16_t)emitted);
        fbc_put_u16(dst + 8, entry_index < 0 ? 0xFFFF : (uint16_t)entry_index);
        fbc_put_u16(dst + 10, (uint16_t)boot_len);
        fbc_put_u32(dst + 12, lead);
        fbc_put_u16(dst + 16, user_base);
        fbc_put_u16(dst + 18, s_natoms);
        fbc_put_u16(dst + 20, s_nimports);
        for (sec = 0; sec < 4; sec++) {
            fbc_put_u32(dst + FORTH_FBC_HDR + sec * 8, sec_off[sec]);
            fbc_put_u32(dst + FORTH_FBC_HDR + sec * 8 + 4, sec_len[sec]);
        }
        o = sec_off[FORTH_FBC_SEC_HEAD];
        for (i = 0; i < n; i++) {
            if (!words[i].is_user || !words[i].body) continue;
            if (words[i].name_atom < 0 || words[i].name_atom > 65534) return -1;
            if (o + FORTH_FBC_HEAD_REC > cap) return -1;
            fbc_put_u16(dst + o, (uint16_t)words[i].name_atom);
            dst[o + 2] = words[i].list_seg;
            fbc_put_u16(dst + o + 3, words[i].list_off);
            fbc_put_u16(dst + o + 5, words[i].comp_len);
            fbc_put_u16(dst + o + 7, words[i].raw_len);
            fbc_put_u32(dst + o + 9, words[i].tail);
            o += FORTH_FBC_HEAD_REC;
        }
        for (i = 0; i < (int)s_nimports; i++) {
            if (o + 6 > sec_off[FORTH_FBC_SEC_HEAD] + head_len) return -1;
            fbc_put_u16(dst + o, s_imp_tok[i]);
            o += 2;
            fbc_put_u16(dst + o, s_imp_mod[i]);
            o += 2;
            fbc_put_u16(dst + o, s_imp_name[i]);
            o += 2;
        }
        if (list_len > 0) rt_memset_scalar(dst + sec_off[FORTH_FBC_SEC_LIST], 0, list_len);
        for (i = 0; i < n; i++) {
            const uint8_t *srcb;
            uint16_t ncopy;
            size_t dest;
            if (!words[i].is_user || !words[i].body) continue;
            if (words[i].raw_len > sizeof s_fbc_scratch) {
                srcb = words[i].body;
                ncopy = words[i].raw_len;
            } else {
                int used = 0;
                uint16_t nenc = 0;
                if (fbc_encode_body(words, n, i, &used, &nenc) != 0) return -1;
                if (used || nenc < words[i].raw_len) {
                    srcb = s_fbc_scratch;
                    ncopy = nenc;
                } else {
                    srcb = words[i].body;
                    ncopy = words[i].raw_len;
                }
            }
            if (ncopy != words[i].comp_len || ncopy == 0) return -1;
            dest = (size_t)sec_off[FORTH_FBC_SEC_LIST] +
                   ((size_t)words[i].list_seg << 16) + words[i].list_off;
            if (dest + ncopy > sec_off[FORTH_FBC_SEC_LIST] + list_len) return -1;
            rt_memcpy_scalar(dst + dest, srcb, ncopy);
        }
        o = sec_off[FORTH_FBC_SEC_DATA];
        if (s_atom_used > 0) {
            rt_memcpy_scalar(dst + o, s_atom_bytes, s_atom_used);
            o += s_atom_used;
        }
        if (boot_len > 0) rt_memcpy_scalar(dst + sec_off[FORTH_FBC_SEC_CODE], boot, boot_len);
        if (out_len) *out_len = file_len;
    }
    return 0;
}

typedef struct {
    uint16_t token;
    uint16_t mod_atom;
    uint16_t name_atom;
} FbcImport;

/* One .head export. The name lives in the atom table. token is user_base
 * plus the word index. tail is the zero-filled gap after the raw body. */
typedef struct {
    uint16_t name_atom;
    uint16_t token;
    uint8_t list_seg;
    uint16_t list_off;
    uint16_t comp_len;
    uint16_t raw_len;
    uint32_t tail;
} FbcHead;

typedef struct {
    const uint8_t *src;
    size_t len;
    size_t o;
    uint8_t version;
    uint16_t nwords;
    uint16_t entry_index;
    uint16_t boot_len;
    uint32_t lead;
    uint16_t user_base;
    uint16_t natoms;
    uint16_t nimports;
    uint16_t index;
    size_t atom_at;
    size_t atom_end;
    uint32_t sec_off[FORTH_FBC_SEC_N];
    uint32_t sec_len[FORTH_FBC_SEC_N];
    FbcHead heads[FORTH_FBC_MAX_WORDS];
    FbcImport imports[FBC_IMPORT_VIEW];
} FbcCur;

/* Scan the packed atom table. The cursor does not keep 65535 atom slots. */
static int fbc_cur_atom(const FbcCur *c, unsigned index, uint8_t *tag, uint8_t *alen,
                        const uint8_t **bytes) {
    size_t o;
    unsigned i = 0;
    if (!c || !c->src || c->atom_at > c->atom_end) return -1;
    o = c->atom_at;
    while (o + 2 <= c->atom_end) {
        uint8_t t = c->src[o];
        uint8_t n = c->src[o + 1];
        size_t rec = o + 2u + (size_t)n;
        if ((t != 1 && t != 2) || n == 0 || rec > c->atom_end) return -1;
        if (i == index) {
            if (tag) *tag = t;
            if (alen) *alen = n;
            if (bytes) *bytes = c->src + o + 2;
            return 0;
        }
        o = rec;
        i++;
        if (i > 65535u) return -1;
    }
    return -1;
}

static int fbc_walk_atoms(FbcCur *c, size_t o, size_t end, size_t *out_o) {
    uint16_t i;
    size_t start = o;
    if (!c || o > end || end > c->len) return -1;
    for (i = 0; i < c->natoms; i++) {
        uint8_t tag;
        uint8_t alen;
        if (o + 2 > end) return -1;
        tag = c->src[o];
        alen = c->src[o + 1];
        if ((tag != 1 && tag != 2) || alen == 0 || o + 2u + (size_t)alen > end) return -1;
        o += 2u + (size_t)alen;
    }
    if (o - start > FORTH_FBC_ATOM_SPACE) return -1;
    c->atom_at = start;
    c->atom_end = o;
    if (out_o) *out_o = o;
    return 0;
}

static int fbc_read_imports(FbcCur *c, size_t o, size_t end) {
    uint16_t i;
    if (!c || c->nimports > FBC_IMPORT_VIEW) return -1;
    for (i = 0; i < c->nimports; i++) {
        uint16_t ma;
        uint16_t na;
        uint8_t tag;
        if (o + 6 > end) return -1;
        c->imports[i].token = fbc_get_u16(c->src + o);
        o += 2;
        ma = fbc_get_u16(c->src + o);
        o += 2;
        na = fbc_get_u16(c->src + o);
        o += 2;
        if (ma >= c->natoms || na >= c->natoms) return -1;
        if (fbc_cur_atom(c, ma, &tag, NULL, NULL) != 0 || tag != 1) return -1;
        if (fbc_cur_atom(c, na, &tag, NULL, NULL) != 0 || tag != 1) return -1;
        c->imports[i].mod_atom = ma;
        c->imports[i].name_atom = na;
    }
    c->o = o;
    return 0;
}

static int fbc_read_hdr(FbcCur *c, const uint8_t *src, size_t len) {
    unsigned s;
    if (!c || !src || len < FORTH_FBC_HDR) return -1;
    if (src[0] != 'F' || src[1] != 'B' || src[2] != 'C' || src[3] != '1') return -1;
    if (src[5] != (uint8_t)FORTH_CELL_SIZE) return -1;
    c->src = src;
    c->len = len;
    c->version = src[4];
    c->nwords = fbc_get_u16(src + 6);
    c->entry_index = fbc_get_u16(src + 8);
    c->boot_len = fbc_get_u16(src + 10);
    c->lead = fbc_get_u32(src + 12);
    c->user_base = fbc_get_u16(src + 16);
    c->natoms = fbc_get_u16(src + 18);
    c->nimports = fbc_get_u16(src + 20);
    c->index = 0;
    c->o = FORTH_FBC_HDR;
    c->atom_at = 0;
    c->atom_end = 0;
    for (s = 0; s < FORTH_FBC_SEC_N; s++) {
        c->sec_off[s] = 0;
        c->sec_len[s] = 0;
    }
    if (c->nwords > FORTH_FBC_MAX_WORDS) return -1;
    if (c->nimports > FBC_IMPORT_VIEW) return -1;
    return 0;
}

static int fbc_open_image(FbcCur *c) {
    uint32_t cursor;
    uint16_t s;
    uint16_t i;
    size_t o;
    size_t data_end;
    if (!c || c->len < FORTH_FBC_HDR + FORTH_FBC_DIR) return -1;
    cursor = FORTH_FBC_HDR + FORTH_FBC_DIR;
    for (s = 0; s < FORTH_FBC_SEC_N; s++) {
        size_t d = FORTH_FBC_HDR + (size_t)s * 8u;
        c->sec_off[s] = fbc_get_u32(c->src + d);
        c->sec_len[s] = fbc_get_u32(c->src + d + 4);
        if (c->sec_off[s] != cursor) return -1;
        if (c->sec_len[s] > c->len || c->sec_off[s] > c->len - c->sec_len[s]) return -1;
        cursor += c->sec_len[s];
    }
    if ((size_t)cursor != c->len) return -1;
    if (c->sec_len[FORTH_FBC_SEC_CODE] != c->boot_len) return -1;
    if (c->sec_len[FORTH_FBC_SEC_HEAD] !=
        (uint32_t)c->nwords * FORTH_FBC_HEAD_REC + (uint32_t)c->nimports * 6u) return -1;
    o = c->sec_off[FORTH_FBC_SEC_DATA];
    data_end = o + c->sec_len[FORTH_FBC_SEC_DATA];
    if (fbc_walk_atoms(c, o, data_end, &o) != 0) return -1;
    if (o != data_end) return -1;
    if (c->nwords > 0) {
        uint32_t last = (uint32_t)c->user_base + (uint32_t)c->nwords - 1u;
        if (c->user_base == 0xFFFF || last > 0xFFFFu) return -1;
    }
    o = (size_t)c->sec_off[FORTH_FBC_SEC_HEAD] + (size_t)c->nwords * FORTH_FBC_HEAD_REC;
    if (fbc_read_imports(c, o, (size_t)c->sec_off[FORTH_FBC_SEC_HEAD] +
                         c->sec_len[FORTH_FBC_SEC_HEAD]) != 0) return -1;
    if (c->o != (size_t)c->sec_off[FORTH_FBC_SEC_HEAD] + c->sec_len[FORTH_FBC_SEC_HEAD]) return -1;
    for (i = 0; i < c->nwords; i++) {
        size_t p = c->sec_off[FORTH_FBC_SEC_HEAD] + (size_t)i * FORTH_FBC_HEAD_REC;
        uint8_t tag;
        uint32_t rel;
        FbcHead *h = &c->heads[i];
        h->name_atom = fbc_get_u16(c->src + p);
        h->list_seg = c->src[p + 2];
        h->list_off = fbc_get_u16(c->src + p + 3);
        h->comp_len = fbc_get_u16(c->src + p + 5);
        h->raw_len = fbc_get_u16(c->src + p + 7);
        h->tail = fbc_get_u32(c->src + p + 9);
        h->token = (uint16_t)(c->user_base + i);
        if (h->name_atom >= c->natoms) return -1;
        if (fbc_cur_atom(c, h->name_atom, &tag, NULL, NULL) != 0 || tag != 1) return -1;
        if (h->comp_len == 0 || h->raw_len == 0) return -1;
        rel = ((uint32_t)h->list_seg << 16) + (uint32_t)h->list_off;
        if ((uint32_t)h->comp_len > c->sec_len[FORTH_FBC_SEC_LIST] ||
            rel > c->sec_len[FORTH_FBC_SEC_LIST] - (uint32_t)h->comp_len) return -1;
    }
    c->o = c->sec_off[FORTH_FBC_SEC_CODE];
    return 0;
}

static int fbc_open(FbcCur *c, const uint8_t *src, size_t len) {
    if (fbc_read_hdr(c, src, len) != 0) return -1;
    if (c->version != FORTH_FBC_VERSION) return -1;
    return fbc_open_image(c);
}

/* Names come from a tag-1 atom. The body sits in .list. */
static int fbc_next_word(FbcCur *c, char *name, size_t name_cap,
                     const uint8_t **body, uint16_t *comp_len, uint16_t *raw_len,
                     uint32_t *tail) {
    const FbcHead *h;
    uint8_t tag;
    uint8_t alen;
    const uint8_t *bytes;
    uint32_t rel;
    size_t body_at;
    if (!c || c->index >= c->nwords) return -1;
    h = &c->heads[c->index];
    if (fbc_cur_atom(c, h->name_atom, &tag, &alen, &bytes) != 0 || tag != 1) return -1;
    if (alen < 1 || alen > 31) return -1;
    if (name && name_cap > 0) {
        size_t copy = alen;
        if (copy >= name_cap) copy = name_cap - 1;
        rt_memcpy_scalar(name, bytes, copy);
        name[copy] = '\0';
    }
    rel = ((uint32_t)h->list_seg << 16) + (uint32_t)h->list_off;
    body_at = (size_t)c->sec_off[FORTH_FBC_SEC_LIST] + (size_t)rel;
    if (body_at + h->comp_len > c->len) return -1;
    if (body) *body = c->src + body_at;
    if (comp_len) *comp_len = h->comp_len;
    if (raw_len) *raw_len = h->raw_len;
    if (tail) *tail = h->tail;
    c->index++;
    return 0;
}

/* Next colon word. comp_len is the stored body. raw_len is the expanded body.
 * tail is the zero-filled gap after the raw body, not stored bytes. */
static int fbc_next(FbcCur *c, char *name, size_t name_cap,
                    const uint8_t **body, uint16_t *comp_len, uint16_t *raw_len,
                    uint32_t *tail) {
    if (!c || c->version != FORTH_FBC_VERSION) return -1;
    return fbc_next_word(c, name, name_cap, body, comp_len, raw_len, tail);
}

static int fbc_expand_atom(const FbcCur *c, unsigned ai, uint8_t *dst, size_t cap, size_t *o) {
    uint8_t tag;
    uint8_t alen;
    const uint8_t *bytes;
    if (!c || !dst || !o || ai >= c->natoms) return -1;
    if (fbc_cur_atom(c, ai, &tag, &alen, &bytes) != 0) return -1;
    if (tag != 2 || alen == 0 || *o + alen > cap) return -1;
    rt_memcpy_scalar(dst + *o, bytes, alen);
    *o += alen;
    return 0;
}

/* FAR in a body is a LIST call. The replacement is the callee's 2-byte token. */
static int fbc_far_token(const FbcCur *c, uint8_t segb, uint16_t off, uint16_t *tok) {
    uint8_t sec;
    uint8_t win;
    uint16_t i;
    if (!c || c->version != FORTH_FBC_VERSION) return -1;
    sec = (uint8_t)(segb & 3u);
    win = (uint8_t)(segb >> 2);
    if (sec != FORTH_FBC_SEC_LIST) return -1;
    for (i = 0; i < c->nwords; i++) {
        if (c->heads[i].list_seg == win && c->heads[i].list_off == off) {
            if (tok) *tok = c->heads[i].token;
            return 0;
        }
    }
    return -1;
}

static int fbc_expand(const FbcCur *c, const uint8_t *comp, uint16_t comp_len,
                      uint8_t *dst, size_t cap, size_t *out_n) {
    size_t i = 0;
    size_t o = 0;
    if (!c || !comp || !dst || !out_n) return -1;
    while (i < comp_len) {
        if (comp[i] == FORTH_TOK_PFX_VENDOR && i + 2 <= comp_len) {
            uint8_t sub = comp[i + 1];
            if (sub == FORTH_VEND_LATOM) {
                if (i + 3 > comp_len) return -1;
                if (fbc_expand_atom(c, comp[i + 2], dst, cap, &o) != 0) return -1;
                i += 3;
                continue;
            }
            if (sub == FORTH_VEND_ATOM16) {
                unsigned ai;
                if (i + 4 > comp_len) return -1;
                ai = ((unsigned)comp[i + 2] << 8) | (unsigned)comp[i + 3];
                if (fbc_expand_atom(c, ai, dst, cap, &o) != 0) return -1;
                i += 4;
                continue;
            }
            if (sub == FORTH_VEND_FAR) {
                uint16_t off;
                uint16_t tok;
                uint8_t b0;
                if (i + 5 > comp_len) return -1;
                off = (uint16_t)(((uint16_t)comp[i + 3] << 8) | comp[i + 4]);
                if (fbc_far_token(c, comp[i + 2], off, &tok) != 0) return -1;
                b0 = (uint8_t)(FORTH_TOK_PFX_USER0 + (tok >> 8));
                if (b0 > FORTH_TOK_PFX_USER7 || o + 2 > cap) return -1;
                dst[o++] = b0;
                dst[o++] = (uint8_t)(tok & 0xFF);
                i += 5;
                continue;
            }
        }
        {
            int is_exit = 0;
            size_t n = forth_fcode_step(comp, comp_len, i, &is_exit);
            size_t k;
            if (n == 0 || n <= i) return -1;
            k = n - i;
            if (o + k > cap) return -1;
            rt_memcpy_scalar(dst + o, comp + i, k);
            o += k;
            i = n;
            (void)is_exit;
        }
    }
    *out_n = o;
    return 0;
}

/* Equal lengths still expand when a far or an atom opcode is present.
 * Those opcodes can cancel, so the stored bytes are not the raw body. */
static int fbc_body_has_ref(const uint8_t *comp, uint16_t comp_len) {
    size_t i = 0;
    if (!comp) return 1;
    while (i < comp_len) {
        int is_exit = 0;
        size_t n;
        if (comp[i] == FORTH_TOK_PFX_VENDOR && i + 1 < comp_len) {
            uint8_t sub = comp[i + 1];
            if (sub == FORTH_VEND_LATOM || sub == FORTH_VEND_ATOM16 ||
                sub == FORTH_VEND_FAR) return 1;
        }
        n = forth_fcode_step(comp, comp_len, i, &is_exit);
        if (n == 0 || n <= i) return 1;
        i = n;
        (void)is_exit;
    }
    return 0;
}

static int fbc_materialize(const FbcCur *c, const uint8_t *comp, uint16_t comp_len,
                           uint16_t raw_len, const uint8_t **out, uint16_t *out_len) {
    size_t n = 0;
    if (!out || !out_len) return -1;
    if (!comp || comp_len == 0 || raw_len == 0) return -1;
    if (comp_len == raw_len && !fbc_body_has_ref(comp, comp_len)) {
        *out = comp;
        *out_len = raw_len;
        return 0;
    }
    if (fbc_expand(c, comp, comp_len, s_fbc_scratch, sizeof s_fbc_scratch, &n) != 0) return -1;
    if (n != (size_t)raw_len) return -1;
    *out = s_fbc_scratch;
    *out_len = raw_len;
    return 0;
}

static int fbc_finish(FbcCur *c, const uint8_t **boot) {
    if (!c || c->version != FORTH_FBC_VERSION || c->index != c->nwords) return -1;
    if (c->sec_off[FORTH_FBC_SEC_CODE] + c->sec_len[FORTH_FBC_SEC_CODE] != c->len) return -1;
    if (c->sec_len[FORTH_FBC_SEC_CODE] != c->boot_len) return -1;
    if (boot) *boot = (c->boot_len > 0) ? c->src + c->sec_off[FORTH_FBC_SEC_CODE] : NULL;
    return 0;
}

static void fbc_clear_gap(ForthVM *vm, forth_cell_t at, uint32_t n) {
    if (!vm || n == 0) return;
    if ((uint32_t)at > vm->arena_cap || n > vm->arena_cap - (uint32_t)at) return;
    rt_memset_scalar(&vm->arena[at], 0, n);
    if (vm->ram && vm->ram != vm->arena &&
        (uint32_t)at <= vm->ram_cap && n <= vm->ram_cap - (uint32_t)at) {
        rt_memset_scalar(&vm->ram[at], 0, n);
    }
}

int forth_fbc_load(ForthVM *vm, const uint8_t *src, size_t len,
                   char *entry, size_t entry_cap) {
    FbcCur cur;
    const uint8_t *boot;

    if (entry && entry_cap > 0) entry[0] = '\0';
    if (!vm || !vm->arena) return -1;
    if (fbc_open(&cur, src, len) != 0) return -1;
    if ((uint32_t)vm->here > vm->arena_cap ||
        cur.lead > vm->arena_cap - (uint32_t)vm->here) return -1;
    fbc_clear_gap(vm, vm->here, cur.lead);
    vm->here += (forth_cell_t)cur.lead;

    while (cur.index < cur.nwords) {
        char name[32];
        const uint8_t *body;
        const uint8_t *rawb;
        uint16_t comp;
        uint16_t raw;
        uint16_t rawn;
        uint32_t tail;
        uint16_t word_index;
        forth_cell_t pfa;

        word_index = cur.index;
        rawb = NULL;
        rawn = 0;
        if (fbc_next(&cur, name, sizeof name, &body, &comp, &raw, &tail) != 0) return -1;
        if (fbc_materialize(&cur, body, comp, raw, &rawb, &rawn) != 0) return -1;
        vm->last_error = 0;
        dict_create_user(vm, name, 0);
        if (vm->last_error != 0) return -1;
        pfa = vm->here;
        if ((uint32_t)pfa > vm->arena_cap ||
            (uint32_t)rawn > vm->arena_cap - (uint32_t)pfa) return -1;
        if (tail > vm->arena_cap - ((uint32_t)pfa + rawn)) return -1;
        rt_memcpy_scalar(&vm->arena[pfa], rawb, rawn);
        fbc_clear_gap(vm, pfa + (forth_cell_t)rawn, tail);
        vm->here = pfa + (forth_cell_t)rawn + (forth_cell_t)tail;
        if (entry && entry_cap > 0 && word_index == cur.entry_index) {
            rt_strscpy(entry, name, entry_cap);
        }
    }
    if (fbc_finish(&cur, &boot) != 0) return -1;
    (void)boot;
    return 0;
}

int forth_fbc_prelude(const uint8_t *src, size_t len, char *dst, size_t cap) {
    FbcCur cur;
    const uint8_t *boot = NULL;
    char name[32];

    if (!dst || cap == 0) return -1;
    dst[0] = '\0';
    if (fbc_open(&cur, src, len) != 0) return -1;
    while (cur.index < cur.nwords) {
        if (fbc_next(&cur, name, sizeof name, NULL, NULL, NULL, NULL) != 0) return -1;
    }
    if (fbc_finish(&cur, &boot) != 0) return -1;
    if ((size_t)cur.boot_len + 1 > cap) return -1;
    if (cur.boot_len > 0 && boot) rt_memcpy_scalar(dst, boot, cur.boot_len);
    dst[cur.boot_len] = '\0';
    return 0;
}

static int forth_src_ext_len(const char *path) {
    size_t n;
    if (!path) return 0;
    n = strlen(path);
    if (n > 6 && strcmp(path + n - 6, ".fcode") == 0) return 6;
    if (n > 4 && strcmp(path + n - 4, ".fth") == 0) return 4;
    if (n > 4 && strcmp(path + n - 4, ".bsf") == 0) return 4;
    if (n > 4 && strcmp(path + n - 4, ".brf") == 0) return 4;
    if (n > 4 && strcmp(path + n - 4, ".bmf") == 0) return 4;
    if (n > 3 && strcmp(path + n - 3, ".ps") == 0) return 3;
    return 0;
}

static int forth_fbc_sibling(const char *src, int ext_len, char *dst, size_t cap) {
    size_t n;
    size_t keep;
    if (!src || !dst || cap < 6 || ext_len <= 0) return -1;
    n = strlen(src);
    if (n < (size_t)ext_len || n - (size_t)ext_len + 4 >= cap) return -1;
    keep = n - (size_t)ext_len;
    memcpy(dst, src, keep);
    dst[keep] = '.';
    dst[keep + 1] = 'f';
    dst[keep + 2] = 'b';
    dst[keep + 3] = 'c';
    dst[keep + 4] = '\0';
    return 0;
}

static int forth_fbc_host_write(const char *path, const uint8_t *img, size_t n) {
    FILE *f;
    size_t wr;
    if (!path || path[0] == '\0' || !img || n == 0) return 0;
    f = fopen(path, "wb");
    if (!f) return 0;
    wr = fwrite(img, 1, n, f);
    if (fclose(f) != 0) return 0;
    return wr == n;
}

/* Hosted desktop also mirrors the image next to the asset the volume was packed from.
 * A host-relative sibling (assets/forth/mars.fbc) is written in place and left there. */
static int forth_fbc_host_mirror(const char *sib, const uint8_t *img, size_t n) {
#if BTRON_HOSTED
    const char *rel;
    char forth_rel[256];
    char path[4][300];
    int i;
    if (!sib || !img || n == 0) return 0;
    if (sib[0] != '/' && forth_fbc_host_write(sib, img, n)) return 1;
    /* A host path such as /tmp/demo.fbc is the file itself. /SYS stays on the volume map. */
    if (sib[0] == '/' && strncmp(sib, "/SYS/", 5) != 0 &&
        strncmp(sib, "/sys/", 5) != 0 &&
        forth_fbc_host_write(sib, img, n)) return 1;
    rel = sib;
    if (strncmp(sib, "/SYS/", 5) == 0) rel = sib + 5;
    else if (sib[0] == '/') rel = sib + 1;
    if (strncmp(rel, "synth/", 6) != 0 && strchr(rel, '/') == NULL) {
        snprintf(forth_rel, sizeof(forth_rel), "forth/%s", rel);
        rel = forth_rel;
    }
    snprintf(path[0], sizeof(path[0]), "assets/%s", rel);
    snprintf(path[1], sizeof(path[1]), "btron/assets/%s", rel);
    snprintf(path[2], sizeof(path[2]), "../btron/assets/%s", rel);
    snprintf(path[3], sizeof(path[3]), "../assets/%s", rel);
    for (i = 0; i < 4; i++) {
        if (forth_fbc_host_write(path[i], img, n)) return 1;
    }
    return 0;
#else
    (void)sib;
    (void)img;
    (void)n;
    return 0;
#endif
}

int forth_fbc_shadow(ForthVM *vm, const ForthVMMark *since, const char *path,
                     uint8_t *image, size_t image_cap,
                     const char *boot, size_t boot_len) {
    int ext;
    char sib[256];
    size_t n = 0;
    int stored;
    int mirrored;
    if (!vm || !since || !path || !image || image_cap < FORTH_FBC_HDR) return -1;
    ext = forth_src_ext_len(path);
    if (ext == 0) return 0;
    if (forth_fbc_sibling(path, ext, sib, sizeof(sib)) != 0) return -1;
    if (forth_fbc_save(vm, since, image, image_cap, &n, boot, boot_len) != 0 || n == 0) {
        return -1;
    }
    stored = vfs_store_file(sib, (const char *)image, n);
    mirrored = forth_fbc_host_mirror(sib, image, n);
    return (stored == 0 || mirrored != 0) ? 0 : -1;
}

__attribute__((weak)) WND* opn_wnd(const char *title, H x, H y, H w, H h, UW attr) {
    (void)title; (void)x; (void)y; (void)w; (void)h; (void)attr;
    return NULL;
}
__attribute__((weak)) ER cls_wnd(WND *wnd) {
    (void)wnd;
    return E_OK;
}
__attribute__((weak)) ER top_wnd(WND *wnd) {
    (void)wnd;
    return E_OK;
}
__attribute__((weak)) ER inval_wnd(WND *wnd) {
    (void)wnd;
    return E_OK;
}
__attribute__((weak)) ER mov_wnd(WND *wnd, H x, H y) {
    (void)wnd; (void)x; (void)y;
    return E_OK;
}
__attribute__((weak)) ER rsz_wnd(WND *wnd, H w, H h) {
    (void)wnd; (void)w; (void)h;
    return E_OK;
}
__attribute__((weak)) WND* open_vobj_manager_window_at(const char *dir_path, H x, H y, H w, H h) {
    (void)dir_path; (void)x; (void)y; (void)w; (void)h;
    return NULL;
}
__attribute__((weak)) int cabinet_wnd_item_count(const WND *wnd) {
    (void)wnd; return 0;
}
__attribute__((weak)) int32_t cabinet_wnd_item_size(const WND *wnd, int idx) {
    (void)wnd; (void)idx; return -1;
}
__attribute__((weak)) void cabinet_wnd_sel_clear(WND *wnd) {
    (void)wnd;
}
__attribute__((weak)) void cabinet_wnd_sel_add(WND *wnd, int idx) {
    (void)wnd; (void)idx;
}
__attribute__((weak)) int cabinet_wnd_copy_sel_to(WND *wnd, const char *dst_dir) {
    (void)wnd; (void)dst_dir; return -1;
}
__attribute__((weak)) int btron_file_copy_active_count(void) { return 0; }
__attribute__((weak)) const BTRON_COPY_JOB* btron_file_copy_get_job(int slot_idx) {
    (void)slot_idx; return NULL;
}
__attribute__((weak)) void btron_file_copy_cancel(int slot_idx) { (void)slot_idx; }
__attribute__((weak)) Volume* vol_find_by_prefix(const char *path, const char **out_suffix) {
    (void)path; if (out_suffix) *out_suffix = NULL; return NULL;
}
__attribute__((weak)) Volume* vol_find_by_name(const char *name) {
    (void)name; return NULL;
}
__attribute__((weak)) UW vol_free_blocks(const Volume *v) { (void)v; return 0; }
__attribute__((weak)) UW vol_total_blocks(const Volume *v) { (void)v; return 0; }
__attribute__((weak)) UW vol_block_size(const Volume *v) { (void)v; return 1024; }
__attribute__((weak)) FID fs_resolve_dir_fid_vol(Volume *v, const char *path) {
    (void)v; (void)path; return FID_INVALID;
}
__attribute__((weak)) ER fs_create_dir_vol(Volume *dst_vol, FID parent_fid, const char *dir_name, FID *out_dir_fid) {
    (void)dst_vol; (void)parent_fid; (void)dir_name; if (out_dir_fid) *out_dir_fid = FID_INVALID; return E_NOSPT;
}
__attribute__((weak)) int fs_vol_check_integrity(Volume *v) { (void)v; return 0; }
__attribute__((weak)) int fs_clean_staging_dir_vol(Volume *v, const char *dir_name) {
    (void)v; (void)dir_name; return 0;
}
__attribute__((weak)) ID cre_tsk(const T_CTSK *pk_ctsk) {
    (void)pk_ctsk;
    return -1;
}
__attribute__((weak)) ER sta_tsk(ID tskid, VW exinf) {
    (void)tskid; (void)exinf;
    return -1;
}
__attribute__((weak)) ER wup_tsk(ID tskid) {
    (void)tskid;
    return 0;
}
__attribute__((weak)) void dly_tsk(W dlytim) {
    if (dlytim > 0) {
#if BTRON_HOSTED
        struct timespec ts;
        ts.tv_sec = dlytim / 1000;
        ts.tv_nsec = (dlytim % 1000) * 1000000L;
        nanosleep(&ts, NULL);
#endif
    }
}
__attribute__((weak)) int vfs_read_file(const char *path, char *buf, size_t max_bytes, size_t *out_bytes) {
    (void)path; (void)buf; (void)max_bytes; (void)out_bytes;
    return -1;
}
__attribute__((weak)) int vfs_read_blob(const char *path, void *buf, size_t cap, size_t *out_bytes) {
    (void)path; (void)buf; (void)cap; (void)out_bytes;
    return -1;
}
__attribute__((weak)) int vfs_store_file(const char *path, const char *buf, size_t bytes) {
    (void)path; (void)buf; (void)bytes;
    return -1;
}
__attribute__((weak)) int vfs_list_dir(const char *path, VfsEntry *entries, int max_entries) {
    (void)path; (void)entries; (void)max_entries;
    return 0;
}
/* Desktop links dsp_bsf.c, which replaces this stub. */
__attribute__((weak)) int bsf_shell_compile(const char *path, char *err, size_t err_len) {
    (void)path;
    if (err && err_len > 0) rt_strscpy(err, "forthc: B-Sound compiler is not linked", err_len);
    return -1;
}
/* Desktop links forth_verifier.c, which replaces these stubs. */
__attribute__((weak)) int forth_verify_body_env(const uint8_t *code, size_t len,
                                                char *err, size_t err_len,
                                                const int16_t *user_d, uint16_t user_base,
                                                uint16_t user_n, const ForthTokFx *fx,
                                                uint16_t fx_n, int32_t *out_d) {
    (void)code; (void)len; (void)user_d; (void)user_base; (void)user_n;
    (void)fx; (void)fx_n; (void)out_d;
    if (err && err_len > 0) rt_strscpy(err, "verifier not linked", err_len);
    return -1;
}
__attribute__((weak)) int forth_verify_body(const uint8_t *code, size_t len,
                                            char *err, size_t err_len) {
    return forth_verify_body_env(code, len, err, err_len, NULL, 0, 0, NULL, 0, NULL);
}
__attribute__((weak)) BOOL wnd_mgr_contains(const WND *wnd) {
    (void)wnd;
    return FALSE;
}
__attribute__((weak)) void wnd_inval_damage_rect(const RECT *r) {
    (void)r;
}

typedef struct ForthContext {
    ForthVM vm;
    ForthVMDefaultBuffers bufs;
    int initialized;
    char emit_buf[256];
    size_t emit_idx;
} ForthContext;

static ForthContext s_default_forth_ctx;
#if BTRON_HOSTED
static __thread ForthContext *s_active_forth_ctx = NULL;
#else
static ForthContext *s_active_forth_ctx = NULL;
#endif

static inline ForthContext *forth_active_ctx(void) {
    return s_active_forth_ctx ? s_active_forth_ctx : &s_default_forth_ctx;
}

ForthContext *forth_context_create(void) {
    return (ForthContext *)calloc(1, sizeof(ForthContext));
}

void forth_context_destroy(ForthContext *ctx) {
    if (!ctx) return;
    if (s_active_forth_ctx == ctx) s_active_forth_ctx = NULL;
    free(ctx);
}

void forth_set_context(ForthContext *ctx) {
    s_active_forth_ctx = ctx;
}

#define s_forth_vm       (forth_active_ctx()->vm)
#define s_forth_bufs     (forth_active_ctx()->bufs)
#define s_vm_initialized (forth_active_ctx()->initialized)
#define s_emit_buf       (forth_active_ctx()->emit_buf)
#define s_emit_idx       (forth_active_ctx()->emit_idx)

#if BTRON_HOSTED
static __thread ShellOutputFn s_clu_out = NULL;
static __thread void *s_clu_ud = NULL;
#else
static ShellOutputFn s_clu_out = NULL;
static void *s_clu_ud = NULL;
#endif

static void clu_forth_reset_vm(void);
static void clu_forth_flush(void);
static int clu_forth_include_file(ForthVM *vm, const char *path);

/* Keyboard Event Ring Buffer for Interactive Forth */
static int s_forth_key_buf[64];
static int s_forth_key_head = 0;
static int s_forth_key_tail = 0;

static void forth_enqueue_key(int key) {
    int next = (s_forth_key_head + 1) % 64;
    if (next != s_forth_key_tail) {
        s_forth_key_buf[s_forth_key_head] = key;
        s_forth_key_head = next;
    }
}

static bool clu_forth_key_q(void) {
    if (s_forth_key_head != s_forth_key_tail) {
        return true;
    }
#if BTRON_HOSTED || defined(FORTH_STANDALONE)
    struct pollfd pfd = { .fd = 0, .events = POLLIN, .revents = 0 };
    if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
        return true;
    }
#endif
    return false;
}

static int clu_forth_key(void) {
    if (s_forth_key_head != s_forth_key_tail) {
        int k = s_forth_key_buf[s_forth_key_tail];
        s_forth_key_tail = (s_forth_key_tail + 1) % 64;
        return k;
    }
#if BTRON_HOSTED || defined(FORTH_STANDALONE)
    int c = getchar();
    if (c == 27) {
        struct pollfd pfd = { .fd = 0, .events = POLLIN, .revents = 0 };
        if (poll(&pfd, 1, 10) > 0 && (pfd.revents & POLLIN)) {
            int c2 = getchar();
            if (c2 == '[' && poll(&pfd, 1, 10) > 0 && (pfd.revents & POLLIN)) {
                int c3 = getchar();
                if (c3 == 'A') return 30; /* Up */
                if (c3 == 'B') return 31; /* Down */
                if (c3 == 'C') return 29; /* Right */
                if (c3 == 'D') return 28; /* Left */
            }
        }
    }
    return c;
#else
    return 0;
#endif
}

#if !defined(FORTH_STANDALONE)
__attribute__((weak)) extern void btron_desktop_step(void);
#endif

static WND *s_forth_active_wnd = NULL;
static ID s_forth_tskid = 0;
static char s_forth_script_path[256];
static volatile bool s_forth_task_running = false;
static void *s_forth_task_owner = NULL;
static ForthContext *s_forth_task_ctx = NULL;
static ShellOutputFn s_forth_task_out = NULL;
static int s_forth_job_fbc = 0;
static int clu_forth_run_fbc(ForthVM *vm, const char *path);

static void forth_worker_task(VW exinf) {
    (void)exinf;
    forth_set_context(s_forth_task_ctx);
    s_clu_out = s_forth_task_out;
    s_clu_ud  = s_forth_task_owner;
    s_forth_task_running = true;
    clu_forth_reset_vm();
    if (s_forth_job_fbc) clu_forth_run_fbc(&s_forth_vm, s_forth_script_path);
    else clu_forth_include_file(&s_forth_vm, s_forth_script_path);
    clu_forth_flush();
    ShellOutputFn done_out = s_forth_task_out;
    void *done_ud = s_forth_task_owner;
    s_forth_task_running = false;
    s_forth_task_owner = NULL;
    s_forth_task_ctx = NULL;
    s_forth_task_out = NULL;
    s_forth_tskid = 0;
    forth_set_context(NULL);
    /* Notify owning terminal to redraw prompt now that foreground Forth exited */
    if (done_out) done_out("", COLOR_WHITE, done_ud);
}

static void forth_wnd_destroy(WND *wnd) {
    if (wnd == s_forth_active_wnd) {
        s_forth_active_wnd = NULL;
    }
    s_forth_vm.halted = true;
    if (s_forth_tskid > 0) {
        wup_tsk(s_forth_tskid);
    }
}

#if BTRON_HOSTED
#include <pthread.h>
static pthread_mutex_t s_forth_wnd_mutex = PTHREAD_MUTEX_INITIALIZER;
#define FORTH_LOCK()   pthread_mutex_lock(&s_forth_wnd_mutex)
#define FORTH_UNLOCK() pthread_mutex_unlock(&s_forth_wnd_mutex)
#else
#define FORTH_LOCK()   ((void)0)
#define FORTH_UNLOCK() ((void)0)
#endif

static bool s_forth_mouse_down = false;
static H s_forth_prev_mx = 0;
static H s_forth_prev_my = 0;

static void forth_wnd_event_handler(WND *wnd, const EVT *evt) {
    (void)wnd;
    if (!evt) return;
    if (evt->type == EV_KEY_DOWN) {
        UW k = evt->key;
        uint16_t mod = (uint16_t)(uintptr_t)evt->data;
        if ((((mod & BTRON_KMOD_CTRL) != 0) && (k == 'c' || k == 'C')) || k == 3) {
            s_forth_vm.halted = true;
            forth_enqueue_key(3);
            if (s_forth_tskid > 0) wup_tsk(s_forth_tskid);
            return;
        }
        BOOL shift = (mod & BTRON_KMOD_SHIFT) != 0;

        if (k == BTRON_KEY_LEFT || k == 28) {
            forth_enqueue_key(shift ? 'a' : 28);
        } else if (k == BTRON_KEY_RIGHT || k == 29) {
            forth_enqueue_key(shift ? 'd' : 29);
        } else if (k == BTRON_KEY_UP || k == 30) {
            forth_enqueue_key(30);
        } else if (k == BTRON_KEY_DOWN || k == 31) {
            forth_enqueue_key(31);
        } else if (k == BTRON_KEY_SPACE || k == ' ') {
            forth_enqueue_key(32);
        } else if (k == BTRON_KEY_ESCAPE || k == 27) {
            forth_enqueue_key(27);
            s_forth_vm.halted = true;
            if (s_forth_tskid > 0) {
                wup_tsk(s_forth_tskid);
            }
            return;
        } else if (k < 128) {
            forth_enqueue_key((int)k);
        }
    } else if (evt->type == EV_BUT_DOWN) {
        s_forth_mouse_down = true;
        s_forth_prev_mx = evt->pos.x;
        s_forth_prev_my = evt->pos.y;
    } else if (evt->type == EV_BUT_UP) {
        s_forth_mouse_down = false;
    } else if (evt->type == EV_MOUSE_MOVE) {
        if (s_forth_mouse_down) {
            H dx = evt->pos.x - s_forth_prev_mx;
            H dy = evt->pos.y - s_forth_prev_my;
            if (dx < -6) { forth_enqueue_key(28); s_forth_prev_mx = evt->pos.x; }
            else if (dx > 6) { forth_enqueue_key(29); s_forth_prev_mx = evt->pos.x; }
            if (dy < -6) { forth_enqueue_key(30); s_forth_prev_my = evt->pos.y; }
            else if (dy > 6) { forth_enqueue_key(31); s_forth_prev_my = evt->pos.y; }
        }
    }
}

#define FORTH_BACKBUFFER_MAX_W 320
#define FORTH_BACKBUFFER_MAX_H 240
#define FORTH_BACKBUFFER_SIZE  (FORTH_BACKBUFFER_MAX_W * FORTH_BACKBUFFER_MAX_H)
static COLOR s_forth_backbuffer_0[FORTH_BACKBUFFER_SIZE];
static COLOR s_forth_backbuffer_1[FORTH_BACKBUFFER_SIZE];
static volatile COLOR *s_forth_draw_target = s_forth_backbuffer_0;
static volatile COLOR *s_forth_disp_target = s_forth_backbuffer_1;
static H s_forth_bb_w = 0;
static H s_forth_bb_h = 0;

static void blit_scaled_backbuffer(COLOR *dst, H dw, H dh, const COLOR *src, H sw, H sh) {
    if (!dst || !src || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    if (dw == sw && dh == sh) {
        memcpy(dst, src, (size_t)dw * (size_t)dh * sizeof(COLOR));
        return;
    }
    /* Fixed-point 16.16 fast streaming scaler (minimal latency, smooth scaling) */
    uint32_t step_x = ((uint32_t)sw << 16) / (uint32_t)dw;
    uint32_t step_y = ((uint32_t)sh << 16) / (uint32_t)dh;

    uint32_t src_y_fp = 0;
    for (H y = 0; y < dh; y++) {
        H sy = (H)(src_y_fp >> 16);
        if (sy >= sh) sy = sh - 1;
        const COLOR *src_row = &src[sy * sw];
        COLOR *dst_row = &dst[y * dw];

        uint32_t src_x_fp = 0;
        for (H x = 0; x < dw; x++) {
            H sx = (H)(src_x_fp >> 16);
            if (sx >= sw) sx = sw - 1;
            dst_row[x] = src_row[sx];
            src_x_fp += step_x;
        }
        src_y_fp += step_y;
    }
}

static void forth_wnd_paint(WND *wnd, GDEV *dev) {
    FORTH_LOCK();
    if (wnd && dev && dev->pixels && s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        blit_scaled_backbuffer(dev->pixels, dev->width, dev->height,
                               (const COLOR *)s_forth_disp_target, s_forth_bb_w, s_forth_bb_h);
        wnd->img_valid = TRUE;
    }
    FORTH_UNLOCK();
}

static void clu_forth_wnd_on_paint(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t xt) {
    (void)vm;
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd) {
        wnd->user_data = (VW)(uintptr_t)xt;
        wnd->paint = forth_wnd_paint;
    }
}

static void clu_forth_ms(ForthVM *vm, forth_cell_t ms) {
    if (vm && vm->halted) return;
    forth_cell_t rem = ms;
    while (rem > 0 && !(vm && vm->halted)) {
        W slice = (rem > 25) ? 25 : (W)rem;
        dly_tsk(slice);
        rem -= slice;
    }
}

static void clu_forth_ensure_vol_dir(const char *dir_path) {
    if (!dir_path || !dir_path[0]) return;
    const char *suf = NULL;
    Volume *v = vol_find_by_prefix(dir_path, &suf);
    if (!v || !suf || !suf[0]) return;
    const char *rel = (suf[0] == '/') ? (suf + 1) : suf;
    if (!rel[0]) return;
    /* Only auto-create single-segment staging directories (e.g. /SYS/dnd_tmp) */
    if (strchr(rel, '/') != NULL) return;
    if (fs_resolve_dir_fid_vol(v, dir_path) == FID_INVALID) {
        FID dfid = FID_INVALID;
        (void)fs_create_dir_vol(v, FID_ROOT, rel, &dfid);
    }
}

static forth_cell_t clu_forth_cab_open(ForthVM *vm, const char *dir_path) {
    (void)vm;
    clu_forth_ensure_vol_dir(dir_path);
    WND *w = open_vobj_manager_window_at(dir_path, 96, 40, 520, 360);
    if (w) {
        top_wnd(w);
        inval_wnd(w);
    }
    return (forth_cell_t)(uintptr_t)w;
}

static void clu_forth_cab_place(ForthVM *vm, forth_cell_t wnd_val,
                                forth_cell_t x, forth_cell_t y,
                                forth_cell_t w, forth_cell_t h) {
    (void)vm;
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (!wnd || !wnd_mgr_contains(wnd)) return;
    mov_wnd(wnd, (H)x, (H)y);
    rsz_wnd(wnd, (H)w, (H)h);
    top_wnd(wnd);
    inval_wnd(wnd);
}

static forth_cell_t clu_forth_cab_count(ForthVM *vm, forth_cell_t wnd_val) {
    (void)vm;
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (!wnd || !wnd_mgr_contains(wnd)) return 0;
    return (forth_cell_t)cabinet_wnd_item_count(wnd);
}

static forth_cell_t clu_forth_cab_item_size(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t idx) {
    (void)vm;
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (!wnd || !wnd_mgr_contains(wnd)) return -1;
    return (forth_cell_t)cabinet_wnd_item_size(wnd, (int)idx);
}

static void clu_forth_cab_sel_clear(ForthVM *vm, forth_cell_t wnd_val) {
    (void)vm;
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (!wnd || !wnd_mgr_contains(wnd)) return;
    cabinet_wnd_sel_clear(wnd);
}

static void clu_forth_cab_sel_add(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t idx) {
    (void)vm;
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (!wnd || !wnd_mgr_contains(wnd)) return;
    cabinet_wnd_sel_add(wnd, (int)idx);
}

static forth_cell_t clu_forth_cab_copy_sel(ForthVM *vm, forth_cell_t wnd_val, const char *dst_dir) {
    (void)vm;
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (!wnd || !wnd_mgr_contains(wnd) || !dst_dir || !dst_dir[0]) return -1;
    clu_forth_ensure_vol_dir(dst_dir);
    return (forth_cell_t)cabinet_wnd_copy_sel_to(wnd, dst_dir);
}

static void clu_forth_copy_status(ForthVM *vm, forth_cell_t *out_active, forth_cell_t *out_errs) {
    (void)vm;
    forth_cell_t active = (forth_cell_t)btron_file_copy_active_count();
    forth_cell_t errs = 0;
    for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
        const BTRON_COPY_JOB *j = btron_file_copy_get_job(i);
        if (j && j->state == COPY_STATE_ERROR) errs++;
    }
    if (out_active) *out_active = active;
    if (out_errs) *out_errs = errs;
}

static void clu_forth_vol_info(ForthVM *vm, const char *vol_name_str,
                               forth_cell_t *out_free_kb, forth_cell_t *out_total_kb) {
    (void)vm;
    Volume *v = vol_find_by_prefix(vol_name_str, NULL);
    if (!v) v = vol_find_by_name(vol_name_str);
    if (!v) {
        if (out_free_kb) *out_free_kb = 0;
        if (out_total_kb) *out_total_kb = 0;
        return;
    }
    UW bsize = vol_block_size(v);
    UW free_kb  = (UW)(((uint64_t)vol_free_blocks(v) * bsize) / 1024ULL);
    UW total_kb = (UW)(((uint64_t)vol_total_blocks(v) * bsize) / 1024ULL);
    if (out_free_kb) *out_free_kb = (forth_cell_t)free_kb;
    if (out_total_kb) *out_total_kb = (forth_cell_t)total_kb;
}

static forth_cell_t clu_forth_vol_check(ForthVM *vm, const char *vol_name_str) {
    (void)vm;
    Volume *v = vol_find_by_prefix(vol_name_str, NULL);
    if (!v) v = vol_find_by_name(vol_name_str);
    if (!v) return -1;
    return (forth_cell_t)fs_vol_check_integrity(v);
}

static forth_cell_t clu_forth_vol_clean(ForthVM *vm, const char *dir_path) {
    (void)vm;
    Volume *v = vol_find_by_prefix(dir_path, NULL);
    if (!v) return 0;
    return (forth_cell_t)fs_clean_staging_dir_vol(v, dir_path);
}

static forth_cell_t clu_forth_wnd_open(ForthVM *vm, forth_cell_t w, forth_cell_t h) {
    (void)vm;
    if (w <= 0 || h <= 0) return 0;
    if (w > 1920) w = 1920;
    if (h > 1080) h = 1080;
    WND *wnd = opn_wnd("B-System Forth Surface", 80, 50, (H)w, (H)h,
                       WND_ATTR_TITLE | WND_ATTR_BORDER | WND_ATTR_CLOSE | WND_ATTR_RESIZE);
    if (!wnd) return 0;
    wnd->paint = forth_wnd_paint;
    wnd->event_handler = forth_wnd_event_handler;
    wnd->destroy = forth_wnd_destroy;
    s_forth_active_wnd = wnd;
    top_wnd(wnd);
    wnd->img_valid = TRUE;

    FORTH_LOCK();
    /* Virtual Forth surface is fixed at requested (w, h) e.g. 320x240 for optimal raymarching speed */
    s_forth_bb_w = (H)w;
    s_forth_bb_h = (H)h;
    if (s_forth_bb_w > FORTH_BACKBUFFER_MAX_W) s_forth_bb_w = FORTH_BACKBUFFER_MAX_W;
    if (s_forth_bb_h > FORTH_BACKBUFFER_MAX_H) s_forth_bb_h = FORTH_BACKBUFFER_MAX_H;
    s_forth_draw_target = s_forth_backbuffer_0;
    s_forth_disp_target = s_forth_backbuffer_1;
    memset(s_forth_backbuffer_0, 0, (size_t)s_forth_bb_w * (size_t)s_forth_bb_h * sizeof(COLOR));
    memset(s_forth_backbuffer_1, 0, (size_t)s_forth_bb_w * (size_t)s_forth_bb_h * sizeof(COLOR));

    if (wnd->dev && wnd->dev->pixels) {
        memset(wnd->dev->pixels, 0, (size_t)wnd->dev->width * (size_t)wnd->dev->height * sizeof(COLOR));
    }
    inval_wnd(wnd);
    FORTH_UNLOCK();
    return (forth_cell_t)(uintptr_t)wnd;
}

static void clu_forth_wnd_close(ForthVM *vm, forth_cell_t wnd_val) {
    (void)vm;
    FORTH_LOCK();
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd_mgr_contains(wnd)) {
        if (wnd == s_forth_active_wnd) {
            s_forth_active_wnd = NULL;
        }
        cls_wnd(wnd);
    }
    FORTH_UNLOCK();
}

static void clu_forth_wnd_pixel(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t x, forth_cell_t y, forth_cell_t col) {
    (void)vm;
    if (s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        if (x >= 0 && x < s_forth_bb_w && y >= 0 && y < s_forth_bb_h) {
            ((COLOR *)s_forth_draw_target)[y * s_forth_bb_w + x] = (COLOR)col;
        }
        return;
    }
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd->dev && wnd->dev->pixels) {
        if (x >= 0 && x < wnd->dev->width && y >= 0 && y < wnd->dev->height) {
            wnd->dev->pixels[y * wnd->dev->width + x] = (COLOR)col;
        }
    }
}

static void clu_forth_wnd_vline(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t x, forth_cell_t y1, forth_cell_t y2, forth_cell_t col) {
    (void)vm;
    if (s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        if (x < 0 || x >= s_forth_bb_w) return;
        if (y1 > y2) { forth_cell_t tmp = y1; y1 = y2; y2 = tmp; }
        if (y1 < 0) y1 = 0;
        if (y2 >= s_forth_bb_h) y2 = s_forth_bb_h - 1;
        if (y1 > y2) return;
        COLOR *px = &((COLOR *)s_forth_draw_target)[y1 * s_forth_bb_w + x];
        H stride = s_forth_bb_w;
        for (forth_cell_t y = y1; y <= y2; y++) {
            *px = (COLOR)col;
            px += stride;
        }
        return;
    }
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd->dev && wnd->dev->pixels) {
        if (x < 0 || x >= wnd->dev->width) return;
        if (y1 > y2) { forth_cell_t tmp = y1; y1 = y2; y2 = tmp; }
        if (y1 < 0) y1 = 0;
        if (y2 >= wnd->dev->height) y2 = wnd->dev->height - 1;
        if (y1 > y2) return;
        COLOR *px = &wnd->dev->pixels[y1 * wnd->dev->width + x];
        H stride = wnd->dev->width;
        for (forth_cell_t y = y1; y <= y2; y++) {
            *px = (COLOR)col;
            px += stride;
        }
    }
}

static void clu_forth_wnd_rect(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t x, forth_cell_t y, forth_cell_t w, forth_cell_t h, forth_cell_t col) {
    (void)vm;
    if (s_forth_bb_w > 0 && s_forth_bb_h > 0 && w > 0 && h > 0) {
        forth_cell_t x2 = x + w - 1;
        forth_cell_t y2 = y + h - 1;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x2 >= s_forth_bb_w) x2 = s_forth_bb_w - 1;
        if (y2 >= s_forth_bb_h) y2 = s_forth_bb_h - 1;
        for (forth_cell_t cy = y; cy <= y2; cy++) {
            COLOR *row = &((COLOR *)s_forth_draw_target)[cy * s_forth_bb_w + x];
            for (forth_cell_t cx = x; cx <= x2; cx++) {
                *row++ = (COLOR)col;
            }
        }
        return;
    }
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd->dev && wnd->dev->pixels && w > 0 && h > 0) {
        forth_cell_t x2 = x + w - 1;
        forth_cell_t y2 = y + h - 1;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x2 >= wnd->dev->width) x2 = wnd->dev->width - 1;
        if (y2 >= wnd->dev->height) y2 = wnd->dev->height - 1;
        for (forth_cell_t cy = y; cy <= y2; cy++) {
            COLOR *row = &wnd->dev->pixels[cy * wnd->dev->width + x];
            for (forth_cell_t cx = x; cx <= x2; cx++) {
                *row++ = (COLOR)col;
            }
        }
    }
}

static void clu_forth_wnd_clear(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t col) {
    (void)vm; (void)wnd_val;
    if (s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        size_t total = (size_t)s_forth_bb_w * (size_t)s_forth_bb_h;
        COLOR c = (COLOR)col;
        COLOR *dst = (COLOR *)s_forth_draw_target;
        for (size_t i = 0; i < total; i++) {
            dst[i] = c;
        }
        return;
    }
    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd->dev && wnd->dev->pixels) {
        size_t total = (size_t)wnd->dev->width * (size_t)wnd->dev->height;
        COLOR c = (COLOR)col;
        for (size_t i = 0; i < total; i++) {
            wnd->dev->pixels[i] = c;
        }
    }
}

static void clu_forth_wnd_update(ForthVM *vm, forth_cell_t wnd_val) {
    (void)vm;
    FORTH_LOCK();
    /* Double-buffering page flip: swap completed draw target into display target */
    COLOR *completed = (COLOR *)s_forth_draw_target;
    s_forth_draw_target = s_forth_disp_target;
    s_forth_disp_target = completed;

    WND *wnd = (WND *)(uintptr_t)wnd_val;
    if (wnd && wnd_mgr_contains(wnd) && wnd->dev && wnd->dev->pixels && s_forth_bb_w > 0 && s_forth_bb_h > 0) {
        blit_scaled_backbuffer(wnd->dev->pixels, wnd->dev->width, wnd->dev->height,
                               (const COLOR *)s_forth_disp_target, s_forth_bb_w, s_forth_bb_h);
        wnd->img_valid = TRUE;
        wnd_inval_damage_rect(&wnd->client);
    }
    FORTH_UNLOCK();
}

static void clu_forth_wnd_size(ForthVM *vm, forth_cell_t wnd_val, forth_cell_t *out_w, forth_cell_t *out_h) {
    (void)vm; (void)wnd_val;
    if (out_w) *out_w = (s_forth_bb_w > 0) ? s_forth_bb_w : 320;
    if (out_h) *out_h = (s_forth_bb_h > 0) ? s_forth_bb_h : 240;
}

static char s_forth_text[65536];
static uint8_t s_forth_image[65536];
static char s_forth_boot[4096];

#define FORTH_BATCH_MAX  64
#define FORTH_BATCH_NAME 96
static char s_forth_batch[FORTH_BATCH_MAX][FORTH_BATCH_NAME];

/* Read a volume file, then the hosted asset it was packed from.
 * /SYS/mars.fth and /SYS/mars.fbc map to assets/forth/. synth/ stays under assets/synth/.
 * Returns -1 when the file is missing or larger than cap. */
static int forth_host_read(const char *path, void *buf, size_t cap, size_t *out_n) {
#if BTRON_HOSTED
    const char *rel;
    char mapped[256];
    char cand[6][300];
    int nc;
    int i;
    if (out_n) *out_n = 0;
    if (!path || !buf || cap == 0) return -1;
    nc = 0;
    snprintf(cand[nc], sizeof(cand[0]), "%s", path);
    nc++;
    rel = path;
    if (strncmp(path, "/SYS/", 5) == 0 || strncmp(path, "/sys/", 5) == 0) rel = path + 5;
    else if (path[0] == '/') rel = path + 1;
    if (strncmp(rel, "synth/", 6) != 0 && strchr(rel, '/') == NULL) {
        snprintf(mapped, sizeof(mapped), "forth/%s", rel);
        rel = mapped;
    }
    snprintf(cand[nc], sizeof(cand[0]), "assets/%s", rel);
    nc++;
    snprintf(cand[nc], sizeof(cand[0]), "btron/assets/%s", rel);
    nc++;
    snprintf(cand[nc], sizeof(cand[0]), "../btron/assets/%s", rel);
    nc++;
    snprintf(cand[nc], sizeof(cand[0]), "../assets/%s", rel);
    nc++;
    for (i = 0; i < nc; i++) {
        FILE *f = fopen(cand[i], "rb");
        long sz;
        size_t n;
        if (!f) continue;
        if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
        sz = ftell(f);
        if (sz < 0 || (size_t)sz > cap) { fclose(f); return -1; }
        if (sz == 0) { fclose(f); continue; }
        if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return -1; }
        n = fread(buf, 1, (size_t)sz, f);
        fclose(f);
        if (n != (size_t)sz) return -1;
        if (out_n) *out_n = n;
        return 0;
    }
    return -1;
#else
    (void)path; (void)buf; (void)cap; (void)out_n;
    return -1;
#endif
}

static int forth_read_bytes(const char *path, void *buf, size_t cap, size_t *out_n) {
    size_t n = 0;
    char sys_path[256];
    if (out_n) *out_n = 0;
    if (!path || !buf || cap == 0) return -1;
    if (vfs_read_blob(path, buf, cap, &n) == 0 && n > 0) {
        if (n == cap) return -1;
        if (out_n) *out_n = n;
        return 0;
    }
    if (path[0] != '/') {
        snprintf(sys_path, sizeof(sys_path), "/SYS/%s", path);
        if (vfs_read_blob(sys_path, buf, cap, &n) == 0 && n > 0 && n < cap) {
            if (out_n) *out_n = n;
            return 0;
        }
    }
    return forth_host_read(path, buf, cap, out_n);
}

static int clu_forth_include_file(ForthVM *vm, const char *path) {
    if (!vm || !path || !*path) return -1;

    size_t got_bytes = 0;
    int read_ok = 0;
    char used[256];
    used[0] = '\0';

    /* 1. Try VFS directly or with /SYS/ prefix */
    if (vfs_read_file(path, s_forth_text, sizeof(s_forth_text) - 1, &got_bytes) == 0 && got_bytes > 0) {
        read_ok = 1;
        snprintf(used, sizeof(used), "%s", path);
    } else {
        char sys_path[256];
        snprintf(sys_path, sizeof(sys_path), "/SYS/%s", path);
        if (vfs_read_file(sys_path, s_forth_text, sizeof(s_forth_text) - 1, &got_bytes) == 0 && got_bytes > 0) {
            read_ok = 1;
            snprintf(used, sizeof(used), "%s", sys_path);
        }
    }

    /* 2. Hosted asset mirror: /SYS/mars.fth is assets/forth/mars.fth. */
    if (!read_ok && forth_host_read(path, s_forth_text, sizeof(s_forth_text) - 1, &got_bytes) == 0) {
        read_ok = 1;
    }

    if (!read_ok) {
        char errmsg[96];
        snprintf(errmsg, sizeof(errmsg), "forth: cannot open '%s'", path);
        forth_abort(vm, errmsg);
        return -1;
    }

    s_forth_text[got_bytes] = '\0';
    if (used[0] == '\0') {
        if (path[0] == '/') snprintf(used, sizeof(used), "%s", path);
        else snprintf(used, sizeof(used), "/SYS/%s", path);
    }

    /* Evaluate line by line. Words defined here become the sibling .fbc. */
    ForthVMMark mark;
    forth_vm_mark(vm, &mark);
    vm->last_error = 0;
    char *cur = s_forth_text;
    while (*cur && !vm->halted) {
        char *line_start = cur;
        while (*cur && *cur != '\r' && *cur != '\n') cur++;
        if (*cur == '\r' || *cur == '\n') {
            *cur++ = '\0';
            if (*cur == '\n') cur++;
        }
        if (*line_start) {
            forth_eval(vm, line_start);
        }
    }
    clu_forth_flush();
    if (vm->last_error == 0 && !vm->state) {
        if (forth_fbc_shadow(vm, &mark, used, s_forth_image, sizeof(s_forth_image), NULL, 0) != 0 && s_clu_out) {
            s_clu_out("forth: FBC cache was not written", COLOR_YELLOW, s_clu_ud);
        }
    }
    return vm->last_error;
}

static forth_cell_t clu_forth_file_read(ForthVM *vm, forth_cell_t dst_addr, forth_cell_t max_bytes, const char *path) {
    if (!vm || !vm->ram || dst_addr < 0 || dst_addr + max_bytes > (forth_cell_t)vm->ram_cap || !path || !*path) return 0;
    size_t got_bytes = 0;
    if (vfs_read_blob(path, &vm->ram[dst_addr], (size_t)max_bytes, &got_bytes) == 0 && got_bytes > 0) {
        return (forth_cell_t)got_bytes;
    }
    char sys_path[128];
    snprintf(sys_path, sizeof(sys_path), "/SYS/%s", path);
    if (vfs_read_blob(sys_path, &vm->ram[dst_addr], (size_t)max_bytes, &got_bytes) == 0 && got_bytes > 0) {
        return (forth_cell_t)got_bytes;
    }
    char lower_sys[128];
    snprintf(lower_sys, sizeof(lower_sys), "/sys/%s", path);
    if (vfs_read_blob(lower_sys, &vm->ram[dst_addr], (size_t)max_bytes, &got_bytes) == 0 && got_bytes > 0) {
        return (forth_cell_t)got_bytes;
    }
#if BTRON_HOSTED
    FILE *f = fopen(path, "rb");
    if (!f) {
        char asset_path[128];
        snprintf(asset_path, sizeof(asset_path), "assets/forth/%s", path);
        f = fopen(asset_path, "rb");
    }
    if (!f) {
        char sys_fpath[128];
        snprintf(sys_fpath, sizeof(sys_fpath), "SYS/%s", path);
        f = fopen(sys_fpath, "rb");
    }
    if (f) {
        got_bytes = fread(&vm->ram[dst_addr], 1, (size_t)max_bytes, f);
        fclose(f);
        return (forth_cell_t)got_bytes;
    }
#endif
    return 0;
}

static void clu_forth_flush(void) {
    if (s_clu_out && s_emit_idx > 0) {
        s_emit_buf[s_emit_idx] = '\0';
        s_clu_out(s_emit_buf, COLOR_LTGRAY, s_clu_ud);
        s_emit_idx = 0;
    }
}

static void clu_forth_emit(char c) {
    if (s_clu_out) {
        if (c == '\n' || s_emit_idx >= sizeof(s_emit_buf) - 2) {
            s_emit_buf[s_emit_idx] = '\0';
            s_clu_out(s_emit_buf, COLOR_LTGRAY, s_clu_ud);
            s_emit_idx = 0;
        } else {
            s_emit_buf[s_emit_idx++] = c;
        }
    } else {
#if BTRON_HOSTED
        putchar(c);
        fflush(stdout);
#else
        (void)c;
#endif
    }
}

static void init_system_devtree(ForthVM *vm) {
    FCodeNode *root = forth_dev_find(vm, "/");
    if (!root) root = forth_dev_create(vm, "/", NULL);
    if (!root) return;
    vm->active_node = root;

    static const char sys_type[] = "boot-firmware";
    static const char sys_model[] = "B-System / Sakamura T-Kernel 2.0 Engine";
    forth_dev_set_prop(root, "device_type", sys_type, (uint16_t)strlen(sys_type));
    forth_dev_set_prop(root, "model", sys_model, (uint16_t)strlen(sys_model));

    FCodeNode *cpus = forth_dev_create(vm, "cpus", root);
    if (cpus) {
#if defined(__aarch64__)
        static const char cpu_model[] = "AArch64 Core (ARMv8-A)";
#elif defined(__x86_64__)
        static const char cpu_model[] = "x86_64 SMP Core (Kota Uchida Engine)";
#elif defined(__arm__)
        static const char cpu_model[] = "ARM32 Core (ARM1136 / Cortex-A7)";
#elif defined(__mips__)
        static const char cpu_model[] = "MIPS R5900 (Emotion Engine)";
#else
        static const char cpu_model[] = "Generic Microprocessor";
#endif
        static const char cpus_type[] = "cpus";
        forth_dev_set_prop(cpus, "device_type", cpus_type, (uint16_t)strlen(cpus_type));
        FCodeNode *cpu0 = forth_dev_create(vm, "cpu@0", cpus);
        if (cpu0) {
            forth_dev_set_prop(cpu0, "model", cpu_model, (uint16_t)strlen(cpu_model));
            static const char cpu_status[] = "running";
            forth_dev_set_prop(cpu0, "status", cpu_status, (uint16_t)strlen(cpu_status));
        }
    }

    FCodeNode *mem = forth_dev_create(vm, "memory@0", root);
    if (mem) {
        static const uint32_t mem_size = (uint32_t)FORTH_ARENA_MAX;
        forth_dev_set_prop(mem, "reg", &mem_size, sizeof(mem_size));
        static const char mem_model[] = "Zero-heap Arena / BTRON Linear Space";
        forth_dev_set_prop(mem, "model", mem_model, (uint16_t)strlen(mem_model));
    }

    FCodeNode *kernel = forth_dev_create(vm, "kernel", root);
    if (kernel) {
        static const char kern_type[] = "microkernel";
        static const char kern_model[] = "Sakamura T-Kernel 2.0 RTOS";
        forth_dev_set_prop(kernel, "device_type", kern_type, (uint16_t)strlen(kern_type));
        forth_dev_set_prop(kernel, "model", kern_model, (uint16_t)strlen(kern_model));

        FCodeNode *tasks = forth_dev_create(vm, "tasks", kernel);
        if (tasks) {
            static const char task_model[] = "ITRON / T-Kernel Task Subsystem";
            forth_dev_set_prop(tasks, "model", task_model, (uint16_t)strlen(task_model));
        }
        FCodeNode *sem = forth_dev_create(vm, "semaphores", kernel);
        if (sem) {
            static const char sem_model[] = "Sync Semaphores & Mutexes";
            forth_dev_set_prop(sem, "model", sem_model, (uint16_t)strlen(sem_model));
        }
        FCodeNode *timer = forth_dev_create(vm, "timer", kernel);
        if (timer) {
            static const char timer_model[] = "System RTC (1000 Hz Tick)";
            forth_dev_set_prop(timer, "model", timer_model, (uint16_t)strlen(timer_model));
        }
    }

    FCodeNode *devices = forth_dev_create(vm, "devices", root);
    if (devices) {
        static const char dev_type[] = "bus";
        static const char dev_model[] = "B-System I/O Bus & Peripherals";
        forth_dev_set_prop(devices, "device_type", dev_type, (uint16_t)strlen(dev_type));
        forth_dev_set_prop(devices, "model", dev_model, (uint16_t)strlen(dev_model));

        FCodeNode *disp = forth_dev_create(vm, "display", devices);
        if (disp) {
            static const char disp_model[] = "VGA 32-bpp Linear Framebuffer";
            forth_dev_set_prop(disp, "model", disp_model, (uint16_t)strlen(disp_model));
        }
        FCodeNode *kbd = forth_dev_create(vm, "keyboard", devices);
        if (kbd) {
            static const char kbd_model[] = "TRON / JIS Keyboard Subsystem";
            forth_dev_set_prop(kbd, "model", kbd_model, (uint16_t)strlen(kbd_model));
        }
        FCodeNode *mouse = forth_dev_create(vm, "mouse", devices);
        if (mouse) {
            static const char mouse_model[] = "2-Button / 3-Button Pointer Device";
            forth_dev_set_prop(mouse, "model", mouse_model, (uint16_t)strlen(mouse_model));
        }
        FCodeNode *storage = forth_dev_create(vm, "storage", devices);
        if (storage) {
            static const char storage_model[] = "HFDS Real Body Storage";
            forth_dev_set_prop(storage, "model", storage_model, (uint16_t)strlen(storage_model));

            FCodeNode *vsys = forth_dev_create(vm, "vol@sys", storage);
            if (vsys) {
                static const char vsys_model[] = "Mounted /SYS (B-FS Volume 1)";
                forth_dev_set_prop(vsys, "model", vsys_model, (uint16_t)strlen(vsys_model));
            }
            FCodeNode *vanders = forth_dev_create(vm, "vol@anders", storage);
            if (vanders) {
                static const char vanders_model[] = "Mounted /ANDERS (B-FS Volume 2)";
                forth_dev_set_prop(vanders, "model", vanders_model, (uint16_t)strlen(vanders_model));
            }
        }
    }
}

static void clu_forth_reset_vm(void) {
    ForthVMConfig cfg = forth_vm_default_config(&s_forth_bufs);
    forth_fbc_reset_modules();
    forth_vm_init_with_config(&s_forth_vm, &cfg);
    s_forth_vm.emit_fn = clu_forth_emit;
    s_forth_vm.key_q_fn = clu_forth_key_q;
    s_forth_vm.key_fn = clu_forth_key;
#if FORTH_ENABLE_WINDOW
    s_forth_vm.include_fn = clu_forth_include_file;
    s_forth_vm.file_read_fn = clu_forth_file_read;
    s_forth_vm.wnd_open_fn = clu_forth_wnd_open;
    s_forth_vm.wnd_close_fn = clu_forth_wnd_close;
    s_forth_vm.wnd_pixel_fn = clu_forth_wnd_pixel;
    s_forth_vm.wnd_vline_fn = clu_forth_wnd_vline;
    s_forth_vm.wnd_rect_fn = clu_forth_wnd_rect;
    s_forth_vm.wnd_clear_fn = clu_forth_wnd_clear;
    s_forth_vm.wnd_update_fn = clu_forth_wnd_update;
    s_forth_vm.wnd_size_fn = clu_forth_wnd_size;
    s_forth_vm.wnd_on_paint_fn = clu_forth_wnd_on_paint;
    s_forth_vm.ms_fn = clu_forth_ms;
    s_forth_vm.cab_open_fn = clu_forth_cab_open;
    s_forth_vm.cab_place_fn = clu_forth_cab_place;
    s_forth_vm.cab_count_fn = clu_forth_cab_count;
    s_forth_vm.cab_item_size_fn = clu_forth_cab_item_size;
    s_forth_vm.cab_sel_clear_fn = clu_forth_cab_sel_clear;
    s_forth_vm.cab_sel_add_fn = clu_forth_cab_sel_add;
    s_forth_vm.cab_copy_sel_fn = clu_forth_cab_copy_sel;
    s_forth_vm.copy_status_fn = clu_forth_copy_status;
    s_forth_vm.vol_info_fn = clu_forth_vol_info;
    s_forth_vm.vol_check_fn = clu_forth_vol_check;
    s_forth_vm.vol_clean_fn = clu_forth_vol_clean;
#endif
#if FORTH_ENABLE_DEVTREE
    init_system_devtree(&s_forth_vm);
#endif
    s_vm_initialized = 1;
}

static void clu_forth_init_vm(void) {
    if (!s_vm_initialized) {
        clu_forth_reset_vm();
    }
}

/* ── Shell: forthc compiles, forth runs a raw .fbc ──────────────── */

static void forth_say(const char *msg, COLOR col) {
    if (s_clu_out) s_clu_out(msg, col, s_clu_ud);
#if BTRON_HOSTED
    else if (msg) fprintf(stderr, "%s\n", msg);
#else
    (void)msg; (void)col;
#endif
}

static const char *forth_skip_ws(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r') s++;
    return s;
}

static int forth_starts_word(const char *s, const char *w) {
    size_t n = strlen(w);
    if (forth_strncasecmp(s, w, n) != 0) return 0;
    return s[n] == '\0' || s[n] == ' ' || s[n] == '\t' || s[n] == '\r';
}

static int forth_line_defines(const char *s, int *in_colon) {
    const char *second;
    s = forth_skip_ws(s);
    if (*in_colon) {
        if (strchr(s, ';') != NULL) *in_colon = 0;
        return 1;
    }
    if (s[0] == ':') {
        if (strchr(s, ';') == NULL) *in_colon = 1;
        return 1;
    }
    if (forth_starts_word(s, "variable") || forth_starts_word(s, "constant") ||
        forth_starts_word(s, "create")) return 1;
    second = s;
    while (*second && *second != ' ' && *second != '\t' && *second != '\r') second++;
    second = forth_skip_ws(second);
    if (forth_starts_word(second, "variable") || forth_starts_word(second, "constant") ||
        forth_starts_word(second, "create")) return 1;
    return 0;
}

/* A one-word line is a program launch (MARS, MANDELBROT). */
static int forth_line_is_launch(const char *s) {
    const char *e;
    s = forth_skip_ws(s);
    if (*s == '\0' || *s == '\\' || *s == '(' || *s == ':') return 0;
    e = s;
    while (*e && *e != ' ' && *e != '\t' && *e != '\r' && *e != '\\') e++;
    if (e == s) return 0;
    e = forth_skip_ws(e);
    if (*e == '\\') return 1;
    return *e == '\0';
}

static int forth_span_is_launch(const char *s, size_t n) {
    char tmp[160];
    size_t c = n;
    if (c >= sizeof(tmp)) c = sizeof(tmp) - 1;
    memcpy(tmp, s, c);
    tmp[c] = '\0';
    while (c > 0 && (tmp[c - 1] == '\r' || tmp[c - 1] == ' ' || tmp[c - 1] == '\t')) {
        tmp[--c] = '\0';
    }
    return forth_line_is_launch(tmp);
}

static int forth_boot_add(size_t *used, const char *line) {
    size_t n = strlen(line);
    if (*used + n + 2 > sizeof(s_forth_boot)) return -1;
    memcpy(s_forth_boot + *used, line, n);
    *used += n;
    s_forth_boot[(*used)++] = '\n';
    s_forth_boot[*used] = '\0';
    return 0;
}

static void forth_copy_arg(const char *args, char *dst, size_t cap) {
    const char *s;
    size_t n;
    if (!dst || cap == 0) return;
    s = args ? forth_skip_ws(args) : "";
    n = strlen(s);
    if (n >= cap) n = cap - 1;
    memcpy(dst, s, n);
    dst[n] = '\0';
    while (n > 0 && (dst[n - 1] == ' ' || dst[n - 1] == '\t' ||
                     dst[n - 1] == '\r' || dst[n - 1] == '\n')) {
        dst[--n] = '\0';
    }
}

static int forth_has_suffix(const char *s, const char *suf) {
    size_t n;
    size_t m;
    if (!s || !suf) return 0;
    n = strlen(s);
    m = strlen(suf);
    if (n <= m) return 0;
    return strcmp(s + n - m, suf) == 0;
}

static int forth_is_source_path(const char *s) {
    return forth_has_suffix(s, ".fth") || forth_has_suffix(s, ".fcode") ||
           forth_has_suffix(s, ".bsf") || forth_has_suffix(s, ".brf") ||
           forth_has_suffix(s, ".bmf") || forth_has_suffix(s, ".ps");
}

static size_t s_forth_shadow_n;

/* Remember the image size for the shell line. Shadow itself stays 0/-1. */
static int forth_shadow_sized(ForthVM *vm, const ForthVMMark *mark, const char *path,
                              const char *boot, size_t boot_len) {
    int ext;
    char sib[256];
    size_t n = 0;
    int stored;
    int mirrored;
    s_forth_shadow_n = 0;
    ext = forth_src_ext_len(path);
    if (ext == 0) return 0;
    if (forth_fbc_sibling(path, ext, sib, sizeof(sib)) != 0) return -1;
    if (forth_fbc_save(vm, mark, s_forth_image, sizeof(s_forth_image), &n, boot, boot_len) != 0 ||
        n == 0) return -1;
    s_forth_shadow_n = n;
    stored = vfs_store_file(sib, (const char *)s_forth_image, n);
    mirrored = forth_fbc_host_mirror(sib, s_forth_image, n);
    return (stored == 0 || mirrored != 0) ? 0 : -1;
}

static int clu_forth_compile_file(ForthVM *vm, const char *path) {
    size_t got = 0;
    size_t off;
    size_t launch_at;
    size_t boot_n;
    int saw_launch;
    int in_colon;
    int read_ok = 0;
    char used[256];
    ForthVMMark mark;

    used[0] = '\0';
    if (vfs_read_file(path, s_forth_text, sizeof(s_forth_text) - 1, &got) == 0 && got > 0) {
        read_ok = 1;
        snprintf(used, sizeof(used), "%s", path);
    } else if (path[0] != '/') {
        char sys_path[256];
        snprintf(sys_path, sizeof(sys_path), "/SYS/%s", path);
        if (vfs_read_file(sys_path, s_forth_text, sizeof(s_forth_text) - 1, &got) == 0 && got > 0) {
            read_ok = 1;
            snprintf(used, sizeof(used), "%s", sys_path);
        }
    }
    if (!read_ok && forth_host_read(path, s_forth_text, sizeof(s_forth_text) - 1, &got) == 0) {
        read_ok = 1;
    }
    if (!read_ok) {
        char msg[160];
        snprintf(msg, sizeof(msg), "forthc: cannot open '%s'", path);
        forth_say(msg, COLOR_RED);
        return -1;
    }
    s_forth_text[got] = '\0';
    if (used[0] == '\0') {
        if (path[0] == '/') snprintf(used, sizeof(used), "%s", path);
        else snprintf(used, sizeof(used), "/SYS/%s", path);
    }

    launch_at = (size_t)-1;
    saw_launch = 0;
    off = 0;
    while (s_forth_text[off] != '\0') {
        size_t start = off;
        while (s_forth_text[off] != '\0' && s_forth_text[off] != '\n' && s_forth_text[off] != '\r') off++;
        if (forth_span_is_launch(s_forth_text + start, off - start)) {
            launch_at = start;
            saw_launch = 1;
        }
        if (s_forth_text[off] == '\r') off++;
        if (s_forth_text[off] == '\n') off++;
    }
    (void)saw_launch;

    forth_vm_mark(vm, &mark);
    vm->last_error = 0;
    vm->halted = false;
    in_colon = 0;
    boot_n = 0;
    s_forth_boot[0] = '\0';
    off = 0;
    while (s_forth_text[off] != '\0' && !vm->halted) {
        size_t start = off;
        char saved;
        const char *body;
        int defines;
        while (s_forth_text[off] != '\0' && s_forth_text[off] != '\n' && s_forth_text[off] != '\r') off++;
        saved = s_forth_text[off];
        s_forth_text[off] = '\0';
        body = forth_skip_ws(s_forth_text + start);
        if (start != launch_at && body[0] != '\0') {
            char line[512];
            size_t ln = strlen(body);
            if (ln >= sizeof(line)) ln = sizeof(line) - 1;
            memcpy(line, body, ln);
            line[ln] = '\0';
            defines = forth_line_defines(line, &in_colon);
            if (!defines && line[0] != '\\' && line[0] != '(') {
                if (forth_boot_add(&boot_n, line) != 0) {
                    forth_say("forthc: prelude does not fit", COLOR_RED);
                    s_forth_text[off] = saved;
                    return -1;
                }
            }
            forth_eval(vm, s_forth_text + start);
            if (vm->last_error != 0) {
                s_forth_text[off] = saved;
                forth_say("forthc: compile failed", COLOR_RED);
                return -1;
            }
        }
        s_forth_text[off] = saved;
        if (s_forth_text[off] == '\r') off++;
        if (s_forth_text[off] == '\n') off++;
    }
    clu_forth_flush();
    if (vm->state) {
        forth_say("forthc: unterminated colon definition", COLOR_RED);
        return -1;
    }
    if (forth_shadow_sized(vm, &mark, used, s_forth_boot, boot_n) != 0) {
        forth_say("forthc: FBC image was not written", COLOR_YELLOW);
        return -1;
    }
    return 0;
}

static int fbc_entry_name(const uint8_t *src, size_t len, char *dst, size_t cap) {
    FbcCur cur;
    char name[32];
    const uint8_t *body = NULL;
    uint16_t blen = 0;
    uint32_t tail = 0;
    if (!dst || cap == 0) return -1;
    dst[0] = '\0';
    if (fbc_open(&cur, src, len) != 0) return -1;
    while (cur.index < cur.nwords) {
        uint16_t idx = cur.index;
        if (fbc_next(&cur, name, sizeof(name), &body, &blen, NULL, &tail) != 0) return -1;
        if (idx == cur.entry_index) rt_strscpy(dst, name, cap);
    }
    return fbc_finish(&cur, NULL);
}

static int clu_forth_run_fbc(ForthVM *vm, const char *path) {
    size_t n = 0;
    char entry[32];
    char msg[160];
    forth_cell_t xt;
    char *p;

    if (forth_read_bytes(path, s_forth_image, sizeof(s_forth_image), &n) != 0) {
        snprintf(msg, sizeof(msg), "forth: cannot open '%s'", path);
        forth_say(msg, COLOR_RED);
        return -1;
    }
    clu_forth_reset_vm();
    vm = &s_forth_vm;
    if (forth_fbc_load(vm, s_forth_image, n, entry, sizeof(entry)) != 0) {
        forth_say("forth: bad FBC image", COLOR_RED);
        return -1;
    }
    if (forth_fbc_prelude(s_forth_image, n, s_forth_boot, sizeof(s_forth_boot)) != 0) {
        forth_say("forth: bad FBC prelude", COLOR_RED);
        return -1;
    }
    p = s_forth_boot;
    vm->last_error = 0;
    while (*p && !vm->halted) {
        char *start = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        if (*p == '\r' || *p == '\n') {
            *p++ = '\0';
            if (*p == '\n') p++;
        }
        if (start[0] != '\0') forth_eval(vm, start);
        if (vm->last_error != 0) {
            forth_say("forth: prelude failed", COLOR_RED);
            clu_forth_flush();
            return -1;
        }
    }
    if (entry[0] == '\0') {
        forth_say("forth: image has no entry word", COLOR_YELLOW);
        clu_forth_flush();
        return 0;
    }
    xt = forth_find_xt(vm, entry);
    if (xt < 0) {
        snprintf(msg, sizeof(msg), "forth: entry %s is missing", entry);
        forth_say(msg, COLOR_RED);
        return -1;
    }
    forth_vm_reset_stacks(vm);
    if (forth_exec_xt(vm, xt) != 0) {
        clu_forth_flush();
        return -1;
    }
    clu_forth_flush();
    return 0;
}

static int forth_open_image(const char *path, size_t *out_n) {
    size_t n = 0;
    char msg[160];
    if (forth_read_bytes(path, s_forth_image, sizeof(s_forth_image), &n) != 0) {
        snprintf(msg, sizeof(msg), "forth: cannot open '%s'", path);
        forth_say(msg, COLOR_RED);
        return -1;
    }
    if (out_n) *out_n = n;
    return 0;
}

static void clu_forth_dis_file(const char *path) {
    FbcCur cur;
    size_t n = 0;
    size_t at = 0;
    if (forth_open_image(path, &n) != 0) return;
    if (fbc_open(&cur, s_forth_image, n) != 0) {
        forth_say("forthdis: bad FBC image", COLOR_RED);
        return;
    }
    while (at < n) {
        char line[192];
        size_t step = 0;
        if (forth_disassemble_at(s_forth_image, n, at, line, sizeof line, &step) != 0 ||
            step == 0 || step > n - at) {
            forth_say("forthdis: truncated image", COLOR_RED);
            return;
        }
        forth_say(line, COLOR_LTGRAY);
        at += step;
    }
}

#define FBC_VDEPTH   6
#define FBC_DEP_CAP  4096
#define FBC_MEMO_MAX 64
#define FBC_CALL_MAX 40

static uint8_t s_dep[FBC_VDEPTH][FBC_DEP_CAP];
static FbcCur s_vcur[FBC_VDEPTH];

typedef struct {
    char path[FBC_MOD_PATH];
    char name[32];
    int16_t depth;
    uint8_t indent;
    uint8_t state;
    uint8_t printed;
} FbcMemo;

static FbcMemo s_memo[FBC_MEMO_MAX];
static int s_nmemo;
static int s_ext_n;
static char s_last_err[80];
static int16_t s_eff[FBC_VDEPTH][FORTH_FBC_MAX_WORDS];
static uint16_t s_toks[FBC_VDEPTH][FBC_CALL_MAX];
static ForthTokFx s_fx[FBC_VDEPTH][FBC_CALL_MAX];

static int fbc_streq(const char *a, const char *b) {
    size_t i = 0;
    if (!a || !b) return 0;
    while (a[i] != '\0' && a[i] == b[i]) i++;
    return a[i] == b[i];
}

static void fbc_say_word(int indent, const char *name, const char *path, const char *status, int bad) {
    char line[192];
    char pad[16];
    int n;
    int i;
    if (!name) name = "?";
    if (!status) status = "rejected";
    n = 2 + indent * 2;
    if (n > 12) n = 12;
    if (n < 0) n = 0;
    for (i = 0; i < n; i++) pad[i] = ' ';
    pad[n] = '\0';
    if (path && path[0] != '\0') {
        rt_snprintf(line, sizeof line, "%s%s  %s  %s", pad, name, path, status);
    } else {
        rt_snprintf(line, sizeof line, "%s%s  %s", pad, name, status);
    }
    forth_say(line, bad ? COLOR_YELLOW : COLOR_GREEN);
}

static int fbc_memo_find(const char *path, const char *name) {
    int i;
    for (i = 0; i < s_nmemo; i++) {
        if (fbc_streq(s_memo[i].path, path) && fbc_streq(s_memo[i].name, name)) return i;
    }
    return -1;
}

static int fbc_atom_copy(const FbcCur *c, uint16_t ai, char *dst, size_t cap) {
    uint8_t tag;
    uint8_t alen;
    const uint8_t *bytes;
    if (!c || !dst || cap == 0 || ai >= c->natoms) return -1;
    if (fbc_cur_atom(c, ai, &tag, &alen, &bytes) != 0 || tag != 1) return -1;
    if ((size_t)alen + 1 > cap || alen == 0) return -1;
    rt_memcpy_scalar(dst, bytes, alen);
    dst[alen] = '\0';
    return 0;
}

static int fbc_tok_in_image(const FbcCur *c, uint16_t tok) {
    if (!c || c->user_base == 0xFFFF || tok < c->user_base) return 0;
    return (uint16_t)(tok - c->user_base) < c->nwords;
}

static int fbc_imp_find(const FbcCur *c, uint16_t tok) {
    uint16_t i;
    if (!c) return -1;
    for (i = 0; i < c->nimports; i++) {
        if (c->imports[i].token == tok) return (int)i;
    }
    return -1;
}

static int fbc_collect_users(const uint8_t *code, uint16_t len, uint16_t *toks, int max) {
    size_t i = 0;
    int n = 0;
    if (!code || !toks || max <= 0) return -1;
    while (i < len) {
        int is_exit = 0;
        size_t next = forth_fcode_step(code, len, i, &is_exit);
        uint8_t op;
        if (next == 0 || next <= i) return -1;
        op = code[i];
        if (op >= FORTH_TOK_PFX_USER0 && op <= FORTH_TOK_PFX_USER7 && next >= i + 2) {
            uint16_t tok = (uint16_t)(((uint16_t)(op - FORTH_TOK_PFX_USER0) << 8) | code[i + 1]);
            int k;
            int seen = 0;
            for (k = 0; k < n; k++) {
                if (toks[k] == tok) seen = 1;
            }
            if (!seen && n < max) toks[n++] = tok;
        }
        i = next;
        (void)is_exit;
    }
    return n;
}

static int fbc_check_words(int depth, const uint8_t *src, size_t len,
                           const char *want, int *words, int *fails, int32_t *out_d);
static int fbc_verify_external(const char *path, const char *name, int depth, int32_t *out_d);

static int fbc_verify_external(const char *path, const char *name, int depth, int32_t *out_d) {
    int mi;
    size_t n = 0;
    size_t pl;
    char opened[160];
    int rc;
    const char *st;
    if (!path || !name || path[0] == '\0') return -1;
    mi = fbc_memo_find(path, name);
    if (mi >= 0) {
        if (s_memo[mi].state == 1) {
            if (!s_memo[mi].printed) {
                fbc_say_word(s_memo[mi].indent, name, path, "recursive", 1);
                s_memo[mi].printed = 1;
                s_ext_n++;
            }
            return -1;
        }
        if (s_memo[mi].state == 2) {
            if (out_d) *out_d = s_memo[mi].depth;
            return 0;
        }
        return -1;
    }
    if (s_nmemo >= FBC_MEMO_MAX || depth <= 0 || depth >= FBC_VDEPTH) {
        fbc_say_word(depth > 0 ? depth : 1, name, path, "recursive", 1);
        s_ext_n++;
        return -1;
    }
    mi = s_nmemo++;
    rt_strscpy(s_memo[mi].path, path, sizeof s_memo[mi].path);
    rt_strscpy(s_memo[mi].name, name, sizeof s_memo[mi].name);
    s_memo[mi].depth = 0;
    s_memo[mi].indent = (uint8_t)depth;
    s_memo[mi].state = 1;
    s_memo[mi].printed = 0;
    pl = rt_strlen(path);
    if (pl < 4 || !fbc_suffix(path, pl, ".fbc")) {
        fbc_say_word(depth, name, path, "missing", 1);
        s_memo[mi].printed = 1;
        s_memo[mi].state = 3;
        s_ext_n++;
        return -1;
    }
    if (path[0] == '/') rt_strscpy(opened, path, sizeof opened);
    else rt_snprintf(opened, sizeof opened, "/SYS/%s", path);
    if (forth_read_bytes(opened, s_dep[depth], FBC_DEP_CAP, &n) != 0 || n == 0) {
        fbc_say_word(depth, name, path, "missing", 1);
        s_memo[mi].printed = 1;
        s_memo[mi].state = 3;
        s_ext_n++;
        return -1;
    }
    rc = fbc_check_words(depth, s_dep[depth], n, name, NULL, NULL, out_d);
    if (rc != 0) {
        st = "user token";
        if (rc == -2) st = "external";
        else if (rc == -4) st = "missing";
        else if (rc == -3) st = s_last_err[0] ? s_last_err : "rejected";
        if (!s_memo[mi].printed) {
            fbc_say_word(depth, name, path, st, 1);
            s_memo[mi].printed = 1;
            s_ext_n++;
        }
        s_memo[mi].state = 3;
        return -1;
    }
    if (out_d && *out_d >= -32768 && *out_d <= 32767) s_memo[mi].depth = (int16_t)*out_d;
    if (!s_memo[mi].printed) {
        fbc_say_word(depth, name, path, "ok", 0);
        s_memo[mi].printed = 1;
        s_ext_n++;
    }
    s_memo[mi].state = 2;
    return 0;
}

static int fbc_check_words(int depth, const uint8_t *src, size_t len,
                           const char *want, int *words, int *fails, int32_t *out_d) {
    FbcCur *cur;
    int16_t *eff;
    int ei;
    char err[80];
    if (depth < 0 || depth >= FBC_VDEPTH || !src) return -1;
    cur = &s_vcur[depth];
    eff = s_eff[depth];
    if (fbc_open(cur, src, len) != 0) return want ? -4 : -1;
    for (ei = 0; ei < FORTH_FBC_MAX_WORDS; ei++) eff[ei] = 32767;
    while (cur->index < cur->nwords) {
        char name[32];
        const uint8_t *body = NULL;
        const uint8_t *rawb = NULL;
        uint16_t comp = 0;
        uint16_t raw = 0;
        uint16_t rawn = 0;
        uint32_t tail = 0;
        uint16_t word_index;
        uint16_t *toks;
        int ntok;
        int t;
        ForthTokFx *fx;
        uint16_t fx_n = 0;
        int ext_fail = 0;
        int32_t stack_d = 0;
        int show;
        word_index = cur->index;
        toks = s_toks[depth];
        fx = s_fx[depth];
        if (fbc_next(cur, name, sizeof name, &body, &comp, &raw, &tail) != 0) return -5;
        show = (want == NULL) || fbc_streq(want, name);
        if (fbc_materialize(cur, body, comp, raw, &rawb, &rawn) != 0) return -5;
        ntok = fbc_collect_users(rawb, rawn, toks, FBC_CALL_MAX);
        if (ntok < 0) {
            if (want == NULL) {
                if (words) (*words)++;
                if (fails) (*fails)++;
                fbc_say_word(0, name, NULL, "truncated", 1);
                continue;
            }
            rt_strscpy(s_last_err, "truncated", sizeof s_last_err);
            return -3;
        }
        for (t = 0; t < ntok; t++) {
            int imp;
            char mpath[96];
            char mname[32];
            int32_t cd = 0;
            if (fbc_tok_in_image(cur, toks[t])) continue;
            imp = fbc_imp_find(cur, toks[t]);
            if (imp < 0) continue;
            if (fbc_atom_copy(cur, cur->imports[imp].mod_atom, mpath, sizeof mpath) != 0 ||
                fbc_atom_copy(cur, cur->imports[imp].name_atom, mname, sizeof mname) != 0 ||
                depth + 1 >= FBC_VDEPTH ||
                fbc_verify_external(mpath, mname, depth + 1, &cd) != 0) {
                ext_fail = 1;
                continue;
            }
            if (fx_n < FBC_CALL_MAX && cd >= -32768 && cd <= 32767) {
                fx[fx_n].token = toks[t];
                fx[fx_n].depth = (int16_t)cd;
                fx_n++;
            }
        }
        if (fbc_materialize(cur, body, comp, raw, &rawb, &rawn) != 0) return -5;
        err[0] = '\0';
        if (want == NULL && words) (*words)++;
        if (ext_fail) {
            if (show) {
                if (want == NULL) {
                    if (fails) (*fails)++;
                    fbc_say_word(0, name, NULL, "external", 1);
                } else {
                    return -2;
                }
            }
            (void)tail;
            continue;
        }
        if (!rawb || forth_verify_body_env(rawb, rawn, err, sizeof err,
                                           eff, cur->user_base, word_index,
                                           fx, fx_n, &stack_d) != 0) {
            if (show) {
                if (want == NULL) {
                    if (fails) (*fails)++;
                    fbc_say_word(0, name, NULL, err[0] ? err : "rejected", 1);
                } else {
                    rt_strscpy(s_last_err, err[0] ? err : "rejected", sizeof s_last_err);
                    return -3;
                }
            }
            continue;
        }
        if (word_index < FORTH_FBC_MAX_WORDS && stack_d >= -32768 && stack_d <= 32767) {
            eff[word_index] = (int16_t)stack_d;
        }
        if (want == NULL) {
            fbc_say_word(0, name, NULL, "ok", 0);
        } else if (show) {
            if (out_d) *out_d = stack_d;
            return 0;
        }
        (void)tail;
    }
    if (fbc_finish(cur, NULL) != 0) return -5;
    if (want != NULL) return -1;
    return 0;
}

static void clu_forth_verify_file(const char *path) {
    size_t n = 0;
    int words = 0;
    int fails = 0;
    int rc;
    char line[160];
    if (forth_open_image(path, &n) != 0) return;
    s_nmemo = 0;
    s_ext_n = 0;
    s_last_err[0] = '\0';
    rc = fbc_check_words(0, s_forth_image, n, NULL, &words, &fails, NULL);
    if (rc == -1) {
        forth_say("forthv: bad FBC image", COLOR_RED);
        return;
    }
    if (rc != 0) {
        forth_say("forthv: truncated image", COLOR_RED);
        return;
    }
    rt_snprintf(line, sizeof line, "forthv: %d words, %d external, %d rejected",
                words, s_ext_n, fails);
    forth_say(line, fails ? COLOR_YELLOW : COLOR_GREEN);
}

static void forth_start_image(const char *path) {
    char msg[280];
    T_CTSK ctsk;
    if (s_forth_task_running) {
        forth_say("forth: a script task is already running", COLOR_YELLOW);
        return;
    }
    strncpy(s_forth_script_path, path, sizeof(s_forth_script_path) - 1);
    s_forth_script_path[sizeof(s_forth_script_path) - 1] = '\0';
    s_forth_job_fbc = 1;
    s_forth_task_owner = s_clu_ud;
    s_forth_task_out   = s_clu_out;
    s_forth_task_ctx   = forth_active_ctx();
    s_forth_vm.halted = false;
    memset(&ctsk, 0, sizeof(ctsk));
    ctsk.exinf = 0;
    ctsk.tskatr = TA_HLNG;
    ctsk.task = forth_worker_task;
    ctsk.itskpri = 10;
    ctsk.stksz = 32768;
    ctsk.name = "forth_task";
    s_forth_tskid = cre_tsk(&ctsk);
    if (s_forth_tskid > 0) {
        sta_tsk(s_forth_tskid, 0);
        snprintf(msg, sizeof(msg), "Forth image started [task %d]: %s", (int)s_forth_tskid, path);
        forth_say(msg, COLOR_GREEN);
    } else {
        s_forth_task_owner = NULL;
        s_forth_task_ctx = NULL;
        s_forth_task_out = NULL;
        (void)clu_forth_run_fbc(&s_forth_vm, path);
    }
}

/* ── CLU Shell Command Entry Point ──────────────────────────────── */
void clu_cmd_forth(const char *args, ShellOutputFn out, void *ud) {
    char path[256];
    char msg[320];
    s_clu_out = out;
    s_clu_ud = ud;
    clu_forth_init_vm();
    forth_copy_arg(args, path, sizeof(path));

    if (path[0] == '\0') {
        out("T-FW OpenFirmware / ANS Forth Engine (B-System CLU)", COLOR_CYAN, ud);
        snprintf(msg, sizeof(msg), "IEEE 1275 Device-Tree (%d-bit Cells, %d KB Arena)",
                 (int)(FORTH_CELL_SIZE * 8), (int)(FORTH_ARENA_MAX / 1024));
        out(msg, COLOR_LTGRAY, ud);
        out("Type WORDS or DEV-TREE for info.", COLOR_YELLOW, ud);
        out("Type 'bye' or 'exit' to return to shell.", COLOR_LTGRAY, ud);
        return;
    }
    if (forth_has_suffix(path, ".fbc")) {
        forth_start_image(path);
        return;
    }
    if (forth_is_source_path(path)) {
        snprintf(msg, sizeof(msg),
                 "forth: '%s' is source. Compile it with forthc, then run the .fbc.", path);
        forth_say(msg, COLOR_YELLOW);
        return;
    }
    forth_eval(&s_forth_vm, path);
    clu_forth_flush();
}

static int forthc_one(const char *path) {
    char sib[256];
    char msg[320];
    char entry[32];
    int ext;
    if (forth_has_suffix(path, ".bsf")) {
        char errb[160];
        errb[0] = '\0';
        if (bsf_shell_compile(path, errb, sizeof(errb)) != 0) {
            forth_say(errb[0] ? errb : "forthc: compile failed", COLOR_RED);
            return -1;
        }
        snprintf(msg, sizeof(msg), "forthc: wrote %s", errb[0] ? errb : path);
        forth_say(msg, COLOR_GREEN);
        return 0;
    }
    clu_forth_reset_vm();
    if (clu_forth_compile_file(&s_forth_vm, path) != 0) return -1;
    sib[0] = '\0';
    if (path[0] != '/') {
        char sys_path[256];
        snprintf(sys_path, sizeof(sys_path), "/SYS/%s", path);
        ext = forth_src_ext_len(sys_path);
        if (ext <= 0 || forth_fbc_sibling(sys_path, ext, sib, sizeof(sib)) != 0) sib[0] = '\0';
    } else {
        ext = forth_src_ext_len(path);
        if (ext <= 0 || forth_fbc_sibling(path, ext, sib, sizeof(sib)) != 0) sib[0] = '\0';
    }
    entry[0] = '\0';
    if (s_forth_shadow_n > 0) {
        (void)fbc_entry_name(s_forth_image, s_forth_shadow_n, entry, sizeof(entry));
    }
    if (sib[0] == '\0') snprintf(sib, sizeof(sib), "%s", path);
    if (entry[0] != '\0') {
        snprintf(msg, sizeof(msg), "forthc: wrote %s (%u bytes, entry %s)",
                 sib, (unsigned)s_forth_shadow_n, entry);
    } else {
        snprintf(msg, sizeof(msg), "forthc: wrote %s (%u bytes)",
                 sib, (unsigned)s_forth_shadow_n);
    }
    forth_say(msg, COLOR_GREEN);
    return 0;
}

static const char *forth_cwd(void) {
    if (g_cwd_path[0] != '\0') return g_cwd_path;
    return "/SYS";
}

static int forth_take_token(const char **ps, char *dst, size_t cap) {
    const char *s;
    size_t n = 0;
    if (!ps || !dst || cap == 0) return 0;
    s = forth_skip_ws(*ps);
    dst[0] = '\0';
    if (*s == '\0') { *ps = s; return 0; }
    if (*s == '"') {
        s++;
        while (*s && *s != '"' && n + 1 < cap) dst[n++] = *s++;
        if (*s == '"') s++;
    } else {
        while (*s && *s != ' ' && *s != '\t' && *s != '\r' && n + 1 < cap) dst[n++] = *s++;
    }
    dst[n] = '\0';
    *ps = s;
    return dst[0] != '\0';
}

static void forth_resolve_folder(const char *arg, char *dst, size_t cap) {
    const char *cwd;
    size_t n;
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!arg || arg[0] == '\0' || strcmp(arg, ".") == 0) {
        snprintf(dst, cap, "%s", forth_cwd());
        return;
    }
    if (arg[0] == '/') {
        snprintf(dst, cap, "%s", arg);
        return;
    }
    cwd = forth_cwd();
    n = strlen(cwd);
    if (n > 0 && cwd[n - 1] == '/') snprintf(dst, cap, "%s%s", cwd, arg);
    else snprintf(dst, cap, "%s/%s", cwd, arg);
}

static int forth_batch_push(int n, int *overflow, const char *name) {
    size_t len;
    if (!name || !forth_is_source_path(name)) return n;
    len = strlen(name);
    if (len == 0 || len >= FORTH_BATCH_NAME || n >= FORTH_BATCH_MAX) {
        if (overflow) *overflow = 1;
        return n;
    }
    memcpy(s_forth_batch[n], name, len + 1);
    return n + 1;
}

static int forth_list_vfs(const char *dir, int *n, int *overflow) {
    static VfsEntry ents[FORTH_BATCH_MAX];
    int c;
    int i;
    c = vfs_list_dir(dir, ents, FORTH_BATCH_MAX);
    if (c <= 0) return -1;
    if (c >= FORTH_BATCH_MAX && overflow) *overflow = 1;
    for (i = 0; i < c; i++) {
        if (ents[i].is_dir) continue;
        *n = forth_batch_push(*n, overflow, ents[i].name);
    }
    return 0;
}

#if BTRON_HOSTED
static int forth_list_host(const char *dir, int *n, int *overflow) {
    DIR *d;
    struct dirent *de;
    d = opendir(dir);
    if (!d) return -1;
    while ((de = readdir(d)) != NULL) {
        char path[512];
        struct stat st;
        if (de->d_name[0] == '\0' || de->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        *n = forth_batch_push(*n, overflow, de->d_name);
    }
    closedir(d);
    return 0;
}
#endif

static int forth_fill_folder(const char *dir, int *n, int *overflow) {
    if (forth_list_vfs(dir, n, overflow) == 0) return 0;
#if BTRON_HOSTED
    if (forth_list_host(dir, n, overflow) == 0) return 0;
#endif
    return -1;
}

static void forth_batch_sort(int n) {
    int i;
    for (i = 1; i < n; i++) {
        char tmp[FORTH_BATCH_NAME];
        int j;
        memcpy(tmp, s_forth_batch[i], FORTH_BATCH_NAME);
        j = i - 1;
        while (j >= 0 && strcmp(s_forth_batch[j], tmp) > 0) {
            memcpy(s_forth_batch[j + 1], s_forth_batch[j], FORTH_BATCH_NAME);
            j--;
        }
        memcpy(s_forth_batch[j + 1], tmp, FORTH_BATCH_NAME);
    }
}

static void forth_compile_folder(const char *arg) {
    char resolved[256];
    char opened[256];
    char full[256];
    char msg[320];
    int n = 0;
    int overflow = 0;
    int ok = 0;
    int failed = 0;
    int i;
    forth_resolve_folder(arg, resolved, sizeof(resolved));
    if (forth_fill_folder(resolved, &n, &overflow) == 0) {
        snprintf(opened, sizeof(opened), "%s", resolved);
    } else if (arg && arg[0] != '\0' && arg[0] != '/' && strcmp(arg, ".") != 0 &&
               forth_fill_folder(arg, &n, &overflow) == 0) {
        snprintf(opened, sizeof(opened), "%s", arg);
    } else {
        snprintf(msg, sizeof(msg), "forthc: cannot open folder '%s'", arg ? arg : ".");
        forth_say(msg, COLOR_RED);
        return;
    }
    if (n == 0) {
        snprintf(msg, sizeof(msg), "forthc: no Forth sources in %s", opened);
        forth_say(msg, COLOR_YELLOW);
        return;
    }
    forth_batch_sort(n);
    for (i = 0; i < n; i++) {
        size_t dn = strlen(opened);
        if (dn > 0 && opened[dn - 1] == '/') {
            snprintf(full, sizeof(full), "%s%s", opened, s_forth_batch[i]);
        } else {
            snprintf(full, sizeof(full), "%s/%s", opened, s_forth_batch[i]);
        }
        if (forthc_one(full) == 0) ok++;
        else failed++;
    }
    if (n > 1 || failed || overflow) {
        snprintf(msg, sizeof(msg), "forthc: %d compiled, %d failed%s",
                 ok, failed, overflow ? " (list truncated)" : "");
        forth_say(msg, failed || overflow ? COLOR_YELLOW : COLOR_GREEN);
    }
}

static void forthc_usage(void) {
    forth_say("forthc: usage: forthc /SYS/mars.fth | forthc --folder .", COLOR_YELLOW);
}

void clu_cmd_forthc(const char *args, ShellOutputFn out, void *ud) {
    char path[256];
    const char *p;
    s_clu_out = out;
    s_clu_ud = ud;
    clu_forth_init_vm();
    p = args ? forth_skip_ws(args) : "";
    if (strncmp(p, "--folder", 8) == 0 &&
        (p[8] == '\0' || p[8] == ' ' || p[8] == '\t')) {
        char folder[256];
        p += 8;
        if (!forth_take_token(&p, folder, sizeof(folder))) {
            forthc_usage();
            return;
        }
        if (s_forth_task_running) {
            forth_say("forthc: a script task is already running", COLOR_YELLOW);
            return;
        }
        forth_compile_folder(folder);
        return;
    }
    forth_copy_arg(args, path, sizeof(path));
    if (!forth_is_source_path(path)) {
        forthc_usage();
        return;
    }
    if (s_forth_task_running) {
        forth_say("forthc: a script task is already running", COLOR_YELLOW);
        return;
    }
    (void)forthc_one(path);
}

void clu_cmd_forthdis(const char *args, ShellOutputFn out, void *ud) {
    char path[256];
    s_clu_out = out;
    s_clu_ud = ud;
    forth_copy_arg(args, path, sizeof(path));
    if (!forth_has_suffix(path, ".fbc")) {
        forth_say("forthdis: usage: forthdis /SYS/mars.fbc", COLOR_YELLOW);
        return;
    }
    clu_forth_dis_file(path);
}

void clu_cmd_forthv(const char *args, ShellOutputFn out, void *ud) {
    char path[256];
    s_clu_out = out;
    s_clu_ud = ud;
    forth_copy_arg(args, path, sizeof(path));
    if (!forth_has_suffix(path, ".fbc")) {
        forth_say("forthv: usage: forthv /SYS/mars.fbc", COLOR_YELLOW);
        return;
    }
    clu_forth_verify_file(path);
}

int clu_forth_is_halted(void) {
    return s_forth_vm.halted;
}

void clu_forth_reset_halt(void) {
    s_forth_vm.halted = false;
}

int clu_forth_is_running(void) {
    return s_forth_task_running ? 1 : 0;
}

int clu_forth_is_running_for(const void *owner) {
    if (!s_forth_task_running) return 0;
    if (!owner) return 1;
    return (s_forth_task_owner == owner) ? 1 : 0;
}

void clu_forth_feed_key(int key) {
    forth_enqueue_key(key);
}

int clu_forth_interrupt(void) {
    int was_running = s_forth_task_running ? 1 : 0;
    ForthContext *ctx = s_forth_task_ctx ? s_forth_task_ctx : forth_active_ctx();
    ctx->vm.halted = true;
    forth_enqueue_key(3);
    if (s_forth_tskid > 0) {
        wup_tsk(s_forth_tskid);
    }
    if (was_running) {
        for (int i = 0; i < BTRON_COPY_MAX_JOBS; i++) {
            btron_file_copy_cancel(i);
        }
        if (s_forth_task_out) s_forth_task_out("^C [FORTH] Script interrupted.", COLOR_RED, s_forth_task_owner);
        else forth_say("^C [FORTH] Script interrupted.", COLOR_RED);
    }
    return was_running;
}

/* ── Interactive CLI REPL ───────────────────────────────────────── */
int forth_repl(ForthVM *vm) {
#if BTRON_HOSTED
    char line[FORTH_TIB_MAX];
    printf("T-FW OpenFirmware / ANS Forth Engine (B-System CLU)\n");
    printf("IEEE 1275 Device-Tree (%d-bit Cells, %d KB Arena)\n",
           (int)(FORTH_CELL_SIZE * 8), (int)(FORTH_ARENA_MAX / 1024));
    printf("Type WORDS or DEV-TREE for info.\n");
    printf("Type 'BYE' or 'exit' to return to shell.\n\n");

    while (!vm->halted) {
        printf("%s", vm->state ? "] " : "ok ");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;

        /* Strip trailing newline */
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
            line[--len] = '\0';
        }

        forth_eval(vm, line);
    }
    return 0;
#else
    (void)vm;
    return 0;
#endif
}

#if defined(FORTH_STANDALONE)
int main(int argc, char **argv) {
    clu_forth_init_vm();

    if (argc > 1) {
        /* Run script or single expression */
        if (strcmp(argv[1], "-e") == 0 && argc > 2) {
            return forth_eval(&s_forth_vm, argv[2]);
        }
        if (forth_has_suffix(argv[1], ".fbc")) {
            return clu_forth_run_fbc(&s_forth_vm, argv[1]) == 0 ? 0 : 1;
        }
        FILE *f = fopen(argv[1], "r");
        if (!f) {
            fprintf(stderr, "forth: cannot open '%s'\n", argv[1]);
            return 1;
        }
        char line[FORTH_TIB_MAX];
        while (fgets(line, sizeof(line), f) && !s_forth_vm.halted) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
                line[--len] = '\0';
            }
            forth_eval(&s_forth_vm, line);
        }
        fclose(f);
        return s_forth_vm.last_error;
    }

    return forth_repl(&s_forth_vm);
}
#endif
