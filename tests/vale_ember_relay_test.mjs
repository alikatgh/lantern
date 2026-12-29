// Real WASM gameplay regression. No browser, network, dependencies or user saves.
// Run: node tests/vale_ember_relay_test.mjs [path/to/lantern-media.wasm]
import fs from 'node:fs';
import path from 'node:path';
import assert from 'node:assert/strict';
import { fileURLToPath } from 'node:url';
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const game = path.join(root, 'games/vale_of_embers');
const wasm = fs.readFileSync(
  process.argv[2] ||
    path.join(root, '../famemu-play/public/assets/lantern-media.wasm'),
);
const source = fs.readFileSync(path.join(game, 'main.wick'), 'utf8');
const keys = [
  'zone',
  'gate_open',
  'first_lamp',
  'px',
  'pz',
  'hp',
  'max_hp',
  'ember_t',
  'relay_west',
  'relay_east',
  'sw1_lit',
  'has_sunblade',
  'shrine_checkpoint',
  'boss_hp',
  'boss_state',
  'boss_z',
  'boss_x',
  'wave_r',
  'wave_active',
  'reflected_waves',
  'bloom_found',
  'gems',
  'mode',
  'trial_started',
  'trial_complete',
  'trial_hp',
  'trial_state',
  'trial_x',
  'trial_z',
  'trial_countered',
  'counter_t',
  'stamina',
  'slash_combo',
  'combo_window',
  'slash_t',
  'slash_cd',
  'dash_t',
  'hitstop_t',
  'hurt_t',
  'dodge_flash',
  'enemies[0].hp',
  'enemies[0].state',
  'enemies[0].ax',
  'enemies[0].az',
];
function cartridge(src) {
  const files = [
    ['game.info', fs.readFileSync(path.join(game, 'game.info'))],
    ['main.wick', Buffer.from(src)],
  ];
  for (const name of fs.readdirSync(game).sort()) {
    if (name.endsWith('.wick') && name !== 'main.wick')
      files.push([name, fs.readFileSync(path.join(game, name))]);
  }
  for (const name of fs.readdirSync(path.join(game, 'assets')))
    files.push([name, fs.readFileSync(path.join(game, 'assets', name))]);
  const parts = [Buffer.from('LANTPKG1'), Buffer.alloc(4)];
  parts[1].writeUInt32LE(files.length);
  for (const [name, data] of files) {
    const n = Buffer.from(name),
      h = Buffer.alloc(2),
      l = Buffer.alloc(4);
    h.writeUInt16LE(n.length);
    l.writeUInt32LE(data.length);
    parts.push(h, n, l, data);
  }
  const all = Buffer.concat(parts);
  let crc = 0xffffffff;
  for (const b of all) {
    crc ^= b;
    for (let i = 0; i < 8; i++)
      crc = crc & 1 ? (crc >>> 1) ^ 0xedb88320 : crc >>> 1;
  }
  const end = Buffer.alloc(4);
  end.writeUInt32LE((crc ^ 0xffffffff) >>> 0);
  return Buffer.concat([all, end]);
}
async function boot(fixture = '') {
  const wasi = {};
  for (const n of [
    'fd_write',
    'fd_seek',
    'fd_close',
    'fd_fdstat_get',
    'fd_prestat_get',
    'fd_prestat_dir_name',
    'clock_time_get',
    'poll_oneoff',
    'environ_sizes_get',
    'environ_get',
  ])
    wasi[n] = () => 0;
  wasi.proc_exit = () => {
    throw Error('engine exit');
  };
  const { instance } = await WebAssembly.instantiate(wasm, {
    wasi_snapshot_preview1: wasi,
  });
  const e = instance.exports;
  e._initialize?.();
  e.lantern_gpu_set_skip_sw?.(1);
  // Probe only observes globals after the real draw. Fixtures isolate later encounters.
  let src =
    source.replace('fn draw() {', 'fn draw_scene() {') +
    '\nfn draw() { draw_scene()\nlt.save("test_probe", ' +
    keys.map((k) => `str(${k})`).join(' + "|" + ') +
    ')\n}\n';
  if (fixture)
    src = src.replace(
      '      reset_world()\n      mode = "play"',
      '      reset_world()\n' + fixture + '\n      mode = "play"',
    );
  const pkg = cartridge(src),
    p = e.malloc(pkg.length);
  new Uint8Array(e.memory.buffer, p, pkg.length).set(pkg);
  const rc = e.lantern_load_pkg(p, pkg.length);
  e.free(p);
  function cstr(p) {
    const bytes = new Uint8Array(e.memory.buffer);
    let end = p;
    while (bytes[end]) end++;
    return new TextDecoder().decode(bytes.subarray(p, end));
  }
  assert.equal(rc, 0, cstr(e.lantern_last_error()));
  let state = {};
  let frames = 0;
  function tick(mask = 0, n = 1) {
    for (let i = 0; i < n; i++) {
      assert.equal(e.lantern_frame(mask), 0, cstr(e.lantern_last_error()));
      frames++;
    }
    const dump = JSON.parse(cstr(e.lantern_saves_dump()));
    const raw = dump.test_probe;
    assert.ok(raw, JSON.stringify(dump));
    state = Object.fromEntries(
      raw
        .split('|')
        .map((v, i) => [
          keys[i],
          v === 'true'
            ? true
            : v === 'false'
              ? false
              : Number.isFinite(Number(v))
                ? Number(v)
                : v,
        ]),
    );
    return state;
  }
  tick(8);
  tick(0);
  return {
    tick,
    get s() {
      return state;
    },
    get frames() {
      return frames;
    },
    move(x, z, limit = 300) {
      for (let i = 0; i < limit; i++) {
        const dx = x - state.px,
          dz = z - state.pz;
        if (Math.hypot(dx, dz) < 0.22) {
          tick(0, 12);
          return;
        }
        let mask = 0;
        if (Math.abs(dx) > 0.14) mask |= dx > 0 ? 128 : 64;
        if (Math.abs(dz) > 0.14) mask |= dz > 0 ? 32 : 16;
        if (i % 20 === 0) mask |= 1;
        tick(mask);
        assert.equal(
          state.mode,
          'play',
          `fell while moving to ${x},${z}: ${JSON.stringify(state)}`,
        );
      }
      throw Error(`move blocked ${JSON.stringify(state)} toward ${x},${z}`);
    },
  };
}
const closedGate = await boot();
closedGate.tick(16, 195);
assert.equal(closedGate.s.zone, 0, 'walking north cannot skip the two lanterns');
assert.equal(closedGate.s.gate_open, false);

