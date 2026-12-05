// On-console DS -> Wii U asset byte order conversion (see wiiu_assetconv.h).
// The format walkers mirror tools/wiiu/wiiu_assets.mjs one to one (that file
// documents each layout; tools/tests/wiiu_assets.test.mjs checks them against
// the real DS writers). Keep both in step.
#include "platform/wiiu/wiiu_assetconv.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "platform/wiiu/wiiu_platform.h"

namespace wiiu::assetconv {

namespace {

constexpr int FORMAT_VERSION = 1;

// ---------------------------------------------------------------- walker

struct Walk {
	const uint8_t* s;
	uint8_t* o;
	uint8_t* cov;
	uint32_t n;
	bool bad = false;
	char err[160] = "";

	Walk(const uint8_t* src, uint8_t* out, uint32_t size) : s(src), o(out), n(size) {
		cov = (uint8_t*)calloc(size ? size : 1, 1);
		if (!cov) fail("sin memoria");
		memcpy(o, s, size);
	}
	~Walk() { free(cov); }
	Walk(const Walk&) = delete;
	Walk& operator=(const Walk&) = delete;

	void fail(const char* what, uint32_t off = 0) {
		if (bad) return;
		bad = true;
		snprintf(err, sizeof err, "%s (offset %u)", what, (unsigned)off);
	}
	bool check(uint64_t off, uint64_t len, const char* what) {
		if (bad) return false;
		if (off + len > n) {
			fail(what, (uint32_t)off);
			return false;
		}
		return true;
	}
	bool claim(uint32_t off, uint32_t len, const char* what) {
		if (!check(off, len, what)) return false;
		for (uint32_t i = off; i < off + len; i++) {
			if (cov[i]) {
				fail(what, i);
				return false;
			}
			cov[i] = 1;
		}
		return true;
	}
	uint32_t r8(uint32_t off) { return check(off, 1, "u8") ? s[off] : 0; }
	uint32_t r16(uint32_t off) { return check(off, 2, "u16") ? (uint32_t)(s[off] | s[off + 1] << 8) : 0; }
	uint32_t r32(uint32_t off) {
		return check(off, 4, "u32") ? (uint32_t)s[off] | (uint32_t)s[off + 1] << 8 | (uint32_t)s[off + 2] << 16 |
		                                  (uint32_t)s[off + 3] << 24
		                            : 0;
	}
	bool tagIs(uint32_t off, const char* t) { return check(off, 4, "tag") && !memcmp(s + off, t, 4); }
	void bytes(uint32_t off, uint32_t len, const char* what) { claim(off, len, what); }
	void u16(uint32_t off, uint32_t cnt, const char* what) {
		if (!claim(off, cnt * 2, what)) return;
		for (uint32_t i = 0, p = off; i < cnt; i++, p += 2) {
			o[p] = s[p + 1];
			o[p + 1] = s[p];
		}
	}
	void u32(uint32_t off, uint32_t cnt, const char* what) {
		if (!claim(off, cnt * 4, what)) return;
		for (uint32_t i = 0, p = off; i < cnt; i++, p += 4) {
			o[p] = s[p + 3];
			o[p + 1] = s[p + 2];
			o[p + 2] = s[p + 1];
			o[p + 3] = s[p];
		}
	}
	// layout: tokens "<count><b|h|w>" separated by spaces (b u8, h 16 bit, w 32 bit)
	uint32_t record(uint32_t off, const char* layout, const char* what) {
		uint32_t p = off;
		const char* c = layout;
		while (*c && !bad) {
			while (*c == ' ') c++;
			if (!*c) break;
			uint32_t cnt = 0;
			while (*c >= '0' && *c <= '9') cnt = cnt * 10 + (uint32_t)(*c++ - '0');
			if (!cnt) cnt = 1;
			const char t = *c++;
			if (t == 'b') { bytes(p, cnt, what); p += cnt; }
			else if (t == 'h') { u16(p, cnt, what); p += cnt * 2; }
			else { u32(p, cnt, what); p += cnt * 4; }
		}
		return p - off;
	}
	uint32_t records(uint32_t off, uint32_t count, const char* layout, const char* what) {
		uint32_t p = off;
		for (uint32_t i = 0; i < count && !bad; i++) p += record(p, layout, what);
		return p - off;
	}
	bool finish() {
		uint32_t i = 0;
		while (i < n && !bad) {
			if (cov[i]) { i++; continue; }
			uint32_t j = i;
			while (j < n && !cov[j]) j++;
			for (uint32_t k = i; k < j; k++)
				if (s[k]) { fail("bytes sin interpretar", i); return false; }
			if (j - i > 15 && j != n) { fail("hueco sin interpretar", i); return false; }
			i = j;
		}
		return !bad;
	}
};

inline uint32_t align4(uint32_t v) { return (v + 3) & ~3u; }

void walkBlob(Walk& w, uint32_t base, uint32_t size);

void dtex(Walk& w, uint32_t base, uint32_t size) {
	if (!w.tagIs(base, "DTEX")) { w.fail("DTEX esperado", base); return; }
	w.record(base, "w h h b b h w", "DTEX");
	const uint32_t fmt = w.r8(base + 8), colors = w.r16(base + 10), texel = w.r32(base + 12);
	if (16 + align4(texel) + colors * 2 > size) { w.fail("DTEX largo", base); return; }
	if (fmt == 7) w.u16(base + 16, texel >> 1, "DTEX RGB15");
	else w.bytes(base + 16, texel, "DTEX texeles");
	w.u16(base + 16 + align4(texel), colors, "DTEX paleta");
}

void dtxd(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "w h h", "DTXD");
	const uint32_t count = w.r16(base + 6);
	for (uint32_t i = 0; i < count && !w.bad; i++) {
		const uint32_t e = base + 8 + i * 40;
		w.record(e, "32b w w", "DTXD entrada");
		const uint32_t off = w.r32(e + 32), len = w.r32(e + 36);
		if (off + len > size) { w.fail("DTXD fuera", e); return; }
		dtex(w, base + off, len);
	}
}

void geometry(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "h h w b b b b 3w", "DMDL geometria");
	const uint32_t nv = w.r16(base), nm = w.r16(base + 2), ni = w.r32(base + 4), vf = w.r8(base + 8);
	uint32_t p = base + 24;
	p += w.records(p, nm, "32b h b b w w", "DMDL material");
	w.u16(p, nv * 3, "DMDL pos");
	p += align4(nv * 6);
	if (vf & 1) { w.u16(p, nv * 2, "DMDL uv"); p += nv * 4; }
	if (vf & 2) { w.u32(p, nv, "DMDL normal"); p += nv * 4; }
	if (vf & 4) { w.u16(p, nv, "DMDL color"); p += align4(nv * 2); }
	if (vf & 8) { w.bytes(p, nv, "DMDL hueso"); p += align4(nv); }
	w.u16(p, ni, "DMDL indices");
	p += align4(ni * 2);
	if (p - base > size) w.fail("DMDL geometria larga", base);
}

