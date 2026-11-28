/*
 * pico_tinygl_rt.c — Freestanding math and libc shims for the PicoCalc image.
 *
 * The 96 KiB TinyGL bump arena left with TinyGL in phase 3. malloc returns
 * NULL. sinf, cosf, and sqrtf stay: GLGears precompute and the PicoGL door
 * call them. There is no 112x96 RGBA buffer.
 *
 * Copyright 2026 Synrc Research Center. MIT License.
 */

#include <stdint.h>
#include <stddef.h>
#define RT_SCALAR_MATH_ONLY 1
#include <rt/math.h>
#include <rt/softfp.h>

void *memset(void *dst, int c, size_t n);

void pico_tgl_arena_reset(void)
{
}

uint32_t pico_tgl_arena_used(void)
{
    return 0;
}

void *malloc(size_t size)
{
    (void)size;
    return NULL;
}

void *calloc(size_t nmemb, size_t size)
{
    size_t total = nmemb * size;
    void *p = malloc(total);
    if (p)
        memset(p, 0, total);
    return p;
}

void free(void *ptr)
{
    (void)ptr;
}

/* ── Minimal Freestanding libc Shims (memcpy/memset in pico_aeabi.c) ───── */

typedef struct _PICO_FILE FILE;
static int s_dummy_file;
FILE *stderr = (FILE *)&s_dummy_file;
FILE *stdout = (FILE *)&s_dummy_file;

void exit(int status) { (void)status; for (;;) { __asm__ volatile ("wfi"); } }
void abort(void)      { for (;;) { __asm__ volatile ("wfi"); } }

#if !defined(PICO_BOARD_RP2040)
/* RP2040 links these from src/rt. This body is only the other board. */
void *memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n; s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (n--) {
        if (*pa != *pb) return (int)*pa - (int)*pb;
        pa++; pb++;
    }
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a && (*a == *b)) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    while (n && *a && (*a == *b)) { a++; b++; n--; }
    return n ? ((int)(uint8_t)*a - (int)(uint8_t)*b) : 0;
}

char *strcpy(char *dst, const char *src) /* flawfinder: ignore */
{
    char *d = dst;
    while ((*d++ = *src++) != '\0') { }
    return dst;
}

char *strncpy(char *dst, const char *src, size_t n)
{
    size_t i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = '\0';
    return dst;
}

char *strcat(char *dst, const char *src) /* flawfinder: ignore */
{
    char *d = dst;
    while (*d) d++;
    while ((*d++ = *src++) != '\0') { }
    return dst;
}

char *strncat(char *dst, const char *src, size_t n)
{
    char *d = dst;
    while (*d) d++;
    while (n-- && *src) *d++ = *src++;
    *d = '\0';
    return dst;
}

char *strstr(const char *hay, const char *ndl)
{
    if (!*ndl) return (char *)hay;
    for (; *hay; hay++) {
        const char *h = hay, *n = ndl;
        while (*h && *n && *h == *n) { h++; n++; }
        if (!*n) return (char *)hay;
    }
    return NULL;
}

char *strchr(const char *s, int c)
{
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return (c == 0) ? (char *)s : NULL;
}

int snprintf(char *buf, size_t cap, const char *fmt, ...) /* flawfinder: ignore */
{
    (void)fmt;
    if (buf && cap > 0) buf[0] = '\0';
    return 0;
}
#endif

/* ── Portable IEEE-754 Single-Precision Soft-Float for Cortex-M0+ (RP2040) ─ */

#if defined(PICO_BOARD_RP2040)

static inline uint32_t f2u(float f)    { union { float f; uint32_t u; } x = { f }; return x.u; }

#if !defined(PICO_QEMU_SOFTFP)
/* RP2040 BootROM Qfplib-M0+ fast single-precision float library (5-8x faster than C) */
typedef void *(*rom_lookup_fn)(uint16_t *table, uint32_t code);
typedef float    (*sf_ff_f)(float, float);
typedef float    (*sf_f_f)(float);
typedef int32_t  (*sf_f_i)(float);
typedef uint32_t (*sf_f_u)(float);
typedef float    (*sf_i_f)(int32_t);
typedef float    (*sf_u_f)(uint32_t);