function lightGate(g, west) {
  g.tick(16, 35);
  g.tick(west ? 64 : 128, 13);
  g.tick(1);
  assert.equal(g.s.first_lamp, west ? -1 : 1);
  g.tick(0, 15);
  assert.equal(g.s.gate_open, false, 'a slash alone does not open the gate');
  g.tick((west ? 128 : 64) | 2, 16);
  assert.equal(g.s.gate_open, true, 'dash carries the spark to the other lantern');
}
const alternate = await boot();
lightGate(alternate, false);
const g = await boot();
lightGate(g, true);
g.tick(0, 16);
g.move(0, 0);
console.log('PASS lanterns in either order and closed gate');
for (let i = 0; i < 240 && g.s.zone === 0; i++) g.tick(16);
assert.equal(g.s.zone, 1, 'north arch enters shrine');
assert.equal(g.s.shrine_checkpoint, true);
// Clear defenders by ordinary timed sword presses while taking a route around the chest.
g.move(-3.7, 2.5);
g.move(-3.7, -4.0);
g.move(-4.1, -5.6);
g.tick(64, 8);
g.tick(0, 1);
g.tick(1);
g.tick(0, 18);
assert.ok(g.s.ember_t > 0, 'west crystal transfers fire on sword input');
g.move(-3.8, -5.6);
g.tick(128 | 2, 12);
g.tick(0, 20);
assert.equal(g.s.relay_west, true, 'dash ignites west ring');
g.move(1.8, -5.6);
g.tick(128 | 2, 12);
g.tick(0, 20);
assert.equal(g.s.relay_east, true, 'dash ignites east ring');
g.move(4.1, -5.6);
g.tick(128, 6);
g.tick(0);
g.tick(1);
g.tick(0, 20);
assert.equal(g.s.sw1_lit, true, 'carried fire completes east crystal');
g.move(2, -2.5);
g.move(1.3, -1.8);
assert.equal(g.s.has_sunblade, true, 'central chest grants Sunblade');
console.log(
  `PASS shrine route: ${g.frames} real input frames; both relays, chest and checkpoint`,
);
// Continue the same run through the gate, reflect the slam and finish the fight.
g.move(1.8, -3.8);
g.move(0, -7.5);
for (let i = 0; i < 70 && g.s.zone === 1; i++) g.tick(16);
assert.equal(g.s.zone, 2);
let swings = 0;
for (let i = 0; i < 1500 && g.s.mode === 'play'; i++) {
  const { px, pz, boss_x, boss_z, boss_state, wave_r, wave_active } = g.s;
  const range = Math.hypot(px - boss_x, pz - boss_z);
  let mask = 0;
  if (wave_active && range - wave_r < 2.5 && range - wave_r > 1) mask = 16 | 2;
  if (boss_state === 3 && swings++ % 26 === 0) mask = 1;
  g.tick(mask);
}
assert.equal(g.s.mode, 'victory', JSON.stringify(g.s));
assert.ok(g.s.reflected_waves >= 3);
console.log('PASS through victory', g.frames, 'frames');
// Targeted encounter fixture: same update/combat code, controlled starting positions.
const boss = await boot(
  '      enter_zone(2, 0, 3.0)\n      has_sunblade = true\n      shrine_checkpoint = true\n      boss_x = 0\n      boss_z = 0\n      boss_state = 2\n      boss_timer = 1\n      wave_active = true\n      wave_r = 1.3',
);
const before = boss.s.hp;
boss.tick(16 | 2, 12);
assert.equal(boss.s.reflected_waves, 1, 'timed dash returns wave');
assert.equal(boss.s.boss_state, 3, 'returned wave breaks armor');
assert.equal(boss.s.hp, before, 'dash avoids damage');
boss.tick(0, 8);
boss.tick(1);
boss.tick(0, 5);
assert.ok(boss.s.boss_hp < 24, 'exposed core takes sword damage');
const retry = await boot(
  '      enter_zone(2, 0, 0)\n      has_sunblade = true\n      chest_open = true\n      relay_west = true\n      relay_east = true\n      sanctum_open = true\n      shrine_checkpoint = true\n      hp = 1\n      boss_x = 0\n      boss_z = 0',
);
assert.equal(retry.s.mode, 'gameover');
retry.tick(1);
retry.tick(0, 2);
assert.equal(retry.s.zone, 1);
assert.equal(retry.s.has_sunblade, true);
assert.equal(retry.s.relay_east, true);
assert.equal(retry.s.hp, 10);
assert.equal(retry.s.boss_hp, 24);
const secret = await boot(
  '      has_sunblade = true\n      px = -4.6\n      pz = 5.3',
);
secret.tick(64 | 2, 12);
assert.equal(secret.s.bloom_found, true);
assert.equal(secret.s.max_hp, 12);
assert.ok(secret.s.gems >= 20);
const cold = await boot('      enter_zone(1, -4.0, -5.6)');
cold.tick(128 | 2, 12);
assert.equal(cold.s.relay_west, false, 'cold dash cannot ignite relay');
const sealed = await boot(
  '      enter_zone(2, 0, 2.5)\n      has_sunblade = true\n      boss_x = 0\n      boss_z = 0\n      boss_state = 1\n      boss_timer = 2',
);
sealed.tick(16, 3);
sealed.tick(1);
assert.equal(sealed.s.boss_hp, 24, 'sealed armor rejects sword spam');
const wave = await boot(
  '      enter_zone(2, 0, 3.0)\n      boss_x = 0\n      boss_z = 0\n      boss_state = 2\n      boss_timer = 1\n      wave_active = true\n      wave_r = 1.3',
);
wave.tick(0, 12);
assert.equal(wave.s.hp, 8, 'unavoided warning wave causes exactly two damage');
assert.equal(wave.s.reflected_waves, 0, 'ordinary stance cannot reflect');
console.log(
  'PASS encounter fixtures: wave reflection and damage, sealed/exposed core, checkpoint retention, cold relay rejection, secret sixth heart',
);

