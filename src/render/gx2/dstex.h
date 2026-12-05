#pragma once

// DS texture memory on the Wii U (render/gx2).
//
// On the DS, glTexImage2D / glColorTableEXT copy texels and palettes into
// texture VRAM, and TEXIMAGE_PARAM / PLTT_BASE carry their VRAM addresses.
// Here every texture name owns its texel copy and the address field of its
// TEXIMAGE_PARAM (bits 0..15) is the name itself; palettes get their own
// numbers, written as PLTT_BASE. Display lists built by the engine with
// glGetTexParameter() / glGetColorTableParameterEXT() values therefore keep
// working unchanged. The GX2 backend decodes texels + palette into an RGBA8
// GPU texture the first time a combination is drawn (gx2_backend.cpp).

#include <stdint.h>

namespace dstex {

struct Texture {
	uint32_t texFormat;   // TEXIMAGE_PARAM (address field = name)
	int palIndex;         // palette number bound to it by glColorTableEXT (0 = none)
	uint8_t* texels;      // DS texel data (format/size from texFormat)
	uint32_t texelBytes;
	uint32_t generation;  // bumped on every texel upload
	void* gpu;            // backend cache entry (owned by the backend)
	bool used;
};

struct Palette {
	uint16_t colors[256];   // RGB15 (native byte order)
	int count;
	uint32_t generation;
	bool used;
};

constexpr int MAX_TEX_NAMES = 4096;
constexpr int MAX_PAL_NAMES = 4096;

// Lookup by the TEXIMAGE_PARAM address field / the PLTT_BASE value.
Texture* byAddr(uint32_t addr);
const Palette* palette(uint32_t palBase);

// Backend hooks: called when a texture name is deleted so its GPU copy can go.
typedef void (*ReleaseFn)(Texture* t);
void setReleaseHook(ReleaseFn fn);

}