static const uint32_t *rp2040_sf_table(void)
{
    static const uint32_t *s_sf = NULL;
    if (!s_sf) {
        uint16_t *data_tbl = (uint16_t *)(uintptr_t)(*(const uint16_t *)0x00000016UL);
        rom_lookup_fn lookup = (rom_lookup_fn)(uintptr_t)(*(const uint16_t *)0x00000018UL);
        s_sf = (const uint32_t *)lookup(data_tbl, (uint32_t)'S' | ((uint32_t)'F' << 8));
    }
    return s_sf;
}

float    __aeabi_fadd(float a, float b)  { return ((sf_ff_f)(uintptr_t)rp2040_sf_table()[0])(a, b); }
float    __aeabi_fsub(float a, float b)  { return ((sf_ff_f)(uintptr_t)rp2040_sf_table()[1])(a, b); }
float    __aeabi_frsub(float a, float b) { return ((sf_ff_f)(uintptr_t)rp2040_sf_table()[1])(b, a); }
float    __aeabi_fmul(float a, float b)  { return ((sf_ff_f)(uintptr_t)rp2040_sf_table()[2])(a, b); }
float    __aeabi_fdiv(float a, float b)  { return ((sf_ff_f)(uintptr_t)rp2040_sf_table()[3])(a, b); }
int32_t  __aeabi_f2iz(float a)           { return ((sf_f_i)(uintptr_t)rp2040_sf_table()[7])(a); }
uint32_t __aeabi_f2uiz(float a)          { return ((sf_f_u)(uintptr_t)rp2040_sf_table()[9])(a); }
float    __aeabi_i2f(int32_t a)          { return ((sf_i_f)(uintptr_t)rp2040_sf_table()[11])(a); }
float    __aeabi_ui2f(uint32_t a)        { return ((sf_u_f)(uintptr_t)rp2040_sf_table()[13])(a); }
#else
static inline float u2f(uint32_t u) { union { float f; uint32_t u; } x; x.u = u; return x.f; }

/* Exact IEEE-754 RNE single-precision via B-RT scalar/softfp.c */
float    __aeabi_fadd(float a, float b)  { return u2f(rt_sf_add(f2u(a), f2u(b))); }
float    __aeabi_fsub(float a, float b)  { return u2f(rt_sf_sub(f2u(a), f2u(b))); }
float    __aeabi_frsub(float a, float b) { return u2f(rt_sf_sub(f2u(b), f2u(a))); }
float    __aeabi_fmul(float a, float b)  { return u2f(rt_sf_mul(f2u(a), f2u(b))); }
float    __aeabi_fdiv(float a, float b)  { return u2f(rt_sf_div(f2u(a), f2u(b))); }
int32_t  __aeabi_f2iz(float a)           { return rt_sf_to_i32(f2u(a)); }
uint32_t __aeabi_f2uiz(float a)          { return rt_sf_to_u32(f2u(a)); }
float    __aeabi_ui2f(uint32_t v)        { return u2f(rt_sf_from_u32(v)); }
float    __aeabi_i2f(int32_t v)          { return u2f(rt_sf_from_i32(v)); }
#endif /* !PICO_QEMU_SOFTFP */

int __aeabi_fcmpeq(float a, float b) { return rt_sf_cmp(f2u(a), f2u(b), 1) == 0; }
int __aeabi_fcmplt(float a, float b) { return rt_sf_cmp(f2u(a), f2u(b), 1) <  0; }
int __aeabi_fcmple(float a, float b) { return rt_sf_cmp(f2u(a), f2u(b), 1) <= 0; }
int __aeabi_fcmpge(float a, float b) { return rt_sf_cmp(f2u(a), f2u(b), -1) >= 0; }
int __aeabi_fcmpgt(float a, float b) { return rt_sf_cmp(f2u(a), f2u(b), -1) >  0; }
int __aeabi_fcmpun(float a, float b) { return rt_sf_unord(f2u(a), f2u(b)); }

#endif /* PICO_BOARD_RP2040 */

/* ── Exact IEEE-754 Double Helpers via B-RT scalar/softfp.c ────────────── */

