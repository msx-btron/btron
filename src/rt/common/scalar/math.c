/*
 * B-System (BTRON 3.20) — src/rt/common/scalar/math.c
 * Portable C99 Scalar Floating-Point Math Library (B-RT)
 * Pure C99, zero heap allocation, no platform-specific assembly,
 * adheres to NASA/JPL Power of Ten rules.
 */

#include <rt/math.h>
#include <stdint.h>

#define RT_PI       3.14159265358979323846
#define RT_PI2      6.28318530717958647693
#define RT_HALF_PI  1.57079632679489661923
#define RT_LN2      0.69314718055994530942
#define RT_INV_LN2  1.44269504088896340736
#define RT_INV_LN10 0.43429448190325182765
#define RT_SQRT2    1.41421356237309504880

int rt_dexp(double x) {
    union { double d; uint64_t u; } v;
    v.d = x;
    return (int)((v.u >> 52) & 0x7FFu) - 1023;
}

double rt_ldexp(double x, int e) {
    union { double d; uint64_t u; } v;
    v.d = x;
    v.u += (uint64_t)(int64_t)e << 52;
    return v.d;
}

double rt_fabs(double x) {
    return (x < 0.0) ? -x : x;
}

float rt_fabsf(float x) {
    return (x < 0.0f) ? -x : x;
}

double rt_floor(double x) {
    int64_t i = (int64_t)x;
    if (x < (double)i) return (double)(i - 1);
    return (double)i;
}

float rt_floorf(float x) {
    return (float)rt_floor((double)x);
}

double rt_ceil(double x) {
    return -rt_floor(-x);
}

float rt_ceilf(float x) {
    return (float)rt_ceil((double)x);
}

double rt_fmod(double x, double y) {
    if (y == 0.0) return 0.0;
    return x - (double)((int64_t)(x / y)) * y;
}

float rt_fmodf(float x, float y) {
    return (float)rt_fmod((double)x, (double)y);
}

long long rt_llround(double x) {
    return (long long)(x >= 0.0 ? x + 0.5 : x - 0.5);
}

double rt_sqrt(double x) {
    if (x == 0.0) return 0.0;
    if (x < 0.0)  return (x - x) / (x - x);
    int e = rt_dexp(x);
    double m = rt_ldexp(x, -e);
    if (e & 1) m += m;
    double r = (m < 2.0) ? 1.3 : 1.8;
    for (int i = 0; i < 6; i++) {
        r = 0.5 * (r + m / r);
    }
    int k = (e >= 0 || (e & 1) == 0) ? (e / 2) : ((e - 1) / 2);
    return rt_ldexp(r, k);
}

float rt_sqrtf(float x) {
    return (float)rt_sqrt((double)x);
}

void rt_sincos(double x, double *s, double *c) {
    int neg_sin = 0;
    if (x < 0.0) { x = -x; neg_sin = 1; }
    if (x > RT_PI) x -= (double)(int64_t)(x / RT_PI2) * RT_PI2;
    if (x > RT_PI) { x = RT_PI2 - x; neg_sin = !neg_sin; }
    int flip_cos = 0;
    if (x > RT_HALF_PI) { x = RT_PI - x; flip_cos = 1; }
    int swap = 0;
    if (x > RT_PI * 0.25) { x = RT_HALF_PI - x; swap = 1; }

    double a2 = x * x;
    double term = x, sum = x;
    for (int n = 3; n <= 13; n += 2) {
        term *= -a2 / ((double)n * (double)(n - 1));
        sum += term;
    }
    double sn = sum;

    term = 1.0;
    sum = 1.0;
    for (int n = 2; n <= 14; n += 2) {
        term *= -a2 / ((double)n * (double)(n - 1));
        sum += term;
    }
    double cs = sum;

    double out_s = swap ? cs : sn;
    double out_c = swap ? sn : cs;
    if (flip_cos) out_c = -out_c;
    if (neg_sin)  out_s = -out_s;
    if (s) *s = out_s;
    if (c) *c = out_c;
}

double rt_sin(double x) {
    double s, c;
    rt_sincos(x, &s, &c);
    return s;
}

float rt_sinf(float x) {
    return (float)rt_sin((double)x);
}

double rt_cos(double x) {
    double s, c;
    rt_sincos(x, &s, &c);
    return c;
}

float rt_cosf(float x) {
    return (float)rt_cos((double)x);
}

double rt_tan(double x) {
    double s, c;
    rt_sincos(x, &s, &c);
    return (c != 0.0) ? (s / c) : 0.0;
}

float rt_tanf(float x) {
    return (float)rt_tan((double)x);
}

