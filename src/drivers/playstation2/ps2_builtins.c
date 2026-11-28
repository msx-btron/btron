#include <stdint.h>
#include <rt/softfp.h>
#include "ps2_fp.h"

uint32_t ps2_sf_addsf3(uint32_t a, uint32_t b) { return rt_sf_add(a, b); }
uint32_t ps2_sf_subsf3(uint32_t a, uint32_t b) { return rt_sf_sub(a, b); }
uint32_t ps2_sf_mulsf3(uint32_t a, uint32_t b) { return rt_sf_mul(a, b); }
uint32_t ps2_sf_divsf3(uint32_t a, uint32_t b) { return rt_sf_div(a, b); }

int32_t ps2_sf_ltsf2(uint32_t a, uint32_t b)  { return rt_sf_cmp(a, b, 1); }
int32_t ps2_sf_lesf2(uint32_t a, uint32_t b)  { return rt_sf_cmp(a, b, 1); }
int32_t ps2_sf_gtsf2(uint32_t a, uint32_t b)  { return rt_sf_cmp(a, b, -1); }
int32_t ps2_sf_gesf2(uint32_t a, uint32_t b)  { return rt_sf_cmp(a, b, -1); }
int32_t ps2_sf_eqsf2(uint32_t a, uint32_t b)  { return rt_sf_cmp(a, b, 1); }
int32_t ps2_sf_nesf2(uint32_t a, uint32_t b)  { return rt_sf_cmp(a, b, 1); }

uint32_t ps2_sf_floatsisf(int32_t v)    { return rt_sf_from_i32(v); }
uint32_t ps2_sf_floatunsisf(uint32_t v) { return rt_sf_from_u32(v); }

uint32_t ps2_sf_fixunssfsi(uint32_t a)
{
    const uint32_t be = (a >> 23) & 0xFFu;
    const uint32_t frac = a & 0x7FFFFFu;

    if (a >> 31) return 0u;                            /* negatives clamp, not wrap */
    if (be == 0xFFu) return frac ? 0u : 0xFFFFFFFFu;
    if (be < 127u) return 0u;
    if (be >= 159u) return 0xFFFFFFFFu;                /* 2^32 or beyond */
    if (be >= 150u) return (frac | 0x800000u) << (int)(be - 150u);   /* shift 0..8 */
    return (frac | 0x800000u) >> (int)(150u - be);                   /* shift 1..23 */
}

#if defined(BTRON_PS2_FP_HW)

int btron_fp_on = 0;                       /* 0 = bit engine, 1 = COP1 */

#define FP_IN  "mtc1 %1, $f0\n\tmtc1 %2, $f2\n\tnop\n\tnop\n\t"
#define FP_OUT "nop\n\tnop\n\tmfc1 %0, $f4\n\tnop\n\tnop"

#define FP_BIN(NAME, OP)                                                     \
static uint32_t NAME(uint32_t a, uint32_t b)                                 \
{                                                                            \
    uint32_t r;                                                              \
    __asm__ (FP_IN OP " $f4, $f0, $f2\n\t" FP_OUT                           \
             : "=r" (r) : "r" (a), "r" (b));                                \
    return r;                                                                \
}

FP_BIN(fp_hw_add, "add.s")
FP_BIN(fp_hw_sub, "sub.s")
FP_BIN(fp_hw_mul, "mul.s")
FP_BIN(fp_hw_div, "div.s")

static uint32_t fp_hw_sqrt(uint32_t a)
{
    uint32_t r;
    __asm__ ("mtc1 %1, $f0\n\tnop\n\tnop\n\t"
             "sqrt.s $f4, $f0\n\t" FP_OUT
             : "=r" (r) : "r" (a));
    return r;
}

static uint32_t fp_hw_cvt_s_w(int32_t v)
{
    uint32_t r;
    __asm__ ("mtc1 %1, $f0\n\tnop\n\tnop\n\t"
             "cvt.s.w $f4, $f0\n\t" FP_OUT
             : "=r" (r) : "r" ((uint32_t)v));
    return r;
}

