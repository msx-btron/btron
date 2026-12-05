#if !defined(RT_SCALAR_MATH_ONLY)
#if defined(__STDC_HOSTED__) && __STDC_HOSTED__ == 1 && !defined(BTRON_UEFI_TARGET)
#include_next <math.h>
#ifndef M_PI
#define M_PI 3.1415926535897932384626433832795
#endif

#define BTRON_F2I(x) ((int)(x))
#define BTRONFLT_LT(a, b) ((a) < (b))
#else
#ifndef _GL_MATH_H_
#define _GL_MATH_H_

#ifndef M_PI
#define M_PI 3.1415926535897932384626433832795
#endif

static inline int btron_dexp(double x) {
    union { double d; unsigned long long u; } v;
    v.d = x;
    return (int)((v.u >> 52) & 0x7ff) - 1023;
}

static inline double btron_ldexp(double x, int e) {
    union { double d; unsigned long long u; } v;
    v.d = x;
    v.u += (unsigned long long)(long long)e << 52;
    return v.d;
}

#if defined(BTRON_PS2_FP_HW)
#include "ps2_fp.h"                 /* ps2_sf_fixsfsi(), ps2_fp_bits_f(), ps2_fp_lt_s() */
#define BTRON_F2I(x) ((int)ps2_sf_fixsfsi(ps2_fp_bits_f(x)))

#define BTRONFLT_LT(a, b) (ps2_fp_lt_s(ps2_fp_bits_f(a), ps2_fp_bits_f(b)) != 0)
#else
#define BTRON_F2I(x) ((int)(x))
#define BTRONFLT_LT(a, b) ((a) < (b))
#endif

#if defined(__i386__) || defined(__x86_64__)

static inline double sin(double x) {
    double res;
    __asm__ ("fsin" : "=t" (res) : "0" (x));
    return res;
}

static inline double cos(double x) {
    double res;
    __asm__ ("fcos" : "=t" (res) : "0" (x));
    return res;
}

static inline double sqrt(double x) {
    double res;
    __asm__ ("fsqrt" : "=t" (res) : "0" (x));
    return res;
}

#else /* no x87: everything below is series and exponent arithmetic */

static inline float fabsf(float);

static inline double sqrt(double x) {
    if (x == 0.0) return 0.0;
    if (x < 0.0)  return (x - x) / (x - x);         /* NaN, as a real sqrt answers */
    int e = btron_dexp(x);
    double m = btron_ldexp(x, -e);                  /* [1,2) */
    if (e & 1) m += m;                              /* [1,4), and sqrt pairs the odd e */
    double r = m < 2.0 ? 1.3 : 1.8;
    for (int i = 0; i < 6; i++) r = 0.5 * (r + m / r);

    int k = (e >= 0 || (e & 1) == 0) ? e / 2 : (e - 1) / 2;
    return btron_ldexp(r, k);
}

static inline void btron_sincos(double x, double *s, double *c) {
    const double pi = 3.14159265358979323846, pi2 = 6.28318530717958647693;
    int neg_sin = 0;
    if (x < 0.0) { x = -x; neg_sin = 1; }               /* sin is odd, cos even */
    if (x > pi) x -= (double)(long long)(x / pi2) * pi2; /* into [0,2pi) */
    if (x > pi) { x = pi2 - x; neg_sin = !neg_sin; }     /* sin(2pi-a) = -sin(a) */
    int flip_cos = 0;
    if (x > pi / 2.0) { x = pi - x; flip_cos = 1; } /* now in [0,pi/2] */
    int swap = 0;
    if (x > pi / 4.0) { x = pi / 2.0 - x; swap = 1; }   /* now in [0,pi/4] */
    double a2 = x * x, term, sum;
    term = x; sum = x;
    for (int n = 3; n <= 13; n += 2) { term *= -a2 / ((double)n * (double)(n - 1)); sum += term; }
    double sn = sum;
    term = 1.0; sum = 1.0;
    for (int n = 2; n <= 14; n += 2) { term *= -a2 / ((double)n * (double)(n - 1)); sum += term; }
    double cs = sum;
    *s = swap ? cs : sn;
    *c = swap ? sn : cs;
    if (flip_cos) *c = -*c;
    if (neg_sin)  *s = -*s;
}

