// SPDX-License-Identifier: Zlib
//
// libnds videoGL (the non-inline part) for the Wii U port.
//
// The matrix helpers, glGetFixed/glGetInt, glClearColor and friends are the
// BlocksDS libnds implementations (Copyright (C) 2005 Michael Noland (joat),
// Jason Rogers (dovoto), Dave Murphy (WinterMute), modified by the BlocksDS
// project), unchanged apart from the busy-waits on the DS geometry FIFO, which
// the software engine never needs. They write the same registers, which go to
// render/gx2/dsgx.
//
// Texture memory differs by design: the DS allocates texture/palette VRAM
// banks; here each texture name keeps its texels in RAM and the GX2 backend
// decodes them for the GPU (render/gx2/dstex.h explains the addressing).

#include <nds.h>

#include <stdlib.h>
#include <string.h>

#include "render/gx2/dstex.h"

namespace dstex {

static Texture s_tex[MAX_TEX_NAMES];
static Palette s_pal[MAX_PAL_NAMES];
static ReleaseFn s_release;
static int s_nextTex = 1, s_nextPal = 1;

Texture* byAddr(uint32_t addr) {
	addr &= 0xFFFF;
	if (addr == 0 || addr >= (uint32_t)MAX_TEX_NAMES || !s_tex[addr].used) return nullptr;
	return &s_tex[addr];
}

const Palette* palette(uint32_t palBase) {
	palBase &= 0x1FFF;
	if (palBase == 0 || palBase >= (uint32_t)MAX_PAL_NAMES || !s_pal[palBase].used) return nullptr;
	return &s_pal[palBase];
}

void setReleaseHook(ReleaseFn fn) { s_release = fn; }

static int allocTex() {
	for (int n = 0; n < MAX_TEX_NAMES - 1; n++) {
		const int i = s_nextTex;
		s_nextTex = s_nextTex + 1 >= MAX_TEX_NAMES ? 1 : s_nextTex + 1;
		if (!s_tex[i].used) {
			memset(&s_tex[i], 0, sizeof s_tex[i]);
			s_tex[i].used = true;
			s_tex[i].texFormat = (uint32_t)i;   // address field = name
			return i;
		}
	}
	return 0;
}

static int allocPal() {
	for (int n = 0; n < MAX_PAL_NAMES - 1; n++) {
		const int i = s_nextPal;
		s_nextPal = s_nextPal + 1 >= MAX_PAL_NAMES ? 1 : s_nextPal + 1;
		if (!s_pal[i].used) {
			memset(&s_pal[i], 0, sizeof s_pal[i]);
			s_pal[i].used = true;
			return i;
		}
	}
	return 0;
}

static void freePal(int i) {
	if (i > 0 && i < MAX_PAL_NAMES) s_pal[i].used = false;
}

static void freeTex(int i) {
	Texture& t = s_tex[i];
	if (!t.used) return;
	if (s_release) s_release(&t);
	free(t.texels);
	freePal(t.palIndex);
	memset(&t, 0, sizeof t);
}

static void freeAll() {
	for (int i = 1; i < MAX_TEX_NAMES; i++) freeTex(i);
	for (int i = 1; i < MAX_PAL_NAMES; i++) s_pal[i].used = false;
}

}

using namespace dstex;

static int s_activeTexture, s_activePalette;
static uint32_t s_clearColor;
static bool s_glActive;

