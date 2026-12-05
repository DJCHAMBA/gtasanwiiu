// Wii U byte order for the gtasads assets.
//
// The DS converter (tools/assets.mjs, tools/portable) writes every format
// little-endian and the engine reads the structures of src/assets/ds_formats.h
// straight from the files. The Wii U CPU (Espresso, PowerPC) is big-endian,
// so this tool rewrites a finished DS asset tree with every 16/32-bit field
// byte-swapped, format by format, following the exact writer layouts:
//
//   DSPK DTXD DTEX DMDL DCOL DANM DSND DSFX DSBK DSBL DSST DVID DWLD DVEH
//   DPED DENX DPOI DSRT + the PC GXT text tables
//
// Integrity: every byte of every binary file must be accounted for by the
// walker (a field, a byte array, or alignment padding that is zero); counts
// and offsets are checked against the file size. A file that does not pass
// is reported and the conversion fails: nothing half-converted is written.
// Byte streams stay as they are: names, 8-bit texels, ADPCM blocks and their
// seek checkpoints (the engine reads those little-endian byte by byte).
//
//   node tools/wiiu/wiiu_assets.mjs <DS asset dir> <Wii U asset dir>
//   node tools/assets.mjs build --target wiiu --source <GTA SA> [--output DIR]

import {mkdir, readdir, readFile, stat, writeFile, copyFile} from 'node:fs/promises';
import {dirname, extname, join, relative, resolve} from 'node:path';
import {pathToFileURL} from 'node:url';

export const FORMAT_VERSION = 1;   // src/platform/wiiu/wiiu_boot.cpp k_assetVersion
export const MARKER = 'wiiu_assets.txt';

class FormatError extends Error {}

// One file being converted: `src` is the DS file, `out` the Wii U copy.
// `cov` marks every byte a walker claimed, to prove nothing was missed.
class Walk {
    constructor(src, name) {
        this.src = src;
        this.out = Buffer.from(src);
        this.cov = new Uint8Array(src.length);
        this.name = name;
        this.view = new DataView(src.buffer, src.byteOffset, src.byteLength);
        this.stats = {};
    }
    fail(msg) { throw new FormatError(`${this.name}: ${msg}`); }
    check(off, len, what) {
        if (!Number.isInteger(off) || !Number.isInteger(len) || off < 0 || len < 0 || off + len > this.src.length)
            this.fail(`${what}: fuera del archivo (offset ${off}, ${len} bytes, archivo ${this.src.length})`);
    }
    claim(off, len, what) {
        this.check(off, len, what);
        const c = this.cov;
        for (let i = off; i < off + len; i++) {
            if (c[i]) this.fail(`${what}: byte ${i} ya pertenece a otro campo`);
            c[i] = 1;
        }
    }
    r8(off) { this.check(off, 1, 'u8'); return this.src[off]; }
    r16(off) { this.check(off, 2, 'u16'); return this.view.getUint16(off, true); }
    s16(off) { this.check(off, 2, 's16'); return this.view.getInt16(off, true); }
    r32(off) { this.check(off, 4, 'u32'); return this.view.getUint32(off, true); }
    tag(off) { this.check(off, 4, 'tag'); return this.src.toString('latin1', off, off + 4); }
    bytes(off, len, what = 'bytes') { this.claim(off, len, what); }
    u16(off, n = 1, what = 'u16') {
        this.claim(off, n * 2, what);
        const o = this.out, s = this.src;
        for (let i = 0, p = off; i < n; i++, p += 2) { o[p] = s[p + 1]; o[p + 1] = s[p]; }
    }
    u32(off, n = 1, what = 'u32') {
        this.claim(off, n * 4, what);
        const o = this.out, s = this.src;
        for (let i = 0, p = off; i < n; i++, p += 4) {
            o[p] = s[p + 3]; o[p + 1] = s[p + 2]; o[p + 2] = s[p + 1]; o[p + 3] = s[p];
        }
    }
    // A record described by a layout string: 'b'=u8, 'h'=16 bit, 'w'=32 bit
    // (int or float), digits repeat the next letter: "24b h h 9h h 3w".
    record(off, layout, what) {
        let p = off;
        for (const token of layout.trim().split(/\s+/)) {
            const m = /^(\d*)([bhw])$/.exec(token);
            if (!m) throw new Error(`layout ${layout}`);
            const n = m[1] ? Number(m[1]) : 1;
            if (m[2] === 'b') { this.bytes(p, n, what); p += n; }
            else if (m[2] === 'h') { this.u16(p, n, what); p += 2 * n; }
            else { this.u32(p, n, what); p += 4 * n; }
        }
        return p - off;
    }
    records(off, count, layout, what) {
        let p = off;
        for (let i = 0; i < count; i++) p += this.record(p, layout, what);
        return p - off;
    }
    count(kind) { this.stats[kind] = (this.stats[kind] || 0) + 1; }
    // every byte claimed; unclaimed bytes must be zero alignment padding
    // (at most 15 bytes in a row, any length at the very end)
    finish() {
        const c = this.cov, s = this.src;
        let i = 0;
        while (i < c.length) {
            if (c[i]) { i++; continue; }
            let j = i;
            while (j < c.length && !c[j]) j++;
            for (let k = i; k < j; k++)
                if (s[k]) this.fail(`${j - i} bytes sin interpretar (no nulos) en el offset ${i}`);
            if (j - i > 15 && j !== c.length) this.fail(`${j - i} bytes sin interpretar en el offset ${i}`);
            i = j;
        }
        return this.out;
    }
}

