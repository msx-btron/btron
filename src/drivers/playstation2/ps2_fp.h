#ifndef _PS2_FP_H_
#define _PS2_FP_H_

#include <stdint.h>

extern int btron_fp_on;

int btron_fp_init(void);

extern uint32_t btron_fp_seen;

const char *btron_fp_law(void);

extern uint32_t btron_fp_calls[7];
#define BTRON_FP_CALLS_N 7

enum {
    FP_SF_ARITH = 0,   /* add/sub/mul in single */
    FP_SF_DIV,         /* div.s, the one op with no short form */
    FP_SF_CMP,         /* the six single-precision predicates */
    FP_SF_CVT,
    FP_DF_ARITH,       /* add/sub/mul in double */
    FP_DF_GEN,
    FP_SF_CVTI         /* int -> float: cvt.s.w, answered by COP1 */
};

uint32_t btron_fp_probe(uint32_t *fcsr);

uint32_t btron_fp_selftest(uint32_t *ops, uint32_t *bad,
                           uint32_t *hw_ticks, uint32_t *soft_ticks);

enum {
    BTRON_FP_CLS_ADD = 0,     /* add.s    */
    BTRON_FP_CLS_SUB,         /* sub.s    */
    BTRON_FP_CLS_MUL,         /* mul.s    */
    BTRON_FP_CLS_DIV,         /* div.s    */
    BTRON_FP_CLS_LTLT,        /* ltsf2/lesf2, asked as `< 0` and `< 1` */
    BTRON_FP_CLS_GTGTE,       /* gtsf2/gesf2, asked as `> 0` and `> -1` */
    BTRON_FP_CLS_EQNE,        /* eqsf2/nesf2 */
    BTRON_FP_CLS_CVT,         /* cvt.s.w, int -> float */
    BTRON_FP_CLS_SQRT,        /* sqrt.s, by squaring the answer back */
    BTRON_FP_CLS_COUNT
};
#define BTRON_FP_CLS_N BTRON_FP_CLS_COUNT
extern const char *const btron_fp_cls_name[BTRON_FP_CLS_N];
extern uint32_t btron_fp_cls[BTRON_FP_CLS_N][4];

enum {
    BTRON_FP_SHAPE_DAZ = 0,
    BTRON_FP_SHAPE_FTZ,
    BTRON_FP_SHAPE_NONFINITE,
    BTRON_FP_SHAPE_INEXACT,
    BTRON_FP_SHAPE_OTHER,
    BTRON_FP_SHAPE_COUNT
};
#define BTRON_FP_SHAPE_N BTRON_FP_SHAPE_COUNT
extern const char *const btron_fp_shape_name[BTRON_FP_SHAPE_N];
extern uint32_t btron_fp_shape[BTRON_FP_SHAPE_N];

extern const char *btron_fp_other_where;

#define BTRON_FP_GAP_N 6
extern uint32_t btron_fp_gap[BTRON_FP_GAP_N];
extern const char *const btron_fp_gap_name[BTRON_FP_GAP_N];

#define BTRON_FP_DUMP_N 8
extern uint32_t btron_fp_dump[BTRON_FP_DUMP_N][6];
extern uint32_t btron_fp_dump_n;

static inline uint32_t ps2_sf_fixsfsi(uint32_t a)
{
    const uint32_t sign = a >> 31;
    const uint32_t be = (a >> 23) & 0xFFu;
    const uint32_t frac = a & 0x7FFFFFu;
    uint32_t mag;

    if (be == 0xFFu) return frac ? 0u : (sign ? 0x80000000u : 0x7FFFFFFFu);
    if (be < 127u) return 0u;
    if (be >= 158u) return sign ? 0x80000000u : 0x7FFFFFFFu;

    if (be >= 150u)
        mag = (frac | 0x800000u) << (int)(be - 150u);      /* the shift is 0..7 */
    else
        mag = (frac | 0x800000u) >> (int)(150u - be);      /* the shift is 1..23 */
    return sign ? (uint32_t)0u - mag : mag;
}

static inline int ps2_fp_lt_s(uint32_t a, uint32_t b)
{
    if ((a & 0x7FFFFFFFu) == 0u) a = 0u;            /* -0 is 0 */
    if ((b & 0x7FFFFFFFu) == 0u) b = 0u;
    if (((a >> 23) & 0xFFu) == 0xFFu && (a & 0x7FFFFFu) != 0u) return 0;    /* a is NaN */
    if (((b >> 23) & 0xFFu) == 0xFFu && (b & 0x7FFFFFu) != 0u) return 0;    /* b is NaN */

    const uint32_t ka = (a & 0x80000000u) ? ~a & 0x7FFFFFFFu : a | 0x80000000u;
    const uint32_t kb = (b & 0x80000000u) ? ~b & 0x7FFFFFFFu : b | 0x80000000u;
    return ka < kb;
}

static inline int ps2_fp_olt_s(uint32_t a, uint32_t b)
{
    int r = 0;

    __asm__ ("mtc1 %1, $f0\n\tmtc1 %2, $f2\n\tnop\n\tnop\n\t"
             "c.olt.s $f0, $f2\n\t"
             "nop\n\t"
             "bc1f 1f\n\t"
             "nop\n\t"
             "li %0, 1\n\t"
             "1:\n\t"
             : "+r" (r) : "r" (a), "r" (b));
    return r;
}

static inline uint32_t ps2_fp_bits_f(float f)
{
    uint32_t u;
    __builtin_memcpy(&u, &f, sizeof u);
    return u;
}

#endif /* _PS2_FP_H_ */
