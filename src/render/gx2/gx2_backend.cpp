#include "render/gx2/gx2_backend.h"

#include <malloc.h>
#include <string.h>

#include <coreinit/memdefaultheap.h>
#include <coreinit/time.h>
#include <gx2/clear.h>
#include <gx2/display.h>
#include <gx2/event.h>
#include <gx2/state.h>
#include <gx2/swap.h>
#include <gx2/draw.h>
#include <gx2/enum.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <whb/gfx.h>

#include "platform/wiiu/wiiu_boot.h"
#include "platform/wiiu/wiiu_platform.h"
#include "render/gx2/dsgx.h"
#include "render/gx2/dstex.h"
#include "render/gx2/shaders/dsgx_gsh.h"

namespace gx2be {

namespace {

constexpr uint32_t STRIDE = sizeof(dsgx::Vertex);   // 48 bytes

struct GpuTex {
	GX2Texture tex;
	uint32_t gen, palGen, palBase, mode;   // what the texels were decoded with
	bool valid;
};

WHBGfxShaderGroup s_group;
bool s_ready;
GX2Sampler s_samplers[3][3];   // [s mode][t mode]: clamp, repeat, mirror
GX2Texture s_white;
GX2Texture s_subTex;
dsgx::Vertex* s_aux;           // full-screen quads (sub screen, brightness)
dsgx::Frame s_frame;
bool s_haveFrame;
int s_bright[2];               // main, sub
SubScreenFn s_subFn;
uint32_t s_presentUs;
uint32_t s_tvW = 1280, s_tvH = 720, s_drcW = 854, s_drcH = 480;
bool s_whbUp;          // WHBGfxInit succeeded (shutdown needed)
bool s_subOnTv;        // message mode: the sub screen is also shown on the TV
uint32_t s_presented;  // frames presented

bool makeTexture(GX2Texture& t, uint32_t w, uint32_t h) {
	memset(&t, 0, sizeof t);
	t.surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
	t.surface.width = w;
	t.surface.height = h;
	t.surface.depth = 1;
	t.surface.mipLevels = 1;
	t.surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
	t.surface.aa = GX2_AA_MODE1X;
	t.surface.use = GX2_SURFACE_USE_TEXTURE;
	t.surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
	t.viewNumMips = 1;
	t.viewNumSlices = 1;
	t.compMap = 0x00010203;   // R G B A
	GX2CalcSurfaceSizeAndAlignment(&t.surface);
	GX2InitTextureRegs(&t);
	t.surface.image = MEMAllocFromDefaultHeapEx(t.surface.imageSize, t.surface.alignment);
	if (!t.surface.image) return false;
	memset(t.surface.image, 0, t.surface.imageSize);
	return true;
}

void freeTexture(GX2Texture& t) {
	if (t.surface.image) MEMFreeToDefaultHeap(t.surface.image);
	t.surface.image = nullptr;
}

inline uint8_t x5to8(uint32_t c) { return (uint8_t)((c << 3) | (c >> 2)); }

inline void putRGB15(uint8_t* px, uint16_t c, uint8_t a) {
	px[0] = x5to8(c & 31);
	px[1] = x5to8((c >> 5) & 31);
	px[2] = x5to8((c >> 10) & 31);
	px[3] = a;
}

// DS texture formats (GBATEK "DS 3D Texture Formats") -> RGBA8
void decode(GX2Texture& t, const dstex::Texture& src, const dstex::Palette* pal, uint32_t texParam) {
	const int fmt = (texParam >> 26) & 7;
	const uint32_t w = 8u << ((texParam >> 20) & 7), h = 8u << ((texParam >> 23) & 7);
	const bool color0 = texParam & (1u << 29);
	const uint8_t* in = src.texels;
	const uint16_t* colors = pal ? pal->colors : nullptr;
	const int ncol = pal ? pal->count : 0;
	auto palColor = [&](uint32_t i, uint8_t a, uint8_t* px) {
		if (!colors || (int)i >= ncol) { px[0] = px[1] = px[2] = 255; px[3] = a; return; }
		putRGB15(px, colors[i], a);
	};
	const uint32_t pitch = t.surface.pitch * 4;
	uint8_t* base = (uint8_t*)t.surface.image;
	for (uint32_t y = 0; y < h; y++) {
		uint8_t* row = base + y * pitch;
		for (uint32_t x = 0; x < w; x++) {
			const uint32_t i = y * w + x;
			uint8_t* px = row + x * 4;
			if (!in) { px[0] = px[1] = px[2] = px[3] = 255; continue; }
			switch (fmt) {
			case 1: {   // A3I5
				const uint8_t b = in[i];
				const uint32_t a3 = b >> 5, a5 = (a3 << 2) + (a3 >> 1);
				palColor(b & 31, (uint8_t)(a5 * 255 / 31), px);
				break;
			}
			case 2: {   // 4-colour palette
				const uint32_t idx = (in[i >> 2] >> ((i & 3) * 2)) & 3;
				palColor(idx, color0 && idx == 0 ? 0 : 255, px);
				break;
			}
			case 3: {   // 16-colour palette
				const uint32_t idx = (in[i >> 1] >> ((i & 1) * 4)) & 15;
				palColor(idx, color0 && idx == 0 ? 0 : 255, px);
				break;
			}
			case 4: {   // 256-colour palette
				const uint32_t idx = in[i];
				palColor(idx, color0 && idx == 0 ? 0 : 255, px);
				break;
			}
			case 6: {   // A5I3
				const uint8_t b = in[i];
				palColor(b & 7, (uint8_t)((b >> 3) * 255 / 31), px);
				break;
			}
			case 7: {   // direct colour, bit 15 = opaque
				const uint16_t c = ((const uint16_t*)in)[i];
				putRGB15(px, c, (c & 0x8000) ? 255 : 0);
				break;
			}
			default:   // 0 / 5 (4x4 compressed, not produced by the asset pipeline)
				px[0] = px[1] = px[2] = px[3] = 255;
				break;
			}
		}
	}
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, t.surface.image, t.surface.imageSize);
}

void releaseTex(dstex::Texture* t) {
	GpuTex* g = (GpuTex*)t->gpu;
	if (!g) return;
	freeTexture(g->tex);
	free(g);
	t->gpu = nullptr;
}

// The GPU texture of a TEXIMAGE_PARAM + PLTT_BASE pair (decoded on demand).
const GX2Texture* textureFor(uint32_t texParam, uint32_t palBase) {
	const int fmt = (texParam >> 26) & 7;
	if (!fmt) return &s_white;
	dstex::Texture* t = dstex::byAddr(texParam & 0xFFFF);
	if (!t || !t->texels) return &s_white;
	const bool paletted = fmt != 7;
	const dstex::Palette* pal = paletted ? dstex::palette(palBase) : nullptr;
	const uint32_t mode = texParam & 0x3FF00000;   // size + format + colour 0
	GpuTex* g = (GpuTex*)t->gpu;
	const uint32_t w = 8u << ((texParam >> 20) & 7), h = 8u << ((texParam >> 23) & 7);
	if (g && (g->tex.surface.width != w || g->tex.surface.height != h)) {
		releaseTex(t);
		g = nullptr;
	}
	if (!g) {
		g = (GpuTex*)calloc(1, sizeof(GpuTex));
		if (!g) return &s_white;
		if (!makeTexture(g->tex, w, h)) {
			free(g);
			return &s_white;
		}
		t->gpu = g;
	}
	const uint32_t palGen = pal ? pal->generation : 0;
	if (!g->valid || g->gen != t->generation || g->mode != mode || g->palBase != palBase || g->palGen != palGen) {
		decode(g->tex, *t, pal, texParam);
		g->gen = t->generation;
		g->mode = mode;
		g->palBase = palBase;
		g->palGen = palGen;
		g->valid = true;
	}
	return &g->tex;
}

const GX2Sampler& samplerFor(uint32_t texParam) {
	auto axis = [](uint32_t p, int repeatBit, int flipBit) {
		if (!(p & (1u << repeatBit))) return 0;     // clamp
		return (p & (1u << flipBit)) ? 2 : 1;         // mirror / repeat
	};
	return s_samplers[axis(texParam, 16, 18)][axis(texParam, 17, 19)];
}

// The 4:3 picture inside a w x h render target (pillar/letterbox, no stretch).
void fit43(uint32_t w, uint32_t h, float& x, float& y, float& fw, float& fh) {
	if (w * 3 >= h * 4) {
		fh = (float)h;
		fw = fh * 4.0f / 3.0f;
	} else {
		fw = (float)w;
		fh = fw * 3.0f / 4.0f;
	}
	x = ((float)w - fw) * 0.5f;
	y = ((float)h - fh) * 0.5f;
}

void setViewportDS(const uint8_t vp[4], float ox, float oy, float fw, float fh) {
	const float sx = fw / 256.0f, sy = fh / 192.0f;
	const float x1 = vp[0], y1 = vp[1], x2 = vp[2], y2 = vp[3];
	const float x = ox + x1 * sx, w = (x2 - x1 + 1.0f) * sx;
	const float y = oy + (191.0f - y2) * sy, h = (y2 - y1 + 1.0f) * sy;
	GX2SetViewport(x, y, w, h, 0.0f, 1.0f);
}

void bindShaders() {
	GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
	GX2SetFetchShader(&s_group.fetchShader);
	GX2SetVertexShader(s_group.vertexShader);
	GX2SetPixelShader(s_group.pixelShader);
	GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);   // the DS culling ran in dsgx
	GX2SetRasterizerClipControl(TRUE, TRUE);                    // rasterizer on, z clipping on
}

