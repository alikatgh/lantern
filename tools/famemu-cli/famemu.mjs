#!/usr/bin/env node
/**
 * famemu — Open-Source Developer CLI & Headless WASM Verifier (Wick 0.7 + Lantern 1.2)
 * Zero external npm dependencies (Node.js 20+ built-ins only).
 *
 * Commands:
 *   famemu init <dir> [--template 3ds-zelda|minimal] [--title "..."] [--author "..."]
 *   famemu check [dir] [--frames 120] [--wasm <path>] [--json]
 *   famemu pack [dir] [-o dist/game.lant]
 *   famemu plan [dir] [--json]
 *   famemu publish [dir] --approve <digest> [--store https://play.famemu.aulenor.com] [--summary "..."] [--controls "..."] [--supporter-url "..."] [--jam micro-jam-1]
 *   famemu spec
 */
import fs from 'node:fs';
import os from 'node:os';
import { createHash } from 'node:crypto';
import { parseArgs } from 'node:util';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const REPO_ROOT = path.resolve(__dirname, '../..');
const DEFAULT_STORE = 'https://play.famemu.aulenor.com';
const RUNTIME_SHA = 'b4e1289ab00a229a7dd5089ecf8ef44baaa4393ba804e2e81e9450c944749dba';
const sha256 = bytes => createHash('sha256').update(bytes).digest('hex');
const MAX_CART = 4 * 1024 * 1024;
const MAX_ART = 1500 * 1024;
function readRegular(file, limit) {
  const st = fs.lstatSync(file);
  if (!st.isFile() || st.size > limit) throw new Error('Expected a bounded regular file: ' + path.basename(file));
  return fs.readFileSync(file);
}
const WASM_CACHE_DIR = path.join(os.homedir(), '.cache', 'famemu');

