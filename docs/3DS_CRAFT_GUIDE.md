# Building 3DS-Grade Games with Lantern 1.0 & Wick 0.5 (The 3DS Craft Guide)

This guide defines the **exact rules, algorithms, rendering techniques, and performance budgets** used by Nintendo 3DS classics (such as *The Legend of Zelda: A Link Between Worlds* on the DMP PICA200 GPU) and exposed directly in **Lantern 1.0 + Wick 0.5**.

## 1. The 7 Rules of 3DS-Class Visual Polish

1. **Oblique Tilt-Forward Projection (`lt.camera_oblique`):**
   Pure top-down cameras only show the tops of heads and roofs. Use `lt.camera_oblique(ex, ey, ez, tx, ty, tz, 46, 36)` to apply a 34°–42° vertical oblique shear so players keep crisp 2D-grid movement while clearly seeing character faces, shields, arched doorways, and cottage facades.
2. **Warm-Sun / Cool-Shadow Hemisphere Lighting (`lt.hemi_light` + `lt.toon`):**
   Never use muddy black/gray ambient shadows. Pair a warm golden sun key (`1.06, 0.99, 0.84`) with a saturated cool emerald-sky bounce fill (`0.26, 0.46, 0.54`) and enable smooth-stepped PICA200 toon shading with Fresnel rim highlights: `lt.toon(3.5, 0.36, 0.32)`.
3. **4-Channel Terrain Splatting (`lt.terrain_splat`):**
   Avoid harsh rectangular floor seams. Blend sunlit meadow grass, golden-ochre dirt paths (with subtle contact darkening at path borders), stone plazas, and terracotta cliff faces smoothly per-pixel over a subdivided heightfield (`lt.terrain`).
4. **256×256 Painterly Textures with Trilinear Mipmaps (`lt.gen_texture`):**
   Every surface needs multi-tone painterly depth, mortar ambient occlusion, or wood/leaf brush strokes—sampled with bilinear filtering + mipmaps so surfaces stay silky at `1200×720` (3× Hi-DPI).
5. **Baked Per-Vertex AO & Soft Grounding Shadows (`lt.draw_fx` + `lt.shadow`):**
   Anchor every building, pedestal, fence, and tree with `ao_base = 0.35..0.45` so geometry darkens softly where it meets the terrain, and place `lt.shadow(x, y + 0.03, z, radius, 0.45)` under every moving character and foe.
6. **Animated Environmental Motion (`lt.water` + `wind_amp` + `lt.arc3d`):**
   Keep worlds alive with dual-layer scrolling cerulean water caustics + shoreline foam (`lt.water`), gentle vertex breeze sway on trees and bushes (`wind_amp = 0.035`), and additive glowing 3D sword arcs & shockwaves (`lt.arc3d`).
7. **Illustrated 3DS HUD (`lt.heart` + `lt.panel9`):**
   Use glossy ruby heart icons (`lt.heart`), a vertical energy/stamina vial (`lt.panel9(..., 3)`), and an illustrated parchment scroll minimap (`lt.panel9(..., 0)`) instead of raw flat boxes.

## 2. Wick 0.5 Language Capabilities for Studio-Scale Games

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
| **Modern 2D / HD-2D** | Lantern 1.0 | `1200×720` GPU | Painted sprites, dynamic lighting, particles, 2.5D |
| **3DS-Class 3D** | Lantern 1.0 | `1200×720` GPU | Full 3D action-adventures (*Vale of Embers 2.0*) |

## 4. Target Performance Budgets (Locked 60 FPS on Mobile & Web)

- **Triangle Budget:** 12,000–35,000 visible triangles/frame (characters 600–1,500 tris, props 80–400 tris).
- **Point Lights:** Up to 4 simultaneous dynamic point lights (`lt.point_light(0..3, ...)`), matching PICA200 hardware.
- **Game Feel Rule:** Always combine smooth circle-vs-bounds sliding movement, 0.20–0.28 s attack cadence, brief invulnerability frames + camera shake + haptics (`lt.rumble`) + synthesized audio feedback on every hit.