#define FP_CMP3(NAME, LO, HI, LESS, MORE)                                          \
static int32_t NAME(uint32_t a, uint32_t b)                                         \
{                                                                                   \
    int32_t r = (MORE);                                                             \
    __asm__ (FP_IN                                                                  \
             "c.olt.s " LO ", " HI "\n\t"                                           \
             "nop\n\t"                                                              \
             "bc1t 2f\n\t"                                                          \
             "nop\n\t"                                                              \
             "c.ole.s " LO ", " HI "\n\t"                                           \
             "nop\n\t"                                                              \
             "bc1t 1f\n\t"                                                          \
             "nop\n\t"                                                              \
             "j 3f\n\t"                                                             \
             "nop\n\t"                                                              \
             "1:\n\tli %0, 0\n\tj 3f\n\tnop\n\t"                                    \
             "2:\n\tli %0, " LESS "\n\t"                                            \
             "3:\n\t"                                                               \
             : "+r" (r) : "r" (a), "r" (b));                                        \
    return r;                                                                       \
}

FP_CMP3(fp_hw_cmp_nan_gt, "$f0", "$f2", "-1", 1)
FP_CMP3(fp_hw_cmp_nan_lt, "$f2", "$f0", "1", -1)

static int32_t fp_hw_cmp_eq(uint32_t a, uint32_t b)
{
    int32_t r = 1;
    __asm__ (FP_IN
             "c.ole.s $f0, $f2\n\t"
             "nop\n\t"
             "bc1f 1f\n\t"
             "nop\n\t"
             "c.ole.s $f2, $f0\n\t"
             "nop\n\t"
             "bc1f 1f\n\t"
             "nop\n\t"
             "li %0, 0\n\t"
             "1:\n\t"
             : "+r" (r) : "r" (a), "r" (b));
    return r;
}

static uint32_t fp_hw_count(void)
{
    uint32_t v;
    __asm__ volatile ("mfc0 %0, $9, 0" : "=r" (v));
    return v;
}

uint32_t btron_fp_probe(uint32_t *fcsr)
{
    uint32_t st;
    __asm__ volatile ("mfc0 %0, $12, 0" : "=r" (st));
    if (fcsr) {
        uint32_t f;
        __asm__ ("cfc1 %0, $31\n\tnop\n\tnop" : "=r" (f));
        *fcsr = f;
    }
    return st;
}

uint32_t btron_fp_seen;                      /* what the proof's fp_hw_add returned */

int btron_fp_init(void)
{
    uint32_t st = btron_fp_probe(0);
    if ((st & 0x10000000u) == 0) {
        st |= 0x20000000u;                          /* CU1 */
        __asm__ volatile ("mtc0 %0, $12, 0\n\tnop\n\tnop" : : "r" (st));
    }
    {
        const uint32_t fcsr_clear = 0u;             /* RN, every exception masked */
        __asm__ volatile ("ctc1 %0, $31\n\tnop\n\tnop" : : "r" (fcsr_clear));
    }
    btron_fp_seen = fp_hw_add(0x3F800000u, 0x40000000u);
    btron_fp_on = (btron_fp_seen == 0x40400000u) ? 1 : 0;
    return btron_fp_on;
}

static const uint32_t s_fp_vec[] = {
    0x3F800000u, 0x40000000u, 0x3FC00000u, 0x3F000000u, 0xBF800000u,
    0x00000000u, 0x80000000u, 0x00400000u, 0x00000001u, 0x007FFFFFu,
    0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x42C80000u, 0x3DCCCCCDu,
    0x3E4CCCCDu, 0x47C35000u, 0x497423F6u, 0x3312D8E0u, 0xC1200000u
};
#define FP_VEC_N ((uint32_t)(sizeof s_fp_vec / sizeof s_fp_vec[0]))

static uint32_t fp_ulp_diff(uint32_t a, uint32_t b)
{
    if (a == b) return 0;

    if ((a & 0x7FFFFFFFu) == 0u && (b & 0x7FFFFFFFu) == 0u) return 0;
    if ((((a >> 23) & 0xFFu) == 0xFFu) && (a & 0x7FFFFFu) &&
        (((b >> 23) & 0xFFu) == 0xFFu) && (b & 0x7FFFFFu)) return 0;
    if ((a >> 31) != (b >> 31)) return 0x7FFFFFFFu;         /* opposite signs */
    return (a > b) ? (a - b) : (b - a);
}

