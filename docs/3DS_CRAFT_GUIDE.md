# Handheld game feel with Lantern 1.2 and Wick 0.7

## The Vale of Embers 4.2 camera

The [original 3DS display](https://www.nintendo.com/eu/media/downloads/support_1/nintendo_3ds_14/Nintendo3DS_OperationsManual_UK.pdf#page=52) gave each eye 400×240 on top and used 320×240 for touch below. Use that upper-screen composition as a readability test. Famemu Play draws one 1200×720 view with a 400×240 logical HUD. It uses WebGL2 and a single input surface. For hardware context see the [PICA200 overview](https://www.3dbrew.org/wiki/GPU).

Play [the opening](https://play.famemu.aulenor.com/play/vale-of-embers) and compare [the Wick source](../games/vale_of_embers/main.wick). At rest on level ground, start with this camera inside `draw()`, using the hero’s position `px, py, pz`.

```wick
lt.camera_oblique(px, py + 10.8, pz + 4.48, px, py + 0.7, pz - 0.22, 34, 2)
```

The eye sits 10.1 units above the focus and 4.7 behind it. That gives a downward angle of about 65°. The last two arguments set the field of view and shear. At the bridge, subtract another `1.04 * smoothstep(2.0, 5.2, pz)` from both Z coordinates to frame the lantern crowns at spawn. Keep the bridge, both lanterns and the hero readable in one frame.

- **Travel.** Follow a damped focus point. Limit velocity lead to 1.15 units sideways and 1.25 along the path. Apply impact shake only to the eye so it cannot drag the next frame off course.
- **Combat.** Buffer the next slash for at least 160 ms, including during a hit pause. Each swing lasts 220 ms. The three cuts allow the next swing after 260, 230 and 380 ms respectively. A dash lasts 240 ms. Play the contact sound on impact so a missed swing sounds different.
- **Encounters.** Widen at the shrine relay. In the arena, aim 43% of the way from Iri to the Guardian and lift the camera as the Guardian rises. Make the landing signal visible before the wave arrives.
- **Verification.** From the Lantern root, run `node tests/vale_ember_relay_test.mjs` with the matching Play runtime. Then check the bridge, lantern dash and boss landing by eye at handheld size. The simulation alone cannot measure motion, frame pacing or audio latency.

## 1. The 9 Rules of True 3DS-Class Visual Polish

1. **Real Hand-Painted Image Assets + Auto-Generated Normal Maps (`lt.load_img`):**
   Procedural noise alone cannot match true hand-painted brushwork. Pack seamless `256×256` `.webp` / `.png` / `.jpg` textures right inside your `.lant` cartridge and load them with `let t_grass = lt.load_img("tex_grass.webp")`. Lantern 1.2 decodes them to WebGL2 `TEXTURE_2D` with trilinear mipmaps, up to **8× anisotropic filtering**, and **automatically generates a companion tangent-space Normal Map** (Sobel height-to-normal) so every brick mortar seam, cobblestone bevel, grass tuft, and ancient flagstone catches real per-pixel 3D directional sunlight!
2. **Real-Time `1024×1024` Directional Soft Shadow Mapping (`lt.shadows(true)`):**
   Enable `lt.shadows(true)` to run a dedicated `1024×1024` sun-space depth pass with **3×3 PCF (9-tap Percentage Closer Filtering)**. Cottages, oak trees, temple archways, pedestals, knights, and bosses cast warm, soft sunlight shadows across the splatted terrain — automatically respecting oblique camera tilt (`uSkewTan`) and wind sway (`uWindAmp`).
3. **Oblique Tilt-Forward Projection (`lt.camera_oblique`):**
   Use the travelling camera above for exploration. Keep screen north aligned with movement and test doorways and fences for occlusion.
4. **Warm-Sun / Cool-Shadow Hemisphere Lighting + ACES Filmic Grading (`lt.hemi_light`, `lt.toon`, `lt.bloom`):**
   Never use muddy black/gray ambient shadows. Pair a warm golden sun key (`1.06, 0.99, 0.84`) with a saturated cool emerald-sky bounce fill (`0.26, 0.46, 0.54`), enable smooth-stepped toon shading with Fresnel rim highlights (`lt.toon(3.5, 0.36, 0.32)`), and finish with `lt.bloom(0.24, 0.14)` for warm ACES filmic color grading without highlight clipping.
5. **4-Channel Terrain Splatting (`lt.terrain_splat`):**
   Avoid harsh rectangular floor seams. Blend hand-painted sunlit meadow grass, golden-ochre dirt paths (with subtle contact darkening at path borders), stone plazas, and terracotta cliff faces smoothly per-pixel over a subdivided heightfield (`lt.terrain`).
6. **Sculpted Multi-Part 3DS Props & Real `.OBJ` GPU Meshes (`lt.prop(0..15)` + `lt.load_mesh`):**
   Never ship raw single-primitive bosses or enemies. Pack custom Wavefront `.obj` meshes inside `.lant` and load them via `lt.load_mesh("model.obj")` (Lantern 1.2 uploads them directly to smooth-normal + baked-AO GPU VBOs), or use the 16 built-in sculpted 3DS props:
   - `0` Stone Cottage (pitched roof, chimney, glowing leaded windows) · `1` Carved Switch Pedestal · `2` Mossy Stone Fence · `3` 7-Lobe Layered Oak Tree · `4` Wooden Plank Bridge · `5` Travelling Hero · `6` Stepped Temple Archway · `7` Ornate Treasure Chest · `8` Terracotta Cliff Edge · `9` Cuttable Leafy Bush
   - `10` **Armored Horned Obsidian Guardian Golem Boss** · `11` **Meadow Slime** · `12` **Armored Shrine Sentinel Knight** · `13` **Blooming Meadow Flower Clump** · `14` **Carved Stone Torch Brazier** · `15` **Carved Dungeon Rune Pillar**
7. **Baked Per-Vertex AO & Soft Grounding Shadows (`lt.draw_fx` + `lt.shadow`):**
   Anchor every building, pedestal, fence, and tree with `ao_base = 0.35..0.45` so geometry darkens softly where it meets the terrain, and place `lt.shadow(x, y + 0.03, z, radius, 0.45)` under every moving character and foe.
8. **Animated Environmental Motion (`lt.water` + `wind_amp` + `lt.arc3d`):**
   Keep worlds alive with dual-layer scrolling cerulean water caustics + Fresnel shoreline foam (`lt.water`), gentle vertex breeze sway on trees, bushes, and flowers (`wind_amp = 0.035..0.06`), and additive glowing 3D sword arcs & shockwaves (`lt.arc3d`).
9. **Illustrated Hand-Painted 3DS HUD (`lt.draw_sprite_ui` + `lt.heart` + `lt.panel9`):**
   Draw real illustrated parchment maps, portraits, and item icons at 3× Hi-DPI with `lt.draw_sprite_ui(t_map, x, y, w, h, alpha)` alongside glossy ruby hearts (`lt.heart`) and vertical stamina vials (`lt.panel9(..., 3)`).

## 2. Wick 0.7 Language Capabilities for Studio-Scale Games

- **Asset Loaders with Graceful Fallback:** `lt.load_img("tex_grass.webp")` returns `-1` if an asset isn't packed yet (never hard-crashing pasted snippets), making `if t_grass < 0 { t_grass = lt.gen_texture(...) }` effortless.
- **Multi-File Modules:** Split large adventures into `world.wick`, `enemies.wick`, `hud.wick`, and `audio.wick` inside your `.lant` cartridge using `import "enemies.wick"`.
- **Compound Assignments on Variables & Record Fields:** Write clean physics and combat updates (`e.hp -= dmg`, `e.x += e.vx * dt`, `e.vx *= damp`, `stamina -= 0.35`).
- **3D Game Math Builtins:** `atan2`, `sign`, `round`, `dist`, `dist3`, `wrap_angle`, `smoothstep`, `pi`, `tau`.
- **Zero-Asset 48 kHz Procedural Synth:** stereo synthesizer (`lt.tone`, `lt.sfx`) for BGM sequencers and tactile sword/gem/secret/boss SFX without external WAV bloat.

## 3. Multi-Bit Engine Selection Guide

| Target Aesthetic | Engine | Resolution | Best For |
|---|---|---|---|
| **8-Bit Classic** | Ember 8 | `256×240` | Strict 6502 palette & tilemap action/platformers |
| **16-Bit Golden Era** | Ember 16 | `256×224` | Parallax pixel JRPGs, Mode-7 racers, shmups |
| **32-Bit Arcade 2D** | Ember 32 | `320×240` | High-sprite-count 2D action, bullet-hell, fighters |
| **Modern 2D / HD-2D** | Lantern 1.2 | `1200×720` GPU | Painted sprites, dynamic lighting, particles, 2.5D |
| **3DS-Class 3D** | Lantern 1.2 | `1200×720` GPU | Full 3D action-adventures (*Vale of Embers 4.2*) |

## 4. Target Performance Budgets (60 FPS target on mobile and web)

- **Cartridge assets.** Vale 4.1 packs its code and illustrations into 210,747 bytes. Check load time and texture memory on target devices when adding new assets.
- **Triangle Budget:** 15,000–40,000 visible triangles/frame (characters 600–1,800 tris, props 80–500 tris) + 1024×1024 shadow pass.
- **Point Lights:** Up to 4 simultaneous dynamic point lights (`lt.point_light(0..3, ...)`), in the Lantern shader.
- **Game Feel Rule:** Always combine smooth circle-vs-bounds sliding movement, 0.20–0.28 s attack cadence, brief invulnerability frames + camera shake + haptics (`lt.rumble`) + synthesized audio feedback on every hit.
