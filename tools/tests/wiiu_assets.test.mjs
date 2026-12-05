// Wii U asset conversion (tools/wiiu/wiiu_assets.mjs).
//
// DS files are produced by the real DS writers (the native CLIs of
// tools/portable, built with `make -f tools/portable/Makefile native`) from
// synthetic sources, or built here byte by byte from ds_formats.h. Each test
// converts them and reads the fields back big-endian, independently of the
// converter, comparing with the little-endian original.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {existsSync, readFileSync as require_} from 'node:fs';
import {mkdtemp, readFile, writeFile, mkdir} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import test from 'node:test';
import {convertBuffer, convertTree, MARKER} from '../wiiu/wiiu_assets.mjs';

const root = resolve(import.meta.dirname, '../..');
const cli = name => join(root, 'build', name);
const haveCli = ['dmdl_cli', 'ifp_cli', 'dspk_cli', 'audio_cli', 'dvid_cli', 'enex_cli'].every(n => existsSync(cli(n)));

function run(name, args) {
    const r = spawnSync(cli(name), args, {encoding: 'utf8'});
    assert.equal(r.status, 0, `${name} ${args.join(' ')}: ${r.stderr}${r.stdout}`);
}

// ---- synthetic sources (RenderWare DFF / ANPK IFP), as in the other tests
function rwChunk(type, data) {
    const h = Buffer.alloc(12);
    h.writeUInt32LE(type);
    h.writeUInt32LE(data.length, 4);
    h.writeUInt32LE(0x1803ffff, 8);
    return Buffer.concat([h, data]);
}

function dff(vertices) {
    const identity = [1, 0, 0, 0, 1, 0, 0, 0, 1];
    const frames = [{parent: -1, pos: [0, 0, 0]}, {parent: 0, pos: [3, 0, 0]}];
    const records = Buffer.alloc(4 + frames.length * 56);
    records.writeUInt32LE(frames.length);
    frames.forEach((f, i) => {
        [...identity, ...f.pos].forEach((v, j) => records.writeFloatLE(v, 4 + i * 56 + j * 4));
        records.writeInt32LE(f.parent, 4 + i * 56 + 48);
    });
    const ext = frames.map((f, i) => rwChunk(3, rwChunk(0x253f2fe, Buffer.from(`node${i}\0`))));
    const frameList = rwChunk(0xe, Buffer.concat([rwChunk(1, records), ...ext]));
    const tris = vertices.length / 3;
    const geometry = Buffer.alloc(16 + tris * 8 + 24 + vertices.length * 12);
    geometry.writeUInt32LE(tris, 4);
    geometry.writeUInt32LE(vertices.length, 8);
    geometry.writeUInt32LE(1, 12);
    for (let t = 0; t < tris; t++)
        [t * 3 + 1, t * 3, 0, t * 3 + 2].forEach((v, i) => geometry.writeUInt16LE(v, 16 + t * 8 + i * 2));
    const start = 16 + tris * 8;
    [0, 0, 0, 10].forEach((v, i) => geometry.writeFloatLE(v, start + i * 4));
    geometry.writeUInt32LE(1, start + 16);
    vertices.flat().forEach((v, i) => geometry.writeFloatLE(v, start + 24 + i * 4));
    const material = rwChunk(7, rwChunk(1, Buffer.concat([Buffer.from([0, 255, 255, 255, 255]), Buffer.alloc(19)])));
    const materials = rwChunk(8, Buffer.concat([rwChunk(1, Buffer.from([1, 0, 0, 0, 255, 255, 255, 255])), material]));
    const geoms = rwChunk(0x1a, Buffer.concat([
        rwChunk(1, Buffer.from([1, 0, 0, 0])), rwChunk(0x0f, Buffer.concat([rwChunk(1, geometry), materials]))]));
    const atomic = Buffer.alloc(8);
    atomic.writeUInt32LE(1);
    return rwChunk(0x10, Buffer.concat([frameList, geoms, rwChunk(0x14, rwChunk(1, atomic))]));
}

function ifpChunk(tag, body) {
    const h = Buffer.alloc(8);
    h.write(tag);
    h.writeUInt32LE(body.length, 4);
    return Buffer.concat([h, body, Buffer.alloc(-body.length & 3)]);
}