const align4 = n => (n + 3) & ~3;

export function layoutSize(layout) {
    let n = 0;
    for (const token of layout.trim().split(/\s+/)) {
        const m = /^(\d*)([bhw])$/.exec(token);
        n += (m[1] ? Number(m[1]) : 1) * ({b: 1, h: 2, w: 4})[m[2]];
    }
    return n;
}

// ---------------------------------------------------------------- formats

function walkBlob(w, base, size, what) {
    if (size < 4) { w.bytes(base, size, what); return; }
    const t = w.tag(base);
    const fn = BLOB[t];
    if (!fn) w.fail(`${what}: formato desconocido '${t.replace(/[^\x20-\x7e]/g, '?')}'`);
    w.count(t);
    fn(w, base, size);
}

function dspk(w, base, size) {
    w.record(base, 'w h h w w', 'DSPK cabecera');
    const count = w.r32(base + 8), names = w.r32(base + 12);
    const entries = [];
    for (let i = 0; i < count; i++) {
        const e = base + 16 + i * 16;
        entries.push({off: w.r32(e + 8), size: w.r32(e + 12)});
    }
    w.u32(base + 16, count * 4, 'DSPK índice');
    let dataStart = base + size;
    for (const e of entries) if (e.size && e.off < dataStart) dataStart = e.off;
    if (base + names > dataStart) w.fail('DSPK: nombres después de los datos');
    w.bytes(base + names, dataStart - (base + names), 'DSPK nombres');
    const seen = new Set();
    for (const [i, e] of entries.entries()) {
        if (!e.size || seen.has(e.off)) continue;
        seen.add(e.off);
        w.check(e.off, e.size, 'DSPK entrada');
        const at = base + names + w.r32(base + 16 + i * 16 + 4);
        let end = at;
        while (end < dataStart && w.src[end]) end++;
        const name = w.src.toString('latin1', at, end);
        if (NODES_DAT.test(name) && !BLOB[w.tag(e.off)]) { w.count('nodes'); nodesDat(w, e.off, e.size); }
        else walkBlob(w, e.off, e.size, `DSPK entrada ${name}`);
    }
}