int cmpU32(const void* a, const void* b) {
	const uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
	return x < y ? -1 : x > y;
}

// unique sorted offsets, each walked with the size up to the next one
template <typename F>
void walkOffsets(Walk& w, uint32_t* offs, uint32_t n, uint32_t base, uint32_t size, F fn) {
	qsort(offs, n, 4, cmpU32);
	for (uint32_t i = 0; i < n && !w.bad; i++) {
		if (i && offs[i] == offs[i - 1]) continue;
		uint32_t end = size;
		for (uint32_t j = i + 1; j < n; j++)
			if (offs[j] != offs[i]) { end = offs[j]; break; }
		if (offs[i] > size) { w.fail("offset fuera", base); return; }
		fn(base + offs[i], end - offs[i]);
	}
}

void dmdl(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "w h h h h h h 4w", "DMDL");
	const uint32_t ver = w.r16(base + 4), flags = w.r16(base + 6);
	const uint32_t frames = w.r16(base + 8), geoms = w.r16(base + 10), atoms = w.r16(base + 12),
	               bones = w.r16(base + 14);
	if (ver != 2) { w.fail("DMDL version", base); return; }
	uint32_t p = base + 32;
	p += w.records(p, frames, "24b h h 9h h 3w", "DMDL frame");
	p += w.records(p, atoms, "h h", "DMDL atomic");
	if (flags & 1) {
		w.u32(p, bones * 12, "DMDL invBone"); p += bones * 48;
		w.u16(p, bones * 2, "DMDL nodos"); p += bones * 4;
		w.u32(p, bones * 12, "DMDL bindLocal"); p += bones * 48;
		w.u32(p, bones * 3, "DMDL bonePos"); p += bones * 12;
	}
	if (w.bad || !geoms) return;
	uint32_t* offs = (uint32_t*)malloc(geoms * 4);
	if (!offs) { w.fail("sin memoria"); return; }
	for (uint32_t i = 0; i < geoms; i++) offs[i] = w.r32(p + i * 4);
	w.u32(p, geoms, "DMDL offsets");
	walkOffsets(w, offs, geoms, base, size, [&](uint32_t at, uint32_t len) { geometry(w, at, len); });
	free(offs);
}

void dcol(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "w h h", "DCOL");
	const uint32_t count = w.r16(base + 6);
	uint32_t p = base + 8;
	for (uint32_t i = 0; i < count && !w.bad; i++) {
		w.u32(p, 1, "DCOL tam");
		const uint32_t len = w.r32(p), start = p + 4;
		w.record(start, "24b h b b 10w h h h h", "DCOL modelo");
		const uint32_t ns = w.r16(start + 68), nb = w.r16(start + 70), nv = w.r16(start + 72), nf = w.r16(start + 74);
		uint32_t q = start + 76;
		q += w.records(q, ns, "4w 4b", "DCOL esfera");
		q += w.records(q, nb, "6w 4b", "DCOL caja");
		w.u16(q, nv * 3, "DCOL vertices");
		q += align4(nv * 6);
		q += w.records(q, nf, "3h 2b", "DCOL cara");
		if (q - start != len) { w.fail("DCOL tamano", start); return; }
		p = q;
	}
	if (p - base > size) w.fail("DCOL largo", base);
}

void danm(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "w h h 24b", "DANM");
	const uint32_t n = w.r16(base + 6);
	for (uint32_t i = 0; i < n && !w.bad; i++) {
		const uint32_t d = base + 32 + i * 32;
		w.record(d, "24b w w", "DANM dir");
		const uint32_t off = w.r32(d + 24), len = w.r32(d + 28);
		if (off + len > size) { w.fail("DANM clip fuera", d); return; }
		uint32_t p = base + off;
		w.record(p, "24b h h", "DANM clip");
		const uint32_t seqs = w.r16(p + 24);
		p += 28;
		for (uint32_t s = 0; s < seqs && !w.bad; s++) {
			w.record(p, "24b h b b h h", "DANM seq");
			const uint32_t trans = w.r8(p + 26), frames = w.r16(p + 28);
			p += 32;
			const uint32_t n16 = frames * (trans ? 8 : 5);
			w.u16(p, n16, "DANM frames");
			p += align4(n16 * 2);
		}
		if (p - (base + off) > len) w.fail("DANM clip largo", base + off);
	}
}