double rt_atan(double x) {
    int neg = 0, inv = 0;
    if (x < 0.0) { neg = 1; x = -x; }
    if (x > 1.0) { inv = 1; x = 1.0 / x; }
    int halves = 0;
    for (int iter = 0; iter < 8 && x > 0.4142135624; iter++) {
        x = x / (1.0 + rt_sqrt(1.0 + x * x));
        halves++;
    }
    double x2 = x * x, term = x, sum = x;
    for (int i = 3; i < 41; i += 2) {
        term *= -x2;
        sum += term / (double)i;
    }
    double r = sum;
    while (halves-- > 0) r += r;
    if (inv) r = RT_HALF_PI - r;
    return neg ? -r : r;
}

float rt_atanf(float x) {
    return (float)rt_atan((double)x);
}

double rt_atan2(double y, double x) {
    if (x == 0.0) {
        if (y > 0.0) return RT_HALF_PI;
        if (y < 0.0) return -RT_HALF_PI;
        return 0.0;
    }
    double a = rt_atan(y / x);
    if (x > 0.0) return a;
    return a + (y >= 0.0 ? RT_PI : -RT_PI);
}

float rt_atan2f(float y, float x) {
    return (float)rt_atan2((double)y, (double)x);
}

double rt_asin(double x) {
    if (x >= 1.0)  return RT_HALF_PI;
    if (x <= -1.0) return -RT_HALF_PI;
    return rt_atan(x / rt_sqrt(1.0 - x * x));
}

float rt_asinf(float x) {
    return (float)rt_asin((double)x);
}

double rt_acos(double x) {
    return RT_HALF_PI - rt_asin(x);
}

float rt_acosf(float x) {
    return (float)rt_acos((double)x);
}

double rt_log(double x) {
    if (x <= 0.0) return 0.0;
    int e = rt_dexp(x);
    double m = rt_ldexp(x, -e);
    if (m > RT_SQRT2) { m *= 0.5; e++; }
    double z = (m - 1.0) / (m + 1.0);
    double z2 = z * z, term = z, sum = z;
    for (int n = 3; n <= 25; n += 2) {
        term *= z2;
        sum += term / (double)n;
    }
    return 2.0 * sum + (double)e * RT_LN2;
}

float rt_logf(float x) {
    return (float)rt_log((double)x);
}

double rt_log2(double x) {
    if (x <= 0.0) return 0.0;
    return rt_log(x) * RT_INV_LN2;
}

float rt_log2f(float x) {
    return (float)rt_log2((double)x);
}

double rt_log10(double x) {
    if (x <= 0.0) return 0.0;
    return rt_log(x) * RT_INV_LN10;
}

float rt_log10f(float x) {
    return (float)rt_log10((double)x);
}

double rt_exp(double x) {
    if (x > 709.0)  return rt_ldexp(1.0, 1023);
    if (x < -709.0) return 0.0;
    int64_t n = (int64_t)(x * RT_INV_LN2);
    double f = x - (double)n * RT_LN2;
    double term = 1.0, sum = 1.0;
    for (int i = 1; i <= 13; i++) {
        term *= f / (double)i;
        sum += term;
    }
    return rt_ldexp(sum, (int)n);
}

float rt_expf(float x) {
    return (float)rt_exp((double)x);
}

double rt_pow(double x, double y) {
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
    return rt_exp(y * rt_log(x));
}

float rt_powf(float x, float y) {
    return (float)rt_pow((double)x, (double)y);
}

double rt_tanh(double x) {
    if (x > 20.0)  return 1.0;
    if (x < -20.0) return -1.0;
    double e2x = rt_exp(2.0 * x);
    return (e2x - 1.0) / (e2x + 1.0);
}

float rt_tanhf(float x) {
    return (float)rt_tanh((double)x);
}

int rt_isnanf(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    return (v.u & 0x7FFFFFFFu) > 0x7F800000u;
}

int rt_isfinitef(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    return (v.u & 0x7F800000u) != 0x7F800000u;
}

int rt_isfinited(double x) {
    union { double d; uint64_t u; } v;
    v.d = x;
    return (v.u & 0x7FF0000000000000ULL) != 0x7FF0000000000000ULL;
}

float rt_fmaxf(float x, float y) {
    if (rt_isnanf(x)) return y;
    if (rt_isnanf(y)) return x;
    return (x > y) ? x : y;
}

float rt_fminf(float x, float y) {
    if (rt_isnanf(x)) return y;
    if (rt_isnanf(y)) return x;
    return (x < y) ? x : y;
}
