---
name: famemu-game-dev
description: Build, verify headlessly in WASM, and publish 3DS-class 3D or HD-2D games in Wick 0.6 + Lantern 1.1 for the Famemu Store (Web, iOS, macOS, Android). Use whenever building, debugging, optimizing, or shipping a Famemu/Lantern/Wick game.
---

# Famemu Game Developer Skill (Wick 0.6 + Lantern 1.1)

Follow this workflow to ship a Nintendo 3DS-grade game cleanly on your first pass, with deterministic headless verification and 1-command multi-platform publishing.

## Step 1: Read the Exact Spec
Never guess `lt.*` APIs or Wick syntax. Read `llms.txt` in this repo (or fetch `https://play.famemu.aulenor.com/llms.txt`).
Remember the top 4 Wick 0.6 syntax rules:
1. Use `elif`, NEVER `else if`.
2. Use `and` / `or` / `not`, NEVER `&&` / `||` / `!`.
3. Explicitly type-annotate every empty list: `let foes: list<Enemy> = []`.
4. Compound assignments (`+=`, `-=`, `*=`, `/=`) work on variables AND record fields (`e.hp -= dmg`).

## Step 2: Scaffold & Organize Multi-File Architecture
Use `node tools/famemu-cli/famemu.mjs init <dir> --template 3ds-zelda` or structure your game cleanly:
- `game.info` — `id`, `title`, `version`, `author`, `entry=main.wick`, `engine=1.1`
- `main.wick` — entry point with `fn update(dt: num)` and `fn draw()`
- `world.wick`, `combat.wick`, `hud.wick` — split complex logic via `import "world.wick"`
- `assets/` — seamless `256×256` `.webp`/`.png` textures (`11–25 KB` each), low-poly `.obj` models, `.wav` SFX

## Step 3: Enforce the 9 Rules of 3DS-Class Visual Craft
- **Real Hand-Painted Textures + Auto-Normal Maps:** Load packed `.webp`/`.png` assets with `lt.load_img("tex_grass.webp")` (and include `if tex < 0 { tex = lt.gen_texture(...) }` fallback so pasted Studio snippets never fail).
- **Real-Time Soft Shadows + ACES Grading:** Call `lt.shadows(true)` and `lt.bloom(0.24, 0.14)` in `draw()`.
- **ALBW Oblique Camera:** Use `lt.camera_oblique(cam_x, cam_y, cam_z, px, py + 0.75, pz - 0.8, 46, 36)`.
- **Warm Sun / Cool Bounce:** `lt.hemi_light(0.42, -1.0, 0.32, 1.06, 0.99, 0.84, 0.26, 0.46, 0.54)` + `lt.toon(3.5, 0.36, 0.32)`.
- **Sculpted Silhouettes:** Use custom `.obj` meshes (`lt.load_mesh`) or built-in `lt.prop(0..15)` (`prop 5` hero, `prop 10` horned golem boss, `prop 11` chu slime, `prop 12` armored knight, `prop 13` meadow flowers, `prop 14` torch brazier, `prop 15` rune pillar).
- **Illustrated HUD:** Draw hand-painted maps/portraits with `lt.draw_sprite_ui(...)`, glossy hearts with `lt.heart(...)`, and RPG panels with `lt.panel9(...)`.
- **Full Multi-Platform Controls:** Support keyboard/gamepad (`lt.key("up"/"down"/"left"/"right"/"z"/"x"/"return")`) AND touch/mouse (`lt.touch_down()`, `lt.touch_x()`, `lt.touch_y()`).

## Step 4: Deterministic Headless WASM Verification (Mandatory Before Publishing)
Run:
```bash
node tools/famemu-cli/famemu.mjs check <dir> --frames 120
```
This compiles `main.wick` + imports inside the real `lantern-studio.wasm` binary, verifies every referenced asset exists in the `.lant` package, simulates 120 frames with synthetic movement/action/start inputs, and confirms:
- Zero compiler or runtime errors
- 3DS GPU pipeline active (`is3dsGpu: true`)
- Cartridge under size budget (`< 1 MB` recommended)

## Step 5: Publish Once → Live on Web, iOS, macOS, and Android
```bash
node tools/famemu-cli/famemu.mjs publish <dir> \
  --summary "Your player-facing game pitch" \
  --controls "WASD/Arrows move · Space/Click Slash · Shift Dash"
```
This packs a CRC-32 verified `LANTPKG1` `.lant` cartridge and publishes it to `https://play.famemu.aulenor.com/api/publish`, returning the instant-play Web link AND adding it to the live Famemu Store catalog consumed by native iOS, macOS, and Android apps.
