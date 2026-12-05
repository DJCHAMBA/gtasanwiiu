#pragma once

// DS 3D registers on the Wii U: each name is a small proxy object at the DS
// address. Writing (MATRIX_MULT4x3 = x, GFX_CONTROL |= bits) and reading
// (GFX_STATUS & BIT(27)) go to the software geometry engine in
// render/gx2/dsgx.cpp, so engine code and libnds' inline videoGL functions
// keep their exact register sequences.

#include <stdint.h>

#include "render/gx2/dsgx.h"

namespace dsgx {

template <int Size>
struct Reg {
	uint32_t addr;
	const Reg& operator=(uint32_t v) const {
		if (Size == 4) write32(addr, v);
		else if (Size == 2) write16(addr, (uint16_t)v);
		else write8(addr, (uint8_t)v);
		return *this;
	}
	uint32_t get() const { return Size == 4 ? read32(addr) : Size == 2 ? read16(addr) : read8(addr); }
	operator uint32_t() const { return get(); }
	const Reg& operator|=(uint32_t v) const { return *this = get() | v; }
	const Reg& operator&=(uint32_t v) const { return *this = get() & v; }
};

template <int Size>
struct RegArray {
	uint32_t addr;
	Reg<Size> operator[](int i) const { return Reg<Size>{ addr + (uint32_t)(i * Size) }; }
};

}

#define DSGX_REG32(a) (dsgx::Reg<4>{ (a) })
#define DSGX_REG16(a) (dsgx::Reg<2>{ (a) })

#define GFX_CONTROL            DSGX_REG16(0x04000060)
#define GFX_RDLINES_COUNT      DSGX_REG32(0x04000320)
#define GFX_EDGE_TABLE         (dsgx::RegArray<2>{ 0x04000330 })
#define GFX_ALPHA_TEST         DSGX_REG16(0x04000340)
#define GFX_CLEAR_COLOR        DSGX_REG32(0x04000350)
#define GFX_CLEAR_DEPTH        DSGX_REG16(0x04000354)
#define GFX_CLRIMAGE_OFFSET    DSGX_REG16(0x04000356)
#define GFX_FOG_COLOR          DSGX_REG32(0x04000358)
#define GFX_FOG_OFFSET         DSGX_REG16(0x0400035C)
#define GFX_FOG_TABLE          (dsgx::RegArray<1>{ 0x04000360 })
#define GFX_TOON_TABLE         (dsgx::RegArray<2>{ 0x04000380 })

#define GFX_FIFO               DSGX_REG32(0x04000400)
#define GFX_STATUS             DSGX_REG32(0x04000600)
#define GFX_COLOR              DSGX_REG32(0x04000480)
#define GFX_VERTEX10           DSGX_REG32(0x04000490)
#define GFX_VERTEX_XY          DSGX_REG32(0x04000494)
#define GFX_VERTEX_XZ          DSGX_REG32(0x04000498)
#define GFX_VERTEX_YZ          DSGX_REG32(0x0400049C)
#define GFX_VERTEX_DIFF        DSGX_REG32(0x040004A0)
#define GFX_VERTEX16           DSGX_REG32(0x0400048C)
#define GFX_TEX_COORD          DSGX_REG32(0x04000488)
#define GFX_TEX_FORMAT         DSGX_REG32(0x040004A8)
#define GFX_PAL_FORMAT         DSGX_REG32(0x040004AC)
#define GFX_CUTOFF_DEPTH       DSGX_REG16(0x04000610)
#define GFX_DIFFUSE_AMBIENT    DSGX_REG32(0x040004C0)
#define GFX_SPECULAR_EMISSION  DSGX_REG32(0x040004C4)
#define GFX_SHININESS          DSGX_REG32(0x040004D0)
#define GFX_POLY_FORMAT        DSGX_REG32(0x040004A4)
#define GFX_ALPHA              DSGX_REG32(0x040004A4)
#define GFX_BEGIN              DSGX_REG32(0x04000500)
#define GFX_END                DSGX_REG32(0x04000504)
#define GFX_FLUSH              DSGX_REG32(0x04000540)
#define GFX_VIEWPORT           DSGX_REG32(0x04000580)
#define GFX_TOON_TABLE_ADDR    0x04000380
#define GFX_EDGE_TABLE_ADDR    0x04000330
#define GFX_BOX_TEST           DSGX_REG32(0x040005C0)
#define GFX_POS_TEST           DSGX_REG32(0x040005C4)
#define GFX_POS_RESULT         (dsgx::RegArray<4>{ 0x04000620 })
#define GFX_VEC_TEST           DSGX_REG32(0x040005C8)
#define GFX_VEC_RESULT         (dsgx::RegArray<2>{ 0x04000630 })
#define GFX_BUSY               (GFX_STATUS & (1u << 27))
#define GFX_VERTEX_RAM_USAGE   DSGX_REG16(0x04000606)
#define GFX_POLYGON_RAM_USAGE  DSGX_REG16(0x04000604)
#define GFX_LIGHT_VECTOR       DSGX_REG32(0x040004C8)
#define GFX_LIGHT_COLOR        DSGX_REG32(0x040004CC)
#define GFX_NORMAL             DSGX_REG32(0x04000484)

#define MATRIX_CONTROL         DSGX_REG32(0x04000440)
#define MATRIX_PUSH            DSGX_REG32(0x04000444)
#define MATRIX_POP             DSGX_REG32(0x04000448)
#define MATRIX_STORE           DSGX_REG32(0x0400044C)
#define MATRIX_RESTORE         DSGX_REG32(0x04000450)
#define MATRIX_IDENTITY        DSGX_REG32(0x04000454)
#define MATRIX_LOAD4x4         DSGX_REG32(0x04000458)
#define MATRIX_LOAD4x3         DSGX_REG32(0x0400045C)
#define MATRIX_MULT4x4         DSGX_REG32(0x04000460)
#define MATRIX_MULT4x3         DSGX_REG32(0x04000464)
#define MATRIX_MULT3x3         DSGX_REG32(0x04000468)
#define MATRIX_SCALE           DSGX_REG32(0x0400046C)
#define MATRIX_TRANSLATE       DSGX_REG32(0x04000470)
#define MATRIX_READ_CLIP       (dsgx::RegArray<4>{ 0x04000640 })
#define MATRIX_READ_VECTOR     (dsgx::RegArray<4>{ 0x04000680 })
#define POINT_RESULT           (dsgx::RegArray<4>{ 0x04000620 })
#define VECTOR_RESULT          (dsgx::RegArray<2>{ 0x04000630 })