static inline uint64_t d2u(double d) { union { double d; uint64_t u; } x = { d }; return x.u; }
static inline double   u2d(uint64_t u) { union { double d; uint64_t u; } x; x.u = u; return x.d; }
static inline uint32_t pf2u(float f) { union { float f; uint32_t u; } x = { f }; return x.u; }
static inline float    pu2f(uint32_t u) { union { float f; uint32_t u; } x; x.u = u; return x.f; }

float    __aeabi_d2f(double a)            { return pu2f(rt_df_to_sf(d2u(a))); }
double   __aeabi_f2d(float a)             { return u2d(rt_sf_to_df(pf2u(a))); }
double   __aeabi_i2d(int32_t a)           { return u2d(rt_df_from_i32(a)); }
double   __aeabi_ui2d(uint32_t a)         { return u2d(rt_df_from_u32(a)); }
double   __aeabi_l2d(int64_t a)           { return u2d(rt_df_from_i64(a)); }
double   __aeabi_ul2d(uint64_t a)         { return u2d(rt_df_from_u64(a)); }
int32_t  __aeabi_d2iz(double a)           { return rt_df_to_i32(d2u(a)); }
uint32_t __aeabi_d2uiz(double a)          { return rt_df_to_u32(d2u(a)); }
int64_t  __aeabi_d2lz(double a)           { return rt_df_to_i64(d2u(a)); }
uint64_t __aeabi_d2ulz(double a)          { return rt_df_to_u64(d2u(a)); }
double   __aeabi_dadd(double a, double b) { return u2d(rt_df_add(d2u(a), d2u(b))); }
double   __aeabi_dsub(double a, double b) { return u2d(rt_df_sub(d2u(a), d2u(b))); }
double   __aeabi_drsub(double a, double b){ return u2d(rt_df_sub(d2u(b), d2u(a))); }
double   __aeabi_dmul(double a, double b) { return u2d(rt_df_mul(d2u(a), d2u(b))); }
double   __aeabi_ddiv(double a, double b) { return u2d(rt_df_div(d2u(a), d2u(b))); }

int __aeabi_dcmpeq(double a, double b) { return rt_df_cmp(d2u(a), d2u(b), 1) == 0; }
int __aeabi_dcmplt(double a, double b) { return rt_df_cmp(d2u(a), d2u(b), 1) <  0; }
int __aeabi_dcmple(double a, double b) { return rt_df_cmp(d2u(a), d2u(b), 1) <= 0; }
int __aeabi_dcmpge(double a, double b) { return rt_df_cmp(d2u(a), d2u(b), -1) >= 0; }
int __aeabi_dcmpgt(double a, double b) { return rt_df_cmp(d2u(a), d2u(b), -1) >  0; }

/* ── Freestanding Math (Target Fast Paths + B-RT scalar/math.c) ────────── */

float fabsf(float x)  { return rt_fabsf(x); }
float floorf(float x) { return rt_floorf(x); }
float ceilf(float x)  { return rt_ceilf(x); }

#if defined(PICO_BOARD_RP2040) && !defined(PICO_QEMU_SOFTFP)
float sqrtf(float x) { return x <= 0.0f ? 0.0f : ((sf_f_f)(uintptr_t)rp2040_sf_table()[6])(x); }
float cosf(float x)  { return ((sf_f_f)(uintptr_t)rp2040_sf_table()[15])(x); }
float sinf(float x)  { return ((sf_f_f)(uintptr_t)rp2040_sf_table()[16])(x); }
#else
#if defined(PICO_BOARD_RP2040)
float sqrtf(float x) { return x <= 0.0f ? 0.0f : rt_sqrtf(x); }
#else
float sqrtf(float x)
{
    float r;
    if (x <= 0.0f) return 0.0f;
    __asm__ volatile ("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
}
#endif
float sinf(float x)  { return rt_sinf(x); }
float cosf(float x)  { return rt_cosf(x); }
#endif

float tanf(float x)               { return rt_tanf(x); }
float powf(float base, float exp) { return rt_powf(base, exp); }

double sin(double x)            { return rt_sin(x); }
double cos(double x)            { return rt_cos(x); }
double tan(double x)            { return rt_tan(x); }
double sqrt(double x)           { return rt_sqrt(x); }
double fabs(double x)           { return rt_fabs(x); }
double floor(double x)          { return rt_floor(x); }
double ceil(double x)           { return rt_ceil(x); }
double pow(double x, double y)  { return rt_pow(x, y); }