function ifp() {
    const frame = (x, t) => {
        const b = Buffer.alloc(32);
        [0, 0.6, 0, 0.8, x, 2, -3, t].forEach((v, i) => b.writeFloatLE(v, i * 4));
        return b;
    };
    const anim = Buffer.alloc(44);
    anim.write('Root');
    anim.writeUInt32LE(3, 28);
    anim.writeInt32LE(0, 40);
    const info = Buffer.alloc(8);
    info.writeUInt32LE(1);
    return ifpChunk('ANPK', Buffer.concat([
        ifpChunk('INFO', Buffer.concat([Buffer.from([1, 0, 0, 0]), Buffer.from('ped\0')])),
        ifpChunk('NAME', Buffer.from('walk_civi\0')),
        ifpChunk('DGAN', Buffer.concat([ifpChunk('INFO', info),
            ifpChunk('CPAN', Buffer.concat([ifpChunk('ANIM', anim),
                ifpChunk('KRT0', Buffer.concat([frame(1, 0), frame(2, 0.5), frame(3, 1)]))]))]))
    ]));
}

const be16 = (b, o) => b.readUInt16BE(o), le16 = (b, o) => b.readUInt16LE(o);
const be32 = (b, o) => b.readUInt32BE(o), le32 = (b, o) => b.readUInt32LE(o);

// Every 16/32-bit value of a span, read in both orders, must match.
function sameValues(ds, wu, off, n, size) {
    for (let i = 0; i < n; i++) {
        const p = off + i * size;
        if (size === 2) assert.equal(be16(wu, p), le16(ds, p), `u16 @${p}`);
        else assert.equal(be32(wu, p), le32(ds, p), `u32 @${p}`);
    }
}

test('DMDL from the real writer: header, frames, geometry arrays swapped', {skip: !haveCli}, async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-dmdl-'));
    const verts = [[0, 0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 1], [1, 1, 0], [1, 0, 1]];
    await writeFile(join(dir, 'a.dff'), dff(verts));
    run('dmdl_cli', [join(dir, 'a.dff'), join(dir, 'a.dmdl')]);
    const ds = await readFile(join(dir, 'a.dmdl'));
    const {data: wu, kind} = convertBuffer(ds, 'a.dff');
    assert.equal(kind, 'DMDL');
    assert.equal(wu.length, ds.length);
    assert.equal(be32(wu, 0), le32(ds, 0));                  // magic as a native u32
    sameValues(ds, wu, 4, 6, 2);                             // version, flags, counts
    sameValues(ds, wu, 16, 4, 4);                            // sphere
    const frames = le16(ds, 8), atomics = le16(ds, 12), geoms = le16(ds, 10);
    let p = 32;
    for (let f = 0; f < frames; f++, p += 60) {
        assert.deepEqual(wu.subarray(p, p + 24), ds.subarray(p, p + 24));   // name: bytes
        sameValues(ds, wu, p + 24, 12, 2);
        sameValues(ds, wu, p + 48, 3, 4);
    }
    p += atomics * 4;
    const g = le32(ds, p);
    assert.equal(be32(wu, p), g);
    assert.equal(geoms, 1);
    const nv = le16(ds, g), ni = le32(ds, g + 4), nm = le16(ds, g + 2), vf = ds[g + 8];
    assert.equal(be16(wu, g), nv);
    let q = g + 24 + nm * 44;
    sameValues(ds, wu, q, nv * 3, 2);                         // positions
    q += (nv * 6 + 3) & ~3;
    if (vf & 1) { sameValues(ds, wu, q, nv * 2, 2); q += nv * 4; }
    if (vf & 2) { sameValues(ds, wu, q, nv, 4); q += nv * 4; }
    if (vf & 4) { sameValues(ds, wu, q, nv, 2); q += (nv * 2 + 3) & ~3; }
    if (vf & 8) q += (nv + 3) & ~3;
    sameValues(ds, wu, q, ni, 2);                             // indices
    assert.ok(ni >= 6);
});

