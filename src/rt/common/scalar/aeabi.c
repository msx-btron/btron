/*
 * B-System (BTRON 3.20) — src/rt/common/scalar/aeabi.c
 * ARM32 EABI 64-bit Integer <-> IEEE-754 Float/Double Conversion Shims (B-RT)
 *
 * Delegates all 6 conversions (__aeabi_l2d, __aeabi_ul2d, __aeabi_l2f,
 * __aeabi_ul2f, __aeabi_d2lz, __aeabi_f2ulz) to the single host-proven
 * IEEE-754 RNE engine in src/rt/common/scalar/softfp.c.
 *
 * Copyright 2026 Synrc Research Center. MIT License.
 */

#include <stdint.h>
#include <rt/softfp.h>

static inline double   ae_u2d(uint64_t u) { union { uint64_t u; double d; } x; x.u = u; return x.d; }
static inline uint64_t ae_d2u(double d)   { union { double d; uint64_t u; } x; x.d = d; return x.u; }
static inline float    ae_u2f(uint32_t u) { union { uint32_t u; float f;  } x; x.u = u; return x.f; }
static inline uint32_t ae_f2u(float f)    { union { float f; uint32_t u;  } x; x.f = f; return x.u; }

double __aeabi_l2d(long long v)
{
    return ae_u2d(rt_df_from_i64((int64_t)v));
}

double __aeabi_ul2d(unsigned long long v)
{
    return ae_u2d(rt_df_from_u64((uint64_t)v));
}

float __aeabi_l2f(long long v)
{
    return ae_u2f(rt_sf_from_i64((int64_t)v));
}

float __aeabi_ul2f(unsigned long long v)
{
    return ae_u2f(rt_sf_from_u64((uint64_t)v));
}

long long __aeabi_d2lz(double d)
{
    return (long long)rt_df_to_i64(ae_d2u(d));
}

unsigned long long __aeabi_d2ulz(double d)
{
    return (unsigned long long)rt_df_to_u64(ae_d2u(d));
}

long long __aeabi_f2lz(float f)
{
    return (long long)rt_sf_to_i64(ae_f2u(f));
}

unsigned long long __aeabi_f2ulz(float f)
{
    return (unsigned long long)rt_sf_to_u64(ae_f2u(f));
}
