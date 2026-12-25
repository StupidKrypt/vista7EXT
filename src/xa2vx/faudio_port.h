/* What FAudio (third_party/faudio) uses of a C library, here Windows' msvcrt.dll. Of the functions for
 * single precision its 32-bit version has none, so the double ones are used. Included by FAudio_internal.h. */
#ifndef VX_FAUDIO_PORT_H
#define VX_FAUDIO_PORT_H
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <math.h>
#include "../common/vx.h"
#include <objbase.h>

/* as XAPOAlloc: effects of programs free what these made, and the other way round. (Functions, not the
 * names: FAudio takes their address, and Windows' are stdcall.) */
static inline void * __cdecl FAudio_malloc(size_t n) { return CoTaskMemAlloc(n); }
static inline void * __cdecl FAudio_realloc(void *p, size_t n) { return CoTaskMemRealloc(p, n); }
static inline void __cdecl FAudio_free(void *p) { CoTaskMemFree(p); }
#define FAudio_zero(p, n) vx_memset(p, 0, n)
#define FAudio_memset(p, v, n) vx_memset(p, v, n)
#define FAudio_memcpy(d, s, n) vx_memcpy(d, s, n)
#define FAudio_memmove(d, s, n) memmove(d, s, n)
#define FAudio_memcmp(a, b, n) memcmp(a, b, n)
#define FAudio_strlen strlen
#define FAudio_strcmp strcmp
#define FAudio_strncmp strncmp
#define FAudio_strlcpy(d, s, n) lstrcpynA(d, s, n)
#define FAudio_pow(x, y) pow(x, y)
#define FAudio_powf(x, y) ((float)pow(x, y))
#define FAudio_log(x) log(x)
#define FAudio_log10(x) log10(x)
#define FAudio_sin(x) sin(x)
#define FAudio_cos(x) cos(x)
#define FAudio_tan(x) tan(x)
#define FAudio_acos(x) acos(x)
#define FAudio_ceil(x) ceil(x)
#define FAudio_floor(x) floor(x)
#define FAudio_abs(x) abs(x)
#define FAudio_ldexp(v, e) ldexp(v, e)
#define FAudio_exp(x) exp(x)
#define FAudio_cosf(x) ((float)cos(x))
#define FAudio_sinf(x) ((float)sin(x))
#define FAudio_sqrtf(x) ((float)sqrt(x))
#define FAudio_acosf(x) ((float)acos(x))
#define FAudio_atan2f(y, x) ((float)atan2(y, x))
#define FAudio_fabsf(x) __builtin_fabsf(x)
#define FAudio_qsort qsort
/* (never ends the program; xa2vx.c refuses beforehand what FAudio only asserts) */
#define FAudio_assert(x) ((void)0)
#define FAudio_Log(m) ((void)0)
#define FAudio_getenv(n) NULL

#define FAudio_swap16LE(x) (x)
#define FAudio_swap32LE(x) (x)
#define FAudio_swap64LE(x) (x)
#endif
