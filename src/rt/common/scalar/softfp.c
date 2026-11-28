/*
 * B-System (BTRON 3.20) — src/rt/common/scalar/softfp.c
 * Portable C99 Exact IEEE-754 Round-Nearest-Even Soft-Float Engine (B-RT)
 *
 * One parameterized bit-level engine serving both binary32 (float) and
 * binary64 (double): subnormals, NaNs, infinities, signed zeros, overflow,
 * and underflow are handled identically to IEEE-754 hardware FPUs.
 *
 * Uses only 32/64-bit integer operations (no FPU instructions, no variable
 * 64-bit shifts, no 64-bit divisions). Verified bit-for-bit against host
 * hardware FPU via `make test-ps2-softfloat`.
 *
 * Copyright 2026 Synrc Research Center. MIT License.
 */

#include <rt/softfp.h>
#include <rt/math.h>
#include <stdint.h>

typedef struct {
    uint32_t frac_bits;      /* mantissa bits in the encoding */
    uint32_t sign_shift;     /* 31 or 63 */
    uint32_t exp_max;        /* exponent field that means inf/NaN */
    int32_t  exp_bias;
    uint64_t mag_mask;       /* low frac_bits set */
    uint64_t quiet;          /* default quiet NaN */
} rt_fp_fmt;

static const rt_fp_fmt FP_F32 = {
    23u, 31u, 0xFFu, 127, 0x7FFFFFULL, 0x7FC00000ULL
};
static const rt_fp_fmt FP_F64 = {
    52u, 63u, 0x7FFu, 1023, 0xFFFFFFFFFFFFFULL, 0x7FF8000000000000ULL
};

#define FPK_ZERO 0
#define FPK_FIN  1
#define FPK_INF  2
#define FPK_NAN  3
#define FPK_BIG  4 /* integer part does not fit 64 bits */

static uint64_t fp_shl(uint64_t v, uint32_t n)
{
    uint32_t hi = (uint32_t)(v >> 32), lo = (uint32_t)v;
    if (n == 0u) return v;
    if (n < 32u) {
        hi = (hi << n) | (lo >> (32u - n));
        lo <<= n;
        return ((uint64_t)hi << 32) | lo;
    }
    if (n < 64u) {
        hi = lo << (n - 32u);
        return (uint64_t)hi << 32;
    }
    return 0ull;
}

static uint64_t fp_shr(uint64_t v, uint32_t n)
{
    uint32_t hi = (uint32_t)(v >> 32), lo = (uint32_t)v;
    if (n == 0u) return v;
    if (n < 32u) {
        lo = (lo >> n) | (hi << (32u - n));
        hi >>= n;
        return ((uint64_t)hi << 32) | lo;
    }
    if (n < 64u) {
        return (uint64_t)(hi >> (n - 32u));
    }
    return 0ull;
}

static int fp_decode(uint64_t bits, const rt_fp_fmt *f, uint32_t *sign,
                     uint64_t *sig, int32_t *exp)
{
    const uint64_t m = bits & f->mag_mask;
    const uint32_t e = (uint32_t)(fp_shr(bits, f->frac_bits) & f->exp_max);

    *sign = (uint32_t)(fp_shr(bits, f->sign_shift) & 1u);
    *sig = m;
    *exp = 0;
    if (e == f->exp_max) return m ? FPK_NAN : FPK_INF;
    if (e == 0u) {
        if (m == 0u) return FPK_ZERO;
        *exp = 1 - f->exp_bias - (int32_t)f->frac_bits;
        return FPK_FIN; /* subnormal */
    }
    *sig = m | fp_shl(1ull, f->frac_bits);
    *exp = (int32_t)e - f->exp_bias - (int32_t)f->frac_bits;
    return FPK_FIN;
}

static uint64_t fp_bits(const rt_fp_fmt *f, uint32_t sign, uint32_t biased, uint64_t field)
{
    return fp_shl((uint64_t)sign, f->sign_shift) | fp_shl((uint64_t)biased, f->frac_bits) | field;
}

static uint64_t fp_inf(const rt_fp_fmt *f, uint32_t sign)  { return fp_bits(f, sign, f->exp_max, 0); }
static uint64_t fp_zero(const rt_fp_fmt *f, uint32_t sign) { return fp_shl((uint64_t)sign, f->sign_shift); }