void setFog(const float rgba[4]) { GX2SetPixelUniformReg(0, 4, rgba); }

void drawBatches(const dsgx::Batch* b, uint32_t n, const dsgx::Vertex* verts, uint32_t nverts, bool translucent,
                 const dsgx::Frame& f, float ox, float oy, float fw, float fh) {
	if (!n || !nverts) return;
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, (void*)verts, nverts * STRIDE);
	GX2SetAttribBuffer(0, nverts * STRIDE, STRIDE, verts);
	const bool blend = translucent && (f.disp3dcnt & (1 << 3));
	GX2SetColorControl(GX2_LOGIC_OP_COPY, blend ? 1 : 0, FALSE, TRUE);
	GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA,
	                   GX2_BLEND_COMBINE_MODE_ADD, TRUE, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA,
	                   GX2_BLEND_COMBINE_MODE_ADD);
	// texels with alpha 0 are never drawn on the DS; GL_ALPHA_TEST raises the bar
	const float ref = (f.disp3dcnt & (1 << 2)) ? (float)(f.alphaTestRef & 31) / 31.0f : 0.0f;
	GX2SetAlphaTest(TRUE, GX2_COMPARE_FUNC_GREATER, ref);
	const dsgx::PolyState* last = nullptr;
	for (uint32_t i = 0; i < n; i++) {
		const dsgx::PolyState& s = b[i].state;
		if (!last || last->texParam != s.texParam || last->palBase != s.palBase) {
			GX2SetPixelTexture(textureFor(s.texParam, s.palBase), 0);
			GX2SetPixelSampler(&samplerFor(s.texParam), 0);
		}
		if (!last || last->polyAttr != s.polyAttr) {
			const bool equal = s.polyAttr & (1u << 14);
			const bool write = !translucent || (s.polyAttr & (1u << 11));
			GX2SetDepthOnlyControl(TRUE, write, equal ? GX2_COMPARE_FUNC_LEQUAL : GX2_COMPARE_FUNC_LESS);
		}
		if (!last || *(const uint32_t*)last->viewport != *(const uint32_t*)s.viewport)
			setViewportDS(s.viewport, ox, oy, fw, fh);
		GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, b[i].count, b[i].first, 1);
		last = &s;
	}
}