// data/paths/nodes<N>.dat (raw inside gta3.img; no magic, found by name).
// Header: 5 u32 counts (nodes, vehicle, ped, navi, links). Path node 28 bytes,
// navi node 14, link 2 x u16, 768-byte filler of empty links (u16 pairs),
// navi links u16, then link lengths, intersection flags and 192 more flag
// bytes (u8), then zero padding up to the IMG sector.
const NODES_DAT = /^nodes\d+\.dat$/i;
function nodesDat(w, base, size) {
    if (size < 20) w.fail('nodes.dat corto');
    const [total, veh, ped, navi, links] = [0, 4, 8, 12, 16].map(k => w.r32(base + k));
    const need = 20 + 28 * total + 14 * navi + 4 * links + 768 + 2 * links + 2 * links + 192;
    if (veh + ped !== total || need > size) w.fail('nodes.dat: cabecera inconsistente');
    w.u32(base, 5, 'nodes cabecera');
    let p = base + 20;
    p += w.records(p, total, 'w w 7h b b w', 'nodes nodo');
    p += w.records(p, navi, '4h b b w', 'nodes navi');
    w.u16(p, links * 2, 'nodes enlaces'); p += links * 4;
    w.u16(p, 384, 'nodes relleno'); p += 768;
    w.u16(p, links, 'nodes enlaces navi'); p += links * 2;
    w.bytes(p, links * 2 + 192, 'nodes longitudes/banderas'); p += links * 2 + 192;
    for (let q = p; q < base + size; q++) if (w.src[q]) w.fail('nodes.dat: datos tras el final');
    w.bytes(p, base + size - p, 'nodes relleno final');
}

function dtxd(w, base, size) {
    w.record(base, 'w h h', 'DTXD cabecera');
    const count = w.r16(base + 6);
    for (let i = 0; i < count; i++) {
        const e = base + 8 + i * 40;
        w.record(e, '32b w w', 'DTXD entrada');
        const off = w.r32(e + 32), len = w.r32(e + 36);
        if (off + len > size) w.fail('DTXD: textura fuera del diccionario');
        dtex(w, base + off, len);
        w.count('DTEX');
    }
}

function dtex(w, base, size) {
    if (w.tag(base) !== 'DTEX') w.fail('DTEX esperado');
    w.record(base, 'w h h b b h w', 'DTEX cabecera');
    const fmt = w.r8(base + 8), colors = w.r16(base + 10), texel = w.r32(base + 12);
    if (16 + align4(texel) + colors * 2 > size) w.fail('DTEX: datos más largos que la textura');
    if (fmt === 7) w.u16(base + 16, texel >> 1, 'DTEX texeles RGB15');
    else w.bytes(base + 16, texel, 'DTEX texeles');
    w.u16(base + 16 + align4(texel), colors, 'DTEX paleta');
}

function geometry(w, base, size) {
    w.record(base, 'h h w b b b b 3w', 'DMDL geometría');
    const nv = w.r16(base), nm = w.r16(base + 2), ni = w.r32(base + 4), vf = w.r8(base + 8);
    let p = base + 24;
    p += w.records(p, nm, '32b h b b w w', 'DMDL material');
    w.u16(p, nv * 3, 'DMDL posiciones'); p += align4(nv * 6);
    if (vf & 1) { w.u16(p, nv * 2, 'DMDL uv'); p += nv * 4; }
    if (vf & 2) { w.u32(p, nv, 'DMDL normales'); p += nv * 4; }
    if (vf & 4) { w.u16(p, nv, 'DMDL colores'); p += align4(nv * 2); }
    if (vf & 8) { w.bytes(p, nv, 'DMDL huesos'); p += align4(nv); }
    w.u16(p, ni, 'DMDL índices'); p += align4(ni * 2);
    if (p - base > size) w.fail('DMDL: geometría más larga que su bloque');
}

function dmdl(w, base, size) {
    w.record(base, 'w h h h h h h 4w', 'DMDL cabecera');
    const ver = w.r16(base + 4), flags = w.r16(base + 6);
    const frames = w.r16(base + 8), geoms = w.r16(base + 10), atoms = w.r16(base + 12), bones = w.r16(base + 14);
    if (ver !== 2) w.fail(`DMDL versión ${ver} no soportada`);
    let p = base + 32;
    p += w.records(p, frames, '24b h h 9h h 3w', 'DMDL frame');
    p += w.records(p, atoms, 'h h', 'DMDL atomic');
    if (flags & 1) {
        w.u32(p, bones * 12, 'DMDL invBone'); p += bones * 48;
        w.u16(p, bones * 2, 'DMDL nodos'); p += bones * 4;
        w.u32(p, bones * 12, 'DMDL bindLocal'); p += bones * 48;
        w.u32(p, bones * 3, 'DMDL bonePos'); p += bones * 12;
    }
    const offsets = [];
    for (let i = 0; i < geoms; i++) offsets.push(w.r32(p + i * 4));
    w.u32(p, geoms, 'DMDL offsets de geometría');
    const sorted = [...new Set(offsets)].sort((a, b) => a - b);
    for (let i = 0; i < sorted.length; i++) {
        const end = i + 1 < sorted.length ? sorted[i + 1] : size;
        geometry(w, base + sorted[i], end - sorted[i]);
    }
}

