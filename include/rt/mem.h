#ifndef RT_MEM_H
#define RT_MEM_H

#include <stddef.h>

void *rt_memcpy_scalar(void *dst, const void *src, size_t n);
void *rt_memmove_scalar(void *dst, const void *src, size_t n);
void *rt_memset_scalar(void *dst, int c, size_t n);
int   rt_memcmp_scalar(const void *a, const void *b, size_t n);

void *rt_memcpy_i386(void *dst, const void *src, size_t n);
void *rt_memset_i386(void *dst, int c, size_t n);
int   rt_memcmp_i386(const void *a, const void *b, size_t n);

void *rt_memcpy_pc98(void *dst, const void *src, size_t n);
void *rt_memset_pc98(void *dst, int c, size_t n);
int   rt_memcmp_pc98(const void *a, const void *b, size_t n);
void *rt_memcpy_pc98_vram(void *dst, const void *src, size_t n);
void *rt_memset_pc98_vram(void *dst, int c, size_t n);

void *rt_memcpy_mmx(void *dst, const void *src, size_t n);
void *rt_memset_mmx(void *dst, int c, size_t n);
int   rt_memcmp_mmx(const void *a, const void *b, size_t n);

void *rt_memcpy_sse(void *dst, const void *src, size_t n);
void *rt_memset_sse(void *dst, int c, size_t n);
int   rt_memcmp_sse(const void *a, const void *b, size_t n);

void *rt_memcpy_sse2(void *dst, const void *src, size_t n);
void *rt_memset_sse2(void *dst, int c, size_t n);
int   rt_memcmp_sse2(const void *a, const void *b, size_t n);

void *rt_memcpy_avx(void *dst, const void *src, size_t n);
void *rt_memset_avx(void *dst, int c, size_t n);
int   rt_memcmp_avx(const void *a, const void *b, size_t n);

void *rt_memcpy_avx2(void *dst, const void *src, size_t n);
void *rt_memset_avx2(void *dst, int c, size_t n);
int   rt_memcmp_avx2(const void *a, const void *b, size_t n);

void *rt_memcpy_avx512(void *dst, const void *src, size_t n);
void *rt_memset_avx512(void *dst, int c, size_t n);
int   rt_memcmp_avx512(const void *a, const void *b, size_t n);

void *rt_memcpy_neon(void *dst, const void *src, size_t n);
void *rt_memset_neon(void *dst, int c, size_t n);
int   rt_memcmp_neon(const void *a, const void *b, size_t n);

void *rt_memcpy_sve(void *dst, const void *src, size_t n);
void *rt_memset_sve(void *dst, int c, size_t n);
int   rt_memcmp_sve(const void *a, const void *b, size_t n);

void *rt_memcpy_sme(void *dst, const void *src, size_t n);
void *rt_memmove_sme(void *dst, const void *src, size_t n);
void *rt_memset_sme(void *dst, int c, size_t n);
int   rt_memcmp_sme(const void *a, const void *b, size_t n);

void *rt_memcpy_rvv(void *dst, const void *src, size_t n);
void *rt_memset_rvv(void *dst, int c, size_t n);
int   rt_memcmp_rvv(const void *a, const void *b, size_t n);

void *rt_memcpy_rv32(void *dst, const void *src, size_t n);
void *rt_memmove_rv32(void *dst, const void *src, size_t n);
void *rt_memset_rv32(void *dst, int c, size_t n);
int   rt_memcmp_rv32(const void *a, const void *b, size_t n);

void *rt_memcpy_rv64(void *dst, const void *src, size_t n);
void *rt_memmove_rv64(void *dst, const void *src, size_t n);
void *rt_memset_rv64(void *dst, int c, size_t n);
int   rt_memcmp_rv64(const void *a, const void *b, size_t n);

void *rt_memcpy_ee(void *dst, const void *src, size_t n);
void *rt_memset_ee(void *dst, int c, size_t n);
int   rt_memcmp_ee(const void *a, const void *b, size_t n);

void *rt_memcpy_rcp(void *dst, const void *src, size_t n);
void *rt_memset_rcp(void *dst, int c, size_t n);
int   rt_memcmp_rcp(const void *a, const void *b, size_t n);

void *rt_memcpy_arm1176(void *dst, const void *src, size_t n);
void *rt_memset_arm1176(void *dst, int c, size_t n);
int   rt_memcmp_arm1176(const void *a, const void *b, size_t n);

void *rt_memcpy_a32(void *dst, const void *src, size_t n);
void *rt_memset_a32(void *dst, int c, size_t n);
int   rt_memcmp_a32(const void *a, const void *b, size_t n);

void *rt_memcpy_m0(void *dst, const void *src, size_t n);
void *rt_memset_m0(void *dst, int c, size_t n);
int   rt_memcmp_m0(const void *a, const void *b, size_t n);

void *rt_memcpy_m3(void *dst, const void *src, size_t n);
void *rt_memset_m3(void *dst, int c, size_t n);
int   rt_memcmp_m3(const void *a, const void *b, size_t n);

void *rt_memcpy_m4(void *dst, const void *src, size_t n);
void *rt_memset_m4(void *dst, int c, size_t n);
int   rt_memcmp_m4(const void *a, const void *b, size_t n);

void *rt_memcpy_m7(void *dst, const void *src, size_t n);
void *rt_memset_m7(void *dst, int c, size_t n);
int   rt_memcmp_m7(const void *a, const void *b, size_t n);

void *rt_memcpy_m33(void *dst, const void *src, size_t n);
void *rt_memset_m33(void *dst, int c, size_t n);
int   rt_memcmp_m33(const void *a, const void *b, size_t n);

void *rt_memcpy_m55(void *dst, const void *src, size_t n);
void *rt_memset_m55(void *dst, int c, size_t n);
int   rt_memcmp_m55(const void *a, const void *b, size_t n);

#endif