#define FP_CLS_ADD    BTRON_FP_CLS_ADD
#define FP_CLS_SUB    BTRON_FP_CLS_SUB
#define FP_CLS_MUL    BTRON_FP_CLS_MUL
#define FP_CLS_DIV    BTRON_FP_CLS_DIV
#define FP_CLS_LTLT   BTRON_FP_CLS_LTLT
#define FP_CLS_GTGTE  BTRON_FP_CLS_GTGTE
#define FP_CLS_EQNE   BTRON_FP_CLS_EQNE
#define FP_CLS_CVT    BTRON_FP_CLS_CVT
#define FP_CLS_SQRT   BTRON_FP_CLS_SQRT
#define FP_CLS_N      BTRON_FP_CLS_N

#define FP_SHAPE_DAZ       BTRON_FP_SHAPE_DAZ
#define FP_SHAPE_FTZ       BTRON_FP_SHAPE_FTZ
#define FP_SHAPE_NONFINITE BTRON_FP_SHAPE_NONFINITE
#define FP_SHAPE_INEXACT   BTRON_FP_SHAPE_INEXACT
#define FP_SHAPE_OTHER     BTRON_FP_SHAPE_OTHER
#define FP_SHAPE_N         BTRON_FP_SHAPE_N

static int fp_f_nonfinite(uint32_t v) { return ((v >> 23) & 0xFFu) == 0xFFu; }
static int fp_f_subnormal(uint32_t v)
{ return ((v >> 23) & 0xFFu) == 0u && (v & 0x7FFFFFu) != 0u; }

static int fp_f_flushed(uint32_t v) { return ((v >> 23) & 0xFFu) == 0u; }

static int fp_f_barely_normal(uint32_t v) { return ((v >> 23) & 0xFFu) == 1u; }

static int fp_cause(uint32_t a, uint32_t b, uint32_t hw, uint32_t soft, int numeric)
{
    if (fp_f_nonfinite(a) || fp_f_nonfinite(b) ||
        (numeric && (fp_f_nonfinite(hw) || fp_f_nonfinite(soft))))
        return FP_SHAPE_NONFINITE;
    if (fp_f_subnormal(a) || fp_f_subnormal(b))
        return FP_SHAPE_DAZ;
    if (numeric && (fp_f_flushed(hw) || fp_f_flushed(soft)) &&
        (fp_f_flushed(hw) || fp_f_barely_normal(hw)) &&
        (fp_f_flushed(soft) || fp_f_barely_normal(soft)))
        return FP_SHAPE_FTZ;
    return FP_SHAPE_OTHER;
}

static int fp_clean_pair(uint32_t a, uint32_t b)
{
    const uint32_t ea = (a >> 23) & 0xFFu, eb = (b >> 23) & 0xFFu;
    return (ea != 0u && ea != 0xFFu && eb != 0u && eb != 0xFFu);
}

static int fp_gap_bucket(uint32_t d)
{
    if (d == 1u) return 0;
    if (d == 2u) return 1;
    return (d >= 0x7FFFFFFFu) ? 3 : 2;
}

static int fp_gap_dir(uint32_t hw, uint32_t sf)
{
    return ((hw & 0x7FFFFFFFu) < (sf & 0x7FFFFFFFu)) ? 4 : 5;
}

#define FP_DUMP_N BTRON_FP_DUMP_N