void dsnd(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "w b b h w w h h w", "DSND");
	const uint32_t fmt = w.r8(base + 4), bytes = w.r32(base + 20);
	if (24 + bytes > size) { w.fail("DSND largo", base); return; }
	if (fmt == 1) w.u16(base + 24, bytes >> 1, "DSND PCM16");
	else w.bytes(base + 24, bytes, "DSND datos");
	const uint32_t tail = base + 24 + align4(bytes), end = base + size;
	if (tail < end) w.bytes(tail, end - tail, "DSND seek");
}

void dsbk(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "w h h", "DSBK");
	const uint32_t n = w.r16(base + 6);
	if (!n || w.bad) return;
	uint32_t* offs = (uint32_t*)malloc(n * 4);
	if (!offs) { w.fail("sin memoria"); return; }
	for (uint32_t i = 0; i < n; i++) offs[i] = w.r32(base + 8 + i * 4);
	w.u32(base + 8, n, "DSBK offsets");
	walkOffsets(w, offs, n, base, size, [&](uint32_t at, uint32_t len) {
		if (!w.tagIs(at, "DSND")) w.fail("DSBK sin DSND", at);
		else dsnd(w, at, len);
	});
	free(offs);
}

void dsfx(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "w h h", "DSFX");
	const uint32_t n = w.r16(base + 6);
	for (uint32_t i = 0; i < n && !w.bad; i++) {
		const uint32_t e = base + 8 + i * 12;
		w.record(e, "w w h h", "DSFX banco");
		const uint32_t off = w.r32(e), len = w.r32(e + 4);
		if (!len) continue;
		if (off + len > size) { w.fail("DSFX fuera", e); return; }
		dsbk(w, base + off, len);
	}
}

void dsbl(Walk& w, uint32_t base, uint32_t) {
	w.record(base, "w h b b h h", "DSBL");
	const uint32_t paks = w.r8(base + 6), banks = w.r16(base + 8);
	w.bytes(base + 12, paks * 16, "DSBL nombres");
	w.records(base + 12 + paks * 16, banks, "b b h", "DSBL banco");
}

void dwld(Walk& w, uint32_t base, uint32_t size) {
	w.record(base, "w h h h h h h h h w 4w", "DWLD");
	const uint32_t gw = w.r16(base + 12), gh = w.r16(base + 14), nm = w.r16(base + 16), nt = w.r16(base + 18);
	const uint32_t ni = w.r32(base + 20), models = w.r32(base + 24), sectors = w.r32(base + 28);
	const uint32_t inst = w.r32(base + 32), col = w.r32(base + 36);
	uint32_t p = base + models;
	p += w.records(p, nm, "24b h h b b h w", "DWLD modelo");
	w.records(p, nt, "24b h h", "DWLD txd");
	w.records(base + sectors, gw * gh, "w h h", "DWLD sector");
	w.records(base + inst, ni, "3w 9h h h h h h", "DWLD instancia");
	uint32_t* seen = (uint32_t*)malloc((nm ? nm : 1) * 4);
	uint32_t nseen = 0;
	if (!seen) { w.fail("sin memoria"); return; }
	for (uint32_t i = 0; i < nm && !w.bad; i++) {
		const uint32_t e = base + col + i * 12;
		const uint32_t off = w.r32(e), len = w.r32(e + 4);
		w.record(e, "w w h h", "DWLD indice col");
		if (!off) continue;
		bool dup = false;
		for (uint32_t k = 0; k < nseen; k++)
			if (seen[k] == off) { dup = true; break; }
		if (dup) continue;
		seen[nseen++] = off;
		if (off + len > size) { w.fail("DWLD col fuera", e); break; }
		const uint32_t c = base + off;
		w.record(c, "6h 4h h h", "DWLD col");
		const uint32_t ns = w.r16(c + 12), nb = w.r16(c + 14), nn = w.r16(c + 16), nv = w.r16(c + 18),
		               nf = w.r16(c + 20);
		uint32_t q = c + 24;
		q += w.records(q, ns, "4h 4b", "DWLD esfera");
		q += w.records(q, nb, "6h 4b", "DWLD caja");
		q += w.records(q, nn, "8h", "DWLD nodo");
		q += w.records(q, nf, "3h 2b 4h", "DWLD cara");
		w.u16(q, nv * 3, "DWLD vertices");
		q += align4(nv * 6);
		if (q - c > len) w.fail("DWLD col larga", c);
	}
	free(seen);
}

void dveh(Walk& w, uint32_t base, uint32_t) {
	static const char* const VEH = "24b 24b 8b 16b h b b w 16b 2w 6w 3w 5w 4b 3w 7w 2w 3w 4b 4b w 15w 21w";
	w.record(base, "w h h h h w w w 36w w h h w w", "DVEH");
	const uint32_t nveh = w.r16(base + 6), ncol = w.r16(base + 8), nsurf = w.r16(base + 10);
	const uint32_t vehOff = w.r32(base + 12), colOff = w.r32(base + 16), surfOff = w.r32(base + 20);
	const uint32_t waterOff = w.r32(base + 168), nwater = w.r16(base + 172), ntracks = w.r16(base + 174);
	const uint32_t trackOff = w.r32(base + 176), nnodes = w.r32(base + 180);
	w.records(base + vehOff, nveh, VEH, "DVEH vehiculo");
	w.bytes(base + colOff, ncol * 4, "DVEH colores");
	w.bytes(base + surfOff, nsurf * 4, "DVEH superficies");
	w.records(base + waterOff, nwater, "12h b b h", "DVEH agua");
	uint32_t p = base + trackOff;
	p += w.records(p, ntracks, "h h w", "DVEH via");
	w.records(p, nnodes, "4h", "DVEH nodo via");
}