static inline double sin(double x) { double s, c; btron_sincos(x, &s, &c); return s; }
static inline double cos(double x) { double s, c; btron_sincos(x, &s, &c); return c; }

static inline float sqrtf(float x) {
    if (x == 0.0f) return x;                        /* +-0 keeps its own sign, as libm */
    union { float f; unsigned int u; } v;
    v.f = x;
    const unsigned int e = (v.u >> 23) & 0xFFu;

    if ((v.u >> 31) || (e == 0xFFu && (v.u & 0x7FFFFFu) != 0u))
        return (x - x) / (x - x);                   /* negative and NaN both answer NaN */
    if (e == 0xFFu) return x;                       /* +inf is its own root */

    float back = 1.0f;
    if (e == 0u) { v.f = x * 281474976710656.0f; back = 5.96046448e-8f; }
    const float s = v.f;                            /* the value whose root this is */

    v.u = 0x5F3759DFu - (v.u >> 1);
    float r = v.f;

    const float half = s * 0.5f;
    for (int i = 0; i < 3; i++) r = r * (1.5f - half * r * r);
    return back * (half * (r + r));                 /* s * r, without a second multiply */
}

static inline void btron_sincosf(float x, float *s, float *c) {
    const float pi = 3.14159274f, pi2 = 6.28318548f;
    const float pio2 = 1.57079637f, pio4 = 0.78539819f;

    const float pi2_lo = -1.74845553e-7f;
    int neg_sin = 0;
    if (x < 0.0f) { x = -x; neg_sin = 1; }                  /* sin odd, cos even */
    if (BTRONFLT_LT(pi, x)) {
        const float k = (float)BTRON_F2I(x / pi2);
        x -= pi2 * k;
        x -= pi2_lo * k;                                    /* into [0,2pi) */
    }

    if (BTRONFLT_LT(pi, x)) { x = (pi2 - x) + pi2_lo; neg_sin = !neg_sin; }  /* sin(2pi-a) = -sin(a) */
    int flip_cos = 0;
    if (BTRONFLT_LT(pio2, x)) { x = pi - x; flip_cos = 1; }  /* now in [0,pi/2] */
    int swap = 0;
    if (BTRONFLT_LT(pio4, x)) { x = pio2 - x; swap = 1; }    /* now in [0,pi/4] */

    const float x2 = x * x;
    const float sn = x * (1.0f + x2 * (-1.66666667e-1f + x2 * (8.33333333e-3f +
                        x2 * (-1.98412698e-4f + x2 * 2.75573192e-6f))));
    const float cs = 1.0f + x2 * (-5.0e-1f + x2 * (4.16666667e-2f +
                        x2 * (-1.38888889e-3f + x2 * 2.48015873e-5f)));
    *s = swap ? cs : sn;
    *c = swap ? sn : cs;
    if (flip_cos) *c = -*c;
    if (neg_sin)  *s = -*s;
}

static inline void btron_sincosf_far(float x, float *s, float *c) {
    const double pi2 = 6.28318530717958647693;
    const double pi2_lo = 2.44929359829470641e-16;
    const double d = x;

    const double q = d * 0.15915494309189533577;
    const long long kk = (long long)(q + (q < 0.0 ? -0.5 : 0.5));
    const double dk = (double)kk;
    btron_sincosf((float)(d - dk * pi2 - dk * pi2_lo), s, c);
}

static inline float sinf(float x) {
    float s, c;
    if (BTRONFLT_LT(fabsf(x), 12.5663706f)) { btron_sincosf(x, &s, &c); return s; }
    if (BTRONFLT_LT(fabsf(x), 2147483648.0f)) { btron_sincosf_far(x, &s, &c); return s; }
    return (float)sin((double)x);
}

static inline float cosf(float x) {
    float s, c;
    if (BTRONFLT_LT(fabsf(x), 12.5663706f)) { btron_sincosf(x, &s, &c); return c; }
    if (BTRONFLT_LT(fabsf(x), 2147483648.0f)) { btron_sincosf_far(x, &s, &c); return c; }
    return (float)cos((double)x);
}

