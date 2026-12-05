#pragma once

// DS 3D geometry engine on the Wii U (render/gx2).
//
// The engine drives the DS 3D hardware through libnds' videoGL API, raw
// geometry registers (MATRIX_MULT4x3 = ..., GFX_VERTEX16 = ...) and packed
// display lists fed to the geometry FIFO (gx::callList). This module is the
// same command processor in software: the register writes, FIFO words and
// display lists of the original code land here unchanged, it runs the DS
// geometry pipeline (matrix stacks, clip matrix, lighting, texture matrix,
// polygon assembly, culling) and hands finished triangles in clip space to
// the GX2 backend (gx2_backend.cpp), which rasterizes them on the GPU.
//
// Register addresses are the DS ones (GBATEK "DS 3D I/O Map"), so code that
// computes command ids from addresses (REG2ID) keeps working.

#include <stdint.h>

namespace dsgx {

// --- register file ---------------------------------------------------------
void write32(uint32_t addr, uint32_t value);
void write16(uint32_t addr, uint16_t value);
void write8(uint32_t addr, uint8_t value);
uint32_t read32(uint32_t addr);
uint16_t read16(uint32_t addr);
uint8_t read8(uint32_t addr);

// One geometry command with its parameters (GBATEK command ids 0x10..0x72).
void command(uint8_t id, const uint32_t* params);
// Packed command list in glCallList format: word 0 = words that follow.
void callList(const uint32_t* list);

// --- per-frame interface for the backend -----------------------------------
struct Vertex {
	float x, y, z, w;   // clip space (DS projection, OpenGL-style z)
	float r, g, b, a;   // 0..1, after lighting / polygon alpha
	float u, v, fog, pad;   // normalized texcoords, fog density 0..1
};

// Polygon state that splits draw batches.
struct PolyState {
	uint32_t texParam;   // TEXIMAGE_PARAM as latched at BEGIN_VTXS
	uint32_t palBase;    // PLTT_BASE as latched at BEGIN_VTXS
	uint32_t polyAttr;   // POLYGON_ATTR as latched at BEGIN_VTXS
	uint8_t viewport[4]; // x1, y1, x2, y2 (DS screen, y from the bottom)
	bool translucent;
	bool operator==(const PolyState& o) const {
		return texParam == o.texParam && palBase == o.palBase && polyAttr == o.polyAttr &&
		       translucent == o.translucent && *(const uint32_t*)viewport == *(const uint32_t*)o.viewport;
	}
	bool operator!=(const PolyState& o) const { return !(*this == o); }
};

struct Batch {
	PolyState state;
	uint32_t first;   // first vertex in its vertex array (opaque or translucent)
	uint32_t count;   // vertices (multiple of 3)
};

// Everything SWAP_BUFFERS (glFlush) closes: the backend draws the opaque
// batches, then the translucent ones (the DS renders opaque polygons first).
struct Frame {
	const Vertex* opaqueVerts;   // vertices of the opaque batches
	uint32_t numOpaqueVerts;
	const Vertex* transVerts;    // vertices of the translucent batches
	uint32_t numTransVerts;
	const Batch* opaque;
	uint32_t numOpaque;
	const Batch* translucent;
	uint32_t numTranslucent;
	uint32_t disp3dcnt;      // GFX_CONTROL
	uint32_t clearColor;     // GFX_CLEAR_COLOR
	uint32_t fogColor;       // GFX_FOG_COLOR
	uint32_t alphaTestRef;   // GFX_ALPHA_TEST
	uint32_t swapFlags;      // SWAP_BUFFERS parameter (bit0 manual sort, bit1 w-buffer)
	uint32_t polygons;       // polygons accepted this frame
};

// Called by SWAP_BUFFERS with the finished frame; the arrays stay valid until
// the next SWAP_BUFFERS. Set by the backend.
typedef void (*FrameSink)(const Frame& f);
void setFrameSink(FrameSink sink);

void reset();             // glInit: power-on state of the geometry engine
uint32_t polygonCount();  // GL_GET_POLYGON_RAM_COUNT of the frame in progress
uint32_t vertexCount();   // GL_GET_VERTEX_RAM_COUNT of the frame in progress

// Fog density (0..1) of a 15-bit DS depth value with the current fog table
// (used per vertex; the DS applies it per pixel).
float fogDensity(int depth15);

}