uint32_t maxEnd(Walk& w, uint32_t at, uint32_t n) {
	uint32_t m = 0;
	for (uint32_t i = 0; i < n; i++) {
		const uint32_t e = w.r16(at + i * 4) + w.r16(at + i * 4 + 2);
		if (e > m) m = e;
	}
	return m;
}

void dped(Walk& w, uint32_t base, uint32_t) {
	w.record(base, "w h 5h 2w 2h 4h 10w 2w 2w 2w", "DPED");
	const uint32_t nm = w.r16(base + 6), ns = w.r16(base + 8), na = w.r16(base + 10), ng = w.r16(base + 12),
	               nz = w.r16(base + 14);
	const uint32_t nn = w.r32(base + 16), nl = w.r32(base + 20), gw = w.r16(base + 28), gh = w.r16(base + 30);
	auto o = [&](int i) { return base + w.r32(base + 36 + i * 4); };
	const uint32_t nrn = w.r32(base + 76), nrl = w.r32(base + 80);
	const uint32_t roadNode = base + w.r32(base + 84), roadLink = base + w.r32(base + 88);
	const uint32_t carGroup = base + w.r32(base + 92), roadCell = base + w.r32(base + 96);
	w.records(o(0), nm, "h 6b h h", "DPED modelo");
	w.bytes(o(1), nm * 48, "DPED nombres");
	w.bytes(o(2), ns * 12, "DPED stats");
	w.bytes(o(3), na * 160, "DPED animgrp");
	const uint32_t members = maxEnd(w, o(4), ng);
	w.records(o(4), ng, "h h", "DPED grupo");
	w.u16(o(4) + ng * 4, members, "DPED miembros");
	w.bytes(o(5), 20 * 2 * 12 * 24, "DPED popcycle");
	w.records(o(6), nz, "4h 16b", "DPED zona");
	w.records(o(7), gw * gh, "h h", "DPED celda");
	w.records(o(8), nn, "4h w 4b", "DPED nodo");
	w.u16(o(9), nl, "DPED enlaces");
	w.records(roadNode, nrn, "4h w 4b", "DPED nodo carretera");
	w.u16(roadLink, nrl, "DPED enlaces carretera");
	const uint32_t cars = maxEnd(w, carGroup, 29);
	w.records(carGroup, 29, "h h", "DPED grupo coches");
	w.u16(carGroup + 29 * 4, cars, "DPED coches");
	w.records(roadCell, gw * gh, "h h", "DPED celda carretera");
}

void denx(Walk& w, uint32_t base, uint32_t) {
	w.record(base, "w h h", "DENX");
	w.records(base + 8, w.r16(base + 6), "11w h h 8b 4b h h", "DENX entrada");
}

void dpoi(Walk& w, uint32_t base, uint32_t) {
	w.record(base, "w h h", "DPOI");
	w.records(base + 8, w.r16(base + 6), "h h b b", "DPOI punto");
}

void dsrt(Walk& w, uint32_t base, uint32_t) {
	w.record(base, "w 6h w w", "DSRT");
	const uint32_t n = w.r16(base + 6), tile = w.r16(base + 10), mip = w.r16(base + 12);
	const uint32_t full = w.r32(base + 16), mips = w.r32(base + 20);
	w.bytes(base + 24, n, "DSRT presentes");
	w.u16(base + full, n * tile * tile, "DSRT teselas");
	w.u16(base + mips, n * mip * mip, "DSRT mips");
}

void gxt(Walk& w, uint32_t base, uint32_t) {
	w.u16(base, 2, "GXT version");
	const uint32_t bits = w.r16(base + 2);
	if (!w.tagIs(base + 4, "TABL")) { w.fail("GXT sin TABL", base); return; }
	w.bytes(base + 4, 4, "GXT TABL");
	w.u32(base + 8, 1, "GXT tam TABL");
	const uint32_t tabl = w.r32(base + 8);
	if (tabl % 12) { w.fail("GXT TABL", base); return; }
	for (uint32_t i = 0; i < tabl / 12 && !w.bad; i++) {
		const uint32_t e = base + 12 + i * 12;
		w.record(e, "8b w", "GXT tabla");
		const uint32_t off = w.r32(e + 8);
		uint32_t p = base + off;
		if (i) { w.bytes(p, 8, "GXT nombre"); p += 8; }
		for (int k = 0; k < 2 && !w.bad; k++) {
			const bool key = w.tagIs(p, "TKEY"), dat = w.tagIs(p, "TDAT");
			w.bytes(p, 4, "GXT etiqueta");
			w.u32(p + 4, 1, "GXT tam");
			const uint32_t len = w.r32(p + 4);
			if (key) w.u32(p + 8, len >> 2, "GXT claves");
			else if (dat) {
				if (bits == 16) w.u16(p + 8, len >> 1, "GXT texto");
				else w.bytes(p + 8, len, "GXT texto");
			} else { w.fail("GXT bloque", p); return; }
			p += 8 + len;
		}
	}
}

// Binary IPL ("bnry", inside gta_int.img / gta3.img): magic, then only
// 32-bit fields (section counts/offsets, inst and cars records).
void bnry(Walk& w, uint32_t base, uint32_t size) {
	if (size < 32 || (size - 4) % 4 || !w.check(base, size, "bnry")) { w.fail("IPL binario tamano", base); return; }
	const uint32_t n = w.r32(base + 4), start = w.r32(base + 28);
	if (start > size || n > (size - start) / 40) { w.fail("IPL binario cabecera", base); return; }
	w.bytes(base, 4, "bnry");
	w.u32(base + 4, (size - 4) / 4, "bnry campos");
}