static uint64_t fp_quiet(uint64_t a, const rt_fp_fmt *f)
{
    return (a | fp_shl(1ull, f->frac_bits - 1u)) & ~fp_shl(1ull, f->sign_shift);
}

static uint64_t fp_nan_convert(uint64_t a, const rt_fp_fmt *from, const rt_fp_fmt *to)
{
    uint64_t payload = a & from->mag_mask;
    if (to->frac_bits > from->frac_bits) payload = fp_shl(payload, to->frac_bits - from->frac_bits);
    else payload = fp_shr(payload, from->frac_bits - to->frac_bits);
    payload |= fp_shl(1ull, to->frac_bits - 1u);
    return fp_bits(to, 0u, to->exp_max, payload);
}

static int32_t fp_msb(uint64_t v)
{
    int32_t r = 0;
    if (v >> 32) { r += 32; v >>= 32; }
    if (v >> 16) { r += 16; v >>= 16; }
    if (v >> 8)  { r += 8;  v >>= 8;  }
    if (v >> 4)  { r += 4;  v >>= 4;  }
    if (v >> 2)  { r += 2;  v >>= 2;  }
    if (v >> 1)  { r += 1;  }
    return r;
}

/* Split at bit n (0 <= n, n >= 64 means "all of it") using 32-bit shifts only
 * so 32-bit targets never emit a 64-bit variable shift libcall. */
static void fp_split(uint64_t v, uint32_t n, uint64_t *keep, uint64_t *drop)
{
    const uint32_t hi = (uint32_t)(v >> 32), lo = (uint32_t)v;
    uint32_t kh, kl, dh, dl;

    if (n == 0u) {
        kh = hi; kl = lo; dh = 0u; dl = 0u;
    } else if (n < 32u) {
        kh = hi >> n; kl = (lo >> n) | (hi << (32u - n)); dh = 0u;
        dl = lo & (((uint32_t)1 << n) - 1u);
    } else if (n == 32u) {
        kh = 0u; kl = hi; dh = 0u; dl = lo;
    } else if (n < 64u) {
        const uint32_t m = n - 32u;
        kh = 0u; kl = hi >> m; dh = hi & (((uint32_t)1 << m) - 1u); dl = lo;
    } else {
        kh = 0u; kl = 0u; dh = hi; dl = lo;
    }

    *keep = ((uint64_t)kh << 32) | kl;
    *drop = ((uint64_t)dh << 32) | dl;
}

static int fp_is_nan(uint64_t bits, const rt_fp_fmt *f)
{
    return (fp_shr(bits, f->frac_bits) & f->exp_max) == f->exp_max && (bits & f->mag_mask) != 0u;
}

static uint64_t fp_pack(uint32_t sign, uint64_t sig, int32_t exp, int32_t extra,
                        const rt_fp_fmt *f)
{
    const int32_t frac = (int32_t)f->frac_bits;
    const int32_t e_min = 1 - f->exp_bias;
    uint64_t kept, dropped;
    int32_t drop, up = 0, biased, m, E;

    if (sig == 0u) return fp_zero(f, sign);

    m = fp_msb(sig);
    E = exp + m;

    if (E >= e_min) drop = m - frac;
    else            drop = (e_min - frac) - exp;

    if (drop <= 0) {
        kept = fp_shl(sig, (uint32_t)(-drop));
        dropped = 0u;
    } else if (drop > 64) {
        return fp_zero(f, sign);
    } else {
        fp_split(sig, (uint32_t)drop, &kept, &dropped);
        const uint64_t half = fp_shl(1ull, (uint32_t)(drop - 1));
        if (dropped > half) up = 1;
        else if (dropped == half && (extra > 0 || (extra == 0 && (kept & 1u)))) up = 1;
    }

    kept += (uint64_t)up;

    if (E < e_min) {
        const uint64_t min_normal = fp_shl(1ull, (uint32_t)frac);
        if (kept == min_normal) return fp_bits(f, sign, 1u, 0u);
        if (kept == 0u) return fp_zero(f, sign);
        return fp_bits(f, sign, 0u, kept);
    }

    if (fp_shr(kept, (uint32_t)(frac + 1))) { kept >>= 1; E += 1; }
    biased = E + f->exp_bias;
    if ((uint32_t)biased >= f->exp_max) return fp_inf(f, sign);
    return fp_bits(f, sign, (uint32_t)biased, kept - fp_shl(1ull, (uint32_t)frac));
}