static inline float floorf(float x) {
    union { float f; unsigned int u; } v;
    v.f = x;
    const unsigned int e = (v.u >> 23) & 0xFFu;
    if (e >= 127u + 23u) return x;                  /* integral already, or inf/NaN */
    if (e < 127u)                                    /* |x| < 1: 0, or -1 if negative */
        return (v.u & 0x7FFFFFu) == 0u ? x           /* +-0 keeps its own sign */
                                       : (v.u & 0x80000000u) ? -1.0f : 0.0f;
    const unsigned int mask = 0x007FFFFFu >> (e - 127u);
    const unsigned int dropped = v.u & mask;
    v.u &= ~mask;                                        /* truncate toward zero */

    if (dropped && (v.u & 0x80000000u)) return v.f - 1.0f;
    return v.f;
}

#endif /* x87 or series */

static inline double fabs(double x) {
    return (x < 0.0) ? -x : x;
}

static inline double atan(double x) {
    int neg = 0, inv = 0;
    if (x < 0.0) { neg = 1; x = -x; }
    if (x > 1.0) { inv = 1; x = 1.0 / x; }   /* atan(x) + atan(1/x) = pi/2 */
    int halves = 0;

    while (x > 0.4142135624) {
        x = x / (1.0 + sqrt(1.0 + x * x));
        halves++;
    }
    double x2 = x * x, term = x, sum = x;
    for (double i = 3.0; i < 41.0; i += 2.0) { term *= -x2; sum += term / i; }
    double r = sum;
    while (halves--) r += r;
    if (inv) r = M_PI / 2.0 - r;
    return neg ? -r : r;
}

static inline double atan2(double y, double x) {
    if (x == 0.0) {
        if (y > 0.0) return M_PI / 2.0;
        if (y < 0.0) return -M_PI / 2.0;
        return 0.0;
    }
    double a = atan(y / x);
    if (x > 0.0) return a;
    return a + (y >= 0.0 ? M_PI : -M_PI);
}

static inline float fabsf(float x)  { return (x < 0.0f) ? -x : x; }
static inline float atan2f(float y, float x) { return (float)atan2((double)y, (double)x); }

static inline double floor(double x) {
    int i = (int)x;
    if (x < (double)i) return (double)(i - 1);
    return (double)i;
}

#if defined(__i386__) || defined(__x86_64__)
static inline float sinf(float x)   { return (float)sin((double)x); }
static inline float cosf(float x)   { return (float)cos((double)x); }
static inline float sqrtf(float x)  { return (float)sqrt((double)x); }
static inline float floorf(float x) { return (float)floor((double)x); }
#endif

static inline double btron_log(double x) {
    int e = btron_dexp(x);
    double m = btron_ldexp(x, -e);              /* [1,2) */
    if (m > 1.41421356237309504880) { m *= 0.5; e++; }   /* [sqrt(1/2),sqrt(2)] */
    double z = (m - 1.0) / (m + 1.0);           /* log m = 2*atanh z */
    double z2 = z * z, term = z, sum = z;
    for (int n = 3; n <= 25; n += 2) { term *= z2; sum += term / (double)n; }
    return 2.0 * sum + (double)e * 0.69314718055994530942;
}

static inline double log10(double x) {
    if (x <= 0.0) return 0.0;
    return btron_log(x) * 0.43429448190325182765;
}

static inline double btron_exp(double x) {
    double n = (double)(long long)(x * 1.44269504088896340736);
    double f = x - n * 0.69314718055994530942;
    double term = 1.0, sum = 1.0;
    for (int i = 1; i <= 13; i++) { term *= f / (double)i; sum += term; }
    return btron_ldexp(sum, (int)n);
}