// Two triangles covering NDC [x0,x1]x[y0,y1] at depth z.
void quad(dsgx::Vertex* v, float x0, float y0, float x1, float y1, float r, float g, float b, float a, float u0,
          float v0, float u1, float v1) {
	const float xs[6] = { x0, x1, x1, x0, x1, x0 }, ys[6] = { y0, y0, y1, y0, y1, y1 };
	const float us[6] = { u0, u1, u1, u0, u1, u0 }, vs[6] = { v0, v0, v1, v0, v1, v1 };
	for (int i = 0; i < 6; i++) {
		v[i] = { xs[i], ys[i], 0.0f, 1.0f, r, g, b, a, us[i], vs[i], 0.0f, 0.0f };
	}
}

// Draws s_aux[first .. first + count) (attribute buffers must stay 64-byte
// aligned, so the base is always s_aux and the offset goes to GX2DrawEx).
void drawOverlayQuads(int first, int count, const GX2Texture* tex, bool blend) {
	GX2SetAttribBuffer(0, 64 * STRIDE, STRIDE, s_aux);
	GX2SetColorControl(GX2_LOGIC_OP_COPY, blend ? 1 : 0, FALSE, TRUE);
	GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA,
	                   GX2_BLEND_COMBINE_MODE_ADD, TRUE, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA,
	                   GX2_BLEND_COMBINE_MODE_ADD);
	GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
	GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
	GX2SetPixelTexture(tex, 0);
	GX2SetPixelSampler(&s_samplers[0][0], 0);
	GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, (uint32_t)count, (uint32_t)first, 1);
}