// Play all three optional trial exchanges using real buttons, rather than
// assigning progress. Its reward must remain useful in the later boss arena.
const trial = await boot(
  '      px = 3.3\n      pz = -2.0\n      yaw = pi\n      for i in 0..len(enemies) { enemies[i].alive = false }',
);
trial.tick(1);
assert.equal(trial.s.trial_started, true, 'sword accepts optional east trial');
const trialHp = trial.s.trial_hp;
trial.tick(0, 20);
trial.tick(1);
assert.equal(trial.s.trial_hp, trialHp, 'closed guard rejects sword spam');
for (let exchange = 0; exchange < 3; exchange++) {
  // Stay south of the knight and wait for its committed amber charge.
  for (let i = 0; i < 180 && trial.s.trial_state !== 2; i++) trial.tick(0);
  assert.equal(trial.s.trial_state, 2, `trial lunge ${exchange + 1}`);
  const hpBefore = trial.s.hp;
  trial.tick(16 | 2, 8);
  assert.equal(trial.s.trial_countered, true, 'timed dash breaks trial guard');
  assert.equal(trial.s.hp, hpBefore, 'successful trial counter avoids damage');
  trial.tick(1);
  assert.equal(trial.s.trial_hp, 2 - exchange, 'one slash earns one trial mark');
  if (exchange < 2) {
    // Return south while the knight recovers; the attack remains readable.
    trial.move(3.3, -1.8);
    trial.tick(16, 2);
    trial.tick(0, 1);
  }
}
assert.equal(trial.s.trial_complete, true, 'three real counter exchanges earn mastery');
assert.equal(trial.s.hp, 10, 'mastery restores health');
assert.ok(trial.s.gems >= 15, 'mastery grants treasure');
console.log(`PASS Cinder Trial: three timed dash-and-slash exchanges in ${trial.frames} frames`);