static inline double pow(double x, double y) {
    if (x <= 0.0) return 0.0;
    if (y == 0.0) return 1.0;
    int yi = (int)y;
    if (y == (double)yi && yi > 0) {
        double r = 1.0;
        double b = x;
        while (yi > 0) {
            if (yi & 1) r *= b;
            b *= b;
            yi >>= 1;
        }
        return r;
    }
#if defined(__i386__) || defined(__x86_64__)
    double res;
    __asm__ ("fyl2x\n\t"
             "fld %%st(0)\n\t"
             "frndint\n\t"
             "fsubr %%st, %%st(1)\n\t"
             "fxch\n\t"
             "f2xm1\n\t"
             "fld1\n\t"
             "faddp\n\t"
             "fscale\n\t"
             "fstp %%st(1)"
             : "=t" (res) : "0" (x), "u" (y) : "st(1)");
    return res;
#else
    return btron_exp(y * btron_log(x));
#endif
}

static inline float powf(float x, float y) { return (float)pow((double)x, (double)y); }
static inline long long llround(double x) { return (long long)(x >= 0.0 ? x + 0.5 : x - 0.5); }

#ifndef M_E
#define M_E 2.71828182845904523536
#endif

static inline double exp(double x) { return pow(M_E, x); }
static inline float expf(float x) { return (float)exp((double)x); }
static inline double log(double x) { return btron_log(x); }
static inline float logf(float x) { return (float)btron_log((double)x); }
static inline double log2(double x) { return btron_log(x) / 0.69314718055994530942; }
static inline float log2f(float x) { return (float)log2((double)x); }
static inline float log10f(float x) { return (float)log10((double)x); }
static inline double tan(double x) {
    double c = cos(x);
    return (c != 0.0) ? (sin(x) / c) : 0.0;
}
static inline float tanf(float x) { return (float)tan((double)x); }
static inline double tanh(double x) {
    if (x > 20.0) return 1.0;
    if (x < -20.0) return -1.0;
    double e2x = exp(2.0 * x);
    return (e2x - 1.0) / (e2x + 1.0);
}
static inline float tanhf(float x) { return (float)tanh((double)x); }
static inline double ceil(double x) { return -floor(-x); }
static inline float ceilf(float x) { return (float)ceil((double)x); }
static inline double asin(double x) {
    if (x >= 1.0) return 3.14159265358979323846 / 2.0;
    if (x <= -1.0) return -3.14159265358979323846 / 2.0;
    return atan(x / sqrt(1.0 - x * x));
}
static inline float asinf(float x) { return (float)asin((double)x); }
static inline double acos(double x) {
    return (3.14159265358979323846 / 2.0) - asin(x);
}
static inline float acosf(float x) { return (float)acos((double)x); }
static inline double fmod(double x, double y) {
    if (y == 0.0) return 0.0;
    return x - (double)((long long)(x / y)) * y;
}
static inline float fmodf(float x, float y) { return (float)fmod((double)x, (double)y); }

static inline int isnanf(float x) {
    union { float f; unsigned int u; } v;
    v.f = x;
    return (v.u & 0x7FFFFFFFu) > 0x7F800000u;
}
static inline int isfinitef(float x) {
    union { float f; unsigned int u; } v;
    v.f = x;
    return (v.u & 0x7F800000u) != 0x7F800000u;
}
static inline int isfinited(double x) {
    union { double d; unsigned long long u; } v;
    v.d = x;
    return (v.u & 0x7FF0000000000000ULL) != 0x7FF0000000000000ULL;
}
#ifndef isfinite
#define isfinite(x) (sizeof(x) == sizeof(float) ? isfinitef((float)(x)) : isfinited((double)(x)))
#endif
static inline float fmaxf(float x, float y) {
    if (isnanf(x)) return y;
    if (isnanf(y)) return x;
    return (x > y) ? x : y;
}
static inline float fminf(float x, float y) {
    if (isnanf(x)) return y;
    if (isnanf(y)) return x;
    return (x < y) ? x : y;
}
static inline double fmax(double x, double y) {
    if (x != x) return y;
    if (y != y) return x;
    return (x > y) ? x : y;
}
static inline double hypot(double x, double y) {
    double ax = fabs(x), ay = fabs(y);
    if (ax < ay) { double t = ax; ax = ay; ay = t; }
    if (ax == 0.0) return 0.0;
    double r = ay / ax;
    return ax * sqrt(1.0 + r * r);
}
static inline double sinh(double x) {
    return 0.5 * (exp(x) - exp(-x));
}
static inline double cosh(double x) {
    return 0.5 * (exp(x) + exp(-x));
}
static inline double round(double x) {
    return (x >= 0.0) ? floor(x + 0.5) : ceil(x - 0.5);
}
static inline double copysign(double x, double y) {
    union { double d; unsigned long long u; } vx, vy;
    vx.d = x;
    vy.d = y;
    vx.u = (vx.u & 0x7FFFFFFFFFFFFFFFULL) | (vy.u & 0x8000000000000000ULL);
    return vx.d;
}