// Master brightness as a black / white veil over the 4:3 picture.
int brightnessQuad(dsgx::Vertex* v, int level, float x0, float y0, float x1, float y1) {
	if (level == 0) return 0;
	const float a = (float)(level < 0 ? -level : level) / 16.0f;
	const float c = level > 0 ? 1.0f : 0.0f;
	quad(v, x0, y0, x1, y1, c, c, c, a > 1.0f ? 1.0f : a, 0, 0, 0, 0);
	return 6;
}

void sinkFrame(const dsgx::Frame& f) {
	s_frame = f;
	s_haveFrame = true;
}

void updateSubTexture() {
	if (!s_subFn) return;
	bool changed = false;
	const uint16_t* px = s_subFn(&changed);
	if (!px || !changed) return;
	uint8_t* base = (uint8_t*)s_subTex.surface.image;
	const uint32_t pitch = s_subTex.surface.pitch * 4;
	for (int y = 0; y < 192; y++) {
		uint8_t* row = base + y * pitch;
		const uint16_t* in = px + y * 256;
		for (int x = 0; x < 256; x++) {
			const uint16_t c = in[x];
			if (c & 0x8000) putRGB15(row + x * 4, c, 255);
			else { row[x * 4] = row[x * 4 + 1] = row[x * 4 + 2] = 0; row[x * 4 + 3] = 255; }
		}
	}
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s_subTex.surface.image, s_subTex.surface.imageSize);
}

}   // namespace

static const char* s_error = "";
const char* lastError() { return s_error; }

static bool failInit(const char* why) {
	s_error = why;
	wiiu::log("gx2: ERROR en el arranque: %s", why);
	return false;
}

bool init() {
	if (s_ready) return true;
	const OSTime t0 = OSGetSystemTime();
	wiiu::stage("gx2: WHBGfxInit");
	wiiu::log("gx2: inicio (WHBGfxInit)");
	if (!WHBGfxInit()) return failInit("WHBGfxInit fallo (GX2, buffers de TV/GamePad)");
	s_whbUp = true;
	{
		GX2ColorBuffer* tv = WHBGfxGetTVColourBuffer();
		GX2ColorBuffer* drc = WHBGfxGetDRCColourBuffer();
		wiiu::log("gx2: TV %ux%u, GamePad %ux%u, formato %u", (unsigned)tv->surface.width,
		          (unsigned)tv->surface.height, (unsigned)drc->surface.width, (unsigned)drc->surface.height,
		          (unsigned)tv->surface.format);
	}
	wiiu::stage("gx2: shaders");
	if (!WHBGfxLoadGFDShaderGroup(&s_group, 0, k_dsgxGsh)) return failInit("no se pudo cargar el shader dsgx.gsh");
	wiiu::log("gx2: shader cargado (VS %u bytes, PS %u bytes)", (unsigned)s_group.vertexShader->size,
	          (unsigned)s_group.pixelShader->size);
	{
		// a shader without semantics / interpolants makes the GPU draw
		// nothing (or hang): refuse it with a clear error instead
		const GX2VertexShader* vs = s_group.vertexShader;
		const GX2PixelShader* ps = s_group.pixelShader;
		wiiu::log("gx2: VS salidas %u semanticas %u atributos %u | PS entradas %u uniformes %u samplers %u",
		          (unsigned)vs->regs.num_spi_vs_out_id, (unsigned)vs->regs.num_sq_vtx_semantic,
		          (unsigned)vs->attribVarCount, (unsigned)ps->regs.num_spi_ps_input_cntl,
		          (unsigned)ps->uniformVarCount, (unsigned)ps->samplerVarCount);
		if (vs->regs.num_spi_vs_out_id == 0 || vs->regs.num_sq_vtx_semantic != 3 || vs->attribVarCount != 3 ||
		    ps->regs.num_spi_ps_input_cntl != 2 || ps->samplerVarCount != 1)
			return failInit("shader dsgx.gsh incompleto (registros sin configurar)");
	}
	if (!WHBGfxInitShaderAttribute(&s_group, "aPosition", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) ||
	    !WHBGfxInitShaderAttribute(&s_group, "aColour", 0, 16, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) ||
	    !WHBGfxInitShaderAttribute(&s_group, "aTexFog", 0, 32, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32))
		return failInit("atributos del shader no encontrados");
	if (!WHBGfxInitFetchShader(&s_group)) return failInit("fetch shader");
	wiiu::stage("gx2: texturas base");

	static const GX2TexClampMode k_mode[3] = { GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_CLAMP_MODE_WRAP,
	                                           GX2_TEX_CLAMP_MODE_MIRROR };
	for (int s = 0; s < 3; s++)
		for (int t = 0; t < 3; t++) {
			// the DS samples nearest-neighbour
			GX2InitSampler(&s_samplers[s][t], GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);
			GX2InitSamplerClamping(&s_samplers[s][t], k_mode[s], k_mode[t], GX2_TEX_CLAMP_MODE_CLAMP);
		}
	if (!makeTexture(s_white, 8, 8) || !makeTexture(s_subTex, 256, 192)) return failInit("sin memoria para texturas base");
	memset(s_white.surface.image, 0xFF, s_white.surface.imageSize);
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s_white.surface.image, s_white.surface.imageSize);
	s_aux = (dsgx::Vertex*)memalign(GX2_VERTEX_BUFFER_ALIGNMENT, 64 * sizeof(dsgx::Vertex));
	if (!s_aux) return failInit("sin memoria para vertices auxiliares");

	GX2ColorBuffer* tv = WHBGfxGetTVColourBuffer();
	GX2ColorBuffer* drc = WHBGfxGetDRCColourBuffer();
	s_tvW = tv->surface.width;
	s_tvH = tv->surface.height;
	s_drcW = drc->surface.width;
	s_drcH = drc->surface.height;

	dsgx::setFrameSink(sinkFrame);
	dstex::setReleaseHook(releaseTex);
	s_ready = true;
	wiiu::log("gx2: listo en %u ms", (unsigned)OSTicksToMilliseconds(OSGetSystemTime() - t0));
	wiiu::logMemory("tras GX2");
	return true;
}