static uint64_t fp_addsub(uint64_t a, uint64_t b, uint32_t flip_b, const rt_fp_fmt *f)
{
    uint32_t sa, sb;
    uint64_t ma, mb;
    int32_t ea, eb;
    const int ka = fp_decode(a, f, &sa, &ma, &ea);
    const int kb = fp_decode(b, f, &sb, &mb, &eb);
    int32_t grid;
    uint64_t ka_m, kb_m, da, db;

    if (ka == FPK_NAN) return fp_quiet(a, f);
    if (kb == FPK_NAN) return fp_quiet(b, f);
    if (flip_b) sb ^= 1u;
    if (ka == FPK_INF || kb == FPK_INF) {
        if (ka == FPK_INF && kb == FPK_INF && sa != sb) return f->quiet;
        return (ka == FPK_INF) ? fp_inf(f, sa) : fp_inf(f, sb);
    }
    if (ma == 0u || mb == 0u) {
        if (ma == 0u && mb == 0u) return fp_zero(f, (sa == sb) ? sa : 0u);
        return fp_pack(ma ? sa : sb, ma ? ma : mb, ma ? ea : eb, 0, f);
    }

    grid = (ea >= eb) ? ea : eb;
    grid -= 3;
    ka_m = ma; kb_m = mb; da = 0u; db = 0u;
    if (ea - grid >= 0) ka_m = fp_shl(ma, (uint32_t)(ea - grid));
    else                fp_split(ma, (uint32_t)(grid - ea), &ka_m, &da);
    if (eb - grid >= 0) kb_m = fp_shl(mb, (uint32_t)(eb - grid));
    else                fp_split(mb, (uint32_t)(grid - eb), &kb_m, &db);

    if (sa == sb) {
        return fp_pack(sa, ka_m + kb_m, grid, (da != 0u || db != 0u) ? 1 : 0, f);
    }
    if (ka_m > kb_m) return fp_pack(sa, ka_m - kb_m, grid, da ? 1 : (db ? -1 : 0), f);
    if (ka_m < kb_m) return fp_pack(sb, kb_m - ka_m, grid, db ? 1 : (da ? -1 : 0), f);
    if (da != db) {
        if (da > db) return fp_pack(sa, da, ea, 0, f);
        return fp_pack(sb, db, eb, 0, f);
    }
    return fp_zero(f, 0u);
}

static uint64_t fp_mul(uint64_t a, uint64_t b, const rt_fp_fmt *f)
{
    uint32_t sa, sb;
    uint64_t ma, mb;
    int32_t ea, eb;
    const int ka = fp_decode(a, f, &sa, &ma, &ea);
    const int kb = fp_decode(b, f, &sb, &mb, &eb);

    if (ka == FPK_NAN) return fp_quiet(a, f);
    if (kb == FPK_NAN) return fp_quiet(b, f);
    if (ka == FPK_INF || kb == FPK_INF) {
        if ((ka == FPK_INF && kb == FPK_ZERO) || (kb == FPK_INF && ka == FPK_ZERO))
            return f->quiet;
        return fp_inf(f, sa ^ sb);
    }
    if (ma == 0u || mb == 0u) return fp_zero(f, sa ^ sb);

    if (f->frac_bits == 23u) {
        return fp_pack(sa ^ sb, rt_mul_u64(ma, mb), ea + eb, 0, f);
    } else {
        const uint32_t a1 = (uint32_t)(ma >> 32), a0 = (uint32_t)ma;
        const uint32_t b1 = (uint32_t)(mb >> 32), b0 = (uint32_t)mb;
        const uint64_t P = rt_mul_u64((uint64_t)a1, (uint64_t)b1);
        const uint64_t M = rt_mul_u64((uint64_t)a1, (uint64_t)b0)
                         + rt_mul_u64((uint64_t)a0, (uint64_t)b1);
        const uint64_t L = rt_mul_u64((uint64_t)a0, (uint64_t)b0);
        const uint64_t S = (uint64_t)(uint32_t)M + (L >> 32);
        const uint64_t T = P + (M >> 32) + (S >> 32);
        const uint64_t hi64 = T;
        const uint64_t lo64 = ((S & 0xFFFFFFFFULL) << 32) | (uint64_t)(uint32_t)L;
        uint64_t sig, dropped, keep;
        uint32_t shift, sticky;

        if (hi64 == 0u) {
            shift = ((uint32_t)fp_msb(lo64) > 54u) ? (uint32_t)fp_msb(lo64) - 54u : 0u;
            fp_split(lo64, shift, &keep, &dropped);
            sig = keep;
        } else {
            uint64_t low_keep, low_drop;
            shift = (uint32_t)fp_msb(hi64) + 10u;
            fp_split(lo64, shift, &low_keep, &low_drop);
            sig = fp_shl(hi64, 64u - shift) | low_keep;
            dropped = low_drop;
        }
        sticky = (dropped != 0u);
        return fp_pack(sa ^ sb, sig, ea + eb + (int32_t)shift, sticky ? 1 : 0, f);
    }
}