static void fp_shape_add(int cause, uint32_t idx, uint32_t a, uint32_t b,
                         uint32_t hw, uint32_t sf, uint32_t gap)
{
    btron_fp_shape[cause]++;
    if (cause != FP_SHAPE_OTHER) return;
    if (btron_fp_other_where == 0) btron_fp_other_where = btron_fp_cls_name[idx];
    if (btron_fp_dump_n < FP_DUMP_N) {
        btron_fp_dump[btron_fp_dump_n][0] = idx;
        btron_fp_dump[btron_fp_dump_n][1] = a;
        btron_fp_dump[btron_fp_dump_n][2] = b;
        btron_fp_dump[btron_fp_dump_n][3] = hw;
        btron_fp_dump[btron_fp_dump_n][4] = sf;
        btron_fp_dump[btron_fp_dump_n][5] = gap;
        btron_fp_dump_n++;
    }
}

uint32_t btron_fp_selftest(uint32_t *ops, uint32_t *bad, uint32_t *hw_ticks, uint32_t *soft_ticks)
{
    uint32_t worst = 0, n = 0, mismatches = 0, i, k, c;
    for (c = 0u; c < FP_CLS_N; c++)
        for (i = 0u; i < 4u; i++) btron_fp_cls[c][i] = 0u;
    for (i = 0u; i < FP_SHAPE_N; i++) btron_fp_shape[i] = 0u;
    for (i = 0u; i < BTRON_FP_GAP_N; i++) btron_fp_gap[i] = 0u;
    btron_fp_other_where = 0;
    btron_fp_dump_n = 0;

#define FP_TALLY_B(IDX, CLEAN, IS_BAD, CAUSE, A_, B_, HW_, SF_, GAP_) do {     \
        const int s_ = (CLEAN) ? 0 : 2;                                        \
        btron_fp_cls[(IDX)][s_]++;                                             \
        n++;                                                                   \
        if (IS_BAD) { btron_fp_cls[(IDX)][s_ + 1]++; mismatches++;              \
                      if (worst < 1u) worst = 1u;                              \
                      fp_shape_add((CAUSE), (IDX), (A_), (B_), (HW_), (SF_),   \
                                   (GAP_)); }                                  \
    } while (0)

#define FP_GAP(IDX, HW, SF)  do {                                              \
        const uint32_t h_ = (HW), f_ = (SF);                                   \
        const uint32_t d_ = fp_ulp_diff(h_, f_);                               \
        const int cl_ = fp_clean_pair(a, b);                                   \
        FP_TALLY_B(IDX, cl_, d_ != 0u, fp_cause(a, b, h_, f_, 1),               \
                   a, b, h_, f_, d_);                                          \
        if (d_ != 0u && cl_) { btron_fp_gap[fp_gap_bucket(d_)]++;               \
                               if (d_ == 1u) btron_fp_gap[fp_gap_dir(h_, f_)]++; } \
        if (d_ > worst) worst = d_;                                            \
    } while (0)