function dcol(w, base, size) {
    w.record(base, 'w h h', 'DCOL cabecera');
    const count = w.r16(base + 6);
    let p = base + 8;
    for (let i = 0; i < count; i++) {
        w.u32(p, 1, 'DCOL tamaño');
        const len = w.r32(p), start = p + 4;
        w.record(start, '24b h b b 10w h h h h', 'DCOL modelo');
        const ns = w.r16(start + 68), nb = w.r16(start + 70), nv = w.r16(start + 72), nf = w.r16(start + 74);
        let q = start + 76;
        q += w.records(q, ns, '4w 4b', 'DCOL esfera');
        q += w.records(q, nb, '6w 4b', 'DCOL caja');
        w.u16(q, nv * 3, 'DCOL vértices'); q += align4(nv * 6);
        q += w.records(q, nf, '3h 2b', 'DCOL cara');
        if (q - start !== len) w.fail(`DCOL: modelo ${i} mide ${q - start}, cabecera dice ${len}`);
        p = q;
    }
    if (p - base > size) w.fail('DCOL: más largo que su bloque');
}

function danm(w, base, size) {
    w.record(base, 'w h h 24b', 'DANM cabecera');
    const n = w.r16(base + 6);
    for (let i = 0; i < n; i++) {
        const d = base + 32 + i * 32;
        w.record(d, '24b w w', 'DANM directorio');
        const off = w.r32(d + 24), len = w.r32(d + 28);
        if (off + len > size) w.fail('DANM: clip fuera del archivo');
        let p = base + off;
        w.record(p, '24b h h', 'DANM clip');
        const seqs = w.r16(p + 24);
        p += 28;
        for (let s = 0; s < seqs; s++) {
            w.record(p, '24b h b b h h', 'DANM secuencia');
            const trans = w.r8(p + 26), frames = w.r16(p + 28);
            p += 32;
            const n16 = frames * (trans ? 8 : 5);
            w.u16(p, n16, 'DANM fotogramas');
            p += align4(n16 * 2);
        }
        if (p - (base + off) > len) w.fail('DANM: clip más largo que su registro');
    }
}

function dsnd(w, base, size) {
    w.record(base, 'w b b h w w h h w', 'DSND cabecera');
    const fmt = w.r8(base + 4), bytes = w.r32(base + 20);
    if (24 + bytes > size) w.fail('DSND: datos fuera del sonido');
    if (fmt === 1) w.u16(base + 24, bytes >> 1, 'DSND PCM16');
    else w.bytes(base + 24, bytes, fmt === 2 ? 'DSND ADPCM' : 'DSND PCM8');
    // ADPCM seek checkpoints after the padded data: bytes (read little-endian by the engine)
    const tail = base + 24 + align4(bytes), end = base + size;
    if (tail < end) w.bytes(tail, end - tail, 'DSND puntos de búsqueda');
}

function dsbk(w, base, size) {
    w.record(base, 'w h h', 'DSBK cabecera');
    const n = w.r16(base + 6);
    const offs = [];
    for (let i = 0; i < n; i++) offs.push(w.r32(base + 8 + i * 4));
    w.u32(base + 8, n, 'DSBK offsets');
    const sorted = [...new Set(offs)].sort((a, b) => a - b);
    for (let i = 0; i < sorted.length; i++) {
        const end = i + 1 < sorted.length ? sorted[i + 1] : size;
        const len = end - sorted[i];
        if (w.tag(base + sorted[i]) !== 'DSND') w.fail('DSBK: se esperaba DSND');
        dsnd(w, base + sorted[i], len);
        w.count('DSND');
    }
}