static uint64_t fp_div(uint64_t a, uint64_t b, const rt_fp_fmt *f)
{
    uint32_t sa, sb;
    uint64_t ma, mb;
    int32_t ea, eb;
    const int ka = fp_decode(a, f, &sa, &ma, &ea);
    const int kb = fp_decode(b, f, &sb, &mb, &eb);
    uint64_t rem, quot = 0u;
    int32_t i, shift;

    if (ka == FPK_NAN) return fp_quiet(a, f);
    if (kb == FPK_NAN) return fp_quiet(b, f);
    if (ka == FPK_INF || kb == FPK_INF) {
        if (ka == kb) return f->quiet;
        if (ka == FPK_INF) return fp_inf(f, sa ^ sb);
        return fp_zero(f, sa ^ sb);
    }
    if (ma == 0u && mb == 0u) return f->quiet;
    if (ma == 0u) return fp_zero(f, sa ^ sb);
    if (mb == 0u) return fp_inf(f, sa ^ sb);

    {
        const int32_t n = fp_msb(ma) - fp_msb(mb);
        if (n >= 0) mb = fp_shl(mb, (uint32_t)n);
        else        ma = fp_shl(ma, (uint32_t)(-n));
        shift = n;
    }

    rem = ma;
    if (rem >= mb) { rem -= mb; quot = 1u; }
    for (i = 0; i < (int32_t)f->frac_bits + 2; i++) {
        uint32_t bit;
        rem <<= 1;
        bit = (rem >= mb) ? 1u : 0u;
        if (bit) rem -= mb;
        quot = (quot << 1) | bit;
    }
    return fp_pack(sa ^ sb, quot, ea - eb + shift - (int32_t)f->frac_bits - 2, rem ? 1 : 0, f);
}

static int32_t fp_order(uint64_t a, uint64_t b, const rt_fp_fmt *f, int32_t unordered)
{
    const uint32_t sa = (uint32_t)(fp_shr(a, f->sign_shift) & 1u);
    const uint32_t sb = (uint32_t)(fp_shr(b, f->sign_shift) & 1u);
    const uint64_t ea = fp_shr(a, f->frac_bits) & f->exp_max, ma = a & f->mag_mask;
    const uint64_t eb = fp_shr(b, f->frac_bits) & f->exp_max, mb = b & f->mag_mask;
    int32_t mag;

    if ((ea == f->exp_max && ma) || (eb == f->exp_max && mb)) return unordered;

    if (ea != eb) mag = (ea > eb) ? 1 : -1;
    else if (ma != mb) mag = (ma > mb) ? 1 : -1;
    else mag = 0;

    if (sa != sb) {
        if (ea == 0u && eb == 0u && ma == 0u && mb == 0u) return 0;
        return sa ? -1 : 1;
    }
    return sa ? -mag : mag;
}

static uint64_t fp_trunc(uint64_t bits, const rt_fp_fmt *f, uint32_t *sign, int *cls)
{
    uint64_t sig, whole, dropped;
    int32_t exp;
    const int kind = fp_decode(bits, f, sign, &sig, &exp);

    *cls = kind;
    if (kind != FPK_FIN) return 0u;
    if (sig == 0u) return 0u;
    if (exp >= 0) {
        if ((int32_t)fp_msb(sig) + exp > 63) { *cls = FPK_BIG; return 0u; }
        return fp_shl(sig, (uint32_t)exp);
    }
    fp_split(sig, (uint32_t)(-exp), &whole, &dropped);
    return whole;
}

/* ── Exported binary32 (single precision) API ─────────────────────────── */

uint32_t rt_sf_add(uint32_t a, uint32_t b) { return (uint32_t)fp_addsub(a, b, 0u, &FP_F32); }
uint32_t rt_sf_sub(uint32_t a, uint32_t b) { return (uint32_t)fp_addsub(a, b, 1u, &FP_F32); }
uint32_t rt_sf_mul(uint32_t a, uint32_t b) { return (uint32_t)fp_mul(a, b, &FP_F32); }
uint32_t rt_sf_div(uint32_t a, uint32_t b) { return (uint32_t)fp_div(a, b, &FP_F32); }

