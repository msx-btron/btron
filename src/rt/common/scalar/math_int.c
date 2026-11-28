/*
 * B-System (BTRON 3.20) — src/rt/common/scalar/math_int.c
 * Portable C99 Scalar Integer (Non-FPU) Math Library (B-RT)
 * Pure C99 integer arithmetic, zero FPU instructions, zero heap allocation,
 * adheres to NASA/JPL Power of Ten rules.
 */

#include <rt/math.h>
#include <stdint.h>

int32_t rt_abs_i32(int32_t x) {
    if (x == INT32_MIN) return INT32_MAX;
    return (x < 0) ? -x : x;
}

int64_t rt_abs_i64(int64_t x) {
    if (x == INT64_MIN) return INT64_MAX;
    return (x < 0) ? -x : x;
}

int32_t rt_clamp_i32(int32_t x, int32_t lo, int32_t hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

int64_t rt_clamp_i64(int64_t x, int64_t lo, int64_t hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

int rt_clz32(uint32_t x) {
    if (x == 0u) return 32;
    int n = 0;
    if ((x & 0xFFFF0000u) == 0u) { n += 16; x <<= 16; }
    if ((x & 0xFF000000u) == 0u) { n +=  8; x <<=  8; }
    if ((x & 0xF0000000u) == 0u) { n +=  4; x <<=  4; }
    if ((x & 0xC0000000u) == 0u) { n +=  2; x <<=  2; }
    if ((x & 0x80000000u) == 0u) { n +=  1; }
    return n;
}

int rt_clz64(uint64_t x) {
    if (x == 0ull) return 64;
    uint32_t hi = (uint32_t)(x >> 32);
    if (hi != 0u) return rt_clz32(hi);
    return 32 + rt_clz32((uint32_t)(x & 0xFFFFFFFFu));
}

int rt_ctz32(uint32_t x) {
    if (x == 0u) return 32;
    int n = 0;
    if ((x & 0x0000FFFFu) == 0u) { n += 16; x >>= 16; }
    if ((x & 0x000000FFu) == 0u) { n +=  8; x >>=  8; }
    if ((x & 0x0000000Fu) == 0u) { n +=  4; x >>=  4; }
    if ((x & 0x00000003u) == 0u) { n +=  2; x >>=  2; }
    if ((x & 0x00000001u) == 0u) { n +=  1; }
    return n;
}

int rt_ctz64(uint64_t x) {
    if (x == 0ull) return 64;
    uint32_t lo = (uint32_t)(x & 0xFFFFFFFFu);
    if (lo != 0u) return rt_ctz32(lo);
    return 32 + rt_ctz32((uint32_t)(x >> 32));
}

int rt_popcount32(uint32_t x) {
    x = x - ((x >> 1) & 0x55555555u);
    x = (x & 0x33333333u) + ((x >> 2) & 0x33333333u);
    x = (x + (x >> 4)) & 0x0F0F0F0Fu;
    return (int)((x * 0x01010101u) >> 24);
}

int rt_popcount64(uint64_t x) {
    return rt_popcount32((uint32_t)(x & 0xFFFFFFFFu))
         + rt_popcount32((uint32_t)(x >> 32));
}

int rt_ilog2_u32(uint32_t x) {
    if (x == 0u) return -1;
    return 31 - rt_clz32(x);
}

int rt_ilog2_u64(uint64_t x) {
    if (x == 0ull) return -1;
    return 63 - rt_clz64(x);
}

uint32_t rt_isqrt32(uint32_t n) {
    uint32_t res = 0u;
    uint32_t bit = 1u << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0u) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

uint64_t rt_isqrt64(uint64_t n) {
    uint64_t res = 0ull;
    uint64_t bit = 1ull << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0ull) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

uint32_t rt_gcd32(uint32_t a, uint32_t b) {
    for (int i = 0; i < 64 && b != 0u; i++) {
        uint32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

uint64_t rt_gcd64(uint64_t a, uint64_t b) {
    for (int i = 0; i < 128 && b != 0ull; i++) {
        uint64_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

uint32_t rt_lcm32(uint32_t a, uint32_t b) {
    if (a == 0u || b == 0u) return 0u;
    return (a / rt_gcd32(a, b)) * b;
}

int64_t rt_ipow64(int64_t base, uint32_t exp) {
    int64_t result = 1;
    for (int i = 0; i < 32 && exp != 0u; i++) {
        if (exp & 1u) result *= base;
        base *= base;
        exp >>= 1;
    }
    return result;
}

uint64_t rt_muldiv64(uint64_t a, uint64_t b, uint64_t d) {
    if (d == 0ull) return 0ull;
    /* Split into quotient + remainder to avoid 64-bit overflow when possible */
    uint64_t q = a / d;
    uint64_t r = a % d;
    return q * b + (r * b) / d;
}

/* ── Portable 32/64-bit Limb Arithmetic (No HW Divide, No 64-bit Mul/Shift) ─
 * Safe to call from compiler-runtime builtins (__aeabi_*, __udivdi3, __divdi3)
 * and softfp.c on Cortex-M0+, MIPS O32, i686, M68k, and RV32I without recursion. */

uint32_t rt_udivmod32(uint32_t n, uint32_t d, uint32_t *rem) {
    uint32_t bit, q;
    if (d == 0u) {
        if (rem) *rem = 0u;
        return 0u;
    }
    if (n < d) {
        if (rem) *rem = n;
        return 0u;
    }
    bit = 1u;
    while ((d & 0x80000000u) == 0u) {
        uint32_t nxt = d << 1;
        if (nxt > n) break;
        d = nxt;
        bit <<= 1;
    }
    q = 0u;
    while (bit != 0u) {
        if (n >= d) {
            n -= d;
            q |= bit;
        }
        d >>= 1;
        bit >>= 1;
    }
    if (rem) *rem = n;
    return q;
}

static void rt_div64_32(uint32_t nh, uint32_t nl, uint32_t d, uint32_t *q, uint32_t *r) {
    uint32_t rem = nh;
    uint32_t quot = 0u;
    for (int i = 0; i < 32; i++) {
        uint32_t bit = nl >> 31;
        uint32_t carry = rem >> 31;
        rem = (rem << 1) | bit;
        nl <<= 1;
        quot <<= 1;
        if (carry || rem >= d) {
            rem -= d;
            quot |= 1u;
        }
    }
    *q = quot;
    *r = rem;
}

uint64_t rt_udivmod64(uint64_t n, uint64_t d, uint64_t *rem) {
    uint32_t nl = (uint32_t)n, nh = (uint32_t)(n >> 32);
    uint32_t dl = (uint32_t)d, dh = (uint32_t)(d >> 32);
    uint32_t rq_l = 0u, rq_h = 0u, rr_l = 0u, rr_h = 0u;

    if ((dl | dh) == 0u) {
        if (rem) *rem = n;
        return 0ull;
    }
    if (dh == 0u && nh == 0u) {
        uint32_t r32 = 0u;
        uint32_t q32 = rt_udivmod32(nl, dl, &r32);
        if (rem) *rem = (uint64_t)r32;
        return (uint64_t)q32;
    }
    if (dh == 0u && nh < dl) {
        uint32_t q32 = 0u, r32 = 0u;
        rt_div64_32(nh, nl, dl, &q32, &r32);
        if (rem) *rem = (uint64_t)r32;
        return (uint64_t)q32;
    }
    for (int i = 0; i < 64; i++) {
        uint32_t bit = nh >> 31;
        uint32_t top = rr_h >> 31;
        rr_h = (rr_h << 1) | (rr_l >> 31);
        rr_l = (rr_l << 1) | bit;
        nh = (nh << 1) | (nl >> 31);
        nl <<= 1;
        rq_h = (rq_h << 1) | (rq_l >> 31);
        rq_l <<= 1;
        if (top || (rr_h > dh) || (rr_h == dh && rr_l >= dl)) {
            uint32_t borrow = (rr_l < dl) ? 1u : 0u;
            rr_l -= dl;
            rr_h -= dh + borrow;
            rq_l |= 1u;
        }
    }
    if (rem) *rem = ((uint64_t)rr_h << 32) | (uint64_t)rr_l;
    return ((uint64_t)rq_h << 32) | (uint64_t)rq_l;
}

int64_t rt_idivmod64(int64_t n, int64_t d, int64_t *rem) {
    if (d == 0) {
        if (rem) *rem = n;
        return 0;
    }
    int nneg = (n < 0);
    int dneg = (d < 0);
    uint64_t un = nneg ? (0ull - (uint64_t)n) : (uint64_t)n;
    uint64_t ud = dneg ? (0ull - (uint64_t)d) : (uint64_t)d;
    uint64_t ur = 0ull;
    uint64_t uq = rt_udivmod64(un, ud, &ur);
    if (rem) *rem = nneg ? (int64_t)(0ull - ur) : (int64_t)ur;
    return (nneg ^ dneg) ? (int64_t)(0ull - uq) : (int64_t)uq;
}

static void rt_mul32_wide(uint32_t a, uint32_t b, uint32_t *lo, uint32_t *hi) {
    uint32_t a0 = a & 0xFFFFu, a1 = a >> 16;
    uint32_t b0 = b & 0xFFFFu, b1 = b >> 16;
    uint32_t p00 = a0 * b0;
    uint32_t p01 = a0 * b1;
    uint32_t p10 = a1 * b0;
    uint32_t p11 = a1 * b1;
    uint32_t mid = (p00 >> 16) + (p01 & 0xFFFFu) + (p10 & 0xFFFFu);
    *lo = (p00 & 0xFFFFu) | (mid << 16);
    *hi = p11 + (p01 >> 16) + (p10 >> 16) + (mid >> 16);
}

uint64_t rt_mul_u64(uint64_t a, uint64_t b) {
    uint32_t al = (uint32_t)a, ah = (uint32_t)(a >> 32);
    uint32_t bl = (uint32_t)b, bh = (uint32_t)(b >> 32);
    uint32_t lo = 0u, hi = 0u;
    rt_mul32_wide(al, bl, &lo, &hi);
    hi += al * bh;
    hi += ah * bl;
    return ((uint64_t)hi << 32) | (uint64_t)lo;
}

#if !defined(__STDC_HOSTED__) || __STDC_HOSTED__ == 0 || defined(BTRON_UEFI_TARGET) || defined(RT_EXPORT_LIBINT64)
/* 64-bit integer compiler-runtime libcalls for freestanding 32-bit targets
 * (MIPS O32 PS2, i686 UEFI / PC-98, M68k, ARM32). Replaces src/kernel/libint64.c. */
uint64_t __udivdi3(uint64_t a, uint64_t b) {
    return rt_udivmod64(a, b, 0);
}

uint64_t __umoddi3(uint64_t a, uint64_t b) {
    uint64_t r = 0ull;
    (void)rt_udivmod64(a, b, &r);
    return r;
}

int64_t __divdi3(int64_t a, int64_t b) {
    return rt_idivmod64(a, b, 0);
}
#endif