// data/paths/nodes<N>.dat, raw inside gta3.img (no magic: found by name).
// Same layout as tools/wiiu/wiiu_assets.mjs nodesDat().
bool isNodesDat(const char* name) {
	if (strncasecmp(name, "nodes", 5)) return false;
	const char* p = name + 5;
	if (!isdigit((unsigned char)*p)) return false;
	while (isdigit((unsigned char)*p)) p++;
	return !strcasecmp(p, ".dat");
}

void nodesDat(Walk& w, uint32_t base, uint32_t size) {
	if (size < 20 || !w.check(base, 20, "nodes")) { w.fail("nodes.dat corto", base); return; }
	const uint64_t total = w.r32(base), veh = w.r32(base + 4), ped = w.r32(base + 8);
	const uint64_t navi = w.r32(base + 12), links = w.r32(base + 16);
	const uint64_t need = 20 + 28 * total + 14 * navi + 4 * links + 768 + 2 * links + 2 * links + 192;
	if (veh + ped != total || need > size) { w.fail("nodes.dat: cabecera inconsistente", base); return; }
	w.u32(base, 5, "nodes cabecera");
	uint32_t p = base + 20;
	p += w.records(p, (uint32_t)total, "w w 7h b b w", "nodes nodo");
	p += w.records(p, (uint32_t)navi, "4h b b w", "nodes navi");
	w.u16(p, (uint32_t)links * 2, "nodes enlaces"); p += (uint32_t)links * 4;
	w.u16(p, 384, "nodes relleno"); p += 768;
	w.u16(p, (uint32_t)links, "nodes enlaces navi"); p += (uint32_t)links * 2;
	w.bytes(p, (uint32_t)links * 2 + 192, "nodes banderas"); p += (uint32_t)links * 2 + 192;
	for (uint32_t q = p; q < base + size; q++)
		if (w.s[q]) { w.fail("nodes.dat: datos tras el final", q); return; }
	w.bytes(p, base + size - p, "nodes relleno final");
}

struct Fmt {
	const char tag[5];
	void (*fn)(Walk&, uint32_t, uint32_t);
};
const Fmt k_fmts[] = {
	{ "DTXD", dtxd }, { "DTEX", dtex }, { "DMDL", dmdl }, { "DCOL", dcol }, { "DANM", danm },
	{ "DSND", dsnd }, { "DSFX", dsfx }, { "DSBK", dsbk }, { "DSBL", dsbl }, { "DWLD", dwld },
	{ "DVEH", dveh }, { "DPED", dped }, { "DENX", denx }, { "DPOI", dpoi }, { "DSRT", dsrt }, { "bnry", bnry },
};

const Fmt* findFmt(const uint8_t* p) {
	for (const Fmt& f : k_fmts)
		if (!memcmp(p, f.tag, 4)) return &f;
	return nullptr;
}

void walkBlob(Walk& w, uint32_t base, uint32_t size) {
	if (size < 4) { w.bytes(base, size, "bytes"); return; }
	if (!w.check(base, 4, "blob")) return;
	const Fmt* f = findFmt(w.s + base);
	if (!f) { w.fail("formato desconocido en el paquete", base); return; }
	f->fn(w, base, size);
}

// ---------------------------------------------------------------- files

struct Ctx {
	ProgressFn progress;
	void* user;
	Progress p;
	Result* r;
	bool stop;
	uint64_t lastReport;
};

bool report(Ctx& c) {
	if (c.stop) return false;
	if (c.progress && (c.p.bytesDone - c.lastReport >= (1u << 20) || c.p.bytesDone == c.p.bytesTotal)) {
		c.lastReport = c.p.bytesDone;
		if (!c.progress(c.p, c.user)) c.stop = true;
	}
	return !c.stop;
}

void setError(Ctx& c, const char* rel, const char* msg) {
	c.r->failed++;
	wiiu::log("assetconv: ERROR %s: %s", rel, msg);
	if (!c.r->error[0]) snprintf(c.r->error, sizeof c.r->error, "%s: %s", rel, msg);
}

bool readAll(const char* path, uint8_t** data, uint32_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	const long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	*data = (uint8_t*)malloc(len > 0 ? (size_t)len : 1);
	const bool ok = *data && len >= 0 && fread(*data, 1, (size_t)len, f) == (size_t)len;
	fclose(f);
	if (!ok) { free(*data); *data = nullptr; return false; }
	*size = (uint32_t)len;
	return true;
}

bool replaceFile(const char* path, const char* tmp) {
	remove(path);
	return rename(tmp, path) == 0;
}

// Whole-file formats (everything but DSPK / DSST / DVID).
bool convertWhole(Ctx& c, const char* path, const char* rel, bool isGxt) {
	uint8_t* src = nullptr;
	uint32_t n = 0;
	if (!readAll(path, &src, &n)) { setError(c, rel, "no se pudo leer"); return false; }
	uint8_t* out = (uint8_t*)malloc(n ? n : 1);
	if (!out) { free(src); setError(c, rel, "sin memoria"); return false; }
	bool ok;
	char err[192] = "";
	{
		Walk w(src, out, n);
		if (isGxt) gxt(w, 0, n);
		else walkBlob(w, 0, n);
		ok = w.finish();
		if (!ok) snprintf(err, sizeof err, "%s", w.err);
	}
	if (ok) {
		char tmp[512];
		snprintf(tmp, sizeof tmp, "%s.tmp", path);
		FILE* f = fopen(tmp, "wb");
		ok = f && fwrite(out, 1, n, f) == n;
		if (f) ok = fclose(f) == 0 && ok;
		ok = ok && replaceFile(path, tmp);
		if (!ok) snprintf(err, sizeof err, "no se pudo escribir");
	}
	free(src);
	free(out);
	c.p.bytesDone += n;
	if (!ok) setError(c, rel, err);
	return ok;
}