int32_t rt_sf_cmp(uint32_t a, uint32_t b, int32_t unordered)
{
    return fp_order(a, b, &FP_F32, unordered);
}

int32_t rt_sf_unord(uint32_t a, uint32_t b)
{
    return (fp_is_nan(a, &FP_F32) || fp_is_nan(b, &FP_F32)) ? 1 : 0;
}

uint32_t rt_sf_from_i32(int32_t v)
{
    const uint32_t sign = (v < 0) ? 1u : 0u;
    const uint64_t mag = (v < 0) ? (uint64_t)0u - (uint64_t)(int64_t)v : (uint64_t)(uint32_t)v;
    return (uint32_t)fp_pack(sign, mag, 0, 0, &FP_F32);
}

uint32_t rt_sf_from_u32(uint32_t v)
{
    return (uint32_t)fp_pack(0u, (uint64_t)v, 0, 0, &FP_F32);
}

uint32_t rt_sf_from_i64(int64_t v)
{
    const uint32_t sign = (v < 0) ? 1u : 0u;
    const uint64_t mag = (v < 0) ? (uint64_t)0u - (uint64_t)v : (uint64_t)v;
    return (uint32_t)fp_pack(sign, mag, 0, 0, &FP_F32);
}

uint32_t rt_sf_from_u64(uint64_t v)
{
    return (uint32_t)fp_pack(0u, v, 0, 0, &FP_F32);
}

int32_t rt_sf_to_i32(uint32_t a)
{
    const uint32_t sign = a >> 31;
    const uint32_t be = (a >> 23) & 0xFFu;
    const uint32_t frac = a & 0x7FFFFFu;
    uint32_t mag;

    if (be == 0xFFu) return frac ? 0 : (sign ? (int32_t)0x80000000u : 0x7FFFFFFF);
    if (be < 127u) return 0;
    if (be >= 158u) return sign ? (int32_t)0x80000000u : 0x7FFFFFFF;
    if (be >= 150u) mag = (frac | 0x800000u) << (int)(be - 150u);
    else            mag = (frac | 0x800000u) >> (int)(150u - be);
    return (int32_t)(sign ? (0u - mag) : mag);
}

uint32_t rt_sf_to_u32(uint32_t a)
{
    const uint32_t be = (a >> 23) & 0xFFu;
    const uint32_t frac = a & 0x7FFFFFu;

    if (a >> 31) return 0u;
    if (be == 0xFFu) return frac ? 0u : 0xFFFFFFFFu;
    if (be < 127u) return 0u;
    if (be >= 159u) return 0xFFFFFFFFu;
    if (be >= 150u) return (frac | 0x800000u) << (int)(be - 150u);
    return (frac | 0x800000u) >> (int)(150u - be);
}

int64_t rt_sf_to_i64(uint32_t a)
{
    uint32_t sign;
    int cls;
    const uint64_t mag = fp_trunc((uint64_t)a, &FP_F32, &sign, &cls);
    const uint64_t max_i64 = 0x7FFFFFFFFFFFFFFFULL;
    if (cls == FPK_NAN) return 0;
    if (cls == FPK_BIG || cls == FPK_INF || mag > max_i64)
        return sign ? (int64_t)(~max_i64) : (int64_t)max_i64;
    return sign ? -(int64_t)mag : (int64_t)mag;
}

uint64_t rt_sf_to_u64(uint32_t a)
{
    uint32_t sign;
    int cls;
    const uint64_t mag = fp_trunc((uint64_t)a, &FP_F32, &sign, &cls);
    if (cls == FPK_NAN || sign) return 0ull;
    if (cls == FPK_BIG || cls == FPK_INF) return 0xFFFFFFFFFFFFFFFFULL;
    return mag;
}

/* ── Exported binary64 (double precision) API ─────────────────────────── */

uint64_t rt_df_add(uint64_t a, uint64_t b) { return fp_addsub(a, b, 0u, &FP_F64); }
uint64_t rt_df_sub(uint64_t a, uint64_t b) { return fp_addsub(a, b, 1u, &FP_F64); }
uint64_t rt_df_mul(uint64_t a, uint64_t b) { return fp_mul(a, b, &FP_F64); }
uint64_t rt_df_div(uint64_t a, uint64_t b) { return fp_div(a, b, &FP_F64); }