function dsfx(w, base, size) {
    w.record(base, 'w h h', 'DSFX cabecera');
    const n = w.r16(base + 6);
    for (let i = 0; i < n; i++) {
        const e = base + 8 + i * 12;
        w.record(e, 'w w h h', 'DSFX banco');
        const off = w.r32(e), len = w.r32(e + 4);
        if (!len) continue;
        if (off + len > size) w.fail('DSFX: banco fuera del archivo');
        dsbk(w, base + off, len);
        w.count('DSBK');
    }
}

function dsbl(w, base) {
    w.record(base, 'w h b b h h', 'DSBL cabecera');
    const paks = w.r8(base + 6), banks = w.r16(base + 8);
    w.bytes(base + 12, paks * 16, 'DSBL nombres');
    w.records(base + 12 + paks * 16, banks, 'b b h', 'DSBL banco');
}

function dsst(w, base, size) {
    w.record(base, 'w h h', 'DSST cabecera');
    const ver = w.r16(base + 4), n = w.r16(base + 6), unit = ver === 2 ? 20 : 12;
    for (let i = 0; i < n; i++) {
        const e = base + 8 + i * unit;
        const off = w.r32(e + 4), len = w.r32(e + 8);
        w.u32(e, unit / 4, 'DSST pista');
        if (off + len > size) w.fail('DSST: pista fuera del archivo');
        dsnd(w, base + off, len);
        w.count('DSND');
    }
}

function dvid(w, base, size) {
    // the engine compares the magic with memcmp(): it stays as text
    w.record(base, '4b h h h h 4b w w', 'DVID cabecera');
    const width = w.r16(base + 6), height = w.r16(base + 8), frames = w.r32(base + 16);
    w.u16(base + 24, 256, 'DVID paleta');
    let p = base + 536;
    const pixels = width * height;
    for (let i = 0; i < frames; i++) {
        w.u32(p, 1, 'DVID audio');
        const audio = w.r32(p);
        w.u16(p + 4, audio >> 1, 'DVID PCM16');
        p += 4 + audio;
        w.bytes(p, pixels, 'DVID imagen');
        p += pixels;
    }
    while (p < base + size) {
        w.u32(p, 1, 'DVID audio final');
        const audio = w.r32(p);
        p += 4;
        if (!audio) break;
        w.u16(p, audio >> 1, 'DVID PCM16 final');
        p += audio;
    }
}

function dwld(w, base, size) {
    w.record(base, 'w h h h h h h h h w 4w', 'DWLD cabecera');
    const gw = w.r16(base + 12), gh = w.r16(base + 14), nm = w.r16(base + 16), nt = w.r16(base + 18);
    const ni = w.r32(base + 20), models = w.r32(base + 24), sectors = w.r32(base + 28);
    const inst = w.r32(base + 32), col = w.r32(base + 36);
    let p = base + models;
    p += w.records(p, nm, '24b h h b b h w', 'DWLD modelo');
    w.records(p, nt, '24b h h', 'DWLD txd');
    w.records(base + sectors, gw * gh, 'w h h', 'DWLD sector');
    w.records(base + inst, ni, '3w 9h h h h h h', 'DWLD instancia');
    const seen = new Set();
    for (let i = 0; i < nm; i++) {
        const e = base + col + i * 12;
        const off = w.r32(e), len = w.r32(e + 4);
        w.record(e, 'w w h h', 'DWLD índice de colisión');
        if (!off || seen.has(off)) continue;
        seen.add(off);
        if (off + len > size) w.fail('DWLD: colisión fuera del archivo');
        const c = base + off;
        w.record(c, '6h 4h h h', 'DWLD colisión');
        const ns = w.r16(c + 12), nb = w.r16(c + 14), nn = w.r16(c + 16), nv = w.r16(c + 18), nf = w.r16(c + 20);
        let q = c + 24;
        q += w.records(q, ns, '4h 4b', 'DWLD esfera');
        q += w.records(q, nb, '6h 4b', 'DWLD caja');
        q += w.records(q, nn, '8h', 'DWLD nodo');
        q += w.records(q, nf, '3h 2b 4h', 'DWLD cara');
        w.u16(q, nv * 3, 'DWLD vértices');
        q += align4(nv * 6);
        if (q - c > len) w.fail(`DWLD: colisión ${i} mide ${q - c}, índice dice ${len}`);
        w.count('WorldCol');
    }
}