// GPU or GX2 failure: GX2 is torn down so the OSScreen message can be shown.
[[noreturn]] void fail(const char* why) {
	wiiu::log("gx2: FALLO: %s (fotogramas presentados: %u)", why, (unsigned)s_presented);
	if (s_whbUp) {
		GX2ResetGPU(0);
		s_ready = false;
		dsgx::setFrameSink(nullptr);
		WHBGfxShutdown();
		s_whbUp = false;
	}
	const char* lines[] = {
		why,
		"El renderizador GX2 no pudo continuar. Envia el archivo de registro",
		"para diagnosticarlo.",
	};
	wiiu::fatalScreen("Error grafico (GX2)", lines, 3);
}

void setSubOnTv(bool on) { s_subOnTv = on; }

void shutdown() {
	if (!s_whbUp) return;
	dsgx::setFrameSink(nullptr);
	if (s_ready) {
		WHBGfxFreeShaderGroup(&s_group);
		freeTexture(s_white);
		freeTexture(s_subTex);
		free(s_aux);
	}
	WHBGfxShutdown();
	s_ready = false;
	s_whbUp = false;
	wiiu::log("gx2: cerrado tras %u fotogramas", (unsigned)s_presented);
}

void setBrightness(int screenMask, int level) {
	if (level < -16) level = -16;
	if (level > 16) level = 16;
	if (screenMask & 1) s_bright[0] = level;
	if (screenMask & 2) s_bright[1] = level;
}

void setSubScreenSource(SubScreenFn fn) { s_subFn = fn; }
uint32_t lastPresentUs() { return s_presentUs; }