int32_t rt_df_cmp(uint64_t a, uint64_t b, int32_t unordered)
{
    return fp_order(a, b, &FP_F64, unordered);
}

int32_t rt_df_unord(uint64_t a, uint64_t b)
{
    return (fp_is_nan(a, &FP_F64) || fp_is_nan(b, &FP_F64)) ? 1 : 0;
}

uint32_t rt_df_to_sf(uint64_t a)
{
    uint32_t sign;
    uint64_t sig;
    int32_t exp;
    const int kind = fp_decode(a, &FP_F64, &sign, &sig, &exp);
    if (kind == FPK_NAN) return (uint32_t)fp_nan_convert(a, &FP_F64, &FP_F32);
    if (kind == FPK_INF) return (uint32_t)fp_inf(&FP_F32, sign);
    return (uint32_t)fp_pack(sign, sig, exp, 0, &FP_F32);
}

uint64_t rt_sf_to_df(uint32_t a)
{
    uint32_t sign;
    uint64_t sig;
    int32_t exp;
    const int kind = fp_decode((uint64_t)a, &FP_F32, &sign, &sig, &exp);
    if (kind == FPK_NAN) return fp_nan_convert((uint64_t)a, &FP_F32, &FP_F64);
    if (kind == FPK_INF) return fp_inf(&FP_F64, sign);
    return fp_pack(sign, sig, exp, 0, &FP_F64);
}

uint64_t rt_df_from_i32(int32_t v)
{
    const uint32_t sign = (v < 0) ? 1u : 0u;
    const uint64_t mag = (v < 0) ? (uint64_t)0u - (uint64_t)(int64_t)v : (uint64_t)(uint32_t)v;
    return fp_pack(sign, mag, 0, 0, &FP_F64);
}

uint64_t rt_df_from_u32(uint32_t v)
{
    return fp_pack(0u, (uint64_t)v, 0, 0, &FP_F64);
}

uint64_t rt_df_from_i64(int64_t v)
{
    const uint32_t sign = (v < 0) ? 1u : 0u;
    const uint64_t mag = (v < 0) ? (uint64_t)0u - (uint64_t)v : (uint64_t)v;
    return fp_pack(sign, mag, 0, 0, &FP_F64);
}

uint64_t rt_df_from_u64(uint64_t v)
{
    return fp_pack(0u, v, 0, 0, &FP_F64);
}

int32_t rt_df_to_i32(uint64_t a)
{
    uint32_t sign;
    int cls;
    const uint64_t mag = fp_trunc(a, &FP_F64, &sign, &cls);
    if (cls == FPK_NAN) return 0;
    if (cls == FPK_BIG || cls == FPK_INF || mag > 0x7FFFFFFFu)
        return sign ? (int32_t)0x80000000u : 0x7FFFFFFF;
    return (int32_t)(sign ? (uint32_t)0u - (uint32_t)mag : (uint32_t)mag);
}

uint32_t rt_df_to_u32(uint64_t a)
{
    uint32_t sign;
    int cls;
    const uint64_t mag = fp_trunc(a, &FP_F64, &sign, &cls);
    if (cls == FPK_NAN || sign) return 0u;
    if (cls == FPK_BIG || cls == FPK_INF || mag > 0xFFFFFFFFu) return 0xFFFFFFFFu;
    return (uint32_t)mag;
}

int64_t rt_df_to_i64(uint64_t a)
{
    uint32_t sign;
    int cls;
    const uint64_t mag = fp_trunc(a, &FP_F64, &sign, &cls);
    const uint64_t max_i64 = 0x7FFFFFFFFFFFFFFFULL;
    if (cls == FPK_NAN) return 0;
    if (cls == FPK_BIG || cls == FPK_INF || mag > max_i64)
        return sign ? (int64_t)(~max_i64) : (int64_t)max_i64;
    return sign ? -(int64_t)mag : (int64_t)mag;
}

uint64_t rt_df_to_u64(uint64_t a)
{
    uint32_t sign;
    int cls;
    const uint64_t mag = fp_trunc(a, &FP_F64, &sign, &cls);
    if (cls == FPK_NAN || sign) return 0ull;
    if (cls == FPK_BIG || cls == FPK_INF) return 0xFFFFFFFFFFFFFFFFULL;
    return mag;
}