// Streams a container: header/index converted in memory, then each payload.
struct Stream {
	FILE* in;
	FILE* out;
	bool ok = true;
	bool copy(uint32_t len, Ctx& c) {
		static uint8_t buf[64 * 1024];
		while (len && ok) {
			const uint32_t k = len < sizeof buf ? len : (uint32_t)sizeof buf;
			ok = fread(buf, 1, k, in) == k && fwrite(buf, 1, k, out) == k;
			len -= k;
			c.p.bytesDone += k;
			if (!report(c)) ok = false;
		}
		return ok;
	}
	// read [len] bytes, walk them as `fn`, write the converted copy
	template <typename F>
	bool blob(uint32_t len, Ctx& c, char* err, F fn) {
		uint8_t* src = (uint8_t*)malloc(len ? len : 1);
		uint8_t* dst = (uint8_t*)malloc(len ? len : 1);
		ok = ok && src && dst && fread(src, 1, len, in) == len;
		if (ok) {
			Walk w(src, dst, len);
			fn(w, len);
			if (!w.finish()) {
				snprintf(err, 160, "%s", w.err);
				ok = false;
			}
		}
		ok = ok && fwrite(dst, 1, len, out) == len;
		free(src);
		free(dst);
		c.p.bytesDone += len;
		report(c);
		return ok && !c.stop;
	}
};