const VEH_INFO = '24b 24b 8b 16b h b b w 16b 2w 6w 3w 5w 4b 3w 7w 2w 3w 4b 4b w 15w 21w';

function dveh(w, base) {
    w.record(base, 'w h h h h w w w 36w w h h w w', 'DVEH cabecera');
    const nveh = w.r16(base + 6), ncol = w.r16(base + 8), nsurf = w.r16(base + 10);
    const vehOff = w.r32(base + 12), colOff = w.r32(base + 16), surfOff = w.r32(base + 20);
    const waterOff = w.r32(base + 168), nwater = w.r16(base + 172), ntracks = w.r16(base + 174);
    const trackOff = w.r32(base + 176), nnodes = w.r32(base + 180);
    if (layoutSize(VEH_INFO) !== 380) throw new Error('VehInfo layout != 380 bytes');
    w.records(base + vehOff, nveh, VEH_INFO, 'DVEH vehículo');
    w.bytes(base + colOff, ncol * 4, 'DVEH colores');
    w.bytes(base + surfOff, nsurf * 4, 'DVEH superficies');
    w.records(base + waterOff, nwater, '12h b b h', 'DVEH agua');
    let p = base + trackOff;
    p += w.records(p, ntracks, 'h h w', 'DVEH vía');
    w.records(p, nnodes, '4h', 'DVEH nodo de vía');
}

function maxEnd(w, at, n) {
    let m = 0;
    for (let i = 0; i < n; i++) m = Math.max(m, w.r16(at + i * 4) + w.r16(at + i * 4 + 2));
    return m;
}

function dped(w, base) {
    w.record(base, 'w h 5h 2w 2h 4h 10w 2w 2w 2w', 'DPED cabecera');
    const nm = w.r16(base + 6), ns = w.r16(base + 8), na = w.r16(base + 10), ng = w.r16(base + 12), nz = w.r16(base + 14);
    const nn = w.r32(base + 16), nl = w.r32(base + 20), gw = w.r16(base + 28), gh = w.r16(base + 30);
    const o = i => base + w.r32(base + 36 + i * 4);
    const nrn = w.r32(base + 76), nrl = w.r32(base + 80);
    const roadNode = base + w.r32(base + 84), roadLink = base + w.r32(base + 88);
    const carGroup = base + w.r32(base + 92), roadCell = base + w.r32(base + 96);
    w.records(o(0), nm, 'h 6b h h', 'DPED modelo');
    w.bytes(o(1), nm * 48, 'DPED nombres');
    w.bytes(o(2), ns * 12, 'DPED estadísticas');
    w.bytes(o(3), na * 160, 'DPED grupos de animación');
    const members = maxEnd(w, o(4), ng);
    w.records(o(4), ng, 'h h', 'DPED grupo');
    w.u16(o(4) + ng * 4, members, 'DPED miembros');
    w.bytes(o(5), 20 * 2 * 12 * 24, 'DPED popcycle');
    w.records(o(6), nz, '4h 16b', 'DPED zona');
    w.records(o(7), gw * gh, 'h h', 'DPED celda');
    w.records(o(8), nn, '4h w 4b', 'DPED nodo');
    w.u16(o(9), nl, 'DPED enlaces');
    w.records(roadNode, nrn, '4h w 4b', 'DPED nodo de carretera');
    w.u16(roadLink, nrl, 'DPED enlaces de carretera');
    const cars = maxEnd(w, carGroup, 29);
    w.records(carGroup, 29, 'h h', 'DPED grupo de coches');
    w.u16(carGroup + 29 * 4, cars, 'DPED coches');
    w.records(roadCell, gw * gh, 'h h', 'DPED celda de carretera');
}

