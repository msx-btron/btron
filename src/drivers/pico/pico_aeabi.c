/*
 * pico_aeabi.c — Minimal Freestanding ARM EABI Integer Divide & Memory Builtins
 *
 * Needed for `-ffreestanding -nostdlib` on ARMv6-M (RP2040 Cortex-M0+, which
 * lacks hardware UDIV/SDIV and has only a 32×32→32 multiply) and for
 * compiler-generated calls. memcpy and memset are B-RT on RP2040.
 * 64-bit products are four 16×16
 * multiplies. Division is restoring division that shifts one bit at a
 * time. A variable shift on this core costs a cycle per bit, and the
 * old 32-step form paid that on every edge and every projection.
 * Quotients match the truncating EABI divide, including a zero divisor.
 * This is not the SIO divider.
 * __aeabi_ldivmod / __aeabi_uldivmod return the quotient in r0:r1 and the
 * remainder in r2:r3; clang reads r2:r3 for the `%` operator.
 *
 * Copyright 2026 Synrc Research Center. MIT License.
 */

#include <stdint.h>
#include <stddef.h>
#include <rt/math.h>

/* Portable 32/64-bit limb divide and 64-bit multiply live in
 * src/rt/common/scalar/math_int.c (rt_udivmod32, rt_udivmod64, rt_idivmod64,
 * rt_mul_u64). This file provides only the ARM EABI calling-convention shims. */

uint32_t __aeabi_uidiv(uint32_t n, uint32_t d)
{
    return rt_udivmod32(n, d, NULL);
}

uint64_t __aeabi_uidivmod(uint32_t n, uint32_t d)
{
    uint32_t rem = 0u;
    uint32_t quot = rt_udivmod32(n, d, &rem);
    return ((uint64_t)rem << 32u) | (uint64_t)quot;
}

int32_t __aeabi_idiv(int32_t n, int32_t d)
{
    int neg = (n < 0) ^ (d < 0);
    uint32_t un = (n < 0) ? (0u - (uint32_t)n) : (uint32_t)n;
    uint32_t ud = (d < 0) ? (0u - (uint32_t)d) : (uint32_t)d;
    uint32_t q  = rt_udivmod32(un, ud, NULL);
    return neg ? (int32_t)(0u - q) : (int32_t)q;
}

uint64_t __aeabi_idivmod(int32_t n, int32_t d)
{
    int qneg = (n < 0) ^ (d < 0);
    int rneg = (n < 0);
    uint32_t un = (n < 0) ? (0u - (uint32_t)n) : (uint32_t)n;
    uint32_t ud = (d < 0) ? (0u - (uint32_t)d) : (uint32_t)d;
    uint32_t rem = 0u;
    uint32_t quot = rt_udivmod32(un, ud, &rem);
    uint32_t sq = qneg ? (0u - quot) : quot;
    uint32_t sr = rneg ? (0u - rem)  : rem;
    return ((uint64_t)sr << 32u) | (uint64_t)sq;
}

int64_t __aeabi_lmul(int64_t a, int64_t b)
{
    return (int64_t)rt_mul_u64((uint64_t)a, (uint64_t)b);
}

__attribute__((used))
static void sdivmod_out(uint32_t nl, uint32_t nh, uint32_t dl, uint32_t dh,
                        uint32_t *o)
{
    if ((dl | dh) == 0u) {
        o[0] = o[1] = o[2] = o[3] = 0u;
        return;
    }
    int64_t n = (int64_t)(((uint64_t)nh << 32) | nl);
    int64_t d = (int64_t)(((uint64_t)dh << 32) | dl);
    int64_t r = 0;
    int64_t q = rt_idivmod64(n, d, &r);
    o[0] = (uint32_t)(uint64_t)q;
    o[1] = (uint32_t)((uint64_t)q >> 32);
    o[2] = (uint32_t)(uint64_t)r;
    o[3] = (uint32_t)((uint64_t)r >> 32);
}

__attribute__((used))
static void udivmod_out(uint32_t nl, uint32_t nh, uint32_t dl, uint32_t dh,
                        uint32_t *o)
{
    if ((dl | dh) == 0u) {
        o[0] = o[1] = o[2] = o[3] = 0u;
        return;
    }
    uint64_t n = ((uint64_t)nh << 32) | nl;
    uint64_t d = ((uint64_t)dh << 32) | dl;
    uint64_t r = 0ull;
    uint64_t q = rt_udivmod64(n, d, &r);
    o[0] = (uint32_t)q;
    o[1] = (uint32_t)(q >> 32);
    o[2] = (uint32_t)r;
    o[3] = (uint32_t)(r >> 32);
}

__attribute__((naked)) void __aeabi_ldivmod(void)
{
    __asm__ volatile(
        "push {r4, lr}\n\t"
        "sub sp, sp, #24\n\t"
        "mov r4, sp\n\t"
        "adds r4, r4, #8\n\t"
        "str r4, [sp]\n\t"
        "bl sdivmod_out\n\t"
        "ldr r0, [sp, #8]\n\t"
        "ldr r1, [sp, #12]\n\t"
        "ldr r2, [sp, #16]\n\t"
        "ldr r3, [sp, #20]\n\t"
        "add sp, sp, #24\n\t"
        "pop {r4, pc}\n\t"
    );
}

__attribute__((naked)) void __aeabi_uldivmod(void)
{
    __asm__ volatile(
        "push {r4, lr}\n\t"
        "sub sp, sp, #24\n\t"
        "mov r4, sp\n\t"
        "adds r4, r4, #8\n\t"
        "str r4, [sp]\n\t"
        "bl udivmod_out\n\t"
        "ldr r0, [sp, #8]\n\t"
        "ldr r1, [sp, #12]\n\t"
        "ldr r2, [sp, #16]\n\t"
        "ldr r3, [sp, #20]\n\t"
        "add sp, sp, #24\n\t"
        "pop {r4, pc}\n\t"
    );
}

#if !defined(PICO_BOARD_RP2040)
void *memset(void *dst, int c, size_t n)
{
    uint8_t *p = (uint8_t *)dst;
    while (n--) *p++ = (uint8_t)c;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}
#else
void *memset(void *dst, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
#endif

void __aeabi_memclr(void *dst, size_t n)        { (void)memset(dst, 0, n); }
void __aeabi_memclr4(void *dst, size_t n)       { (void)memset(dst, 0, n); }
void __aeabi_memclr8(void *dst, size_t n)       { (void)memset(dst, 0, n); }
void __aeabi_memset(void *dst, size_t n, int c) { (void)memset(dst, c, n); }
void __aeabi_memset4(void *dst, size_t n, int c){ (void)memset(dst, c, n); }
void __aeabi_memcpy(void *d, const void *s, size_t n)  { (void)memcpy(d, s, n); }
void __aeabi_memcpy4(void *d, const void *s, size_t n) { (void)memcpy(d, s, n); }