bool convertStreamed(Ctx& c, const char* path, const char* rel, const char* kind) {
	char tmp[512];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	Stream s;
	s.in = fopen(path, "rb");
	s.out = s.in ? fopen(tmp, "wb") : nullptr;
	char err[160] = "error de lectura/escritura";
	if (!s.in || !s.out) {
		if (s.in) fclose(s.in);
		setError(c, rel, "no se pudo abrir");
		return false;
	}
	fseek(s.in, 0, SEEK_END);
	const uint32_t fileSize = (uint32_t)ftell(s.in);
	fseek(s.in, 0, SEEK_SET);
	uint32_t pos = 0;
	if (!strcmp(kind, "DSPK")) {
		uint8_t h[16];
		s.ok = fread(h, 1, 16, s.in) == 16;
		const uint32_t count = h[8] | h[9] << 8 | h[10] << 16 | (uint32_t)h[11] << 24;
		const uint32_t names = h[12] | h[13] << 8 | h[14] << 16 | (uint32_t)h[15] << 24;
		fseek(s.in, 0, SEEK_SET);
		// header + index (+ names) in memory
		const uint32_t idxLen = 16 + count * 16;
		uint8_t* idx = (uint8_t*)malloc(idxLen);
		s.ok = s.ok && idx && fread(idx, 1, idxLen, s.in) == idxLen;
		struct E { uint32_t off, size; };
		E* e = (E*)malloc((count ? count : 1) * sizeof(E));
		uint32_t dataStart = fileSize;
		if (s.ok && e) {
			for (uint32_t i = 0; i < count; i++) {
				const uint8_t* p = idx + 16 + i * 16;
				e[i].off = p[8] | p[9] << 8 | p[10] << 16 | (uint32_t)p[11] << 24;
				e[i].size = p[12] | p[13] << 8 | p[14] << 16 | (uint32_t)p[15] << 24;
				if (e[i].size && e[i].off < dataStart) dataStart = e[i].off;
			}
			uint8_t* out = (uint8_t*)malloc(idxLen);
			if (out) {
				Walk w(idx, out, idxLen);
				w.record(0, "w h h w w", "DSPK");
				w.u32(16, count * 4, "DSPK indice");
				s.ok = w.finish() && fwrite(out, 1, idxLen, s.out) == idxLen;
				if (w.bad) snprintf(err, sizeof err, "%s", w.err);
				free(out);
			} else s.ok = false;
			pos = idxLen;
			if (s.ok && (names < idxLen || dataStart < names)) { s.ok = false; snprintf(err, sizeof err, "DSPK nombres"); }
			// names + padding: bytes (kept in memory to recognise nodes*.dat)
			uint8_t* nm = nullptr;
			const uint32_t nmLen = s.ok ? dataStart - names : 0;
			if (s.ok) {
				nm = (uint8_t*)malloc(nmLen + 1);
				s.ok = nm && names == pos && fread(nm, 1, nmLen, s.in) == nmLen &&
				       fwrite(nm, 1, nmLen, s.out) == nmLen;
				if (s.ok) { nm[nmLen] = 0; pos = dataStart; c.p.bytesDone += nmLen; }
				else snprintf(err, sizeof err, "DSPK nombres");
			}
			// payloads in file order (the writer lays them out sorted by TOC order = ascending offsets)
			for (uint32_t i = 0; i < count && s.ok && !c.stop; i++) {
				if (!e[i].size) continue;
				if (e[i].off < pos) continue;   // shared payload already written
				if (e[i].off > pos) { s.copy(e[i].off - pos, c); pos = e[i].off; }   // alignment
				if (e[i].off + e[i].size > fileSize) { s.ok = false; snprintf(err, sizeof err, "DSPK entrada fuera"); break; }
				const uint32_t no = idx[16 + i * 16 + 4] | idx[16 + i * 16 + 5] << 8 |
				                    idx[16 + i * 16 + 6] << 16 | (uint32_t)idx[16 + i * 16 + 7] << 24;
				const char* name = no < nmLen ? (const char*)nm + no : "";
				s.blob(e[i].size, c, err, [&](Walk& w, uint32_t len) {
					if (isNodesDat(name) && len >= 4 && !findFmt(w.s)) nodesDat(w, 0, len);
					else walkBlob(w, 0, len);
				});
				pos += e[i].size;
			}
			free(nm);
			if (s.ok && pos < fileSize) s.copy(fileSize - pos, c);
		} else s.ok = false;
		free(idx);
		free(e);
	} else if (!strcmp(kind, "DSST")) {
		uint8_t h[8];
		s.ok = fread(h, 1, 8, s.in) == 8;
		const uint32_t ver = h[4] | h[5] << 8, n = h[6] | h[7] << 8, unit = ver == 2 ? 20 : 12;
		const uint32_t idxLen = 8 + n * unit;
		fseek(s.in, 0, SEEK_SET);
		uint8_t* idx = (uint8_t*)malloc(idxLen);
		uint8_t* out = (uint8_t*)malloc(idxLen);
		s.ok = s.ok && idx && out && fread(idx, 1, idxLen, s.in) == idxLen;
		struct T { uint32_t off, size; };
		T* t = (T*)malloc((n ? n : 1) * sizeof(T));
		if (s.ok && t) {
			for (uint32_t i = 0; i < n; i++) {
				const uint8_t* p = idx + 8 + i * unit;
				t[i].off = p[4] | p[5] << 8 | p[6] << 16 | (uint32_t)p[7] << 24;
				t[i].size = p[8] | p[9] << 8 | p[10] << 16 | (uint32_t)p[11] << 24;
			}
			Walk w(idx, out, idxLen);
			w.record(0, "w h h", "DSST");
			w.u32(8, n * unit / 4, "DSST pistas");
			s.ok = w.finish() && fwrite(out, 1, idxLen, s.out) == idxLen;
			pos = idxLen;
			for (uint32_t i = 0; i < n && s.ok && !c.stop; i++) {
				if (t[i].off < pos) continue;
				if (t[i].off > pos) { s.copy(t[i].off - pos, c); pos = t[i].off; }
				s.blob(t[i].size, c, err, [&](Walk& wb, uint32_t len) { dsnd(wb, 0, len); });
				pos += t[i].size;
			}
			if (s.ok && pos < fileSize) s.copy(fileSize - pos, c);
		} else s.ok = false;
		free(idx);
		free(out);
		free(t);
	} else {   // DVID: header + palette, then per frame audio (PCM16) + pixels
		uint8_t h[536], o[536];
		s.ok = fread(h, 1, 536, s.in) == 536;
		const uint32_t width = h[6] | h[7] << 8, height = h[8] | h[9] << 8;
		const uint32_t frames = h[16] | h[17] << 8 | h[18] << 16 | (uint32_t)h[19] << 24;
		if (s.ok) {
			Walk w(h, o, 536);
			w.record(0, "4b h h h h 4b w w", "DVID");
			w.u16(24, 256, "DVID paleta");
			s.ok = w.finish() && fwrite(o, 1, 536, s.out) == 536;
		}
		pos = 536;
		auto audio = [&](uint32_t& left) {
			uint8_t len[4];
			s.ok = s.ok && fread(len, 1, 4, s.in) == 4;
			left = len[0] | len[1] << 8 | len[2] << 16 | (uint32_t)len[3] << 24;
			const uint8_t sw[4] = { len[3], len[2], len[1], len[0] };
			s.ok = s.ok && fwrite(sw, 1, 4, s.out) == 4;
			pos += 4;
			if (s.ok && left)
				s.blob(left, c, err, [&](Walk& wb, uint32_t l) { wb.u16(0, l >> 1, "DVID PCM16"); });
			pos += left;
		};
		for (uint32_t i = 0; i < frames && s.ok && !c.stop; i++) {
			uint32_t left;
			audio(left);
			if (s.ok) { s.copy(width * height, c); pos += width * height; }
		}
		while (s.ok && !c.stop && pos < fileSize) {
			uint32_t left;
			audio(left);
			if (!left) break;
		}
	}
	fclose(s.in);
	const bool closed = fclose(s.out) == 0;
	bool ok = s.ok && closed && !c.stop;
	if (ok) ok = replaceFile(path, tmp);
	else remove(tmp);
	if (!ok && !c.stop) setError(c, rel, err);
	return ok;
}

bool isCopyFile(const char* rel) {
	static const char* const k_dirs[] = { "data/", "audio/config/" };
	for (const char* d : k_dirs)
		if (!strncasecmp(rel, d, strlen(d))) return true;
	const char* dot = strrchr(rel, '.');
	if (!dot) return false;
	static const char* const k_ext[] = { ".dat", ".ide", ".ipl", ".cut", ".zon", ".txt", ".cfg", ".scm", ".ini",
		                                 ".json", ".md", ".csv", ".fxt", ".ped", ".grp", ".fxp", ".log", ".sav" };
	for (const char* e : k_ext)
		if (!strcasecmp(dot, e)) return true;
	return false;
}