#define FP_SAME(IDX, TEST)   FP_TALLY_B(IDX, fp_clean_pair(a, b), (TEST),       \
                                        fp_cause(a, b, 0u, 0u, 0),              \
                                        a, b, 0u, 0u, 0u)

    for (i = 0; i < FP_VEC_N; i++) {
        for (k = 0; k < FP_VEC_N; k++) {
            const uint32_t a = s_fp_vec[i], b = s_fp_vec[k];
            FP_GAP(FP_CLS_ADD, fp_hw_add(a, b), ps2_sf_addsf3(a, b));
            FP_GAP(FP_CLS_SUB, fp_hw_sub(a, b), ps2_sf_subsf3(a, b));
            FP_GAP(FP_CLS_MUL, fp_hw_mul(a, b), ps2_sf_mulsf3(a, b));
            FP_GAP(FP_CLS_DIV, fp_hw_div(a, b), ps2_sf_divsf3(a, b));

            FP_SAME(FP_CLS_LTLT, (fp_hw_cmp_nan_gt(a, b) < 0) != (ps2_sf_ltsf2(a, b) < 0));
            FP_SAME(FP_CLS_LTLT, (fp_hw_cmp_nan_gt(a, b) < 1) != (ps2_sf_lesf2(a, b) < 1));
            FP_SAME(FP_CLS_GTGTE, (fp_hw_cmp_nan_lt(a, b) > 0) != (ps2_sf_gtsf2(a, b) > 0));
            FP_SAME(FP_CLS_GTGTE, (fp_hw_cmp_nan_lt(a, b) > -1) != (ps2_sf_gesf2(a, b) > -1));
            FP_SAME(FP_CLS_EQNE, (fp_hw_cmp_eq(a, b) == 0) != (ps2_sf_eqsf2(a, b) == 0));
            FP_SAME(FP_CLS_EQNE, (fp_hw_cmp_eq(a, b) != 0) != (ps2_sf_nesf2(a, b) != 0));
        }
    }

    for (i = 0; i < FP_VEC_N; i++) {
        const int32_t v = (int32_t)s_fp_vec[i];
        const uint32_t av = (v < 0) ? (0u - (uint32_t)v) : (uint32_t)v;
        const int exact_ = av < 0x00800000u;
        const uint32_t h_ = fp_hw_cvt_s_w(v), f_ = ps2_sf_floatsisf(v);
        FP_TALLY_B(FP_CLS_CVT, exact_, h_ != f_,
                   exact_ ? FP_SHAPE_OTHER : FP_SHAPE_INEXACT,
                   (uint32_t)v, (uint32_t)v, h_, f_, fp_ulp_diff(h_, f_));
    }

    for (i = 0; i < FP_VEC_N; i++) {
        const uint32_t a = s_fp_vec[i];
        const uint32_t b = a;                 /* FP_SAME splits on a pair; this is one value */
        const uint32_t e = (a >> 23) & 0xFFu;
        uint32_t s, back, d;
        if (e == 0u || e == 0xFFu || (a >> 31)) continue;
        s = fp_hw_sqrt(a);
        back = fp_hw_mul(s, s);
        d = fp_ulp_diff(back, a);
        if (d > 3u && worst < 3u) worst = 3u;
        FP_SAME(FP_CLS_SQRT, d > 3u);
    }

    if (ops)        *ops        = n;
    if (bad)        *bad        = mismatches;
    if (hw_ticks || soft_ticks) {
        int rep;
        for (rep = 0; rep < 2; rep++) {          /* 0 = hardware, 1 = bit engine */
            uint32_t acc = 0x3F800000u, c0, c1t;
            int j;

            c0 = fp_hw_count();
            for (j = 0; j < 4000; j++) {
                acc = rep ? ps2_sf_addsf3(acc, 0x3F000000u) : fp_hw_add(acc, 0x3F000000u);
                acc = rep ? ps2_sf_mulsf3(acc, 0x3F800000u) : fp_hw_mul(acc, 0x3F800000u);
                acc = rep ? ps2_sf_divsf3(acc, 0x3F000000u) : fp_hw_div(acc, 0x3F000000u);
                acc = rep
                    ? ((ps2_sf_ltsf2(acc, 0x40000000u) < 0)
                        ? ps2_sf_addsf3(acc, 0x3D4CCCCDu) : ps2_sf_mulsf3(acc, 0x3FC00000u))
                    : ((fp_hw_cmp_nan_gt(acc, 0x40000000u) < 0)
                        ? fp_hw_add(acc, 0x3D4CCCCDu) : fp_hw_mul(acc, 0x3FC00000u));
            }
            c1t = fp_hw_count() - c0;
            if (rep == 0) { if (hw_ticks) *hw_ticks = c1t; }
            else          { if (soft_ticks) *soft_ticks = c1t; }
            if (acc == 0xDEADBEEFu) acc = 0x3F800000u;   /* keep the chain live */
        }
    }
    return worst;
}

#else

int btron_fp_on = 0;
uint32_t btron_fp_seen;

uint32_t btron_fp_probe(uint32_t *fcsr) { if (fcsr) *fcsr = 0u; return 0u; }
int btron_fp_init(void) { return 0; }
uint32_t btron_fp_selftest(uint32_t *ops, uint32_t *bad, uint32_t *hw, uint32_t *soft)
{
    if (ops) *ops = 0u;
    if (bad) *bad = 0u;
    if (hw) *hw = 0u;
    if (soft) *soft = 0u;
    return 0u;
}

#endif /* BTRON_PS2_FP_HW */