#endif /* _GL_MATH_H_ */
#endif /* HOSTED */
#endif /* !RT_SCALAR_MATH_ONLY */

#ifndef RT_SCALAR_MATH_DECLS_H
#define RT_SCALAR_MATH_DECLS_H

#include <stdint.h>

/* B-RT portable scalar floating-point math (src/rt/common/scalar/math.c) */
int       rt_dexp(double x);
double    rt_ldexp(double x, int e);
double    rt_fabs(double x);
float     rt_fabsf(float x);
double    rt_floor(double x);
float     rt_floorf(float x);
double    rt_ceil(double x);
float     rt_ceilf(float x);
double    rt_fmod(double x, double y);
float     rt_fmodf(float x, float y);
long long rt_llround(double x);
double    rt_sqrt(double x);
float     rt_sqrtf(float x);
void      rt_sincos(double x, double *s, double *c);
double    rt_sin(double x);
float     rt_sinf(float x);
double    rt_cos(double x);
float     rt_cosf(float x);
double    rt_tan(double x);
float     rt_tanf(float x);
double    rt_atan(double x);
float     rt_atanf(float x);
double    rt_atan2(double y, double x);
float     rt_atan2f(float y, float x);
double    rt_asin(double x);
float     rt_asinf(float x);
double    rt_acos(double x);
float     rt_acosf(float x);
double    rt_log(double x);
float     rt_logf(float x);
double    rt_log2(double x);
float     rt_log2f(float x);
double    rt_log10(double x);
float     rt_log10f(float x);
double    rt_exp(double x);
float     rt_expf(float x);
double    rt_pow(double x, double y);
float     rt_powf(float x, float y);
double    rt_tanh(double x);
float     rt_tanhf(float x);
int       rt_isnanf(float x);
int       rt_isfinitef(float x);
int       rt_isfinited(double x);
float     rt_fmaxf(float x, float y);
float     rt_fminf(float x, float y);

int32_t   rt_abs_i32(int32_t x);
int64_t   rt_abs_i64(int64_t x);
int32_t   rt_clamp_i32(int32_t x, int32_t lo, int32_t hi);
int64_t   rt_clamp_i64(int64_t x, int64_t lo, int64_t hi);
int       rt_clz32(uint32_t x);
int       rt_clz64(uint64_t x);
int       rt_ctz32(uint32_t x);
int       rt_ctz64(uint64_t x);
int       rt_popcount32(uint32_t x);
int       rt_popcount64(uint64_t x);
int       rt_ilog2_u32(uint32_t x);
int       rt_ilog2_u64(uint64_t x);
uint32_t  rt_isqrt32(uint32_t n);
uint64_t  rt_isqrt64(uint64_t n);
uint32_t  rt_gcd32(uint32_t a, uint32_t b);
uint64_t  rt_gcd64(uint64_t a, uint64_t b);
uint32_t  rt_lcm32(uint32_t a, uint32_t b);
int64_t   rt_ipow64(int64_t base, uint32_t exp);
uint64_t  rt_muldiv64(uint64_t a, uint64_t b, uint64_t d);
uint32_t  rt_udivmod32(uint32_t n, uint32_t d, uint32_t *rem);
uint64_t  rt_udivmod64(uint64_t n, uint64_t d, uint64_t *rem);
int64_t   rt_idivmod64(int64_t n, int64_t d, int64_t *rem);
uint64_t  rt_mul_u64(uint64_t a, uint64_t b);

#endif /* RT_SCALAR_MATH_DECLS_H */
