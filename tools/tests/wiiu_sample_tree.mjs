// Writes a small DS asset tree with the real DS writers (native CLIs) for
// the cross-check of the two Wii U converters (CI, workflow wiiu.yml):
//   node tools/tests/wiiu_sample_tree.mjs OUT_DIR SCRATCH_DIR
import {spawnSync} from 'node:child_process';
import {mkdirSync, writeFileSync, readFileSync} from 'node:fs';
import {join} from 'node:path';
const root=new URL('../..', import.meta.url).pathname;
const cli=n=>join(root,'build',n);
function run(n,a){const r=spawnSync(cli(n),a,{encoding:'utf8'}); if(r.status) throw new Error(n+r.stderr+r.stdout);}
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

const D=process.argv[2], T=process.argv[3];
for (const d of [D, T, D+'/models', D+'/anim', D+'/audio/sfx', D+'/movies', D+'/data', D+'/text']) mkdirSync(d,{recursive:true});
writeFileSync(T+'/a.dff', dff([[0,0,0],[1,0,0],[0,1,0],[0,0,1],[1,1,0],[1,0,1]]));
run('dmdl_cli',[T+'/a.dff',T+'/a.dmdl']);
writeFileSync(T+'/p.ifp', ifp()); run('ifp_cli',[T+'/p.ifp', D+'/anim/ped.ifp','1']);
writeFileSync(T+'/c.dtxd', dtxdSample()); writeFileSync(D+'/models/hud.txd', dtxdSample());
writeFileSync(T+'/d.ipl', bnrySample()); writeFileSync(T+'/n.dat', nodesSample());
run('dspk_cli',[D+'/models/gta3.dspk','a.dff',T+'/a.dmdl','b.ifp',D+'/anim/ped.ifp','c.txd',T+'/c.dtxd','d_stream0.ipl',T+'/d.ipl','nodes12.dat',T+'/n.dat']);
const pcm=Buffer.alloc(4000); for(let i=0;i<2000;i++) pcm.writeInt16LE(Math.round(Math.sin(i/5)*9000),i*2);
writeFileSync(T+'/in.pcm',pcm);
run('audio_cli',['sound',T+'/in.pcm',D+'/audio/sfx/a.dsnd','22050','22050','pcm16']);
run('audio_cli',['sound',T+'/in.pcm',D+'/audio/sfx/b.dsnd','22050','22050','adpcm']);
const pal=Buffer.alloc(768,7), fr=Buffer.alloc(256*256*3,9), au=Buffer.alloc(22050*2); for(let i=0;i<22050;i++) au.writeInt16LE(i%20000-10000,i*2);
writeFileSync(T+'/p.rgb',pal); writeFileSync(T+'/f.pal',fr); writeFileSync(T+'/a.pcm',au);
run('dvid_cli',[T+'/p.rgb',T+'/f.pal',T+'/a.pcm',D+'/movies/logo.dvid','10','22050']);
writeFileSync(T+'/x.ipl','enex\n2522.0, -1679.2, 15.0, 0.0, 1.5, 1.5, 0, 2523.0, -1680.0, 1001.0, 180.0, 3, 4, "CJ_HOUS", 0, 2, 0, 24\nend\n');
run('enex_cli',[D+'/data/entry_exits.denx',T+'/x.ipl']);
writeFileSync(D+'/data/timecyc.dat','hola\n');
