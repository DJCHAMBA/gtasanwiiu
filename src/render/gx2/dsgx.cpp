#include "render/gx2/dsgx.h"

#include <malloc.h>
#include <math.h>
#include <string.h>

// Software model of the DS geometry engine (GBATEK "DS 3D Matrix Load/Multiply",
// "DS 3D Polygon Attributes", "DS 3D Polygon Light Parameters", "DS 3D Texture
// Coordinates", "DS 3D Fog"). Matrices are kept in float (the Espresso has an
// FPU; the DS uses s20.12) with the DS row-vector convention v' = v * M and the
// DS multiplication order (a new matrix is multiplied in from the left).

namespace dsgx {

namespace {

struct Mat {
	float m[16];   // row major, m[r * 4 + c]
};

inline void identity(Mat& a) {
	memset(a.m, 0, sizeof a.m);
	a.m[0] = a.m[5] = a.m[10] = a.m[15] = 1.0f;
}

// r = a * b
inline void mul(Mat& r, const Mat& a, const Mat& b) {
	Mat t;
	for (int i = 0; i < 4; i++)
		for (int j = 0; j < 4; j++)
			t.m[i * 4 + j] = a.m[i * 4 + 0] * b.m[0 * 4 + j] + a.m[i * 4 + 1] * b.m[1 * 4 + j] +
			                 a.m[i * 4 + 2] * b.m[2 * 4 + j] + a.m[i * 4 + 3] * b.m[3 * 4 + j];
	r = t;
}

inline float fx12(uint32_t v) { return (float)(int32_t)v * (1.0f / 4096.0f); }

// Parameter words per command id (GBATEK "DS 3D Geometry Commands").
int paramCount(uint8_t id) {
	switch (id) {
	case 0x10: return 1;   // MTX_MODE
	case 0x11: return 0;   // MTX_PUSH
	case 0x12: return 1;   // MTX_POP
	case 0x13: return 1;   // MTX_STORE
	case 0x14: return 1;   // MTX_RESTORE
	case 0x15: return 0;   // MTX_IDENTITY
	case 0x16: return 16;  // MTX_LOAD_4x4
	case 0x17: return 12;  // MTX_LOAD_4x3
	case 0x18: return 16;  // MTX_MULT_4x4
	case 0x19: return 12;  // MTX_MULT_4x3
	case 0x1A: return 9;   // MTX_MULT_3x3
	case 0x1B: return 3;   // MTX_SCALE
	case 0x1C: return 3;   // MTX_TRANS
	case 0x20: return 1;   // COLOR
	case 0x21: return 1;   // NORMAL
	case 0x22: return 1;   // TEXCOORD
	case 0x23: return 2;   // VTX_16
	case 0x24: return 1;   // VTX_10
	case 0x25: return 1;   // VTX_XY
	case 0x26: return 1;   // VTX_XZ
	case 0x27: return 1;   // VTX_YZ
	case 0x28: return 1;   // VTX_DIFF
	case 0x29: return 1;   // POLYGON_ATTR
	case 0x2A: return 1;   // TEXIMAGE_PARAM
	case 0x2B: return 1;   // PLTT_BASE
	case 0x30: return 1;   // DIF_AMB
	case 0x31: return 1;   // SPE_EMI
	case 0x32: return 1;   // LIGHT_VECTOR
	case 0x33: return 1;   // LIGHT_COLOR
	case 0x34: return 32;  // SHININESS
	case 0x40: return 1;   // BEGIN_VTXS
	case 0x41: return 0;   // END_VTXS
	case 0x50: return 1;   // SWAP_BUFFERS
	case 0x60: return 1;   // VIEWPORT
	case 0x70: return 3;   // BOX_TEST
	case 0x71: return 2;   // POS_TEST
	case 0x72: return 1;   // VEC_TEST
	default: return -1;    // undefined: ignored
	}
}

// Capacity of one frame (the DS stops at 2048 polygons / 6144 vertices; the
// Wii U port keeps a much larger ceiling so the polygon budget of the engine,
// not the emulated RAM, decides what is drawn).
constexpr uint32_t MAX_VERTS = 3 * 65536;
constexpr uint32_t MAX_BATCHES = 8192;

struct FrameBuf {
	Vertex* opaqueV;
	Vertex* transV;
	Batch* opaqueB;
	Batch* transB;
	uint32_t nOpaqueV, nTransV, nOpaqueB, nTransB;
};

struct Light {
	float dir[3];    // transformed by the directional matrix
	float half[3];   // (dir + line of sight) / 2
	float color[3];
};

struct State {
	// matrices
	int mode;
	Mat proj, projStack;
	int projSP;
	Mat pos, vec;
	Mat posStack[32], vecStack[32];
	int sp;
	Mat tex, texStack;
	int texSP;
	Mat clip;
	bool clipDirty;
	// vertex attributes
	float color[3];
	float s, t;            // current texcoord (texels)
	float rawS, rawT;      // TEXCOORD parameter (texels) for texgen 2/3
	int16_t lastX, lastY, lastZ;
	// material + lights
	float diffuse[3], ambient[3], specular[3], emission[3];
	bool shinyTable;
	uint8_t shininess[128];
	Light light[4];
	// polygon state
	uint32_t polyAttrPending, polyAttr;
	uint32_t texParam, palBase;
	PolyState cur;
	int prim;              // -1 outside BEGIN/END
	Vertex strip[4];
	int stripN;            // vertices collected in the current primitive window
	int stripTri;          // triangles emitted in the current strip (winding parity)
	uint8_t viewport[4];
	// 3D registers outside the geometry engine
	uint32_t disp3dcnt, clearColor, fogColor, alphaRef, clrImageOffset;
	uint16_t clearDepth, fogOffset;
	uint8_t fogTable[32];
	uint16_t edgeTable[8], toonTable[32];
	// command input
	uint8_t regCmd;
	uint32_t regParams[32];
	int regN;
	uint8_t fifoIds[4];
	int fifoIdN, fifoIdPos;
	uint32_t fifoParams[32];
	int fifoN, fifoNeed;
	// tests
	uint32_t posResult[4];
	uint16_t vecResult[4];
	bool boxResult;
	// statistics of the frame in progress
	uint32_t polys, verts;
};

State g;
FrameBuf s_fb[2];
int s_cur;
FrameSink s_sink;
bool s_ready;

bool allocFrames() {
	if (s_ready) return true;
	for (auto& f : s_fb) {
		f.opaqueV = (Vertex*)memalign(256, MAX_VERTS * sizeof(Vertex));
		f.transV = (Vertex*)memalign(256, MAX_VERTS / 4 * sizeof(Vertex));
		f.opaqueB = (Batch*)malloc(MAX_BATCHES * sizeof(Batch));
		f.transB = (Batch*)malloc(MAX_BATCHES * sizeof(Batch));
		if (!f.opaqueV || !f.transV || !f.opaqueB || !f.transB) return false;
		f.nOpaqueV = f.nTransV = f.nOpaqueB = f.nTransB = 0;
	}
	s_ready = true;
	return true;
}

const Mat& clipMatrix() {
	if (g.clipDirty) {
		mul(g.clip, g.pos, g.proj);
		g.clipDirty = false;
	}
	return g.clip;
}

// m = n * m for the selected matrix (+ the vector matrix in mode 2)
void multiply(const Mat& n, bool scale) {
	if (g.mode == 0) mul(g.proj, n, g.proj);
	else if (g.mode == 3) mul(g.tex, n, g.tex);
	else {
		mul(g.pos, n, g.pos);
		if (g.mode == 2 && !scale) mul(g.vec, n, g.vec);
	}
	g.clipDirty = true;
}

void load(const Mat& n) {
	if (g.mode == 0) g.proj = n;
	else if (g.mode == 3) g.tex = n;
	else {
		g.pos = n;
		if (g.mode == 2) g.vec = n;
	}
	g.clipDirty = true;
}

inline float c5(uint32_t c, int shift) { return (float)((c >> shift) & 31) * (1.0f / 31.0f); }

inline int texW(uint32_t p) { return 8 << ((p >> 20) & 7); }
inline int texH(uint32_t p) { return 8 << ((p >> 23) & 7); }
inline int texFormat(uint32_t p) { return (p >> 26) & 7; }

float fogFor(float z, float w) {
	if (!(g.disp3dcnt & (1 << 7)) || !(g.cur.polyAttr & (1u << 15)) || w == 0.0f) return 0.0f;
	int d = (int)((z / w) * 16384.0f) + 0x3FFF;
	d = d < 0 ? 0 : d > 0x7FFF ? 0x7FFF : d;
	return fogDensity(d);
}

FrameBuf& fb() { return s_fb[s_cur]; }

void emitTriangle(const Vertex& a, const Vertex& b, const Vertex& c) {
	FrameBuf& f = fb();
	const bool tr = g.cur.translucent;
	Vertex* dst = tr ? f.transV : f.opaqueV;
	uint32_t& n = tr ? f.nTransV : f.nOpaqueV;
	const uint32_t cap = tr ? MAX_VERTS / 4 : MAX_VERTS;
	if (n + 3 > cap) return;
	Batch* bs = tr ? f.transB : f.opaqueB;
	uint32_t& nb = tr ? f.nTransB : f.nOpaqueB;
	if (!nb || bs[nb - 1].state != g.cur || bs[nb - 1].first + bs[nb - 1].count != n) {
		if (nb >= MAX_BATCHES) return;
		bs[nb].state = g.cur;
		bs[nb].first = n;
		bs[nb].count = 0;
		nb++;
	}
	dst[n] = a;
	dst[n + 1] = b;
	dst[n + 2] = c;
	n += 3;
	bs[nb - 1].count += 3;
}

// Culling and far-plane rejection of one polygon (3 or 4 vertices, in the DS
// vertex order), then emission as triangles.
void emitPolygon(const Vertex* v, int n) {
	const uint32_t attr = g.cur.polyAttr;
	// alpha 0 = wireframe on the DS: edges only (not emulated: dropped)
	if (((attr >> 16) & 31) == 0) return;
	if (!(attr & (1u << 12))) {   // hide polygons crossing the far plane
		for (int i = 0; i < n; i++)
			if (v[i].z > v[i].w) return;
	}
	// orientation of the visible part: sign of det[x y w] of the first three
	// vertices (valid in homogeneous space, also across the near plane)
	const float det = v[0].x * (v[1].y * v[2].w - v[2].y * v[1].w) - v[1].x * (v[0].y * v[2].w - v[2].y * v[0].w) +
	                  v[2].x * (v[0].y * v[1].w - v[1].y * v[0].w);
	const bool front = det > 0.0f;   // counter-clockwise on screen (y up)
	const bool renderFront = attr & (1u << 7), renderBack = attr & (1u << 6);
	if (det != 0.0f && ((front && !renderFront) || (!front && !renderBack))) return;
	g.polys++;
	emitTriangle(v[0], v[1], v[2]);
	if (n == 4) emitTriangle(v[0], v[2], v[3]);
}

void lightVertex(const float nrm[3]) {
	float col[3] = { g.emission[0], g.emission[1], g.emission[2] };
	for (int i = 0; i < 4; i++) {
		if (!(g.cur.polyAttr & (1u << i))) continue;
		const Light& L = g.light[i];
		float dl = -(L.dir[0] * nrm[0] + L.dir[1] * nrm[1] + L.dir[2] * nrm[2]);
		if (dl < 0.0f) dl = 0.0f;
		float sl = -(L.half[0] * nrm[0] + L.half[1] * nrm[1] + L.half[2] * nrm[2]);
		if (sl < 0.0f) sl = 0.0f;
		sl = sl * sl;
		if (sl > 1.0f) sl = 1.0f;
		if (g.shinyTable) sl = g.shininess[(int)(sl * 127.0f)] * (1.0f / 255.0f);
		for (int k = 0; k < 3; k++)
			col[k] += g.specular[k] * L.color[k] * sl + g.diffuse[k] * L.color[k] * dl + g.ambient[k] * L.color[k];
	}
	for (int k = 0; k < 3; k++) g.color[k] = col[k] > 1.0f ? 1.0f : col[k];
}

void cmdNormal(uint32_t p) {
	auto n10 = [](uint32_t v) { return (float)((int32_t)(v << 22) >> 22) * (1.0f / 512.0f); };
	const float in[3] = { n10(p), n10(p >> 10), n10(p >> 20) };
	if ((g.texParam >> 30) == 2) {   // texgen from the normal
		const Mat& t = g.tex;
		g.s = (in[0] * t.m[0] + in[1] * t.m[4] + in[2] * t.m[8]) * 16.0f + g.rawS;
		g.t = (in[0] * t.m[1] + in[1] * t.m[5] + in[2] * t.m[9]) * 16.0f + g.rawT;
	}
	const Mat& v = g.vec;
	float nrm[3];
	for (int k = 0; k < 3; k++) nrm[k] = in[0] * v.m[0 * 4 + k] + in[1] * v.m[1 * 4 + k] + in[2] * v.m[2 * 4 + k];
	lightVertex(nrm);
}

void cmdTexcoord(uint32_t p) {
	g.rawS = (float)(int16_t)(p & 0xFFFF) * (1.0f / 16.0f);
	g.rawT = (float)(int16_t)(p >> 16) * (1.0f / 16.0f);
	if ((g.texParam >> 30) == 1) {   // ( S T 1/16 1/16 ) * texture matrix
		const Mat& t = g.tex;
		g.s = g.rawS * t.m[0] + g.rawT * t.m[4] + (t.m[8] + t.m[12]) * (1.0f / 16.0f);
		g.t = g.rawS * t.m[1] + g.rawT * t.m[5] + (t.m[9] + t.m[13]) * (1.0f / 16.0f);
	} else {
		g.s = g.rawS;
		g.t = g.rawT;
	}
}

void vertex(int16_t x, int16_t y, int16_t z) {
	g.lastX = x;
	g.lastY = y;
	g.lastZ = z;
	if (g.prim < 0) return;
	const float fx = x * (1.0f / 4096.0f), fy = y * (1.0f / 4096.0f), fz = z * (1.0f / 4096.0f);
	const Mat& c = clipMatrix();
	Vertex o;
	o.x = fx * c.m[0] + fy * c.m[4] + fz * c.m[8] + c.m[12];
	o.y = fx * c.m[1] + fy * c.m[5] + fz * c.m[9] + c.m[13];
	o.z = fx * c.m[2] + fy * c.m[6] + fz * c.m[10] + c.m[14];
	o.w = fx * c.m[3] + fy * c.m[7] + fz * c.m[11] + c.m[15];
	if ((g.texParam >> 30) == 3) {   // texgen from the vertex position
		const Mat& t = g.tex;
		g.s = (fx * t.m[0] + fy * t.m[4] + fz * t.m[8]) * 16.0f + g.rawS;
		g.t = (fx * t.m[1] + fy * t.m[5] + fz * t.m[9]) * 16.0f + g.rawT;
	}
	o.r = g.color[0];
	o.g = g.color[1];
	o.b = g.color[2];
	o.a = (float)((g.cur.polyAttr >> 16) & 31) * (1.0f / 31.0f);
	const uint32_t tp = g.cur.texParam;
	if (texFormat(tp)) {
		o.u = g.s / (float)texW(tp);
		o.v = g.t / (float)texH(tp);
	} else {
		o.u = o.v = 0.0f;
	}
	o.fog = fogFor(o.z, o.w);
	o.pad = 0.0f;
	g.verts++;

	Vertex* s = g.strip;
	switch (g.prim) {
	case 0:   // GL_TRIANGLES
		s[g.stripN++] = o;
		if (g.stripN == 3) { emitPolygon(s, 3); g.stripN = 0; }
		break;
	case 1:   // GL_QUADS
		s[g.stripN++] = o;
		if (g.stripN == 4) { emitPolygon(s, 4); g.stripN = 0; }
		break;
	case 2:   // GL_TRIANGLE_STRIP: every other triangle has reversed order
		s[g.stripN++] = o;
		if (g.stripN == 3) {
			if (g.stripTri & 1) {
				const Vertex t[3] = { s[1], s[0], s[2] };
				emitPolygon(t, 3);
			} else {
				emitPolygon(s, 3);
			}
			g.stripTri++;
			s[0] = s[1];
			s[1] = s[2];
			g.stripN = 2;
		}
		break;
	case 3:   // GL_QUAD_STRIP: vertices 0 1 2 3 form the quad 0 1 3 2
		s[g.stripN++] = o;
		if (g.stripN == 4) {
			const Vertex q[4] = { s[0], s[1], s[3], s[2] };
			emitPolygon(q, 4);
			s[0] = s[2];
			s[1] = s[3];
			g.stripN = 2;
		}
		break;
	}
}

void begin(uint32_t type) {
	g.polyAttr = g.polyAttrPending;
	g.prim = (int)(type & 3);
	g.stripN = 0;
	g.stripTri = 0;
	g.cur.polyAttr = g.polyAttr;
	g.cur.texParam = (g.disp3dcnt & 1) ? g.texParam : 0;
	g.cur.palBase = g.palBase;
	memcpy(g.cur.viewport, g.viewport, 4);
	const uint32_t alpha = (g.polyAttr >> 16) & 31;
	const int fmt = texFormat(g.cur.texParam);
	g.cur.translucent = (alpha > 0 && alpha < 31) || fmt == 1 || fmt == 6;
}

void swapBuffers(uint32_t flags) {
	FrameBuf& f = fb();
	if (s_sink) {
		Frame fr;
		fr.opaqueVerts = f.opaqueV;
		fr.numOpaqueVerts = f.nOpaqueV;
		fr.transVerts = f.transV;
		fr.numTransVerts = f.nTransV;
		fr.opaque = f.opaqueB;
		fr.numOpaque = f.nOpaqueB;
		fr.translucent = f.transB;
		fr.numTranslucent = f.nTransB;
		fr.disp3dcnt = g.disp3dcnt;
		fr.clearColor = g.clearColor;
		fr.fogColor = g.fogColor;
		fr.alphaTestRef = g.alphaRef;
		fr.swapFlags = flags;
		fr.polygons = g.polys;
		s_sink(fr);
	}
	s_cur ^= 1;
	FrameBuf& n = fb();
	n.nOpaqueV = n.nTransV = n.nOpaqueB = n.nTransB = 0;
	g.polys = g.verts = 0;
}

}   // namespace

void setFrameSink(FrameSink sink) { s_sink = sink; }

void reset() {
	allocFrames();
	memset(&g, 0, sizeof g);
	identity(g.proj);
	identity(g.pos);
	identity(g.vec);
	identity(g.tex);
	g.clipDirty = true;
	g.mode = 0;
	g.prim = -1;
	g.color[0] = g.color[1] = g.color[2] = 1.0f;
	g.polyAttrPending = g.polyAttr = (31u << 16) | (3u << 6);
	g.viewport[0] = 0;
	g.viewport[1] = 0;
	g.viewport[2] = 255;
	g.viewport[3] = 191;
	g.clearDepth = 0x7FFF;
	g.regN = 0;
	g.fifoIdN = g.fifoIdPos = 0;
	for (auto& f : s_fb) f.nOpaqueV = f.nTransV = f.nOpaqueB = f.nTransB = 0;
}

uint32_t polygonCount() { return g.polys; }
uint32_t vertexCount() { return g.verts; }

float fogDensity(int depth15) {
	const int shift = (g.disp3dcnt >> 8) & 15;
	const int step = 0x400 >> shift;
	if (step <= 0) return g.fogTable[31] >= 127 ? 1.0f : g.fogTable[31] * (1.0f / 128.0f);
	const int rel = depth15 - (int)g.fogOffset;
	int dens;
	if (rel <= 0) dens = g.fogTable[0];
	else {
		const int i = rel / step;
		if (i >= 31) dens = g.fogTable[31];
		else {
			const int frac = rel - i * step;
			dens = (g.fogTable[i] * (step - frac) + g.fogTable[i + 1] * frac) / step;
		}
	}
	dens &= 127;
	return dens >= 127 ? 1.0f : dens * (1.0f / 128.0f);
}

void command(uint8_t id, const uint32_t* p) {
	switch (id) {
	case 0x10: g.mode = p[0] & 3; break;
	case 0x11:   // MTX_PUSH
		if (g.mode == 0) { g.projStack = g.proj; g.projSP = 1; }
		else if (g.mode == 3) { g.texStack = g.tex; g.texSP = 1; }
		else if (g.sp < 31) { g.posStack[g.sp] = g.pos; g.vecStack[g.sp] = g.vec; g.sp++; }
		break;
	case 0x12: {   // MTX_POP
		if (g.mode == 0) { g.proj = g.projStack; g.projSP = 0; }
		else if (g.mode == 3) { g.tex = g.texStack; g.texSP = 0; }
		else {
			const int n = (int32_t)(p[0] << 26) >> 26;
			int sp = g.sp - n;
			sp = sp < 0 ? 0 : sp > 31 ? 31 : sp;
			g.sp = sp;
			g.pos = g.posStack[sp];
			g.vec = g.vecStack[sp];
		}
		g.clipDirty = true;
		break;
	}
	case 0x13: {   // MTX_STORE
		const int i = p[0] & 31;
		if (g.mode == 0) g.projStack = g.proj;
		else if (g.mode == 3) g.texStack = g.tex;
		else if (i < 31) { g.posStack[i] = g.pos; g.vecStack[i] = g.vec; }
		break;
	}
	case 0x14: {   // MTX_RESTORE
		const int i = p[0] & 31;
		if (g.mode == 0) g.proj = g.projStack;
		else if (g.mode == 3) g.tex = g.texStack;
		else if (i < 31) { g.pos = g.posStack[i]; g.vec = g.vecStack[i]; }
		g.clipDirty = true;
		break;
	}
	case 0x15: { Mat m; identity(m); load(m); break; }
	case 0x16: { Mat m; for (int i = 0; i < 16; i++) m.m[i] = fx12(p[i]); load(m); break; }
	case 0x17: case 0x19: {
		Mat m;
		for (int r = 0; r < 4; r++) {
			for (int c = 0; c < 3; c++) m.m[r * 4 + c] = fx12(p[r * 3 + c]);
			m.m[r * 4 + 3] = r == 3 ? 1.0f : 0.0f;
		}
		if (id == 0x17) load(m); else multiply(m, false);
		break;
	}
	case 0x18: { Mat m; for (int i = 0; i < 16; i++) m.m[i] = fx12(p[i]); multiply(m, false); break; }
	case 0x1A: {
		Mat m;
		identity(m);
		for (int r = 0; r < 3; r++)
			for (int c = 0; c < 3; c++) m.m[r * 4 + c] = fx12(p[r * 3 + c]);
		multiply(m, false);
		break;
	}
	case 0x1B: {
		Mat m;
		identity(m);
		m.m[0] = fx12(p[0]);
		m.m[5] = fx12(p[1]);
		m.m[10] = fx12(p[2]);
		multiply(m, true);
		break;
	}
	case 0x1C: {
		Mat m;
		identity(m);
		m.m[12] = fx12(p[0]);
		m.m[13] = fx12(p[1]);
		m.m[14] = fx12(p[2]);
		multiply(m, false);
		break;
	}
	case 0x20:
		g.color[0] = c5(p[0], 0);
		g.color[1] = c5(p[0], 5);
		g.color[2] = c5(p[0], 10);
		break;
	case 0x21: cmdNormal(p[0]); break;
	case 0x22: cmdTexcoord(p[0]); break;
	case 0x23: vertex((int16_t)(p[0] & 0xFFFF), (int16_t)(p[0] >> 16), (int16_t)(p[1] & 0xFFFF)); break;
	case 0x24: {
		auto v10 = [](uint32_t v) { return (int16_t)(((int32_t)(v << 22) >> 22) << 6); };
		vertex(v10(p[0]), v10(p[0] >> 10), v10(p[0] >> 20));
		break;
	}
	case 0x25: vertex((int16_t)(p[0] & 0xFFFF), (int16_t)(p[0] >> 16), g.lastZ); break;
	case 0x26: vertex((int16_t)(p[0] & 0xFFFF), g.lastY, (int16_t)(p[0] >> 16)); break;
	case 0x27: vertex(g.lastX, (int16_t)(p[0] & 0xFFFF), (int16_t)(p[0] >> 16)); break;
	case 0x28: {
		auto d10 = [](uint32_t v) { return (int32_t)(v << 22) >> 22; };
		vertex((int16_t)(g.lastX + d10(p[0])), (int16_t)(g.lastY + d10(p[0] >> 10)), (int16_t)(g.lastZ + d10(p[0] >> 20)));
		break;
	}
	case 0x29: g.polyAttrPending = p[0]; break;
	case 0x2A: g.texParam = p[0]; break;
	case 0x2B: g.palBase = p[0] & 0x1FFF; break;
	case 0x30:
		for (int k = 0; k < 3; k++) {
			g.diffuse[k] = c5(p[0], k * 5);
			g.ambient[k] = c5(p[0], 16 + k * 5);
		}
		if (p[0] & (1u << 15)) for (int k = 0; k < 3; k++) g.color[k] = g.diffuse[k];
		break;
	case 0x31:
		for (int k = 0; k < 3; k++) {
			g.specular[k] = c5(p[0], k * 5);
			g.emission[k] = c5(p[0], 16 + k * 5);
		}
		g.shinyTable = p[0] & (1u << 15);
		break;
	case 0x32: {
		auto n10 = [](uint32_t v) { return (float)((int32_t)(v << 22) >> 22) * (1.0f / 512.0f); };
		const int i = p[0] >> 30;
		const float in[3] = { n10(p[0]), n10(p[0] >> 10), n10(p[0] >> 20) };
		Light& L = g.light[i];
		const Mat& v = g.vec;
		for (int k = 0; k < 3; k++) L.dir[k] = in[0] * v.m[0 * 4 + k] + in[1] * v.m[1 * 4 + k] + in[2] * v.m[2 * 4 + k];
		L.half[0] = L.dir[0] * 0.5f;
		L.half[1] = L.dir[1] * 0.5f;
		L.half[2] = (L.dir[2] - 1.0f) * 0.5f;
		break;
	}
	case 0x33: {
		Light& L = g.light[p[0] >> 30];
		for (int k = 0; k < 3; k++) L.color[k] = c5(p[0], k * 5);
		break;
	}
	case 0x34:
		for (int i = 0; i < 32; i++)
			for (int b = 0; b < 4; b++) g.shininess[i * 4 + b] = (uint8_t)(p[i] >> (8 * b));
		break;
	case 0x40: begin(p[0]); break;
	case 0x41: g.prim = -1; break;
	case 0x50: swapBuffers(p[0]); break;
	case 0x60:
		g.viewport[0] = (uint8_t)p[0];
		g.viewport[1] = (uint8_t)(p[0] >> 8);
		g.viewport[2] = (uint8_t)(p[0] >> 16);
		g.viewport[3] = (uint8_t)(p[0] >> 24);
		break;
	case 0x70: g.boxResult = true; break;   // BOX_TEST: reported as inside
	case 0x71: {
		const float fx = (int16_t)(p[0] & 0xFFFF) * (1.0f / 4096.0f);
		const float fy = (int16_t)(p[0] >> 16) * (1.0f / 4096.0f), fz = (int16_t)(p[1] & 0xFFFF) * (1.0f / 4096.0f);
		g.lastX = (int16_t)(p[0] & 0xFFFF);
		g.lastY = (int16_t)(p[0] >> 16);
		g.lastZ = (int16_t)(p[1] & 0xFFFF);
		const Mat& c = clipMatrix();
		for (int k = 0; k < 4; k++)
			g.posResult[k] = (uint32_t)(int32_t)((fx * c.m[k] + fy * c.m[4 + k] + fz * c.m[8 + k] + c.m[12 + k]) * 4096.0f);
		break;
	}
	case 0x72: {
		auto n10 = [](uint32_t v) { return (float)((int32_t)(v << 22) >> 22) * (1.0f / 512.0f); };
		const float in[3] = { n10(p[0]), n10(p[0] >> 10), n10(p[0] >> 20) };
		const Mat& v = g.vec;
		for (int k = 0; k < 3; k++)
			g.vecResult[k] = (uint16_t)(int16_t)((in[0] * v.m[k] + in[1] * v.m[4 + k] + in[2] * v.m[8 + k]) * 4096.0f);
		break;
	}
	default: break;
	}
}

void callList(const uint32_t* list) {
	const uint32_t count = list[0];
	for (uint32_t i = 1; i <= count; i++) write32(0x04000400, list[i]);
}

// --- registers ---------------------------------------------------------------

static void fifoWord(uint32_t w) {
	if (g.fifoIdPos >= g.fifoIdN) {
		// command word: up to four ids, then their parameters in order
		g.fifoIdN = 0;
		for (int i = 0; i < 4; i++) {
			const uint8_t id = (uint8_t)(w >> (8 * i));
			if (id) g.fifoIds[g.fifoIdN++] = id;
		}
		g.fifoIdPos = 0;
		g.fifoN = 0;
		// leading zero-parameter commands run immediately
		while (g.fifoIdPos < g.fifoIdN) {
			const int n = paramCount(g.fifoIds[g.fifoIdPos]);
			if (n > 0) { g.fifoNeed = n; break; }
			if (n == 0) command(g.fifoIds[g.fifoIdPos], g.fifoParams);
			g.fifoIdPos++;
		}
		return;
	}
	g.fifoParams[g.fifoN++] = w;
	if (g.fifoN < g.fifoNeed) return;
	command(g.fifoIds[g.fifoIdPos], g.fifoParams);
	g.fifoIdPos++;
	g.fifoN = 0;
	while (g.fifoIdPos < g.fifoIdN) {
		const int n = paramCount(g.fifoIds[g.fifoIdPos]);
		if (n > 0) { g.fifoNeed = n; break; }
		if (n == 0) command(g.fifoIds[g.fifoIdPos], g.fifoParams);
		g.fifoIdPos++;
	}
}

void write32(uint32_t addr, uint32_t v) {
	if (addr == 0x04000400) { fifoWord(v); return; }
	if (addr >= 0x04000440 && addr < 0x04000600) {
		const uint8_t id = (uint8_t)((addr - 0x04000400) >> 2);
		const int n = paramCount(id);
		if (n < 0) return;
		if (n == 0) { command(id, &v); return; }
		if (g.regCmd != id) { g.regCmd = id; g.regN = 0; }
		g.regParams[g.regN++] = v;
		if (g.regN >= n) {
			command(id, g.regParams);
			g.regN = 0;
		}
		return;
	}
	switch (addr) {
	case 0x04000060: g.disp3dcnt = v & 0xFFFF; return;
	case 0x04000340: g.alphaRef = v & 31; return;
	case 0x04000350: g.clearColor = v; return;
	case 0x04000354: g.clearDepth = v & 0x7FFF; g.clrImageOffset = v >> 16; return;
	case 0x04000358: g.fogColor = v; return;
	case 0x0400035C: g.fogOffset = v & 0x7FFF; return;
	default: break;
	}
	// byte/halfword tables written as words
	if (addr >= 0x04000330 && addr < 0x04000340) { write16(addr, (uint16_t)v); write16(addr + 2, (uint16_t)(v >> 16)); return; }
	if (addr >= 0x04000360 && addr < 0x04000380) { for (int i = 0; i < 4; i++) write8(addr + i, (uint8_t)(v >> (8 * i))); return; }
	if (addr >= 0x04000380 && addr < 0x040003C0) { write16(addr, (uint16_t)v); write16(addr + 2, (uint16_t)(v >> 16)); return; }
}

void write16(uint32_t addr, uint16_t v) {
	if (addr >= 0x04000330 && addr < 0x04000340) { g.edgeTable[(addr - 0x04000330) >> 1] = v; return; }
	if (addr >= 0x04000380 && addr < 0x040003C0) { g.toonTable[(addr - 0x04000380) >> 1] = v; return; }
	if (addr >= 0x04000360 && addr < 0x04000380) { write8(addr, (uint8_t)v); write8(addr + 1, (uint8_t)(v >> 8)); return; }
	if (addr == 0x04000354) { g.clearDepth = v & 0x7FFF; return; }
	if (addr == 0x0400035C) { g.fogOffset = v & 0x7FFF; return; }
	write32(addr, v);
}

void write8(uint32_t addr, uint8_t v) {
	if (addr >= 0x04000360 && addr < 0x04000380) { g.fogTable[addr - 0x04000360] = v & 127; return; }
	write16(addr, v);
}

uint32_t read32(uint32_t addr) {
	switch (addr) {
	case 0x04000060: return g.disp3dcnt;
	case 0x04000320: return 46;   // RDLINES_COUNT: no line buffer underflow
	case 0x04000340: return g.alphaRef;
	case 0x04000350: return g.clearColor;
	case 0x04000354: return g.clearDepth | (g.clrImageOffset << 16);
	case 0x04000358: return g.fogColor;
	case 0x0400035C: return g.fogOffset;
	case 0x04000600:   // GXSTAT: FIFO empty, engine idle; box test result in bit 1
		return (g.boxResult ? 2u : 0u) | (1u << 25) | (1u << 26) | ((uint32_t)g.sp << 8) | ((uint32_t)g.projSP << 13);
	case 0x04000604: return (g.polys & 0xFFF) | ((g.verts & 0x1FFF) << 16);
	default: break;
	}
	if (addr >= 0x04000620 && addr < 0x04000630) return g.posResult[(addr - 0x04000620) >> 2];
	if (addr >= 0x04000630 && addr < 0x04000638) {
		const int i = (addr - 0x04000630) >> 1;
		return g.vecResult[i] | ((uint32_t)g.vecResult[i + 1] << 16);
	}
	if (addr >= 0x04000640 && addr < 0x04000680) {   // CLIPMTX_RESULT (s20.12)
		const int i = (addr - 0x04000640) >> 2;
		return (uint32_t)(int32_t)(clipMatrix().m[i] * 4096.0f);
	}
	if (addr >= 0x04000680 && addr < 0x040006A4) {   // VECMTX_RESULT (3x3)
		const int i = (addr - 0x04000680) >> 2;
		return (uint32_t)(int32_t)(g.vec.m[(i / 3) * 4 + i % 3] * 4096.0f);
	}
	return 0;
}

uint16_t read16(uint32_t addr) {
	if (addr >= 0x04000330 && addr < 0x04000340) return g.edgeTable[(addr - 0x04000330) >> 1];
	if (addr >= 0x04000380 && addr < 0x040003C0) return g.toonTable[(addr - 0x04000380) >> 1];
	return (uint16_t)(read32(addr & ~3u) >> ((addr & 2) * 8));
}

uint8_t read8(uint32_t addr) {
	if (addr >= 0x04000360 && addr < 0x04000380) return g.fogTable[addr - 0x04000360];
	return (uint8_t)(read32(addr & ~3u) >> ((addr & 3) * 8));
}

}