const failedTrial = await boot(
  '      px = 3.3\n      pz = -2.5\n      yaw = pi\n      trial_started = true\n      trial_state = 2\n      trial_timer = 0.5\n      for i in 0..len(enemies) { enemies[i].alive = false }',
);
failedTrial.tick(0, 12);
assert.equal(failedTrial.s.hp, 9, 'unavoided trial lunge deals one readable hit');
assert.equal(failedTrial.s.trial_countered, false, 'ordinary collision does not open guard');
failedTrial.tick(1);
assert.equal(failedTrial.s.trial_hp, 3, 'recovery after failed dodge cannot earn a mark');

const mastered = await boot(
  '      trial_complete = true\n      enter_zone(2, 0, 3.0)\n      has_sunblade = true\n      shrine_checkpoint = true\n      boss_x = 0\n      boss_z = 0\n      boss_state = 2\n      boss_timer = 1\n      wave_active = true\n      wave_r = 1.3',
);
mastered.tick(16 | 2, 12);
assert.ok(mastered.s.counter_t > 0, 'earned mastery charges on boss reflection');
mastered.tick(0, 8);
mastered.tick(1);
assert.equal(mastered.s.boss_hp, 16, 'earned counter doubles first exposed-core strike');
assert.equal(mastered.s.counter_t, 0, 'counter power is consumed by a hit');
const expiredCounter = await boot(
  '      trial_complete = true\n      counter_t = 0.02\n      enter_zone(2, 0, 2.5)\n      has_sunblade = true\n      boss_x = 0\n      boss_z = 0\n      boss_state = 3\n      boss_timer = 2\n      yaw = pi',
);
expiredCounter.tick(0, 8);
expiredCounter.tick(1);
assert.equal(expiredCounter.s.boss_hp, 20, 'expired counter returns to normal Sunblade damage');
const retryMastery = await boot(
  '      trial_complete = true\n      shrine_checkpoint = true\n      enter_zone(2, 0, 0)\n      hp = 1\n      boss_x = 0\n      boss_z = 0',
);
assert.equal(retryMastery.s.mode, 'gameover');
retryMastery.tick(1);
retryMastery.tick(0, 2);
assert.equal(retryMastery.s.trial_complete, true, 'checkpoint keeps earned mastery');
assert.equal(retryMastery.s.counter_t, 0, 'checkpoint clears transient counter power');
console.log('PASS mastery reward: stronger boss counter, single-use power, checkpoint retention');

