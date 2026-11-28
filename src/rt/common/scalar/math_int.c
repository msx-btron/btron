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