// ---- CRC-32 & LANTPKG1 Packer/Unpacker (exact match with lantern/src/package.cpp) ----
const CRC_TABLE = new Uint32Array(256);
for (let i = 0; i < 256; i++) {
  let c = i;
  for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
  CRC_TABLE[i] = c >>> 0;
}
function crc32(bytes) {
  let c = 0xffffffff;
  for (let i = 0; i < bytes.length; i++) c = CRC_TABLE[(c ^ bytes[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}
function validEntryName(name) {
  if (!name || name.length > 255 || name.startsWith('/') || name.startsWith('.') || name.endsWith('/')) return false;
  for (const seg of name.split('/')) {
    if (!seg || seg === '.' || seg === '..' || seg.startsWith('.') || seg.includes('\\') || seg.includes('\0')) return false;
  }
  return true;
}
function packLant(files) {
  const enc = new TextEncoder();
  const entries = files.map(([name, data]) => {
    if (!validEntryName(name)) throw new Error(`Invalid package path: ${name}`);
    const nb = enc.encode(name);
    const db = typeof data === 'string' ? enc.encode(data) : new Uint8Array(data);
    return [nb, db];
  });
  let total = 16;
  for (const [nb, db] of entries) total += 2 + nb.length + 4 + db.length;
  const out = new Uint8Array(total);
  const dv = new DataView(out.buffer);
  out.set(enc.encode('LANTPKG1'), 0);
  dv.setUint32(8, entries.length, true);
  let off = 12;
  for (const [nb, db] of entries) {
    dv.setUint16(off, nb.length, true); off += 2;
    out.set(nb, off); off += nb.length;
    dv.setUint32(off, db.length, true); off += 4;
    out.set(db, off); off += db.length;
  }
  dv.setUint32(off, crc32(out.subarray(0, off)), true);
  return out;
}

// ---- Project Scanner ----
const ALLOWED_PACK_EXTS = new Set(['.wick', '.webp', '.png', '.jpg', '.jpeg', '.bmp', '.obj', '.glb', '.wav', '.txt', '.wasm']);

function parseGameInfo(text) {
  const info = {};
  for (const line of text.split(/\r?\n/)) {
    const clean = line.split('#')[0].trim();
    const eq = clean.indexOf('=');
    if (eq > 0) info[clean.slice(0, eq).trim()] = clean.slice(eq + 1).trim();
  }
  return info;
}

function collectProject(dir) {
  const absDir = path.resolve(dir || '.');
  const infoPath = path.join(absDir, 'game.info');
  const mainPath = path.join(absDir, 'main.wick');
  if (!fs.existsSync(infoPath)) throw new Error(`Missing game.info in ${absDir}`);
  if (!fs.existsSync(mainPath)) throw new Error(`Missing main.wick in ${absDir}`);

  const infoBytes = readRegular(infoPath, 16384);
  let budget = MAX_CART - infoBytes.length;
  let scanned = 0;
  const info = parseGameInfo(infoBytes.toString('utf8'));
  const files = [['game.info', infoBytes]];
  const seen = new Set(['game.info']);
  const warnings = [];
  const referencedAssets = new Set();

  function walk(cur, relPrefix = '') {
    for (const ent of fs.readdirSync(cur, { withFileTypes: true })) {
      if (++scanned > 4096 || relPrefix.split('/').length > 16) throw new Error('Project tree exceeds scan limit.');
      if (/^secrets\./i.test(ent.name)) continue;
      if (ent.name.startsWith('.') || ent.name === 'dist' || ent.name === 'node_modules' || ent.name === 'assets_raw') continue;
      const full = path.join(cur, ent.name);
      const rel = relPrefix ? `${relPrefix}/${ent.name}` : ent.name;
      if (ent.isSymbolicLink()) throw new Error('Remove linked entries from the game project: ' + rel);
      if (ent.isDirectory()) {
        walk(full, rel);
      } else if (ent.isFile()) {
        const ext = path.extname(ent.name).toLowerCase();
        if (!ALLOWED_PACK_EXTS.has(ext) || (ext === '.txt' && !rel.startsWith('assets/'))) continue;
        // Pack files in assets/ at root name too if referenced flat, otherwise keep relative path
        const packName = rel.startsWith('assets/') ? path.basename(rel) : rel;
        if (seen.has(packName)) throw new Error('Ambiguous packaged filename: ' + packName);
        if (files.length >= 512) throw new Error('At most 512 files per cartridge.');
        seen.add(packName);
        const bytes = readRegular(full, budget);
        budget -= bytes.length;
        if (['.png', '.jpg', '.jpeg', '.webp', '.bmp'].includes(ext) && bytes.length > 250 * 1024) {
          warnings.push(`Large image asset "${packName}" (${(bytes.length / 1024).toFixed(0)} KB). Recommended <= 250 KB (try 256x256 .webp).`);
        }
        files.push([packName, bytes]);
        if (ext === '.wick') {
          const src = bytes.toString('utf8');
          for (const m of src.matchAll(/lt\.(?:load_img|load_mesh|load_texture|load_sound)\(\s*"([^"]+)"\s*\)/g)) {
            referencedAssets.add(m[1]);
          }
        }
      }
    }
  }
  walk(absDir);

  const missingAssets = [];
  for (const ref of referencedAssets) {
    if (!seen.has(ref) && !seen.has(path.basename(ref))) {
      missingAssets.push(ref);
    }
  }
  // Match the bundled cartridges regardless of filesystem traversal order.
  const rank = name => name === 'game.info' ? 0 : name === 'main.wick' ? 1 : 2;
  files.sort(([a], [b]) => rank(a) - rank(b) || (a < b ? -1 : a > b ? 1 : 0));
  const lantBytes = packLant(files);
  if (lantBytes.length > MAX_CART) throw new Error('Cartridge exceeds 4 MiB.');
  if (lantBytes.length > 2 * 1024 * 1024) {
    warnings.push(`Cartridge size is ${(lantBytes.length / 1024 / 1024).toFixed(2)} MB. Target < 1 MB for instant mobile/web load.`);
  }
  return { absDir, info, files, lantBytes, warnings, missingAssets };
}

// ---- Headless WASM Verification (runs real lantern-media.wasm in Node.js — zero browser!) ----
const cachedRuntime = path.join(WASM_CACHE_DIR, RUNTIME_SHA + '.wasm');
function localRuntime(explicit) {
  const files = explicit ? [path.resolve(explicit)] : [
    path.join(REPO_ROOT, '../famemu-play/public/assets/lantern-media.wasm'),
    path.join(__dirname, 'lantern-media.wasm'), cachedRuntime,
  ];
  return files.find(f => fs.existsSync(f));
}

async function installRuntime() {
  if (!fs.existsSync(cachedRuntime)) {
    const res = await fetch(DEFAULT_STORE + '/assets/lantern-media.wasm', {
      redirect: 'error', signal: AbortSignal.timeout(15000),
    });
    if (!res.ok) throw new Error('Runtime download failed (' + res.status + ')');
    const chunks = [];
    let size = 0;
    for await (const chunk of res.body) {
      if ((size += chunk.length) > 4 * 1024 * 1024) throw new Error('Runtime download too large.');
      chunks.push(chunk);
    }
    const bytes = Buffer.concat(chunks);
    if (sha256(bytes) !== RUNTIME_SHA) throw new Error('Runtime does not match this SDK. Use a matching local build with --wasm.');
    fs.mkdirSync(WASM_CACHE_DIR, { recursive: true });
    fs.writeFileSync(cachedRuntime, bytes, { flag: 'wx', mode: 0o600 });
  }
  if (sha256(readRegular(cachedRuntime, MAX_CART)) !== RUNTIME_SHA) throw new Error('Unexpected cached runtime.');
  console.log('Verified Lantern runtime ' + RUNTIME_SHA);
}

function makeWasiStubs() {
  return {
    wasi_snapshot_preview1: {
      fd_write: () => 0, fd_seek: () => 8, fd_close: () => 0,
      fd_fdstat_get: () => 8, fd_prestat_get: () => 8, fd_prestat_dir_name: () => 8,
      clock_time_get: () => 0, poll_oneoff: () => 0,
      environ_sizes_get: () => 0, environ_get: () => 0,
      proc_exit: () => { throw new Error('WASM engine exited'); },
    },
  };
}

function readCString(memory, ptr, maxLen = 4096) {
  if (!ptr) return '';
  const u8 = new Uint8Array(memory.buffer, ptr);
  let end = 0;
  while (end < maxLen && u8[end] !== 0) end++;
  return new TextDecoder().decode(u8.subarray(0, end));
}

async function runHeadlessCheck(proj, { frames = 120, wasmPath } = {}) {
  const resolvedWasm = localRuntime(wasmPath);
  if (!resolvedWasm) throw new Error('Runtime missing. Use --wasm <local build> or run famemu runtime.');
  const wasmBytes = readRegular(resolvedWasm, MAX_CART);
  const runtimeSha256 = sha256(wasmBytes);
  if (!wasmPath && runtimeSha256 !== RUNTIME_SHA) throw new Error('Runtime mismatch. Use --wasm only for a trusted local build.');
  const { instance } = await WebAssembly.instantiate(wasmBytes, makeWasiStubs());
  const exp = instance.exports;
  exp._initialize?.();

  const ptr = exp.malloc(proj.lantBytes.length);
  new Uint8Array(exp.memory.buffer, ptr, proj.lantBytes.length).set(proj.lantBytes);
  let rc;
  try {
    rc = exp.lantern_load_pkg(ptr, proj.lantBytes.length);
  } finally {
    exp.free(ptr);
  }
  if (rc !== 0) {
    const err = readCString(exp.memory, exp.lantern_last_error()) || 'Failed to compile/load .lant package';
    return { passed: false, stage: 'compile', error: err, warnings: proj.warnings, missingAssets: proj.missingAssets };
  }

  // Simulate realistic gameplay frames (Start/Enter, Up+Right walk, Sword Z, Dash X, idle)
  const inputs = [
    [0, 8],     // Press Start (Enter) on frame 0
    [10, 1],    // Press A/Z (Sword/Confirm)
    [20, 16],   // Hold Up
    [45, 16 | 128], // Up+Right
    [60, 1],    // Sword slash
    [75, 2],    // Dash roll
    [95, 64],   // Left
  ];
  let maxGpuCmds = 0;
  for (let f = 0; f < frames; f++) {
    let mask = 0;
    for (const [startF, m] of inputs) {
      if (f >= startF && f < startF + 8) mask |= m;
    }
    const frc = exp.lantern_frame(mask);
    if (frc !== 0) {
      const err = readCString(exp.memory, exp.lantern_last_error()) || `Runtime error on frame ${f}`;
      return { passed: false, stage: `frame-${f}`, error: err, warnings: proj.warnings, missingAssets: proj.missingAssets };
    }
    const len = exp.lantern_gpu_cmd_len ? exp.lantern_gpu_cmd_len() : 0;
    if (len > maxGpuCmds) maxGpuCmds = len;
  }

  return {
    passed: true, runtimeSha256, cartridgeSha256: sha256(proj.lantBytes),
    title: proj.info.title || 'Untitled',
    id: proj.info.id || '',
    files: proj.files.length,
    bytes: proj.lantBytes.length,
    framesSimulated: frames,
    is3dsGpu: exp.lantern_gpu_is_3ds ? exp.lantern_gpu_is_3ds() === 1 : false,
    maxGpuCmdFloats: maxGpuCmds,
    warnings: proj.warnings,
    missingAssets: proj.missingAssets,
  };
}

// ---- Templates for `famemu init` ----
function scaffoldProject(dir, { template = '3ds-zelda', title, author = 'Indie Creator' }) {
  const absDir = path.resolve(dir);
  const slug = path.basename(absDir).toLowerCase().replace(/[^a-z0-9-]+/g, '-') || 'my-game';
  const gameTitle = title || slug.split('-').map(w => w ? w[0].toUpperCase() + w.slice(1) : '').join(' ');
  if (fs.existsSync(absDir) && (fs.lstatSync(absDir).isSymbolicLink() || fs.readdirSync(absDir).length)) throw new Error('Choose an empty project directory.');
  if (!['3ds-zelda', 'minimal'].includes(template)) throw new Error('Unknown template.');
  if (/[\r\n"#\\]/.test(gameTitle + author)) throw new Error('Use a single line without quotes, # or backslashes.');
  fs.mkdirSync(path.join(absDir, 'assets'), { recursive: true });

  fs.writeFileSync(path.join(absDir, 'game.info'), [
    `id=com.famemu.${slug}`,
    `title=${gameTitle}`,
    'version=1.0.0',
    `author=${author}`,
    'entry=main.wick',
    'engine=1.2',
    '',
  ].join('\n'));

  const worldWick = `// world.wick — Imported automatically by main.wick via Wick 0.7 multi-file modules!
let m_terr     = lt.terrain(24, 0.35, 4.4, 11)
let p_cottage  = lt.prop(0)
let p_pedestal = lt.prop(1)
let p_oak      = lt.prop(3)
let p_hero     = lt.prop(5)
let p_bush     = lt.prop(9)
let p_slime    = lt.prop(11)
let p_flower   = lt.prop(13)
let p_brazier  = lt.prop(14)

// Loads real hand-painted 256x256 .webp/.png from assets/ if present, with instant procedural fallback!
let t_grass  = lt.load_img("tex_grass.webp")
if t_grass < 0  { t_grass  = lt.gen_texture(0, 1, 0.22, 0.72, 0.24) }
let t_brick  = lt.load_img("tex_stone_brick.webp")
if t_brick < 0  { t_brick  = lt.gen_texture(1, 2, 0.78, 0.68, 0.52) }
let t_dirt   = lt.load_img("tex_dirt_path.webp")
if t_dirt < 0   { t_dirt   = lt.gen_texture(2, 3, 0.80, 0.66, 0.44) }
let t_marble = lt.load_img("tex_dungeon_tile.webp")
if t_marble < 0 { t_marble = lt.gen_texture(5, 6, 0.52, 0.58, 0.66) }
let t_cliff  = lt.load_img("tex_cliff.webp")
if t_cliff < 0  { t_cliff  = lt.gen_texture(8, 9, 0.78, 0.42, 0.26) }
let t_leaves = lt.gen_texture(6, 7, 0.20, 0.66, 0.24)

fn ground_y(x: num, z: num): num {
  return lt.terrain_height(x / 26.0, z / 26.0, 0.35, 4.4, 11) * smoothstep(2.0, 5.2, abs(x))
}
`;

  const mainWick = template === 'minimal' ? `// ${gameTitle} — Minimal Wick 0.7 + Lantern 1.2 Starter
let cube = lt.cube()
let t = 0.0

fn update(dt: num) { t += dt }

fn draw() {
  lt.shadows(true)
  lt.sky(0.14, 0.42, 0.84, 0.88, 0.86, 0.70)
  lt.hemi_light(0.4, -1.0, 0.3, 1.05, 0.98, 0.85, 0.25, 0.42, 0.52)
  lt.camera_oblique(0, 4.5, 6.5, 0, 0.5, 0, 48, 30)
  lt.draw_fx(cube, 0, 0.8 + sin(t * 2) * 0.2, 0, t, t * 1.4, 0, 1.2, 1.2, 1.2, 0.98, 0.76, 0.24, -1, 0.2, 0, 0.1)
  lt.print("${gameTitle.toUpperCase()}", 12, 12, 1, 0.92, 0.55, 1)
}
` : `// ${gameTitle} — 3DS-Zelda Starter (Wick 0.7 + Lantern 1.2 GPU)
// Controls: WASD/Arrows/Drag Move · Space/Z/Click Sword · Shift/X/Right-Click Dash
import "world.wick"

let px = 0.0  let pz = 4.2  let yaw = pi
let hp = 10   let gems = 0  let t = 0.0
let slash = 0.0  let dash = 0.0

fn update(dt: num) {
  t += dt
  if slash > 0 { slash = max(0, slash - dt) }
  if dash > 0  { dash = max(0, dash - dt) }

  let ix = 0.0  let iz = 0.0
  if lt.key("left")  { ix -= 1 }
  if lt.key("right") { ix += 1 }
  if lt.key("up")    { iz -= 1 }
  if lt.key("down")  { iz += 1 }
  if lt.touch_down() {
    let dx = (lt.touch_x() - 200.0) / 80.0
    let dy = (lt.touch_y() - 120.0) / 60.0
    if sqrt(dx * dx + dy * dy) > 0.2 { ix = dx  iz = dy }
  }
  let d = sqrt(ix * ix + iz * iz)
  if d > 0.01 {
    ix /= d  iz /= d
    yaw += wrap_angle(atan2(ix, iz) - yaw) * min(1, dt * 15)
    let spd = 5.4
    if dash > 0 { spd = 11.0 }
    px = clamp(px + ix * spd * dt, -7.5, 5.2)
    pz = clamp(pz + iz * spd * dt, -6.5, 7.5)
  }
  if lt.pressed("z") or lt.pressed("space") or lt.touch_pressed() {
    slash = 0.24
    lt.sfx(0, 0.4)
    gems += 1
  }
  if (lt.pressed("x") or lt.pressed("c")) and dash <= 0 {
    dash = 0.20
    lt.sfx(2, 0.3)
  }
}

fn draw() {
  let py = ground_y(px, pz)
  lt.shadows(true)
  lt.bloom(0.24, 0.14)
  lt.sky(0.18, 0.52, 0.92, 0.92, 0.88, 0.68)
  lt.fog(24, 52, 0.72, 0.84, 0.78)
  lt.hemi_light(0.42, -1.0, 0.32, 1.06, 0.99, 0.84, 0.26, 0.46, 0.54)
  lt.toon(3.5, 0.36, 0.32)
  lt.camera_oblique(px * 0.8, py + 8.4, pz + 8.0, px, py + 0.75, pz - 0.8, 46, 36)

  lt.terrain_splat(m_terr, t_grass, t_dirt, t_marble, t_cliff, 11)
  lt.water(9.6, -0.22, 0, 6.6, 24, t)
  lt.draw_fx(p_cottage, -4.6, ground_y(-4.6, -2.5), -2.5, 0, 0.22, 0, 0.9, 0.9, 0.9, 1, 1, 1, t_brick, 0.40, 0, 0)
  lt.draw_fx(p_pedestal, -3.0, ground_y(-3.0, 1.4), 1.4, 0, 0, 0, 1, 1, 1, 1, 1, 1, t_marble, 0.40, 0, 0.08)
  lt.draw_fx(p_pedestal,  3.0, ground_y( 3.0, 1.4), 1.4, 0, 0, 0, 1, 1, 1, 1, 1, 1, t_marble, 0.40, 0, 0.08)
  lt.draw_fx(p_brazier,  -2.4, ground_y(-2.4, -4.8), -4.8, 0, 0, 0, 0.95, 0.95, 0.95, 1, 1, 1, t_marble, 0.35, 0, 0.25)
  lt.draw_fx(p_brazier,   2.4, ground_y( 2.4, -4.8), -4.8, 0, 0, 0, 0.95, 0.95, 0.95, 1, 1, 1, t_marble, 0.35, 0, 0.25)
  lt.draw_fx(p_oak, -6.2, ground_y(-6.2, 2.2), 2.2, 0, 0.5, 0, 1.1, 1.1, 1.1, 1, 1, 1, t_leaves, 0.36, 0.035, 0)
  lt.draw_fx(p_bush, 2.4, ground_y(2.4, 3.6), 3.6, 0, 0, 0, 1, 1, 1, 1, 1, 1, t_leaves, 0.35, 0.04, 0)
  lt.draw_fx(p_flower, -2.0, ground_y(-2.0, 3.8), 3.8, 0, 0.4, 0, 1.2, 1.2, 1.2, 1, 1, 1, -1, 0.2, 0.06, 0)
  lt.draw_fx(p_slime, 2.6, ground_y(2.6, -1.2), -1.2, 0, atan2(px - 2.6, pz + 1.2), 0, 1.05, 0.9 + abs(sin(t * 4)) * 0.16, 1.05, 0.22, 0.92, 0.42, -1, 0.3, 0, 0.05)

  lt.shadow(px, py + 0.03, pz, 0.78, 0.45)
  lt.draw_fx(p_hero, px, py, pz, 0, yaw, 0, 1.05, 1.05, 1.05, 1, 1, 1, -1, 0.15, 0, 0)
  if slash > 0 {
    let p = 1.0 - slash / 0.24
    let a = atan2(cos(yaw), sin(yaw))
    lt.arc3d(px, py + 0.68, pz, 0.65, 2.3, a - 1.2, a - 1.2 + p * 2.4, 0.38, 0.94, 1.0, 0.88 * (1 - p * 0.45))
  }

  for i in 0..5 { lt.heart(8 + i * 14, 8, 2) }
  lt.panel9(228, 6, 166, 18, 1)
  lt.print("GEMS:" + str(gems), 236, 10, 0.36, 0.98, 0.62, 1)
  lt.print("${gameTitle.toUpperCase().slice(0, 12)}", 304, 10, 0.98, 0.84, 0.46, 1)
}
`;

  if (template !== 'minimal') fs.writeFileSync(path.join(absDir, 'world.wick'), worldWick);
  fs.writeFileSync(path.join(absDir, 'main.wick'), mainWick);

  const agentRules = `# ${gameTitle} — AI Agent & Developer Rules (Famemu / Wick 0.7 + Lantern 1.2)

- **Full Language & Engine Spec:** Fetch \`https://play.famemu.aulenor.com/llms.txt\` (or read \`llms.txt\` in \`alikatgh/lantern\`).
- **Strict Wick 0.7 Rules:** Use \`elif\` (never \`else if\`), \`and\`/\`or\`/\`not\` (never \`&&\`/\`||\`/\`!\`), type-annotate empty lists (\`let arr: list<T> = []\`), split big systems with \`import "file.wick"\`.
- **3DS-Zelda Visual Bar:** Always enable \`lt.shadows(true)\`, \`lt.bloom(0.24, 0.14)\`, \`lt.camera_oblique(..., 46, 36)\`, and pack seamless 256×256 \`.webp\` textures inside \`assets/\` loaded via \`lt.load_img("...")\`.
- **Mandatory Verification Before Shipping:**
  \`\`\`bash
  famemu check .
  famemu plan . --json
  \`\`\`
  Stop for creator review. Never request a key or publish from an agent session.
`;
  fs.writeFileSync(path.join(absDir, 'CLAUDE.md'), agentRules);
  fs.writeFileSync(path.join(absDir, 'AGENTS.md'), agentRules);
  fs.writeFileSync(path.join(absDir, '.cursorrules'), agentRules);

  console.log(`Scaffolded Famemu Wick 0.7 project at ${absDir}`);
  console.log(`  Next steps:`);
  console.log(`    1. Put seamless 256x256 .webp/.png textures or .obj models in ${path.join(dir, 'assets')}`);
  console.log(`    2. Verify headlessly: famemu check ${dir}`);
  console.log(`    3. Prepare a local release plan: famemu plan ${dir}`);
}

// ---- CLI Argument Parser ----
const stringFlags = ['template','title','author','frames','wasm','store','summary','controls','supporter-url','jam','genre','cover','shot','tags','rating','version','notes','description','approve'];
async function main() {
  const { positionals: [cmd = 'help', ...args], values: flags } = parseArgs({
    allowPositionals: true,
    options: {
      ...Object.fromEntries(stringFlags.map(key => [key, { type: 'string' }])),
      json: { type: 'boolean' }, help: { type: 'boolean', short: 'h' },
      out: { type: 'string', short: 'o' },
    },
  });
  if (args.length > 1) throw new Error('Specify one project directory.');
  const storeUrl = (flags.store ?? process.env.FAMEMU_STORE_URL ?? DEFAULT_STORE).replace(/\/$/, '');
  if (flags.help || cmd === 'help') {
    console.log(`famemu — Open-Source Developer CLI for Wick 0.7 + Lantern 1.2\n
Commands:
  init <dir> [--template 3ds-zelda|minimal] [--title "..."] [--author "..."]
  check [dir] [--frames 120] [--wasm <path>] [--json]
  pack [dir] [-o dist/game.lant]
  runtime  Install the pinned Lantern WASM (network access)
  plan [dir] [--json]  Verify and preview a release locally without credentials
  publish [dir] --approve <reviewed plan digest> [--store ${DEFAULT_STORE}] [--summary "..."] [--controls "..."] [--supporter-url "..."] [--jam micro-jam-1]
  spec     Print full machine-readable llms.txt specification for AI agents`);
    return;
  }

  if (cmd === 'runtime') return installRuntime();

  if (cmd === 'spec') {
    const localSpec = path.join(REPO_ROOT, 'llms.txt');
    if (fs.existsSync(localSpec)) {
      process.stdout.write(fs.readFileSync(localSpec, 'utf8'));
    } else {
      throw new Error('Open llms.txt in the Lantern repository.');
    }
    return;
  }

  if (cmd === 'init') {
    const dir = args[0];
    if (!dir) throw new Error('Usage: famemu init <directory> [--template 3ds-zelda|minimal]');
    scaffoldProject(dir, {
      template: String(flags.template || '3ds-zelda'),
      title: typeof flags.title === 'string' ? flags.title : undefined,
      author: typeof flags.author === 'string' ? flags.author : 'Indie Creator',
    });
    return;
  }

  if (cmd === 'pack') {
    const proj = collectProject(args[0] || '.');
    const outPath = path.resolve(flags.out || path.join(proj.absDir, 'dist', `${path.basename(proj.absDir)}.lant`));
    if (!outPath.toLowerCase().endsWith('.lant') || (fs.existsSync(outPath) && !fs.lstatSync(outPath).isFile())) throw new Error('Choose a regular .lant output file.');
    fs.mkdirSync(path.dirname(outPath), { recursive: true });
    fs.writeFileSync(outPath, proj.lantBytes);
    console.log(`Packed ${outPath} (${proj.lantBytes.length.toLocaleString()} bytes, ${proj.files.length} files, CRC-32 OK)`);
    for (const w of proj.warnings) console.warn(`  WARN: ${w}`);
    if (proj.missingAssets.length) console.warn(`  WARN: Referenced assets not found: ${proj.missingAssets.join(', ')}`);
    return;
  }

  if (cmd === 'check') {
    const proj = collectProject(args[0] || '.');
    const frames = Number(flags.frames ?? 120);
    if (!Number.isInteger(frames) || frames < 1 || frames > 3600) throw new Error('Frames must be an integer from 1 to 3600.');
    const res = await runHeadlessCheck(proj, {
      frames,
      wasmPath: typeof flags.wasm === 'string' ? flags.wasm : undefined,
      storeUrl,
    });
    if (flags.json) {
      console.log(JSON.stringify(res, null, 2));
    } else if (res.passed) {
      console.log(`PASS: "${res.title}" compiled & ran ${res.framesSimulated} frames cleanly in Lantern 1.2 WASM!`);
      console.log(`  Package: ${res.bytes.toLocaleString()} bytes (${res.files} files) · 3DS WebGL2 GPU: ${res.is3dsGpu ? 'YES' : 'NO'} · Peak GPU stream: ${res.maxGpuCmdFloats} floats`);
      for (const w of res.warnings) console.warn(`  WARN: ${w}`);
      if (res.missingAssets.length) console.warn(`  WARN: Missing optional assets: ${res.missingAssets.join(', ')}`);
    } else {
      console.error(`FAIL (${res.stage}): ${res.error}`);
    }
    if (!res.passed) process.exitCode = 1;
    return;
  }

  if (cmd === 'plan' || cmd === 'publish') {
    // Authorize only the canonical store. Never send credentials to a project-provided endpoint.
    if (storeUrl !== DEFAULT_STORE) throw new Error('This SDK publishes only to the official Famemu Store.');
    const proj = collectProject(args[0] || '.');
    const check = await runHeadlessCheck(proj, {
      frames: 120,
      wasmPath: typeof flags.wasm === 'string' ? flags.wasm : undefined,
      storeUrl,
    });
    if (!check.passed) {
      if (flags.json) console.log(JSON.stringify(check));
      else console.error(`Check failed (${check.stage}): ${check.error}`);
      process.exitCode = 1;
      return;
    }
    const mimeForImg = p => {
      const e = path.extname(p).toLowerCase();
      if (e === '.webp') return 'image/webp';
      if (e === '.jpg' || e === '.jpeg') return 'image/jpeg';
      if (e === '.png') return 'image/png';
      throw new Error('Use PNG, JPEG or WebP artwork.');
    };
    let coverBase64 = '';
    let coverMime = 'image/png';
    const coverFlag = typeof flags.cover === 'string' ? flags.cover : '';
    const autoCover = coverFlag
      ? path.resolve(coverFlag)
      : ['cover.png', 'cover.webp', 'cover.jpg', 'assets/cover.png', 'assets/cover.webp'].map(f => path.join(proj.absDir, f)).find(f => fs.existsSync(f));
    if (autoCover) {
      coverMime = mimeForImg(autoCover);
      coverBase64 = readRegular(autoCover, MAX_ART).toString('base64');
    }
    const screenshots = [];
    const shotFlag = typeof flags.shot === 'string' ? flags.shot.split(',').map(s => s.trim()).filter(Boolean) : [];
    if (shotFlag.length > 4) throw new Error('Choose at most four screenshots.');
    for (const sf of shotFlag) {
      const ap = path.resolve(sf);
      screenshots.push({ mime: mimeForImg(ap), dataBase64: readRegular(ap, MAX_ART).toString('base64') });
    }
    const tags = typeof flags.tags === 'string'
      ? flags.tags.split(',').map(s => s.trim()).filter(Boolean)
      : ['Wick 0.7', 'Lantern 1.2'];

    if (tags.length > 6 || tags.some(t => t.length > 24)) throw new Error('Use up to six tags of 24 characters each.');
    const payload = {
      title: String(flags.title || proj.info.title || path.basename(proj.absDir)),
      author: String(flags.author || proj.info.author || 'Famemu Creator'),
      genre: String(flags.genre || proj.info.genre || '3D Adventure'),
      tags,
      contentRating: String(flags.rating || 'Everyone'),
      version: String(flags.version || proj.info.version || '1.0.0'),
      releaseNotes: String(flags.notes || 'Published via famemu CLI.'),
      summary: String(flags.summary || proj.info.summary || '3DS-class 3D game built with Wick 0.7 + Lantern 1.2.'),
      description: String(flags.description || flags.summary || proj.info.summary || '3DS-class 3D game built with Wick 0.7 + Lantern 1.2.'),
      controls: String(flags.controls || proj.info.controls || 'WASD / Arrows / Drag move · Space / Click Action · Shift Dash'),
      supporterUrl: typeof flags['supporter-url'] === 'string' ? flags['supporter-url'] : '',
      jamId: typeof flags.jam === 'string' ? flags.jam : '',
      coverBase64: coverBase64 || undefined,
      coverMime,
      screenshots,
      packageBase64: Buffer.from(proj.lantBytes).toString('base64'),
    };
    const bodyJson = JSON.stringify(payload);
    const requestBytes = Buffer.byteLength(bodyJson);
    if (requestBytes > 16 * 1024 * 1024) throw new Error('Upload exceeds 16 MiB including artwork and encoding.');
    const digest = sha256(JSON.stringify([storeUrl, check.runtimeSha256, bodyJson]));
    if (cmd === 'plan') {
      const { packageBase64, coverBase64, screenshots, ...listing } = payload;
      const media = [coverBase64, ...screenshots.map(shot => shot.dataBase64)];
      const plan = {
        schema: 'famemu.release.v1', action: 'review', published: false, storeUrl,
        digest, requestBytes, listing, check, cartridgeSha256: sha256(proj.lantBytes),
        files: proj.files.map(([name, bytes]) => ({ name, bytes: bytes.length, sha256: sha256(bytes) })),
        media: media.map((data, i) => data ? { kind: i ? 'screenshot' : 'cover', sha256: sha256(Buffer.from(data, 'base64')) } : null).filter(Boolean),
      };
      console.log(JSON.stringify(plan, null, flags.json ? 0 : 2));
      return;
    }
    if (flags.approve !== digest) throw new Error('Missing or stale approval. Review famemu plan with the same listing options first.');
    const apiKey = process.env.FAMEMU_API_KEY?.trim();
    if (!apiKey) throw new Error('A publish-scoped key is required in the trusted release environment.');
    const headers = { 'Content-Type': 'application/json', Authorization: 'Bearer ' + apiKey };
    const res = await fetch(`${storeUrl}/api/publish`, {
      method: 'POST',
      headers,
      body: bodyJson, redirect: 'error', signal: AbortSignal.timeout(20000),
    });
    const body = await res.json().catch(() => ({}));
    if (!res.ok) {
      throw new Error(`Publish failed (${res.status}). Check permissions and listing requirements.`);
    }
    if (!/^[a-z0-9-]+$/.test(body.game?.slug || '')) throw new Error('Unexpected response. Check the store before retrying.');
    if (flags.json) return console.log(JSON.stringify({ published: true, digest, slug: body.game.slug }));
    console.log('Published to the Famemu Store.');
    console.log(`  Store Page:    ${storeUrl}${body.storeUrl || '/game/' + body.game?.slug}`);
    console.log(`  Play URL:      ${storeUrl}${body.playUrl}`);
    console.log(`  Cartridge URL: ${storeUrl}${body.game?.cartridgeUrl || ''}`);
    console.log(`  Slug:          ${body.game?.slug}`);
    return;
  }

  throw new Error(`Unknown command: ${cmd}. Run "famemu help" for usage.`);
}

main().catch(err => {
  if (process.argv.includes('--json')) console.log(JSON.stringify({ passed: false, stage: 'input', error: err.message }));
  else console.error(err.message || err);
  process.exit(1);
});
