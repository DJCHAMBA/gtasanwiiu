#pragma once

// Wii U (WUT) replacement for libnds' <nds/ndstypes.h>: the integer types and
// the key bits the engine headers use. Only on the include path of the Wii U
// build (Makefile.wiiu); the DS build keeps the real libnds header.
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef volatile uint8_t vu8;
typedef volatile uint16_t vu16;
typedef volatile uint32_t vu32;
typedef volatile int8_t vs8;
typedef volatile int16_t vs16;
typedef volatile int32_t vs32;
typedef volatile uint64_t vu64;
typedef volatile int64_t vs64;

#ifndef RGB15
#define RGB15(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10)))
#endif

#ifndef BIT
#define BIT(n) (1u << (n))
#endif

// Memory placement attributes of the DS (ITCM/DTCM/TWL sections): the Wii U
// has one flat address space, so they expand to nothing.
#define ITCM_CODE
#define ITCM_FUNC(x) x
#define ITCM_DATA
#define ITCM_DATA_VAR(x) x
#define ITCM_BSS
#define ITCM_BSS_VAR(x) x
#define DTCM_DATA
#define DTCM_DATA_VAR(x) x
#define DTCM_BSS
#define DTCM_BSS_VAR(x) x
#define TWL_CODE
#define TWL_FUNC(x) x
#define TWL_DATA
#define TWL_DATA_VAR(x) x
#define TWL_BSS
#define TWL_BSS_VAR(x) x
#define ARM_CODE
#define THUMB_CODE
#ifndef PACKED
#define PACKED __attribute__((packed))
#endif
#define LIBNDS_DEPRECATED
#define LIBNDS_NOINLINE __attribute__((noinline))
#define LIBNDS_ALWAYS_INLINE __attribute__((always_inline))
#define LIBNDS_NORETURN __attribute__((noreturn))
#define LIBNDS_PRINTFLIKE(x, y) __attribute__((format(printf, x, y)))
#define LIBNDS_NONNULL(...)
#define COMPILER_MEMORY_BARRIER() __asm__ volatile("" ::: "memory")
#define WARN_UNUSED_RESULT __attribute__((warn_unused_result))

// Fixed point types of the DS geometry engine, used by the engine's maths.
typedef int16_t v16;   // 4.12 vertex
typedef int16_t t16;   // 12.4 texture coordinate
typedef int32_t f32;   // 20.12 matrix element

// Same bit values as libnds (KEYPAD_BITS): menus and game code test these.
enum KEYPAD_BITS {
	KEY_A = 1 << 0,
	KEY_B = 1 << 1,
	KEY_SELECT = 1 << 2,
	KEY_START = 1 << 3,
	KEY_RIGHT = 1 << 4,
	KEY_LEFT = 1 << 5,
	KEY_UP = 1 << 6,
	KEY_DOWN = 1 << 7,
	KEY_R = 1 << 8,
	KEY_L = 1 << 9,
	KEY_X = 1 << 10,
	KEY_Y = 1 << 11,
	KEY_TOUCH = 1 << 12,
	KEY_LID = 1 << 13,
	// Wii U only (GamePad / Pro Controller)
	KEY_ZL = 1 << 16,
	KEY_ZR = 1 << 17,
	KEY_STICK_L = 1 << 18,
	KEY_STICK_R = 1 << 19,
};