test('DANM from the real writer: directory, sequences and key frames', {skip: !haveCli}, async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-danm-'));
    await writeFile(join(dir, 'ped.ifp'), ifp());
    run('ifp_cli', [join(dir, 'ped.ifp'), join(dir, 'ped.danm'), '1']);
    const ds = await readFile(join(dir, 'ped.danm'));
    const {data: wu, kind} = convertBuffer(ds, 'anim/ped.ifp');
    assert.equal(kind, 'DANM');
    assert.deepEqual(wu.subarray(8, 32), ds.subarray(8, 32));   // block name
    const off = le32(ds, 32 + 24);
    assert.equal(be32(wu, 32 + 24), off);
    const seq = off + 28, frames = le16(ds, seq + 28), trans = ds[seq + 26];
    assert.equal(be16(wu, seq + 28), frames);
    sameValues(ds, wu, seq + 32, frames * (trans ? 8 : 5), 2);
});

test('DSND PCM16 samples swapped, ADPCM blocks kept as bytes', {skip: !haveCli}, async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-dsnd-'));
    const pcm = Buffer.alloc(2000);
    for (let i = 0; i < 1000; i++) pcm.writeInt16LE(Math.round(Math.sin(i / 7) * 12000), i * 2);
    await writeFile(join(dir, 'in.pcm'), pcm);
    run('audio_cli', ['sound', join(dir, 'in.pcm'), join(dir, 'a.dsnd'), '22050', '22050', 'pcm16']);
    run('audio_cli', ['sound', join(dir, 'in.pcm'), join(dir, 'b.dsnd'), '22050', '22050', 'adpcm']);
    const a = await readFile(join(dir, 'a.dsnd'));
    const b = await readFile(join(dir, 'b.dsnd'));
    const wa = convertBuffer(a, 'a.dsnd').data, wb = convertBuffer(b, 'b.dsnd').data;
    assert.equal(a[4], 1);
    sameValues(a, wa, 24, le32(a, 20) / 2, 2);
    assert.equal(b[4], 2);
    assert.deepEqual(wb.subarray(24), b.subarray(24));         // ADPCM: untouched
    sameValues(b, wb, 8, 2, 4);
});

test('DVID: palette and audio swapped, magic and pixels kept', {skip: !haveCli}, async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-dvid-'));
    const pal = Buffer.alloc(768);
    for (let i = 0; i < 768; i++) pal[i] = (i * 7) & 255;
    const frames = Buffer.alloc(256 * 256 * 2);
    for (let i = 0; i < frames.length; i++) frames[i] = i & 255;
    const audio = Buffer.alloc(22050 * 2);
    for (let i = 0; i < 22050; i++) audio.writeInt16LE((i * 13) % 30000 - 15000, i * 2);
    await writeFile(join(dir, 'p.rgb'), pal);
    await writeFile(join(dir, 'f.pal'), frames);
    await writeFile(join(dir, 'a.pcm'), audio);
    run('dvid_cli', [join(dir, 'p.rgb'), join(dir, 'f.pal'), join(dir, 'a.pcm'), join(dir, 'v.dvid'), '10', '22050']);
    const ds = await readFile(join(dir, 'v.dvid'));
    const wu = convertBuffer(ds, 'movies/logo.dvid').data;
    assert.equal(wu.toString('latin1', 0, 4), 'DVID');
    sameValues(ds, wu, 24, 256, 2);
    const chunk = le32(ds, 536);
    assert.equal(be32(wu, 536), chunk);
    sameValues(ds, wu, 540, chunk / 2, 2);
    assert.deepEqual(wu.subarray(540 + chunk, 540 + chunk + 65536), ds.subarray(540 + chunk, 540 + chunk + 65536));
});