extern "C" {

// --- matrices (libnds, unchanged) ---------------------------------------------

void glRotatef32i(int angle, int32_t x, int32_t y, int32_t z) {
	int32_t axis[3];
	int32_t sin = sinLerp(angle);
	int32_t cos = cosLerp(angle);
	int32_t one_minus_cos = inttof32(1) - cos;

	axis[0] = x;
	axis[1] = y;
	axis[2] = z;

	normalizef32(axis);

	MATRIX_MULT3x3 = cos + mulf32(one_minus_cos, mulf32(axis[0], axis[0]));
	MATRIX_MULT3x3 = mulf32(one_minus_cos, mulf32(axis[0], axis[1])) + mulf32(axis[2], sin);
	MATRIX_MULT3x3 = mulf32(mulf32(one_minus_cos, axis[0]), axis[2]) - mulf32(axis[1], sin);

	MATRIX_MULT3x3 = mulf32(mulf32(one_minus_cos, axis[0]), axis[1]) - mulf32(axis[2], sin);
	MATRIX_MULT3x3 = cos + mulf32(mulf32(one_minus_cos, axis[1]), axis[1]);
	MATRIX_MULT3x3 = mulf32(mulf32(one_minus_cos, axis[1]), axis[2]) + mulf32(axis[0], sin);

	MATRIX_MULT3x3 = mulf32(mulf32(one_minus_cos, axis[0]), axis[2]) + mulf32(axis[1], sin);
	MATRIX_MULT3x3 = mulf32(mulf32(one_minus_cos, axis[1]), axis[2]) - mulf32(axis[0], sin);
	MATRIX_MULT3x3 = cos + mulf32(mulf32(one_minus_cos, axis[2]), axis[2]);
}

void glOrthof32(int left, int right, int bottom, int top, int zNear, int zFar) {
	MATRIX_MULT4x4 = divf32(inttof32(2), right - left);
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;

	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = divf32(inttof32(2), top - bottom);
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;

	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = divf32(inttof32(-2), zFar - zNear);
	MATRIX_MULT4x4 = 0;

	MATRIX_MULT4x4 = -divf32(right + left, right - left);
	MATRIX_MULT4x4 = -divf32(top + bottom, top - bottom);
	MATRIX_MULT4x4 = -divf32(zFar + zNear, zFar - zNear);
	MATRIX_MULT4x4 = floattof32(1.0f);
}

void gluLookAtf32(int eyex, int eyey, int eyez, int lookAtx, int lookAty, int lookAtz, int upx, int upy, int upz) {
	int32_t side[3], forward[3], up[3], eye[3];

	forward[0] = eyex - lookAtx;
	forward[1] = eyey - lookAty;
	forward[2] = eyez - lookAtz;

	normalizef32(forward);

	up[0] = upx;
	up[1] = upy;
	up[2] = upz;
	eye[0] = eyex;
	eye[1] = eyey;
	eye[2] = eyez;

	crossf32(up, forward, side);
	normalizef32(side);
	crossf32(forward, side, up);

	glMatrixMode(GL_MODELVIEW);

	MATRIX_MULT4x3 = side[0];
	MATRIX_MULT4x3 = up[0];
	MATRIX_MULT4x3 = forward[0];

	MATRIX_MULT4x3 = side[1];
	MATRIX_MULT4x3 = up[1];
	MATRIX_MULT4x3 = forward[1];

	MATRIX_MULT4x3 = side[2];
	MATRIX_MULT4x3 = up[2];
	MATRIX_MULT4x3 = forward[2];

	MATRIX_MULT4x3 = -dotf32(eye, side);
	MATRIX_MULT4x3 = -dotf32(eye, up);
	MATRIX_MULT4x3 = -dotf32(eye, forward);
}

void glFrustumf32(int left, int right, int bottom, int top, int near, int far) {
	MATRIX_MULT4x4 = divf32(2 * near, right - left);
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;

	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = divf32(2 * near, top - bottom);
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;

	MATRIX_MULT4x4 = divf32(right + left, right - left);
	MATRIX_MULT4x4 = divf32(top + bottom, top - bottom);
	MATRIX_MULT4x4 = -divf32(far + near, far - near);
	MATRIX_MULT4x4 = floattof32(-1.0f);

	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = -divf32(2 * mulf32(far, near), far - near);
	MATRIX_MULT4x4 = 0;
}

void gluPerspectivef32(int fovy, int aspect, int zNear, int zFar) {
	int xmin, xmax, ymin, ymax;

	ymax = mulf32(zNear, tanLerp(fovy >> 1));

	ymin = -ymax;
	xmin = mulf32(ymin, aspect);
	xmax = mulf32(ymax, aspect);

	glFrustumf32(xmin, xmax, ymin, ymax, zNear, zFar);
}

void gluPickMatrix(int x, int y, int width, int height, const int viewport[4]) {
	MATRIX_MULT4x4 = inttof32(viewport[2]) / width;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;

	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = inttof32(viewport[3]) / height;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;

	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = inttof32(1);
	MATRIX_MULT4x4 = 0;

	MATRIX_MULT4x4 = inttof32(viewport[2] + ((viewport[0] - x) << 1)) / width;
	MATRIX_MULT4x4 = inttof32(viewport[3] + ((viewport[1] - y) << 1)) / height;
	MATRIX_MULT4x4 = 0;
	MATRIX_MULT4x4 = inttof32(1);
}

void glResetMatrixStack(void) {
	// projection stack (1 deep): pop it if something is on it
	if ((GFX_STATUS & (1 << 13)) != 0) {
		glMatrixMode(GL_PROJECTION);
		glPopMatrix(1);
	}
	glMatrixMode(GL_MODELVIEW);
	glPopMatrix((GFX_STATUS >> 8) & 0x1F);

	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glMatrixMode(GL_TEXTURE);
	glLoadIdentity();
}

void glMaterialf(GL_MATERIALS_ENUM mode, rgb color) {
	static uint32_t diffuse_ambient = 0;
	static uint32_t specular_emission = 0;

	switch (mode) {
	case GL_AMBIENT: diffuse_ambient = (color << 16) | (diffuse_ambient & 0xFFFF); break;
	case GL_DIFFUSE: diffuse_ambient = color | (diffuse_ambient & 0xFFFF0000); break;
	case GL_AMBIENT_AND_DIFFUSE: diffuse_ambient = color + (color << 16); break;
	case GL_SPECULAR: specular_emission = color | (specular_emission & 0xFFFF0000); break;
	case GL_SHININESS: break;
	case GL_EMISSION: specular_emission = (color << 16) | (specular_emission & 0xFFFF); break;
	}

	GFX_DIFFUSE_AMBIENT = diffuse_ambient;
	GFX_SPECULAR_EMISSION = specular_emission;
}

void glTexCoord2f32(int32_t u, int32_t v) {
	Texture* tex = byAddr((uint32_t)s_activeTexture);
	if (tex) {
		int x = (tex->texFormat >> 20) & 7;
		int y = (tex->texFormat >> 23) & 7;
		glTexCoord2t16(f32tot16(mulf32(u, inttof32(8 << x))), f32tot16(mulf32(v, inttof32(8 << y))));
	}
}

void glTexCoord2f(float s, float t) {
	Texture* tex = byAddr((uint32_t)s_activeTexture);
	if (tex) {
		int x = (tex->texFormat >> 20) & 7;
		int y = (tex->texFormat >> 23) & 7;
		glTexCoord2t16(floattot16(s * (8 << x)), floattot16(t * (8 << y)));
	}
}

// --- state ------------------------------------------------------------------

int glInit(void) {
	if (s_glActive) return 1;
	dsgx::reset();

	s_clearColor = 0;
	s_activeTexture = 0;
	s_activePalette = 0;

	glResetMatrixStack();
	glFlush(0);
	GFX_CONTROL = 0;
	glClearColor(0, 0, 0, 31);
	glClearPolyID(0);
	glClearDepth(GL_MAX_DEPTH);
	GFX_TEX_FORMAT = 0;
	GFX_POLY_FORMAT = 0;

	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	glMatrixMode(GL_TEXTURE);
	glLoadIdentity();

	s_glActive = true;
	return 1;
}

int glDeinit(void) {
	freeAll();
	s_glActive = false;
	return 1;
}

void glResetTextures(void) {
	freeAll();
	s_activeTexture = s_activePalette = 0;
}

void glGetFixed(const GL_GET_ENUM param, int* f) {
	switch (param) {
	case GL_GET_MATRIX_VECTOR:
		for (int i = 0; i < 9; i++) f[i] = (int)MATRIX_READ_VECTOR[i];
		break;
	case GL_GET_MATRIX_CLIP:
		for (int i = 0; i < 16; i++) f[i] = (int)MATRIX_READ_CLIP[i];
		break;
	case GL_GET_MATRIX_PROJECTION:
		glMatrixMode(GL_POSITION);
		glPushMatrix();
		glLoadIdentity();
		for (int i = 0; i < 16; i++) f[i] = (int)MATRIX_READ_CLIP[i];
		glPopMatrix(1);
		break;
	case GL_GET_MATRIX_POSITION:
		glMatrixMode(GL_PROJECTION);
		glPushMatrix();
		glLoadIdentity();
		for (int i = 0; i < 16; i++) f[i] = (int)MATRIX_READ_CLIP[i];
		glPopMatrix(1);
		break;
	default: break;
	}
}

void glGetInt(GL_GET_ENUM param, int* i) {
	Texture* tex;
	switch (param) {
	case GL_GET_POLYGON_RAM_COUNT: *i = (int)dsgx::polygonCount(); break;
	case GL_GET_VERTEX_RAM_COUNT: *i = (int)dsgx::vertexCount(); break;
	case GL_GET_TEXTURE_WIDTH:
		tex = byAddr((uint32_t)s_activeTexture);
		if (tex) *i = 8 << ((tex->texFormat >> 20) & 7);
		break;
	case GL_GET_TEXTURE_HEIGHT:
		tex = byAddr((uint32_t)s_activeTexture);
		if (tex) *i = 8 << ((tex->texFormat >> 23) & 7);
		break;
	default: break;
	}
}

void glCallList(const void* list) { dsgx::callList((const uint32_t*)list); }

void glClearColor(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha) {
	s_clearColor = (s_clearColor & 0xFFE08000) | (0x7FFF & RGB15(red, green, blue)) | ((alpha & 0x1F) << 16);
	GFX_CLEAR_COLOR = s_clearColor;
}

void glClearPolyID(uint8_t ID) {
	s_clearColor = (s_clearColor & 0xC0FFFFFF) | ((ID & 0x3F) << 24);
	GFX_CLEAR_COLOR = s_clearColor;
}

void glClearFogEnable(bool enable) {
	s_clearColor = (s_clearColor & 0xFFFF7FFF) | (enable ? BIT(15) : 0);
	GFX_CLEAR_COLOR = s_clearColor;
}

// --- textures ------------------------------------------------------------------

int glGenTextures(int n, int* names) {
	for (int i = 0; i < n; i++) {
		names[i] = allocTex();
		if (!names[i]) {
			for (int j = 0; j < i; j++) freeTex(names[j]);
			return 0;
		}
	}
	return n;
}

int glDeleteTextures(int n, int* names) {
	for (int i = 0; i < n; i++) {
		if (names[i] <= 0 || names[i] >= MAX_TEX_NAMES) continue;
		if (names[i] == s_activeTexture) {
			GFX_TEX_FORMAT = 0;
			GFX_PAL_FORMAT = 0;
			s_activeTexture = s_activePalette = 0;
		}
		freeTex(names[i]);
		names[i] = 0;
	}
	return 1;
}

int glLockVRAMBank(uint16_t* addr) { (void)addr; return 1; }
int glUnlockVRAMBank(uint16_t* addr) { (void)addr; return 1; }

int glBindTexture(int target, int name) {
	(void)target;
	if (s_activeTexture == name) return 0;
	Texture* tex = byAddr((uint32_t)name);
	if (!tex) {
		GFX_TEX_FORMAT = 0;
		GFX_PAL_FORMAT = 0;
		s_activePalette = 0;
		s_activeTexture = 0;
		return 0;
	}
	GFX_TEX_FORMAT = tex->texFormat;
	s_activeTexture = name;
	if (tex->palIndex) {
		GFX_PAL_FORMAT = (uint32_t)tex->palIndex;
		s_activePalette = tex->palIndex;
	} else {
		GFX_PAL_FORMAT = 0;
		s_activePalette = 0;
	}
	return 1;
}

int glColorTableNtr(size_t num_colors, const void* table) {
	Texture* tex = byAddr((uint32_t)s_activeTexture);
	if (!tex) return 0;
	if (tex->palIndex) {   // replaced (or removed with num_colors == 0)
		freePal(tex->palIndex);
		tex->palIndex = 0;
		s_activePalette = 0;
		GFX_PAL_FORMAT = 0;
	}
	if (num_colors == 0) return 1;
	if (num_colors > 256) num_colors = 256;
	const int p = allocPal();
	if (!p) return 0;
	Palette& pal = s_pal[p];
	pal.count = (int)num_colors;
	pal.generation++;
	if (table) memcpy(pal.colors, table, num_colors * 2);
	tex->palIndex = p;
	s_activePalette = p;
	GFX_PAL_FORMAT = (uint32_t)p;
	return 1;
}

int glColorSubTableNtr(int start, int count, const void* data) {
	if (!s_activePalette) return 0;
	Palette& pal = s_pal[s_activePalette];
	if (start < 0 || count < 0 || start + count > pal.count) return 0;
	memcpy(pal.colors + start, data, (size_t)count * 2);
	pal.generation++;
	return 1;
}

int glGetColorTableNtr(void* table) {
	if (!s_activePalette) return 0;
	const Palette& pal = s_pal[s_activePalette];
	memcpy(table, pal.colors, (size_t)pal.count * 2);
	return 1;
}

int glAssignColorTable(int target, int name) {
	(void)target;
	Texture* tex = byAddr((uint32_t)s_activeTexture);
	Texture* src = byAddr((uint32_t)name);
	if (!tex || !src || !src->palIndex) return 0;
	// palettes are owned by one texture here: give the active one a copy
	const Palette& from = s_pal[src->palIndex];
	return glColorTableNtr((size_t)from.count, from.colors);
}

int glTexParameter(int target, int param) {
	(void)target;
	if (s_activeTexture == 0) {
		GFX_TEX_FORMAT = 0;
		return 0;
	}
	Texture* tex = byAddr((uint32_t)s_activeTexture);
	GFX_TEX_FORMAT = tex->texFormat = (tex->texFormat & 0x1FF0FFFF) | (uint32_t)param;
	return 1;
}

void* glGetTexturePointer(int name) {
	Texture* tex = byAddr((uint32_t)name);
	return tex ? tex->texels : nullptr;
}

void* glGetTextureExtPointer(int name) {
	(void)name;
	return nullptr;   // GL_COMPRESSED is not produced by the asset pipeline
}

void* glGetColorTablePointer(int name) {
	Texture* tex = byAddr((uint32_t)name);
	return tex && tex->palIndex ? s_pal[tex->palIndex].colors : nullptr;
}

u32 glGetTexParameter(void) {
	Texture* tex = byAddr((uint32_t)s_activeTexture);
	return tex ? tex->texFormat : 0;
}

int glGetColorTableParameterEXT(int target, int pname, int* params) {
	(void)target;
	if (!s_activePalette) {
		*params = -1;
		return 0;
	}
	if (pname == GL_COLOR_TABLE_FORMAT_EXT) *params = s_activePalette;
	else if (pname == GL_COLOR_TABLE_WIDTH_EXT) *params = s_pal[s_activePalette].count;
	else *params = -1;
	return 1;
}

int glTexImageNtr2D(GL_TEXTURE_TYPE_ENUM type, int sizeX, int sizeY, int param, const void* texture,
                    const void* texture_ext) {
	static const uint32_t typeSizes[9] = { 0, 8, 2, 4, 8, 3, 8, 16, 16 };
	(void)texture_ext;
	Texture* tex = byAddr((uint32_t)s_activeTexture);
	if (!tex) return 0;
	if (type > GL_RGB) return 0;
	// sizes in pixels or as TEXTURE_SIZE enums (libnds accepts both)
	if (sizeX > 7) sizeX = glTexSizeToEnum(sizeX);
	if (sizeY > 7) sizeY = glTexSizeToEnum(sizeY);
	if (sizeX < 0 || sizeY < 0) return 0;
	if (type == GL_COMPRESSED) return 0;   // not produced by the asset pipeline (see PORTING_PLAN_WIIU.md)

	const uint32_t size = ((uint32_t)(8 << sizeX) * (uint32_t)(8 << sizeY) * typeSizes[type]) >> 3;
	if (type != GL_NOTEXTURE) {
		if (tex->texelBytes != size) {
			free(tex->texels);
			tex->texels = (uint8_t*)malloc(size);
			if (!tex->texels) {
				tex->texelBytes = 0;
				return 0;
			}
			tex->texelBytes = size;
		}
		if (texture) {
			if (type == GL_RGB) {   // direct colour without alpha: set the alpha bits like libnds
				const uint16_t* src = (const uint16_t*)texture;
				uint16_t* dst = (uint16_t*)tex->texels;
				for (uint32_t i = 0; i < size / 2; i++) dst[i] = src[i] | 0x8000;
			} else {
				memcpy(tex->texels, texture, size);
			}
		}
		tex->generation++;
	}
	tex->texFormat = ((uint32_t)sizeX << 20) | ((uint32_t)sizeY << 23) |
	                 ((uint32_t)(type == GL_RGB ? GL_RGBA : type) << 26) | (tex->texFormat & 0xFFFF);
	glTexParameter(0, param);
	return 1;
}

}   // extern "C"