// The three-cut rhythm uses actual press edges and expires after a pause.
const quiet = '      px = 0\n      pz = 1\n      for i in 0..len(enemies) { enemies[i].alive = false }';
const chain = await boot(quiet);
for (let cut = 1; cut <= 3; cut++) {
  chain.tick(1);
  assert.equal(chain.s.slash_combo, cut, `cut ${cut} follows the preceding recovery`);
  chain.tick(0, 17);
}
chain.tick(0, 46);
chain.tick(1);
assert.equal(chain.s.slash_combo, 1, 'a deliberate pause starts a fresh chain');
chain.tick(0);
chain.tick(2);
assert.equal(chain.s.slash_t, 0, 'dash cancels the sword recovery pose');
assert.ok(chain.s.dash_t > 0, 'dash cancel starts on its input edge');

const target = '      px = 0\n      pz = 2.2\n      yaw = pi\n      for i in 1..len(enemies) { enemies[i].alive = false }\n      enemies[0].x = 0\n      enemies[0].z = 0\n      enemies[0].hp = 20\n      enemies[0].state = 1\n      enemies[0].timer = 20';
const lightCut = await boot(target);
lightCut.tick(1);
assert.equal(lightCut.s['enemies[0].hp'], 19, 'opening cut deals one damage');
assert.equal(lightCut.s['enemies[0].state'], 3, 'sword hit interrupts the committed attack');
assert.ok(lightCut.s.hitstop_t > 0, 'impact pauses the simulation');
lightCut.tick(0);
lightCut.tick(1); // Queue a press during hitstop, then let recovery finish.
lightCut.tick(0, 24);
assert.equal(lightCut.s.slash_combo, 2, 'hitstop preserves a queued follow-up press');
const heavyCut = await boot(target + '\n      slash_combo = 2\n      combo_window = 0.5');
heavyCut.tick(1);
assert.equal(heavyCut.s['enemies[0].hp'], 18, 'third cut deals heavier damage');
assert.ok(heavyCut.s.hitstop_t > 0.05, 'finisher has a heavier impact pause');
const backwards = await boot(target + '\n      yaw = 0');
backwards.tick(1);
assert.equal(backwards.s['enemies[0].hp'], 20, 'sword facing matters; enemies behind the hero are safe');

const approach = target + '\n      pz = 2.6\n      enemies[0].state = 0\n      enemies[0].timer = 0';
const warned = await boot(approach);
assert.equal(warned.s['enemies[0].state'], 1, 'nearby enemy warns before attacking');
const lockedX = warned.s['enemies[0].ax'], lockedZ = warned.s['enemies[0].az'];
warned.tick(128, 20);
assert.equal(warned.s.hp, 10, 'warning phase causes no contact damage');
assert.equal(warned.s['enemies[0].ax'], lockedX, 'tell commits the horizontal lane');
assert.equal(warned.s['enemies[0].az'], lockedZ, 'tell commits the forward lane');
warned.tick(0, 40);
assert.equal(warned.s.hp, 10, 'sidestepping the committed lane avoids damage');
const missedTell = await boot(approach);
missedTell.tick(0, 56);
assert.equal(missedTell.s.hp, 9, 'ignoring the tell takes one lunge hit');
const perfect = await boot(target + '\n      pz = 1.9\n      enemies[0].state = 2\n      enemies[0].timer = 0.28\n      enemies[0].ax = 0\n      enemies[0].az = 1');
perfect.tick(16 | 2, 5);
assert.equal(perfect.s.hp, 10, 'dash into committed attack avoids the hit');
assert.ok(perfect.s.dodge_flash > 0, 'clean dodge emits its distinct feedback window');
assert.ok(perfect.s.stamina > 0.8, 'clean dodge refunds stamina for an immediate response');
console.log('PASS combat rhythm: three-cut finisher, recovery cancel, hitstop buffer, facing, committed tells, sidestep and clean-dash refund');
