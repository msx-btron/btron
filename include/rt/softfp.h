/*
 * B-System (BTRON 3.20) — include/rt/softfp.h
 * Portable C99 Exact IEEE-754 Round-Nearest-Even Soft-Float Engine (B-RT)
 *
 * Pure integer bit-pattern API (uint32_t for binary32, uint64_t for binary64).
 * Zero FPU instructions, zero 64-bit variable shifts, zero 64-bit divisions.
 * Shared across non-FPU / partial-FPU targets (PlayStation 2 R5900, RP2040
 * Cortex-M0+, RP2350 FPv5-SP double path, M68k, RV32I).
 *
 * Copyright 2026 Synrc Research Center. MIT License.
 */

#ifndef RT_SOFTFP_H
#define RT_SOFTFP_H

#include <stdint.h>

/* ── IEEE-754 binary32 (single precision) ─────────────────────────────── */
uint32_t rt_sf_add(uint32_t a, uint32_t b);
uint32_t rt_sf_sub(uint32_t a, uint32_t b);
uint32_t rt_sf_mul(uint32_t a, uint32_t b);
uint32_t rt_sf_div(uint32_t a, uint32_t b);
int32_t  rt_sf_cmp(uint32_t a, uint32_t b, int32_t unordered);
int32_t  rt_sf_unord(uint32_t a, uint32_t b);

uint32_t rt_sf_from_i32(int32_t v);
uint32_t rt_sf_from_u32(uint32_t v);
uint32_t rt_sf_from_i64(int64_t v);
uint32_t rt_sf_from_u64(uint64_t v);

int32_t  rt_sf_to_i32(uint32_t a);
uint32_t rt_sf_to_u32(uint32_t a);
int64_t  rt_sf_to_i64(uint32_t a);
uint64_t rt_sf_to_u64(uint32_t a);

/* ── IEEE-754 binary64 (double precision) ─────────────────────────────── */
uint64_t rt_df_add(uint64_t a, uint64_t b);
uint64_t rt_df_sub(uint64_t a, uint64_t b);
uint64_t rt_df_mul(uint64_t a, uint64_t b);
uint64_t rt_df_div(uint64_t a, uint64_t b);
int32_t  rt_df_cmp(uint64_t a, uint64_t b, int32_t unordered);
int32_t  rt_df_unord(uint64_t a, uint64_t b);

uint32_t rt_df_to_sf(uint64_t a);
uint64_t rt_sf_to_df(uint32_t a);

uint64_t rt_df_from_i32(int32_t v);
uint64_t rt_df_from_u32(uint32_t v);
uint64_t rt_df_from_i64(int64_t v);
uint64_t rt_df_from_u64(uint64_t v);

int32_t  rt_df_to_i32(uint64_t a);
uint32_t rt_df_to_u32(uint64_t a);
int64_t  rt_df_to_i64(uint64_t a);
uint64_t rt_df_to_u64(uint64_t a);

#endif /* RT_SOFTFP_H */
