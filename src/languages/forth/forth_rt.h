/*
 * B-System BTRON3 / T-FW — forth_rt.h
 * Scalar entry points from src/rt/common/scalar.
 * Hosted include/rt/string.h and stdio.h forward to the system headers,
 * so the prototypes those shims hide are repeated here. The bodies are
 * the C files under src/rt/common/scalar/, not libc.
 */

#ifndef FORTH_RT_H
#define FORTH_RT_H

#include "rt/mem.h"
#include <stdarg.h>
#include <stddef.h>

size_t rt_strlen(const char *s);
size_t rt_strscpy(char *dst, const char *src, size_t n);
int    rt_vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
int    rt_snprintf(char *buf, size_t n, const char *fmt, ...);

#endif