const char *btron_fp_law(void)
{
#if defined(BTRON_PS2_FP_HW)
    return btron_fp_on ? "hw:cop1" : "hw:bit-engine";
#else
    return "soft";
#endif
}

uint32_t btron_fp_cls[BTRON_FP_CLS_N][4];
const char *const btron_fp_cls_name[BTRON_FP_CLS_N] = {
    "add", "sub", "mul", "div", "lt/le", "gt/ge", "eq/ne", "cvt.s.w", "sqrt"
};

uint32_t btron_fp_shape[BTRON_FP_SHAPE_N];
const char *const btron_fp_shape_name[BTRON_FP_SHAPE_N] = {
    "daz", "ftz", "nonfinite", "inexact", "other"
};
const char *btron_fp_other_where;

uint32_t btron_fp_gap[BTRON_FP_GAP_N];
const char *const btron_fp_gap_name[BTRON_FP_GAP_N] = {
    "1ulp", "2ulp", "wide", "sign", "small", "large"
};
uint32_t btron_fp_dump[BTRON_FP_DUMP_N][6];
uint32_t btron_fp_dump_n;   /* how many of those rows hold a pair */

#if defined(BTRON_PS2_FP_HW)
#define FP_PICK(HW, SF, x, y) (btron_fp_on ? (HW)((x), (y)) : (SF)((x), (y)))
#define FP_PICK1(HW, SF, x)   (btron_fp_on ? (HW)(x) : (SF)(x))
#else
#define FP_PICK(HW, SF, x, y) (SF)((x), (y))
#define FP_PICK1(HW, SF, x)   (SF)(x)
#endif

uint32_t btron_fp_calls[7];
#if BTRON_PS2_FP_COUNT
#define FP_COUNT(cls) (btron_fp_calls[cls]++)
#else
#define FP_COUNT(cls) ((void)0)
#endif

uint32_t __addsf3(uint32_t a, uint32_t b) { FP_COUNT(FP_SF_ARITH); return FP_PICK(fp_hw_add, ps2_sf_addsf3, a, b); }
uint32_t __subsf3(uint32_t a, uint32_t b) { FP_COUNT(FP_SF_ARITH); return FP_PICK(fp_hw_sub, ps2_sf_subsf3, a, b); }
uint32_t __mulsf3(uint32_t a, uint32_t b) { FP_COUNT(FP_SF_ARITH); return FP_PICK(fp_hw_mul, ps2_sf_mulsf3, a, b); }
uint32_t __divsf3(uint32_t a, uint32_t b) { FP_COUNT(FP_SF_DIV); return FP_PICK(fp_hw_div, ps2_sf_divsf3, a, b); }

int32_t __ltsf2(uint32_t a, uint32_t b)  { FP_COUNT(FP_SF_CMP); return FP_PICK(fp_hw_cmp_nan_gt, ps2_sf_ltsf2, a, b); }
int32_t __lesf2(uint32_t a, uint32_t b)  { FP_COUNT(FP_SF_CMP); return FP_PICK(fp_hw_cmp_nan_gt, ps2_sf_lesf2, a, b); }
int32_t __gtsf2(uint32_t a, uint32_t b)  { FP_COUNT(FP_SF_CMP); return FP_PICK(fp_hw_cmp_nan_lt, ps2_sf_gtsf2, a, b); }
int32_t __gesf2(uint32_t a, uint32_t b)  { FP_COUNT(FP_SF_CMP); return FP_PICK(fp_hw_cmp_nan_lt, ps2_sf_gesf2, a, b); }
int32_t __eqsf2(uint32_t a, uint32_t b)  { FP_COUNT(FP_SF_CMP); return FP_PICK(fp_hw_cmp_eq, ps2_sf_eqsf2, a, b); }
int32_t __nesf2(uint32_t a, uint32_t b)  { FP_COUNT(FP_SF_CMP); return FP_PICK(fp_hw_cmp_eq, ps2_sf_nesf2, a, b); }

