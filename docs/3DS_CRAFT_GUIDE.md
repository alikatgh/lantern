# Building 3DS-Grade Games with Lantern 1.1 & Wick 0.6 (The 3DS Craft Guide)

This guide defines the **exact rules, algorithms, rendering techniques, asset pipelines, and performance budgets** used by Nintendo 3DS classics (such as *The Legend of Zelda: A Link Between Worlds* on the DMP PICA200 GPU) and exposed directly in **Lantern 1.1 + Wick 0.6**.

## 1. The 9 Rules of True 3DS-Class Visual Polish

1. **Real Hand-Painted Image Assets + Auto-Generated Normal Maps (`lt.load_img`):**
   Procedural noise alone cannot match true hand-painted brushwork. Pack seamless `256×256` `.webp` / `.png` / `.jpg` textures right inside your `.lant` cartridge and load them with `let t_grass = lt.load_img("tex_grass.webp")`. Lantern 1.1 decodes them to WebGL2 `TEXTURE_2D` with trilinear mipmaps, up to **8× anisotropic filtering**, and **automatically generates a companion tangent-space Normal Map** (Sobel height-to-normal) so every brick mortar seam, cobblestone bevel, grass tuft, and ancient flagstone catches real per-pixel 3D directional sunlight!
2. **Real-Time `1024×1024` Directional Soft Shadow Mapping (`lt.shadows(true)`):**
   Enable `lt.shadows(true)` to run a dedicated `1024×1024` sun-space depth pass with **3×3 PCF (9-tap Percentage Closer Filtering)**. Cottages, oak trees, temple archways, pedestals, knights, and bosses cast warm, soft sunlight shadows across the splatted terrain — automatically respecting oblique camera tilt (`uSkewTan`) and wind sway (`uWindAmp`).
3. **Oblique Tilt-Forward Projection (`lt.camera_oblique`):**
   Pure top-down cameras only show the tops of heads and roofs. Use `lt.camera_oblique(ex, ey, ez, tx, ty, tz, 46, 36)` to apply a 34°–42° vertical oblique shear so players keep crisp 2D-grid movement while clearly seeing character faces, shields, arched doorways, and cottage facades.
4. **Warm-Sun / Cool-Shadow Hemisphere Lighting + ACES Filmic Grading (`lt.hemi_light`, `lt.toon`, `lt.bloom`):**
   Never use muddy black/gray ambient shadows. Pair a warm golden sun key (`1.06, 0.99, 0.84`) with a saturated cool emerald-sky bounce fill (`0.26, 0.46, 0.54`), enable smooth-stepped PICA200 toon shading with Fresnel rim highlights (`lt.toon(3.5, 0.36, 0.32)`), and finish with `lt.bloom(0.24, 0.14)` for Nintendo-warm ACES filmic color grading without highlight clipping.
5. **4-Channel Terrain Splatting (`lt.terrain_splat`):**
   Avoid harsh rectangular floor seams. Blend hand-painted sunlit meadow grass, golden-ochre dirt paths (with subtle contact darkening at path borders), stone plazas, and terracotta cliff faces smoothly per-pixel over a subdivided heightfield (`lt.terrain`).
6. **Sculpted Multi-Part 3DS Props & Real `.OBJ` GPU Meshes (`lt.prop(0..15)` + `lt.load_mesh`):**
   Never ship raw single-primitive bosses or enemies. Pack custom Wavefront `.obj` meshes inside `.lant` and load them via `lt.load_mesh("model.obj")` (Lantern 1.1 uploads them directly to smooth-normal + baked-AO GPU VBOs), or use the 16 built-in sculpted 3DS props:
   - `0` Hyrule Stone Cottage (pitched roof, chimney, glowing leaded windows) · `1` Carved Switch Pedestal · `2` Mossy Stone Fence · `3` 7-Lobe Layered Zelda Oak Tree · `4` Wooden Plank Bridge · `5` Expressive ALBW Hero · `6` Stepped Temple Archway · `7` Ornate Treasure Chest · `8` Terracotta Cliff Edge · `9` Cuttable Leafy Bush
   - `10` **Armored Horned Obsidian Guardian Golem Boss** · `11` **Expressive Zelda Chu/Slime** · `12` **Armored Shrine Sentinel Knight** · `13` **Blooming Meadow Flower Clump** · `14` **Carved Stone Torch Brazier** · `15` **Carved Dungeon Rune Pillar**
