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
typedef volatile int32_t vs32;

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