// Byte order of one file: 0 text/copy, 1 DS order (convert), 2 already Wii U, -1 unknown binary
int classify(const char* path, const char* rel, char* kind) {
	FILE* f = fopen(path, "rb");
	uint8_t h[8] = {};
	const size_t n = f ? fread(h, 1, 8, f) : 0;
	if (f) fclose(f);
	const char* dot = strrchr(rel, '.');
	if (dot && !strcasecmp(dot, ".gxt") && n >= 4) {
		strcpy(kind, "GXT");
		return h[0] == 4 && h[1] == 0 ? 1 : h[0] == 0 && h[1] == 4 ? 2 : -1;
	}
	if (n >= 6 && !memcmp(h, "DVID", 4)) {
		strcpy(kind, "DVID");
		return h[4] == 1 && h[5] == 0 ? 1 : h[4] == 0 && h[5] == 1 ? 2 : -1;
	}
	if (n >= 4) {
		uint8_t rev[4] = { h[3], h[2], h[1], h[0] };
		static const char* const k_all[] = { "DSPK", "DSST", "DTXD", "DTEX", "DMDL", "DCOL", "DANM", "DSND",
			                                 "DSFX", "DSBK", "DSBL", "DWLD", "DVEH", "DPED", "DENX", "DPOI", "DSRT" };
		for (const char* t : k_all) {
			if (!memcmp(h, t, 4)) { strcpy(kind, t); return 1; }
			if (!memcmp(rev, t, 4)) { strcpy(kind, t); return 2; }
		}
	}
	if (isCopyFile(rel)) return 0;
	return -1;
}

struct FileList {
	char (*rel)[160];
	uint32_t* size;
	uint32_t n, cap;
};

void scan(const char* root, const char* sub, FileList& fl) {
	char dirPath[1024];
	snprintf(dirPath, sizeof dirPath, "%s%s%s", root, *sub ? "/" : "", sub);
	DIR* d = opendir(dirPath);
	if (!d) return;
	while (struct dirent* e = readdir(d)) {
		if (e->d_name[0] == '.') continue;
		char rel[512], full[1024];
		snprintf(rel, sizeof rel, "%s%s%s", sub, *sub ? "/" : "", e->d_name);
		if (strlen(rel) >= 160) continue;   // longer than any asset path
		snprintf(full, sizeof full, "%s/%s", root, rel);
		struct stat st;
		if (stat(full, &st) != 0) continue;
		if (S_ISDIR(st.st_mode)) { scan(root, rel, fl); continue; }
		const size_t len = strlen(rel);
		if (len > 4 && !strcmp(rel + len - 4, ".tmp")) { remove(full); continue; }   // leftover of a stopped run
		if (!strcmp(rel, "wiiu_assets.txt") || !strcmp(rel, "gtasads_wiiu.log")) continue;
		if (fl.n == fl.cap) {
			const uint32_t cap = fl.cap ? fl.cap * 2 : 256;
			void* r = realloc(fl.rel, cap * sizeof *fl.rel);
			if (!r) break;
			fl.rel = (char(*)[160])r;
			void* sz = realloc(fl.size, cap * sizeof *fl.size);
			if (!sz) break;
			fl.size = (uint32_t*)sz;
			fl.cap = cap;
		}
		memcpy(fl.rel[fl.n], rel, strlen(rel) + 1);
		fl.size[fl.n] = (uint32_t)st.st_size;
		fl.n++;
	}
	closedir(d);
}

}   // namespace

Result convertTree(const char* root, ProgressFn progress, void* user) {
	Result r = {};
	FileList fl = {};
	scan(root, "", fl);
	Ctx c = {};
	c.progress = progress;
	c.user = user;
	c.r = &r;
	c.p.filesTotal = fl.n;
	for (uint32_t i = 0; i < fl.n; i++) c.p.bytesTotal += fl.size[i];
	wiiu::log("assetconv: %u archivos, %u MB en %s", (unsigned)fl.n, (unsigned)(c.p.bytesTotal >> 20), root);
	for (uint32_t i = 0; i < fl.n && !c.stop; i++) {
		char path[400], kind[8] = "";
		snprintf(path, sizeof path, "%s/%s", root, fl.rel[i]);
		c.p.current = fl.rel[i];
		c.p.filesDone = i;
		report(c);
		const int cls = classify(path, fl.rel[i], kind);
		if (cls == 0) { r.copied++; c.p.bytesDone += fl.size[i]; continue; }
		if (cls == 2) { r.alreadyWiiU++; c.p.bytesDone += fl.size[i]; continue; }
		if (cls < 0) { setError(c, fl.rel[i], "formato binario desconocido"); c.p.bytesDone += fl.size[i]; continue; }
		const uint64_t before = c.p.bytesDone;
		bool ok;
		if (!strcmp(kind, "DSPK") || !strcmp(kind, "DSST") || !strcmp(kind, "DVID"))
			ok = convertStreamed(c, path, fl.rel[i], kind);
		else
			ok = convertWhole(c, path, fl.rel[i], !strcmp(kind, "GXT"));
		c.p.bytesDone = before + fl.size[i];
		if (ok) r.converted++;
	}
	c.p.filesDone = fl.n;
	free(fl.rel);
	free(fl.size);
	if (c.stop) snprintf(r.error, sizeof r.error, "conversion detenida (se puede continuar luego)");
	r.ok = !c.stop && r.failed == 0;
	if (r.ok) {
		char marker[320];
		snprintf(marker, sizeof marker, "%s/wiiu_assets.txt", root);
		FILE* f = fopen(marker, "w");
		r.ok = f && fprintf(f, "gtasads-wiiu-assets %d\nconvertido en la consola: %u, ya Wii U: %u, texto: %u\n",
		                    FORMAT_VERSION, (unsigned)r.converted, (unsigned)r.alreadyWiiU, (unsigned)r.copied) > 0;
		if (f) r.ok = fclose(f) == 0 && r.ok;
		if (!r.ok) snprintf(r.error, sizeof r.error, "no se pudo escribir wiiu_assets.txt");
	}
	wiiu::log("assetconv: fin ok=%d convertidos=%u ya_wiiu=%u texto=%u errores=%u %s", r.ok, (unsigned)r.converted,
	          (unsigned)r.alreadyWiiU, (unsigned)r.copied, (unsigned)r.failed, r.error);
	return r;
}

}