function denx(w, base) {
    w.record(base, 'w h h', 'DENX cabecera');
    w.records(base + 8, w.r16(base + 6), '11w h h 8b 4b h h', 'DENX entrada');
}

function dpoi(w, base) {
    w.record(base, 'w h h', 'DPOI cabecera');
    w.records(base + 8, w.r16(base + 6), 'h h b b', 'DPOI punto');
}

function dsrt(w, base) {
    w.record(base, 'w 6h w w', 'DSRT cabecera');
    const n = w.r16(base + 6), tile = w.r16(base + 10), mip = w.r16(base + 12);
    const full = w.r32(base + 16), mips = w.r32(base + 20);
    w.bytes(base + 24, n, 'DSRT presentes');
    w.u16(base + full, n * tile * tile, 'DSRT teselas');
    w.u16(base + mips, n * mip * mip, 'DSRT mips');
}

// PC GXT (San Andreas): u16 version, u16 bits per char; TABL; per table TKEY + TDAT
function gxt(w, base, size) {
    w.u16(base, 2, 'GXT versión');
    const bits = w.r16(base + 2);
    if (w.tag(base + 4) !== 'TABL') w.fail('GXT sin TABL');
    w.bytes(base + 4, 4, 'GXT TABL');
    w.u32(base + 8, 1, 'GXT tamaño TABL');
    const tabl = w.r32(base + 8);
    if (tabl % 12) w.fail('GXT: TABL mal formado');
    const tables = [];
    for (let i = 0; i < tabl / 12; i++) {
        const e = base + 12 + i * 12;
        w.record(e, '8b w', 'GXT tabla');
        tables.push(w.r32(e + 8));
    }
    tables.forEach((off, i) => {
        let p = base + off + (i ? 8 : 0);   // tables after MAIN start with their 8-byte name
        if (i) w.bytes(base + off, 8, 'GXT nombre de tabla');
        for (let k = 0; k < 2; k++) {
            const t = w.tag(p);
            w.bytes(p, 4, 'GXT etiqueta');
            w.u32(p + 4, 1, 'GXT tamaño');
            const len = w.r32(p + 4);
            if (t === 'TKEY') w.u32(p + 8, len >> 2, 'GXT claves');
            else if (t === 'TDAT') {
                if (bits === 16) w.u16(p + 8, len >> 1, 'GXT texto');
                else w.bytes(p + 8, len, 'GXT texto');
            } else w.fail(`GXT: bloque '${t}' inesperado`);
            p += 8 + len;
        }
    });
    if (size < 12) w.fail('GXT corto');
}

// Binary IPL ("bnry"): the streamed instance placements inside gta_int.img /
// gta3.img. Header (magic + section counts and offsets) and records (inst:
// 7 floats + 3 ints; cars: 4 floats + 8 ints) are all 32-bit fields.
function bnry(w, base, size) {
    if (size < 32 || (size - 4) % 4) w.fail('IPL binario: tamaño inválido');
    const n = w.r32(base + 4), start = w.r32(base + 28);
    if (start > size || n > (size - start) / 40) w.fail('IPL binario: cabecera inconsistente');
    w.bytes(base, 4, 'IPL binario magia');
    w.u32(base + 4, (size - 4) / 4, 'IPL binario campos');
}

const BLOB = {
    DSPK: dspk, DTXD: dtxd, DTEX: dtex, DMDL: dmdl, DCOL: dcol, DANM: danm, DSND: dsnd, DSFX: dsfx,
    DSBK: dsbk, DSBL: dsbl, DSST: dsst, DVID: dvid, DWLD: dwld, DVEH: dveh, DPED: dped, DENX: denx,
    DPOI: dpoi, DSRT: dsrt, bnry,
};

// Files the engine reads as text or as byte streams: copied unchanged.
const TEXT_EXT = new Set(['.dat', '.ide', '.ipl', '.cut', '.zon', '.txt', '.cfg', '.scm', '.ini', '.json', '.md',
                          '.csv', '.fxt', '.ped', '.grp', '.fxp']);