function dtxdSample() {
    // two textures: PAL16 4x? (8x8) with 16 colours, and direct RGB15 8x8
    const pal16 = Buffer.alloc(16 + 32 + 32);
    pal16.write('DTEX');
    pal16.writeUInt16LE(8, 4); pal16.writeUInt16LE(8, 6);
    pal16[8] = 3; pal16[9] = 1; pal16.writeUInt16LE(16, 10); pal16.writeUInt32LE(32, 12);
    for (let i = 0; i < 32; i++) pal16[16 + i] = i * 5;
    for (let i = 0; i < 16; i++) pal16.writeUInt16LE(0x1234 + i * 0x101, 48 + i * 2);
    const direct = Buffer.alloc(16 + 128);
    direct.write('DTEX');
    direct.writeUInt16LE(8, 4); direct.writeUInt16LE(8, 6);
    direct[8] = 7; direct.writeUInt32LE(128, 12);
    for (let i = 0; i < 64; i++) direct.writeUInt16LE(0x8000 | (i * 517) & 0x7fff, 16 + i * 2);
    const head = Buffer.alloc(8 + 2 * 40);
    head.write('DTXD');
    head.writeUInt16LE(1, 4); head.writeUInt16LE(2, 6);
    head.write('grass', 8); head.writeUInt32LE(88, 40); head.writeUInt32LE(pal16.length, 44);
    head.write('sign', 48); head.writeUInt32LE(88 + pal16.length, 80); head.writeUInt32LE(direct.length, 84);
    return Buffer.concat([head, pal16, direct]);
}

test('DTXD/DTEX: palette and direct-colour texels swapped, PAL texels kept', () => {
    const ds = dtxdSample();
    const wu = convertBuffer(ds, 'models/hud.txd').data;
    assert.deepEqual(wu.subarray(8, 40), ds.subarray(8, 40));
    sameValues(ds, wu, 40, 2, 4);
    assert.deepEqual(wu.subarray(88 + 16, 88 + 48), ds.subarray(88 + 16, 88 + 48));   // PAL16 texels
    sameValues(ds, wu, 88 + 48, 16, 2);                                                // palette
    sameValues(ds, wu, 168 + 16, 64, 2);                                               // RGB15 texels
});

test('binary IPL (bnry) inside a DSPK: magic kept, every 32-bit field swapped', {skip: !haveCli}, async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-bnry-'));
    const ipl = bnrySample();
    await writeFile(join(dir, 'd.ipl'), ipl);
    run('dspk_cli', [join(dir, 'p.dspk'), 'd_stream0.ipl', join(dir, 'd.ipl')]);
    const ds = await readFile(join(dir, 'p.dspk'));
    const r = convertBuffer(ds, 'models/gta_int.dspk');
    assert.deepEqual(r.stats, {DSPK: 1, bnry: 1});
    const off = le32(ds, 16 + 8);
    assert.equal(r.data.toString('latin1', off, off + 4), 'bnry');
    sameValues(ds, r.data, off + 4, (ipl.length - 4) / 4, 4);
    assert.equal(r.data.readFloatBE(off + 76), 1.5);
    assert.equal(r.data.readInt32BE(off + 76 + 36), -1);
});

function bnrySample() {
    // GTA SA binary IPL: 'bnry', 6 section counts, 12 offset words, then inst records.
    const b = Buffer.alloc(76 + 2 * 40);
    b.write('bnry', 0); b.writeUInt32LE(2, 4); b.writeUInt32LE(76, 28);
    for (let i = 0; i < 2; i++) {
        const p = 76 + i * 40;
        [1.5, -2.25, 30, 0, 0, 0.7071, 0.7071].forEach((v, j) => b.writeFloatLE(v + i, p + j * 4));
        b.writeInt32LE(1234 + i, p + 28); b.writeInt32LE(0, p + 32); b.writeInt32LE(-1, p + 36);
    }
    return b;
}