7. **Baked Per-Vertex AO & Soft Grounding Shadows (`lt.draw_fx` + `lt.shadow`):**
   Anchor every building, pedestal, fence, and tree with `ao_base = 0.35..0.45` so geometry darkens softly where it meets the terrain, and place `lt.shadow(x, y + 0.03, z, radius, 0.45)` under every moving character and foe.
8. **Animated Environmental Motion (`lt.water` + `wind_amp` + `lt.arc3d`):**
   Keep worlds alive with dual-layer scrolling cerulean water caustics + Fresnel shoreline foam (`lt.water`), gentle vertex breeze sway on trees, bushes, and flowers (`wind_amp = 0.035..0.06`), and additive glowing 3D sword arcs & shockwaves (`lt.arc3d`).
9. **Illustrated Hand-Painted 3DS HUD (`lt.draw_sprite_ui` + `lt.heart` + `lt.panel9`):**
   Draw real illustrated parchment maps, portraits, and item icons at 3× Hi-DPI with `lt.draw_sprite_ui(t_map, x, y, w, h, alpha)` alongside glossy ruby hearts (`lt.heart`) and vertical stamina vials (`lt.panel9(..., 3)`).

## 2. Wick 0.6 Language Capabilities for Studio-Scale Games

- **Asset Loaders with Graceful Fallback:** `lt.load_img("tex_grass.webp")` returns `-1` if an asset isn't packed yet (never hard-crashing pasted snippets), making `if t_grass < 0 { t_grass = lt.gen_texture(...) }` effortless.
- **Multi-File Modules:** Split large adventures into `world.wick`, `enemies.wick`, `hud.wick`, and `audio.wick` inside your `.lant` cartridge using `import "enemies.wick"`.
- **Compound Assignments on Variables & Record Fields:** Write clean physics and combat updates (`e.hp -= dmg`, `e.x += e.vx * dt`, `e.vx *= damp`, `stamina -= 0.35`).
- **3D Game Math Builtins:** `atan2`, `sign`, `round`, `dist`, `dist3`, `wrap_angle`, `smoothstep`, `pi`, `tau`.
- **Zero-Asset 48 kHz Procedural Synth:** 10-voice stereo synthesizer (`lt.tone`, `lt.sfx`) for BGM sequencers and tactile sword/gem/secret/boss SFX without external WAV bloat.

## 3. Multi-Bit Engine Selection Guide

| Target Aesthetic | Engine | Resolution | Best For |
|---|---|---|---|
| **8-Bit Classic** | Ember 8 | `256×240` | Strict 6502 palette & tilemap action/platformers |
| **16-Bit Golden Era** | Ember 16 | `256×224` | Parallax pixel JRPGs, Mode-7 racers, shmups |
| **32-Bit Arcade 2D** | Ember 32 | `320×240` | High-sprite-count 2D action, bullet-hell, fighters |
| **Modern 2D / HD-2D** | Lantern 1.1 | `1200×720` GPU | Painted sprites, dynamic lighting, particles, 2.5D |
| **3DS-Class 3D** | Lantern 1.1 | `1200×720` GPU | Full 3D action-adventures (*Vale of Embers 3.0*) |

## 4. Target Performance Budgets (Locked 60 FPS on Mobile & Web)

- **Cartridge Asset Budget:** Keep `.webp` 256×256 textures to `11–20 KB` each so a complete hand-painted 3DS game (`vale-of-embers.lant`) ships under **~180 KB total**!
- **Triangle Budget:** 15,000–40,000 visible triangles/frame (characters 600–1,800 tris, props 80–500 tris) + 1024×1024 shadow pass.
- **Point Lights:** Up to 4 simultaneous dynamic point lights (`lt.point_light(0..3, ...)`), matching PICA200 hardware.
- **Game Feel Rule:** Always combine smooth circle-vs-bounds sliding movement, 0.20–0.28 s attack cadence, brief invulnerability frames + camera shake + haptics (`lt.rumble`) + synthesized audio feedback on every hit.