// Folders the DS build copies verbatim from the PC game (resources.toml
// [data], [audio_config]): the engine reads them as text or byte tables.
const COPY_DIRS = ['data/', 'audio/config/'];

// Converts one file. Returns {data, kind, stats} or throws FormatError.
export function convertBuffer(src, name) {
    const ext = extname(name).toLowerCase();
    const w = new Walk(src, name);
    if (ext === '.gxt') {
        gxt(w, 0, src.length);
        w.count('GXT');
        return {data: w.finish(), kind: 'GXT', stats: w.stats};
    }
    const t = src.length >= 4 ? src.toString('latin1', 0, 4) : '';
    if (BLOB[t]) {
        w.count(t);
        BLOB[t](w, 0, src.length);
        return {data: w.finish(), kind: t, stats: w.stats};
    }
    const lower = name.toLowerCase();
    if (TEXT_EXT.has(ext) || COPY_DIRS.some(d => lower.startsWith(d)))
        return {data: src, kind: 'texto', stats: {}};
    throw new FormatError(`${name}: formato binario desconocido ('${t.replace(/[^\x20-\x7e]/g, '?')}')`);
}

async function* files(dir) {
    for (const e of await readdir(dir, {withFileTypes: true})) {
        const p = join(dir, e.name);
        if (e.isDirectory()) yield* files(p);
        else if (e.isFile()) yield p;
    }
}

// Converts a whole DS asset tree. Unknown binary files fail the run unless
// listed in `allowCopy`; nothing is written for a file that fails.
export async function convertTree(input, output, {log = console.log, allowUnknown = false} = {}) {
    input = resolve(input);
    output = resolve(output);
    const totals = {};
    let count = 0, bytes = 0, copied = 0;
    const errors = [];
    for await (const file of files(input)) {
        const rel = relative(input, file).split('\\').join('/');
        if (rel === MARKER || rel.startsWith('.')) continue;
        const dest = join(output, rel);
        await mkdir(dirname(dest), {recursive: true});
        const src = await readFile(file);
        try {
            const r = convertBuffer(src, rel);
            if (r.kind === 'texto') {
                await copyFile(file, dest);
                copied++;
            } else {
                await writeFile(dest, r.data);
                for (const [k, v] of Object.entries(r.stats)) totals[k] = (totals[k] || 0) + v;
            }
            count++;
            bytes += src.length;
            if (count % 50 === 0) log(`  ${count} archivos...`);
        } catch (e) {
            if (!(e instanceof FormatError)) throw e;
            if (allowUnknown && /desconocido/.test(e.message)) {
                await copyFile(file, dest);
                copied++;
                log(`  AVISO (copiado sin cambios): ${e.message}`);
            } else errors.push(e.message);
        }
    }
    if (errors.length) {
        for (const m of errors) log(`  ERROR: ${m}`);
        throw new Error(`${errors.length} archivo(s) no se pudieron convertir a Wii U`);
    }
    const summary = Object.entries(totals).sort().map(([k, v]) => `${k}=${v}`).join(' ');
    await writeFile(join(output, MARKER),
        `gtasads-wiiu-assets ${FORMAT_VERSION}\n` +
        `archivos ${count} (texto copiado ${copied})\n` +
        `bloques ${summary}\n` +
        `bytes ${bytes}\n`);
    log(`Wii U: ${count} archivos (${(bytes / 1048576).toFixed(1)} MiB), ${copied} de texto; ${summary}`);
    return {count, bytes, totals};
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
    const [input, output, ...rest] = process.argv.slice(2);
    if (!input || !output) {
        console.error('Uso: node tools/wiiu/wiiu_assets.mjs <carpeta DS> <carpeta Wii U> [--allow-unknown]');
        process.exit(1);
    }
    try {
        if (!(await stat(input)).isDirectory()) throw new Error(`${input} no es una carpeta`);
        await convertTree(input, output, {allowUnknown: rest.includes('--allow-unknown')});
    } catch (e) {
        console.error(e.message);
        process.exitCode = 1;
    }
}