test('paths nodes<N>.dat inside a DSPK (no magic, found by name)', {skip: !haveCli}, async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-nodes-'));
    const src = nodesSample();
    await writeFile(join(dir, 'n.dat'), src);
    run('dspk_cli', [join(dir, 'p.dspk'), 'nodes12.dat', join(dir, 'n.dat')]);
    const ds = await readFile(join(dir, 'p.dspk'));
    const r = convertBuffer(ds, 'models/gta3.dspk');
    assert.deepEqual(r.stats, {DSPK: 1, nodes: 1});
    const o = le32(ds, 16 + 8), d = r.data;
    assert.equal(d.readUInt32BE(o + 16), 2);                      // links
    assert.equal(d.readInt16BE(o + 20 + 8), -1200);              // node x
    assert.equal(d.readUInt32BE(o + 20 + 24), 0x00011201);       // node flags
    assert.equal(d[o + 20 + 22], 3);                             // width stays a byte
    const navi = o + 20 + 56;
    assert.equal(d.readUInt32BE(navi + 10), 0x123);              // unaligned navi flags
    assert.equal(d.readUInt16BE(navi + 14 + 6), 0);              // second link node
    // a nodes file with a corrupt header is rejected, not copied
    const bad = Buffer.from(src); bad.writeUInt32LE(99, 0);
    await writeFile(join(dir, 'b.dat'), bad);
    run('dspk_cli', [join(dir, 'q.dspk'), 'nodes3.dat', join(dir, 'b.dat')]);
    assert.throws(() => convertBuffer(require_(join(dir, 'q.dspk')), 'models/gta3.dspk'), /nodes/);
});

function nodesSample() {
    // data/paths/nodes<N>.dat: 2 vehicle nodes, 1 navi node, 2 links, filler, flags, sector padding.
    const total = 2, navi = 1, links = 2;
    const size = 20 + 28 * total + 14 * navi + 4 * links + 768 + 2 * links + 2 * links + 192;
    const b = Buffer.alloc(2048);
    [total, total, 0, navi, links].forEach((v, i) => b.writeUInt32LE(v, i * 4));
    let p = 20;
    for (let i = 0; i < total; i++, p += 28) {
        b.writeInt16LE(-1200 + i, p + 8); b.writeInt16LE(800, p + 10); b.writeInt16LE(96, p + 12);
        b.writeUInt16LE(0x7FFE, p + 14); b.writeUInt16LE(i, p + 16); b.writeUInt16LE(10, p + 18);
        b.writeUInt16LE(i, p + 20); b[p + 22] = 3; b[p + 23] = 1; b.writeUInt32LE(0x00011201 + i, p + 24);
    }
    b.writeInt16LE(-1199, p); b.writeInt16LE(801, p + 2); b.writeUInt16LE(10, p + 4); b.writeUInt16LE(0, p + 6);
    b[p + 8] = 100; b[p + 9] = 0xA0; b.writeUInt32LE(0x00000123, p + 10); p += 14;
    for (let i = 0; i < links; i++, p += 4) { b.writeUInt16LE(10, p); b.writeUInt16LE(1 - i, p + 2); }
    for (let i = 0; i < 192; i++, p += 4) { b.writeUInt16LE(0xFFFF, p); b.writeUInt16LE(0, p + 2); }
    for (let i = 0; i < links; i++, p += 2) b.writeUInt16LE(0x2801 + i, p);
    for (let i = 0; i < links; i++) b[p++] = 5 + i;
    for (let i = 0; i < links; i++) b[p++] = i;
    b[p + 7] = 3;
    if (p + 192 !== size) throw new Error('nodesSample layout');
    return b;
}

test('DSPK from the real writer: index swapped, every payload converted', {skip: !haveCli}, async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-dspk-'));
    await writeFile(join(dir, 'a.dff'), dff([[0, 0, 0], [1, 0, 0], [0, 1, 0]]));
    run('dmdl_cli', [join(dir, 'a.dff'), join(dir, 'a.dmdl')]);
    await writeFile(join(dir, 'b.ifp'), ifp());
    run('ifp_cli', [join(dir, 'b.ifp'), join(dir, 'b.danm'), '1']);
    await writeFile(join(dir, 'c.dtxd'), dtxdSample());
    run('dspk_cli', [join(dir, 'p.dspk'), 'a.dff', join(dir, 'a.dmdl'), 'b.ifp', join(dir, 'b.danm'),
        'c.txd', join(dir, 'c.dtxd')]);
    const ds = await readFile(join(dir, 'p.dspk'));
    const r = convertBuffer(ds, 'models/gta3.dspk');
    assert.equal(r.kind, 'DSPK');
    assert.deepEqual(r.stats, {DSPK: 1, DMDL: 1, DANM: 1, DTXD: 1, DTEX: 2});
    const count = le32(ds, 8);
    sameValues(ds, r.data, 0, 1, 4);
    sameValues(ds, r.data, 16, count * 4, 4);
});

