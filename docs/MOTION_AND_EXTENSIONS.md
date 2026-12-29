# Lantern 1.3 / 1.4 Motion Core, GPU Skinning & Wick 0.8 C++ Extensibility

Lantern 1.3 + 1.4 and Wick 0.8 upgrade every 3D game across **Web (WASM + WebGL2)**, **macOS**, **iOS (App Store compliant)**, and **Android** from stateless sine-wave puppet transforms to stateful, physics-driven, extensible character motion.

---

## 1. Lantern 1.3 Deterministic Motion Core (`lt.actor_*`)

Implemented once in C++20 ([src/motion.hpp](../src/motion.hpp)) and shared identically between native builds and `lantern-media.wasm`:

- **World-Space Foot Locking + 2-Bone Analytical Leg IK:** Each actor tracks world-space planted left/right foot anchors on the terrain heightfield (`lt.actor_ground`), lifting one foot at a time onto velocity-predicted landing targets along a parabolic arc and solving hip/knee/ankle angles analytically — eliminating ice-skating on flat ground, turns, and slopes.
- **2nd-Order Spring-Damper Dynamics (`f, z, r`):** Semi-implicit unconditionally stable springs drive pelvis suspension/squash, torso acceleration lean & turn-banking roll, head/eye gaze tracking, world-velocity scarf/cloak/hair follow-through, and weapon recoil.
- **Inertialization Blending:** Quintic C2 offset decay smoothly absorbs state transitions (`idle → run → attack → dash`) with zero popping.
- **Upper-Body Gaze / Look-At:** `lt.actor_look(actor, tx, ty, tz, weight)` leads with eyes, then head, then chest.
- **Impact Hitstop & Directional Recoil:** `lt.actor_impulse(actor, ix, iy, iz, hitstop_sec)` injects physical knockback + freeze-frame hitstop.
- **Queryable World Bones:** `lt.actor_bone_x/y/z(actor, bone)` returns solved world-space coordinates for `lt.BONE_FOOT_L`, `lt.BONE_FOOT_R`, `lt.BONE_HEAD`, `lt.BONE_HAND_R`, `lt.BONE_WEAPON_TIP`, `lt.BONE_LANTERN`, etc.

```wick
let hero = lt.actor_create(0, 1.12)
lt.actor_spring(hero, lt.SPRING_TORSO, 5.2, 0.66, 0.48)
lt.actor_spring(hero, lt.SPRING_CLOTH, 3.3, 0.42, 0.90)

// Inside update(dt):
lt.actor_ground(hero, py, slope_nx, slope_nz)
lt.actor_look(hero, target_x, target_y, target_z, 0.92)
let ev = lt.actor_step(hero, dt, px, py, pz, yaw, move_spd, swing_prog, dash_prog, 0)
// ev bit 0 = left foot planted, bit 1 = right foot planted, bit 2 = landed, bit 3 = hitstop

// Inside draw():
lt.actor_draw(hero, 0, equipment_bits, flash)
```

---

## 2. Lantern 1.4 Data-Driven Skeletons & 24-Bone Linear-Blend Skinning (`lt.skel_*`)

Any game can define arbitrary skeletons up to **24 bones** (biped, quadruped, serpent, bird, spirit, or custom rig) with zero hardcoded `kind` numbers:

- `lt.skel_create(bone_count)` → handle
- `lt.skel_bone(skel, bone_idx, parent_idx, bx, by, bz)` → hierarchical bind pose
- `lt.skel_bind_mesh(skel, verts20)` → 20 floats/vertex (`pos3 norm3 uv2 rgba4 joints4 weights4`)
- `lt.skel_set_bone(skel, bone_idx, px, py, pz, rx, ry, rz, sx, sy, sz)` → live local TRS
- `lt.skel_draw(skel, x, y, z, rx, ry, rz, sx, sy, sz, r, g, b, tex, glow)` → renders via **24-bone GPU vertex skinning** in WebGL2 (both Shadow Map + PICA200 Lit Pass) and CPU linear-blend skinning in Lantern's native software renderer.

---

## 3. Wick 0.8 Extensibility: Portable C++ WASM Modules & Native C ABI Plugins

Write custom physics, inverse kinematics, cloth, AI, or math once in C++ using [sdk/lantern_ext.h](../sdk/lantern_ext.h) (see [examples/cpp_ext/locomotion_ext.cpp](../examples/cpp_ext/locomotion_ext.cpp)):

### Option A — Portable `.wasm` Cartridge Extension (Runs Everywhere, App Store Safe)
Compile C++ to a tiny freestanding `.wasm` module and pack it inside your `.lant` cartridge:

```bash
python3 tools/build_ext.py examples/cpp_ext/locomotion_ext.cpp -o ext/locomotion.wasm
# or via Famemu CLI:
famemu ext examples/cpp_ext/locomotion_ext.cpp -o ext/locomotion.wasm
```

Bind it directly in Wick 0.8 with static compile-time type checking:

```wick
extern "ext/locomotion.wasm" {
  fn stride_cadence(speed: num, slope_dot: num): num
  fn bank_curve(ang_vel: num, speed: num): num
}

let cadence = stride_cadence(move_spd, slope_dot)
```

On Web, macOS, iOS, and Android, Lantern executes bundled `.wasm` extensions through its zero-dependency, zero-JIT, memory-bounded, fuel-capped WebAssembly MVP executor ([src/wasm_ext.hpp](../src/wasm_ext.hpp)) — **100% compliant with Apple App Store guidelines**.

### Option B — Static Native C++ Module (macOS / iOS / Android Native Apps)
For first-party or App Store native builds, register the exact same C++ functions statically via `lt_register_module` in [include/lantern.h](../include/lantern.h):

```cpp
static double bank_wrapper(const double* a, int n) { return n >= 2 ? bank_curve(a[0], a[1]) : 0.0; }
const LtExtEntry kEntries[] = { { "bank_curve", bank_wrapper } };
lt_register_module("locomotion_ext", kEntries, 1);
```

And bind in Wick with `extern "locomotion_ext" { fn bank_curve(ang_vel: num, speed: num): num }`. Native registrations resolve automatically before `.wasm` fallback, giving zero-overhead native execution on macOS/iOS App Store builds while keeping identical `.wick` gameplay code.