uint32_t __floatsisf(int32_t v)   { FP_COUNT(FP_SF_CVTI); return FP_PICK1(fp_hw_cvt_s_w, ps2_sf_floatsisf, (uint32_t)v); }
uint32_t __floatunsisf(uint32_t v){ FP_COUNT(FP_SF_CVTI); return ps2_sf_floatunsisf(v); }   /* cvt.s.w is signed: keep the engine */

uint32_t __fixsfsi(uint32_t a)    { FP_COUNT(FP_SF_CVT); return ps2_sf_fixsfsi(a); }
uint32_t __fixunssfsi(uint32_t a) { FP_COUNT(FP_SF_CVT); return ps2_sf_fixunssfsi(a); }

uint64_t __adddf3(uint64_t a, uint64_t b) { FP_COUNT(FP_DF_ARITH); return rt_df_add(a, b); }
uint64_t __subdf3(uint64_t a, uint64_t b) { FP_COUNT(FP_DF_ARITH); return rt_df_sub(a, b); }
uint64_t __muldf3(uint64_t a, uint64_t b) { FP_COUNT(FP_DF_ARITH); return rt_df_mul(a, b); }
uint64_t __divdf3(uint64_t a, uint64_t b) { FP_COUNT(FP_DF_GEN);   return rt_df_div(a, b); }

int32_t __ltdf2(uint64_t a, uint64_t b)  { FP_COUNT(FP_DF_GEN); return rt_df_cmp(a, b, 1); }
int32_t __ledf2(uint64_t a, uint64_t b)  { FP_COUNT(FP_DF_GEN); return rt_df_cmp(a, b, 1); }
int32_t __gtdf2(uint64_t a, uint64_t b)  { FP_COUNT(FP_DF_GEN); return rt_df_cmp(a, b, -1); }
int32_t __gedf2(uint64_t a, uint64_t b)  { FP_COUNT(FP_DF_GEN); return rt_df_cmp(a, b, -1); }
int32_t __eqdf2(uint64_t a, uint64_t b)  { FP_COUNT(FP_DF_GEN); return rt_df_cmp(a, b, 1); }
int32_t __nedf2(uint64_t a, uint64_t b)  { FP_COUNT(FP_DF_GEN); return rt_df_cmp(a, b, 1); }
int32_t __unorddf2(uint64_t a, uint64_t b)
{
    FP_COUNT(FP_DF_GEN);
    return rt_df_unord(a, b);
}

uint32_t __truncdfsf2(uint64_t a)   { FP_COUNT(FP_DF_GEN); return rt_df_to_sf(a); }
uint64_t __extendsfdf2(uint32_t a)  { FP_COUNT(FP_DF_GEN); return rt_sf_to_df(a); }
uint64_t __floatsidf(int32_t v)     { FP_COUNT(FP_DF_GEN); return rt_df_from_i32(v); }
uint64_t __floatunsidf(uint32_t v)  { FP_COUNT(FP_DF_GEN); return rt_df_from_u32(v); }
int32_t  __fixdfsi(uint64_t a)      { FP_COUNT(FP_DF_GEN); return rt_df_to_i32(a); }
uint64_t __floatdidf(int64_t v)     { FP_COUNT(FP_DF_GEN); return rt_df_from_i64(v); }
int64_t  __fixdfdi(uint64_t a)      { FP_COUNT(FP_DF_GEN); return rt_df_to_i64(a); }

uint64_t __floatundidf(uint64_t v)  { FP_COUNT(FP_DF_GEN);  return rt_df_from_u64(v); }
uint32_t __floatundisf(uint64_t v)  { FP_COUNT(FP_SF_CVTI); return rt_sf_from_u64(v); }
int64_t  __fixsfdi(uint32_t a)      { FP_COUNT(FP_SF_CVT);  return rt_sf_to_i64(a); }
uint64_t __fixunssfdi(uint32_t a)   { FP_COUNT(FP_SF_CVT);  return rt_sf_to_u64(a); }
uint32_t __floatdisf(int64_t v)     { FP_COUNT(FP_SF_CVTI); return rt_sf_from_i64(v); }
uint64_t __fixunsdfdi(uint64_t a)   { FP_COUNT(FP_DF_GEN);  return rt_df_to_u64(a); }