test('DENX from the real writer (floats swapped, names kept)', {skip: !haveCli}, async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-denx-'));
    await writeFile(join(dir, 'a.ipl'),
        'enex\n2522.0, -1679.2, 15.0, 0.0, 1.5, 1.5, 0, 2523.0, -1680.0, 1001.0, 180.0, 3, 4, "CJ_HOUS", 0, 2, 0, 24\nend\n');
    run('enex_cli', [join(dir, 'e.denx'), join(dir, 'a.ipl')]);
    const ds = await readFile(join(dir, 'e.denx'));
    const wu = convertBuffer(ds, 'data/entry_exits.denx').data;
    const n = le16(ds, 6);
    assert.ok(n >= 1);
    for (let i = 0; i < n; i++) {
        const e = 8 + i * 64;
        for (let k = 0; k < 11; k++) assert.equal(wu.readFloatBE(e + k * 4), ds.readFloatLE(e + k * 4));
        assert.deepEqual(wu.subarray(e + 48, e + 60), ds.subarray(e + 48, e + 60));
    }
});

test('GXT (PC): table sizes and keys swapped, 8-bit text kept', () => {
    const tkey = Buffer.alloc(16);
    tkey.writeUInt32LE(0, 0); tkey.writeUInt32LE(0xdeadbeef, 4);
    tkey.writeUInt32LE(3, 8); tkey.writeUInt32LE(0x12345678, 12);
    const tdat = Buffer.from('Hi\0Yo\0\0\0');
    const tabl = Buffer.alloc(12);
    tabl.write('MAIN'); tabl.writeUInt32LE(24, 8);
    const sec = (tag, body) => { const h = Buffer.alloc(8); h.write(tag); h.writeUInt32LE(body.length, 4); return Buffer.concat([h, body]); };
    const head = Buffer.from([4, 0, 8, 0]);
    const ds = Buffer.concat([head, sec('TABL', tabl), sec('TKEY', tkey), sec('TDAT', tdat)]);
    const wu = convertBuffer(ds, 'text/american.gxt').data;
    assert.equal(be16(wu, 0), 4);
    assert.equal(wu.toString('latin1', 4, 8), 'TABL');
    assert.equal(be32(wu, 8), 12);
    assert.equal(be32(wu, 20), 24);
    assert.equal(be32(wu, 28), 16);
    assert.equal(be32(wu, 36), 0xdeadbeef);
    assert.deepEqual(wu.subarray(56), tdat);
});

test('unclaimed non-zero bytes and out-of-range offsets are rejected', () => {
    const bad = Buffer.concat([dtxdSample(), Buffer.from([1, 2, 3, 4, 5])]);
    assert.throws(() => convertBuffer(bad, 'x.txd'), /sin interpretar/);
    const broken = dtxdSample();
    broken.writeUInt32LE(9999, 40);
    assert.throws(() => convertBuffer(broken, 'x.txd'), /fuera/);
    assert.throws(() => convertBuffer(Buffer.from('ZZZZ1234'), 'x.bin'), /desconocido/);
});

test('convertTree writes the version marker and copies text files', async () => {
    const dir = await mkdtemp(join(tmpdir(), 'wiiu-tree-'));
    await mkdir(join(dir, 'in/models'), {recursive: true});
    await mkdir(join(dir, 'in/data'), {recursive: true});
    await writeFile(join(dir, 'in/models/hud.txd'), dtxdSample());
    await writeFile(join(dir, 'in/data/timecyc.dat'), 'text\n');
    await convertTree(join(dir, 'in'), join(dir, 'out'), {log: () => {}});
    const marker = await readFile(join(dir, 'out', MARKER), 'utf8');
    assert.match(marker, /^gtasads-wiiu-assets 1\n/);
    assert.equal(await readFile(join(dir, 'out/data/timecyc.dat'), 'utf8'), 'text\n');
    const txd = await readFile(join(dir, 'out/models/hud.txd'));
    assert.equal(be32(txd, 0), 0x44585444);   // 'DTXD' as the engine's native DS_FOURCC value
});
