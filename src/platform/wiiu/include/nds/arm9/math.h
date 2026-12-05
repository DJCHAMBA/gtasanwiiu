#pragma once

// Wii U replacement for libnds <nds/arm9/math.h>. The DS does these with its
// hardware divider / square root unit; here they are the same operations in
// C with the same results (GBATEK "DS Maths": truncating division, 64/32-bit
// modes, division by zero returns -/+1 against the numerator's sign and the
// numerator as remainder; integer square roots rounded down).

#include <math.h>
#include <stdint.h>

#include <nds/ndstypes.h>

#ifdef __cplusplus
extern "C" {
#endif

#define inttof32(n)   ((n) * (1 << 12))
#define f32toint(n)   ((n) / (1 << 12))
#define floattof32(n) ((int)((n) * (1 << 12)))
#define f32tofloat(n) (((float)(n)) / (float)(1 << 12))

static inline int64_t dsmath_div64(int64_t num, int64_t den) {
	if (den == 0) return num < 0 ? 1 : -1;
	if (num == INT64_MIN && den == -1) return INT64_MIN;
	return num / den;
}
static inline int64_t dsmath_mod64(int64_t num, int64_t den) {
	if (den == 0) return num;
	if (num == INT64_MIN && den == -1) return 0;
	return num % den;
}
static inline uint32_t dsmath_isqrt64(uint64_t a) {
	uint64_t r = (uint64_t)sqrt((double)a);
	while (r * r > a) r--;
	while ((r + 1) * (r + 1) <= a) r++;
	return (uint32_t)r;
}

static inline int32_t divf32(int32_t num, int32_t den) { return (int32_t)dsmath_div64((int64_t)num << 12, den); }
static inline int32_t mulf32(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 12); }
// sqrtf32 is also a GCC builtin (_Float32 sqrt) in C: the libnds name maps
// to dsmath_sqrtf32 so C files (nds_trig.c) compile too.
static inline uint32_t dsmath_sqrtf32(uint32_t a) { return dsmath_isqrt64((uint64_t)a << 12); }
#define sqrtf32 dsmath_sqrtf32
static inline int32_t div32(int32_t num, int32_t den) { return (int32_t)dsmath_div64(num, den); }
static inline int32_t mod32(int32_t num, int32_t den) { return (int32_t)dsmath_mod64(num, den); }
static inline int32_t div64(int64_t num, int32_t den) { return (int32_t)dsmath_div64(num, den); }
static inline int32_t mod64(int64_t num, int32_t den) { return (int32_t)dsmath_mod64(num, den); }
static inline int64_t div64_64(int64_t num, int64_t den) { return dsmath_div64(num, den); }
static inline uint32_t sqrt32(uint32_t a) { return dsmath_isqrt64(a); }
static inline uint32_t sqrt64(uint64_t a) { return dsmath_isqrt64(a); }

static inline void crossf32(int32_t* a, int32_t* b, int32_t* result) {
	result[0] = mulf32(a[1], b[2]) - mulf32(b[1], a[2]);
	result[1] = mulf32(a[2], b[0]) - mulf32(b[2], a[0]);
	result[2] = mulf32(a[0], b[1]) - mulf32(b[0], a[1]);
}
static inline int32_t dotf32(int32_t* a, int32_t* b) {
	return mulf32(a[0], b[0]) + mulf32(a[1], b[1]) + mulf32(a[2], b[2]);
}
static inline void normalizef32(int32_t* a) {
	int32_t magnitude = (int32_t)sqrtf32((uint32_t)(mulf32(a[0], a[0]) + mulf32(a[1], a[1]) + mulf32(a[2], a[2])));
	a[0] = divf32(a[0], magnitude);
	a[1] = divf32(a[1], magnitude);
	a[2] = divf32(a[2], magnitude);
}

// The DS computes this with the 64-bit integer square root unit; the
// Espresso has a hardware FPU.
static inline float hw_sqrtf(float x) { return sqrtf(x); }

#ifdef __cplusplus
}
#endif