void present() {
	if (!s_ready) return;
	const OSTime t0 = OSGetSystemTime();
	const bool trace = s_presented < 3;   // the first frames are logged step by step
	if (trace) wiiu::log("gx2: fotograma %u: inicio", (unsigned)s_presented);
	wiiu::stage("present: textura del GamePad");
	updateSubTexture();
	wiiu::stage("present: esperar intercambio anterior");
	WHBGfxBeginRender();
	wiiu::stage("present: dibujar TV");

	// --- TV: the DS main 3D screen -------------------------------------------
	WHBGfxBeginRenderTV();
	const dsgx::Frame& f = s_frame;
	const uint32_t cc = s_haveFrame ? f.clearColor : 0;
	// the area outside the 4:3 picture stays black; the DS clear colour fills the picture
	WHBGfxClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	float ox, oy, fw, fh;
	fit43(s_tvW, s_tvH, ox, oy, fw, fh);
	bindShaders();
	GX2SetScissor((uint32_t)ox, (uint32_t)oy, (uint32_t)fw, (uint32_t)fh);
	int aux = 0;
	{
		// clear colour of the 3D picture (rear plane): a full quad behind everything
		GX2SetViewport(ox, oy, fw, fh, 0.0f, 1.0f);
		quad(s_aux, -1, -1, 1, 1, (cc & 31) / 31.0f, ((cc >> 5) & 31) / 31.0f, ((cc >> 10) & 31) / 31.0f, 1.0f, 0, 0,
		     0, 0);
		aux = 6;
		GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, s_aux, 64 * STRIDE);
		const float noFog[4] = { 0, 0, 0, 1 };
		setFog(noFog);
		drawOverlayQuads(0, 6, &s_white, false);
	}
	if (s_haveFrame) {
		const uint32_t fc = f.fogColor;
		const float fog[4] = { (fc & 31) / 31.0f, ((fc >> 5) & 31) / 31.0f, ((fc >> 10) & 31) / 31.0f, 1.0f };
		setFog(fog);
		drawBatches(f.opaque, f.numOpaque, f.opaqueVerts, f.numOpaqueVerts, false, f, ox, oy, fw, fh);
		drawBatches(f.translucent, f.numTranslucent, f.transVerts, f.numTransVerts, true, f, ox, oy, fw, fh);
	}
	if (s_subOnTv) {   // message mode: the GamePad picture on the TV too
		GX2SetViewport(ox, oy, fw, fh, 0.0f, 1.0f);
		quad(s_aux + aux, -1, -1, 1, 1, 1, 1, 1, 1, 0.0f, 1.0f, 1.0f, 0.0f);
		GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, s_aux, 64 * STRIDE);
		drawOverlayQuads(aux, 6, &s_subTex, false);
		aux += 6;
	}
	{
		GX2SetViewport(ox, oy, fw, fh, 0.0f, 1.0f);
		const int n = brightnessQuad(s_aux + aux, s_bright[0], -1, -1, 1, 1);
		if (n) {
			GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, s_aux, 64 * STRIDE);
			drawOverlayQuads(aux, n, &s_white, true);
			aux += n;
		}
	}
	WHBGfxFinishRenderTV();
	if (trace) wiiu::log("gx2: fotograma %u: TV enviada (%u lotes opacos, %u translucidos)", (unsigned)s_presented,
	                     (unsigned)(s_haveFrame ? f.numOpaque : 0), (unsigned)(s_haveFrame ? f.numTranslucent : 0));
	wiiu::stage("present: dibujar GamePad");

	// --- GamePad: the DS sub screen ---------------------------------------------
	WHBGfxBeginRenderDRC();
	WHBGfxClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	bindShaders();
	fit43(s_drcW, s_drcH, ox, oy, fw, fh);
	GX2SetScissor((uint32_t)ox, (uint32_t)oy, (uint32_t)fw, (uint32_t)fh);
	GX2SetViewport(ox, oy, fw, fh, 0.0f, 1.0f);
	const float noFog[4] = { 0, 0, 0, 1 };
	setFog(noFog);
	dsgx::Vertex* sv = s_aux + aux;
	quad(sv, -1, -1, 1, 1, 1, 1, 1, 1, 0.0f, 1.0f, 1.0f, 0.0f);   // v = 0 is the top row
	int n = 6;
	n += brightnessQuad(sv + 6, s_bright[1], -1, -1, 1, 1);
	GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, s_aux, 64 * STRIDE);
	drawOverlayQuads(aux, 6, &s_subTex, false);
	if (n > 6) drawOverlayQuads(aux + 6, n - 6, &s_white, true);
	WHBGfxFinishRenderDRC();

	// WHBGfxFinishRender without hiding a GPU hang: GX2DrawDone returns
	// FALSE when the GPU did not finish (timeout)
	wiiu::stage("present: intercambio + esperar GPU");
	GX2SwapScanBuffers();
	GX2Flush();
	if (!GX2DrawDone()) fail("la GPU no termino el fotograma (GX2DrawDone: tiempo agotado)");
	GX2SetTVEnable(TRUE);
	GX2SetDRCEnable(TRUE);
	s_presentUs = (uint32_t)OSTicksToMicroseconds(OSGetSystemTime() - t0);
	if (trace) wiiu::log("gx2: fotograma %u presentado en %u us", (unsigned)s_presented, (unsigned)s_presentUs);
	s_presented++;
	wiiu::heartbeat();
	wiiu::stage("bucle del juego");
}

}
