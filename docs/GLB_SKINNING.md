# Lantern 1.4 Studio `.glb` Skinned Character Guide

Lantern 1.4 supports **zero-dependency glTF 2.0 binary (`.glb`) skinned characters** across WebGL2, macOS Metal, iOS Metal, and native CPU software rendering — with automatic retargeting from the **Lantern 1.3 Nintendo Motion Core** (`lt.actor_step`).

## 1. Export from Blender / Blockbench
- Format: **glTF Binary (`.glb`)**
- Rig: Up to **24 bones**, max 4 weights per vertex (`JOINTS_0`, `WEIGHTS_0`)
- Texture: Embed baseColor PNG/WebP directly in the `.glb`
- Place the file in your cartridge's `assets/` folder (e.g. `assets/hero.glb`)

## 2. Standard Bone Names for Automatic Motion Core Retargeting
Name your bones using standard Mixamo / Blender / VRM / Unity conventions (case/separator insensitive):
- `Pelvis` / `Hips` / `Root`
- `Spine`, `Chest` / `Spine2`, `Neck`, `Head`
- `LeftUpperArm`, `LeftForearm`, `RightUpperArm`, `RightForearm`
- `LeftUpLeg` / `LeftThigh`, `LeftLeg` / `LeftShin`, `RightUpLeg`, `RightLeg`
- Optional secondary springs: `Cape` / `Cloak` / `Scarf`, `Hair` / `Ponytail`

## 3. Three-Line Wick 0.8 Usage
```wick
let hero = lt.actor_create(0, 1.12)
let skel = lt.skel_load_glb("assets/hero.glb")

fn update(dt: num) {
  lt.actor_step(hero, dt, x, y, z, yaw, speed, swing, dash, 0)
  lt.actor_drive_skel(hero, skel)
}

fn draw() {
  // Pass tex = -1 (14th arg) to automatically bind the embedded .glb baseColor texture
  lt.skel_draw(skel, x, y, z, 0, yaw, 0, 1.12, 1.12, 1.12, 1, 1, 1, -1, 0)
}
```

## 4. Reference Generator (Compact Indexed glTF 2.0)
Generate a compact indexed (`UNSIGNED_SHORT` indices + normalized `UNSIGNED_BYTE` `WEIGHTS_0` + Sub-filtered 24-bit RGB PNG, ~20–33 KB) 14-bone skinned humanoid `.glb` with an embedded painted PNG texture (`sentinel`, `elder-maren`, `bram-merchant`, `orin-smith`, `obsidian-guardian`, `kora-keeper`, or `astrolabe-scout`):
```bash
python3 tools/build_studio_glb.py --style sentinel games/vale_of_embers/assets/shrine_sentinel.glb
python3 tools/build_studio_glb.py --style elder-maren games/vale_of_embers/assets/elder_maren.glb
python3 tools/build_studio_glb.py --style bram-merchant games/vale_of_embers/assets/bram_merchant.glb
python3 tools/build_studio_glb.py --style orin-smith games/vale_of_embers/assets/orin_smith.glb
python3 tools/build_studio_glb.py --style obsidian-guardian games/vale_of_embers/assets/obsidian_guardian.glb
python3 tools/build_studio_glb.py --style kora-keeper ../famemu-play/games/kora-night/assets/kora_keeper.glb
python3 tools/build_studio_glb.py --style astrolabe-scout ../famemu-play/games/wicklab/assets/astrolabe_scout.glb
```
