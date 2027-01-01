# Changelog — lantern & wick

All notable changes to the engine and its language. Format inspired by
[Keep a Changelog](https://keepachangelog.com/); versioning is informal
while the stack is pre-1.0 (`engine=0.7` in `.lant` manifests).

## [Unreleased]

### Lantern 3.6.1 Iri's Route-Bark True-Compass Birch Cartography & Grounded Northern Hearth Folklore Rewrite

- **Compass-Truthful Hand-Inked Birch-Bark Map (`games/vale_of_embers/atlas.wick`, `world_ext.wick`, `lantern-gpu.js`)**: Replaced the inaccurate dark-navy flowchart with **Iri's Route-Bark**—a hand-cut birch-bark scroll derived 1:1 from real N/S/E/W exits (straight south from Twin-Lamp Alaas to Red-Ochre Sand-Bluffs, fixed north/south polarity between Kettle-Well Village → Rime-Scour Snow-Ridge → Permafrost Ice-Cellar, aligned south dungeon archways in Zones 5 & 7, dedicated **SMOKE-SIDE** charred soot-bark inset for the mirror realm, eastern river bank, `N` compass needle, gold seal pips, zero orphan floating dots, and luma-aware letterpress ink in `lantern-gpu.js`).
- **Grounded Sakha / Northern Hearth Folklore Voice (`mode_data.wick`, `world_ext.wick`, `dungeons_full.wick`, `lens.wick`, `main.wick`, `online_modes.wick`, `tools_weave.wick`)**: Stripped generic fantasy names and tutorial-bot exposition across all 16 regions, 7 bosses (`Khoro`, `Chugun`, `Nalim`, `Kolkun`, `Slyuda`, `Oymya`, `Kul-Toyon`), Zone 2 boss (`Kharai, Soot-Kettle`), 4 distinct village voices (`Bridge Warden`, `Bram`, `Orin`, `Granny Maren`), timber road posts, and Iri's Courier Pack journal.
- **Distinct Human Voices Across All Flagship Titles, Storefront & Apple Metal Letterpress Ink (`kora-night`, `bitlab`, `wicklab`, `catalog.mjs`, `en.json`, `index.html`, `LanternMetalRenderer.swift`)**: Rewrote `Kora Night` (terse high-pass monastic watch with monk Lobsang, frozen yak-butter bowls, and juniper smoke), `BitLab 8080` (1977 JPL night-shift flight-controller radio chatter at `03:14Z`), `WickLab 3D` (island clockmaker Old Kestrel's jammed brass sundial & chalk door notes), and Famemu Play storefront/Studio copy; added matching luma-aware letterpress ink rendering (`luma >= 0.46`) to `LanternMetalRenderer.swift` on native macOS/iOS Metal.

### Lantern 3.6.0 WASM SIMD 128, WebGL2 & Apple Metal GPU Instancing, Opt-In WebGPU WGSL Backend, Zero-Build TypeScript Checking & Famemu Play UI Polish

- **WebAssembly SIMD 128 + Bulk Memory (`famemu-play/scripts/build-wasm.py`, `lantern-media.wasm`, `ember-all.wasm`)**: Recompiled both browser WASM runtimes with WASI SDK 35 (`-O3 -msimd128 -mbulk-memory -mnontrapping-fptoint -msign-ext`), verified live `0xFD` SIMD instructions inside both binaries, and synced `RUNTIME_SHA` across `famemu-play/public/sdk/famemu.mjs` and `lantern/tools/famemu-cli/famemu.mjs`.
- **GPU Instanced Rendering Across WebGL2 & Apple Metal (`famemu-play/public/js/lantern-gpu.js`, `famemu-physical-handheld-20261102/Sources/famemu/LanternMetalRenderer.swift`)**: Added `VS_SHADOW_INST` / `VS_3D_INST` / `FS_3D_INST` (`gl.drawArraysInstanced`, 24-float per-instance VBO) on WebGL2 and `InstanceData` / `v_shadow_3d_inst` / `v_lantern_3d_inst` (`drawPrimitives(..., instanceCount:)`) on native macOS/iOS Metal—collapsing repeated trees, bushes, rocks, flowers, pillars, and world props into single hardware draw calls across both Shadow Pass and Main Lit Pass.
- **Opt-In WebGPU WGSL Renderer Backend (`famemu-play/public/js/lantern-webgpu.js`, `engines.js`)**: Added a zero-dependency WebGPU WGSL renderer (`LanternWebGpuRenderer`, storage-buffer instancing, native `[0, 1]` WebGPU depth projection, `detectWebGpuSupport()`) selectable via `?renderer=webgpu` while keeping the full-featured WebGL2 GPU-instanced renderer as the automatic default.
- **Zero-Build TypeScript Typechecking & Automated Coverage (`famemu-play/tsconfig.json`, `types/env.d.ts`, `tests/webgpu-and-instancing.test.mjs`)**: Added JSDoc + `checkJs` `tsc --noEmit` verification across all 8 core browser runtime modules (`0` errors) and expanded automated tests to **90/90 PASS** (WASM SIMD bytecode verification, instancing batch collapse, and WebGPU WGSL/depth checks).
- **Famemu Play Multi-View UI Polish (`public/workspace.css`, `public/player.css`, `public/js/app.js`, `public/index.html`, `catalog.mjs`)**: Replaced the orphan 8th shelf card with a balanced 8-column desktop cartridge shelf (`4×2` tablet, snap rail mobile); moved engine labels out of cover corners into card metadata so game art stays unobstructed; aligned card footers on a single baseline; replaced legacy cover thumbnails with fresh sculpted renders; harmonized `/modes` and Play Theater (`player.css`) on the warm matte-obsidian + warm-paper + vermilion token system with molded hardware keycaps and clean neutral vs. primary hover hierarchy.

### Lantern 3.5.0 Ground-Locked 2-Bone IK Locomotion, Waist-Pivoted Rig, Articulated Ankle Flex & Coupled Steering

- **Exact Ground-Locked Analytical 2-Bone IK (`src/motion.hpp`, `tests/motion_ext_test.cpp`)**: Replaced piecewise cosine stance Euler curves with a strictly linear world-locked stance foot trajectory (`evalGroundLockedFoot` + `groundLockedStrideLen = sweep * sc / duty`) targeting the ankle joint (`L1=0.295, L2=0.265`, sole offset `0.105`)—cutting full-sprint planted foot slip to **`0.0166 u`** with exact **`0.0000 u`** floor grounding, blended inverted-pendulum walk vault vs. spring-mass run pogo with true airborne flight, terrain-slope heel-strike/flat-stance/toe-off ankle pitch, rolling-peak stop-skid detection, and zero-spike idle/run transitions.
- **Waist-Pivoted Torso, Floor-Anchored Squash & Articulated Boots (`famemu-play/public/js/char-rig.js`, `LanternMetalRenderer.swift`, `src/skeleton.hpp`)**: Fixed `char-rig.js` so `hero.torso` and `knight.torso` hinge cleanly at waist height (`y = 0.685`) instead of the floor (`y = 0`)—eliminating hip shearing during sprint leans and carving turns; anchored `squashY` to the floor (`y = 0`) on both WebGL2 and Apple Metal so landing/braking squash never lifts boots; split Iri's lower leg into articulated `shinUpper` + ankle-pivoted `foot` (`lAnklePitch`/`rAnklePitch`); raised Iri's tunic hem slightly (`y = 0.510`) for crisp overhead leg readability; and normalized `.glb` pelvis offsets in `skeleton.hpp` (`invSc`) to eliminate double-scaled bounce.
- **Coupled Turn-Arc Steering & Pivot-Skid Feel (`games/vale_of_embers/main.wick`)**: Coupled directional acceleration to facing alignment with a crisp 180° pivot-skid brake + dust burst on sharp reversals, smooth walk-to-sprint ramp (`5.35 u/s`), and fixed rolling-peak stop-skid dust puffs.

### Lantern 3.4.0 Metal Shadow Skew/Wind & 9-Tap Bokeh Parity, Wind Waker Water Glints, 151 Apple Hardened C++ Checks & 7-Dungeon Elemental FX

- **Optical & Shadow Lockstep (`LanternMetalRenderer.swift`, `lantern-gpu.js`)**: Matched Metal's directional shadow pass (`v_shadow_3d`, `v_shadow_skinned`) to WebGL2's exact oblique skew and foliage wind sway; upgraded Metal's overhead miniature diorama tilt-shift (`f_post_diorama`) to WebGL2's 9-tap circular bokeh kernel; and added *Wind Waker*-style directional sun-specular water glints across both WebGL2 and Metal (`mode == 2`).
- **Hardened Native Apple C++ Runtime Coverage (`Tests/FamemuEngineTests/LanternHarness/main.cpp`)**: Added end-to-end native C++ tests verifying compact indexed glTF 2.0 `.glb` loading (`UNSIGNED_SHORT` indices + normalized `UNSIGNED_BYTE` `WEIGHTS_0`), `lt.actor_drive_skel`, `lt.actor_bone_x` readback, `GPU_SKEL_MESH_REG` / `GPU_SKEL_DRAW` / `GPU_SKEL_GLB_TEX` command emission, and clean `skipSw` reset across consecutive sessions (**`151/151` Apple C++ checks PASS**).
- **7-Dungeon Elemental Atmospheres & Cross-Title Gameplay Juice (`dungeons_full.wick`, `online_modes.wick`, `kora-night`, `bitlab`, `wicklab`)**:
  - *Vale of Embers*: Distinct deterministic atmospheric particle systems across all 7 dungeons (spores, magma cinders, aqua bubbles, brass sparks, violet prism motes, frostvault snow, eclipse ash) + Hollow Sovereign Phase II / Final Phase HUD bar labels.
  - *Kora Night*: Four-Fold Clockwise Kora Blessing (`+10` Merit, `+5` score when spinning all 4 cardinal prayer wheels clockwise in sequence) + luminous Himalayan moonlit halo shifting to warm dawn gold.
  - *BitLab 8080*: Earth Deep Space Network (`DSN-GOLDSTONE`, `DSN-CANBERRA`, `DSN-MADRID`) telemetry logs + live 3D Carry/Zero flag beacon rings on the front bezel.
  - *WickLab 3D*: Expanding sky-tinted harmonic wave sweeping outward from the central Sundial on time-of-day shifts + curling chimney smoke rising from the Keeper's Cottage.

### Lantern 3.0.0 Full 7-Character Studio `.glb` Cast, Exact Parametric Metal `ARC3D` Rings, Multi-Pass Bloom, Resculpted Metal Iri & Deep Living Worlds

- **7 Compact Indexed 14-Bone Studio `.glb` Characters (`tools/build_studio_glb.py`, `vale_of_embers`, `wicklab`, `kora-night`)**: Upgraded `build_studio_glb.py` with lossless 24-bit RGB Sub-filtered PNG encoding and seamless shoulder-blended 14-bone rigs, adding 4 new bespoke studio `.glb` models alongside `shrine_sentinel.glb`, `elder_maren.glb`, and `kora_keeper.glb`:
  - `bram_merchant.glb` (`21.7 KB`): Hearthhaven tool merchant in emerald cap & woven tunic carrying his glowing brass merchant lantern (`lt.BONE_HAND_L`).
  - `orin_smith.glb` (`20.8 KB`): Master blacksmith in scorched riveted leather apron swinging his forged iron hammer (`lt.BONE_HAND_R`) with anvil sparks.
  - `obsidian_guardian.glb` (`27.4 KB`): Towering horned Obsidian Sanctum Boss driven live by `a_boss` with molten fist embers (`lt.BONE_HAND_L`/`R`) and dynamic Phase II HUD banner.
  - `astrolabe_scout.glb` (`20.1 KB`): WickLab 3D celestial explorer in indigo hood & cerulean coat carrying a glowing Golden Astrolabe Compass Staff (`lt.BONE_HAND_R`).
- **Native Apple Metal Optical Lockstep & Exact Parametric `ARC3D` (`LanternMetalRenderer.swift`, `lantern-gpu.js`)**:
  - **Exact Parametric `ARC3D` on Metal**: Upgraded `v_lantern_3d`, `f_lantern_3d`, and `makeArcUnitMesh` (48 segments) to evaluate exact `(rIn..rOut, a0..a1)` per draw call with seamless 360° closed rings vs tapered slash crescents—matching WebGL2 pixel-for-pixel on boss shockwaves, arena inlays, sword arcs, gust countdown gauges, and Saturn rings.
  - **Multi-Pass Saturation-Boosted Dual-Kawase Bloom & Resculpted Metal Iri**: Upgraded Metal's selective bloom to saturation-boosted extraction (`luma + sat * 0.28`) + 3-pass wide Kawase blur + emissive HDR lift, and resculpted Metal Iri's puff shoulders, curved cream capelet above her coat V-neck, swept ginger bangs + high ponytail bun, and angled heraldic ember shield.
  - **Volumetric Daytime Sunbeams**: Added subtle Ghibli-style diagonal god-rays radiating from the upper-right sun disc across daytime/sunset skies on both WebGL2 and Native Apple Metal.
- **Deep Living Worlds & Interactive Lore Across All 4 Flagship Games**:
  - *Vale of Embers*: Full 5-`.glb` cast (`shrine_sentinel`, `elder_maren`, `bram_merchant`, `orin_smith`, `obsidian_guardian`), curling chimney smoke on Bram's Shop & Orin's Smithy, rising forge embers, interactive carved story waystones across Highvale & Undervale Zones 4–8, and `warp_boss` host verification shortcut (`vale-of-embers.lant` = `961,127 B`).
  - *Kora Night*: Diegetic 8-petal golden Merit Lotus ring blooming around the Stupa plinth (`1 petal / 12.5 Merit`), rising golden butter-lamp embers, wind-tilted blizzard streaks, and golden dawn victory fireflies.
  - *BitLab 8080*: Smooth spring-animated 3D toggle keycaps, animated 3D copper-bus data-packet pulses traveling `REG A/B → ALU OUT`, 8 live telemetry oscilloscope bars, and a rotating 3D deep-space radar dish tracking Probe 8080.
  - *WickLab 3D*: Live 14-bone `astrolabe_scout.glb` with glowing Astrolabe Staff, counter-orbiting Celestial Orrery, glowing stepping stones toward the active Phase Shrine, and 3-page interactive Keeper's Cottage door journal.

### Lantern 2.6.0 Compact Indexed `.glb` Skinning + Elder Maren Studio Model, Procedural Atmospheric Skies & Micro-Relief Parity, and Living World Storytelling

- **Indexed glTF 2.0 `.glb` Compression (~3.8× Smaller) & Live 14-Bone `elder_maren.glb` (`tools/build_studio_glb.py`, `games/vale_of_embers/assets/elder_maren.glb`, `main.wick`, `world_ext.wick`)**: Upgraded `build_studio_glb.py` to emit deduplicated indexed glTF 2.0 (`UNSIGNED_SHORT` indices + normalized `UNSIGNED_BYTE` `WEIGHTS_0`), cutting 14-bone studio `.glb` payloads by ~3.8× (`shrine_sentinel.glb` `115 KB → 30.4 KB`, `kora_keeper.glb` `118 KB → 33.2 KB`, freeing `~145 KB` across `kora-night.lant` and `vale-of-embers.lant`!). Added `--style elder-maren` (`23.8 KB`, midnight-azure pointed sage hood, silver hair, sapphire forehead sigil, gilded stole, starry cloak) wired live onto Elder Maren (`a_npc_maren` → `lt.actor_drive_skel` + `lt.skel_draw`) with her Motion Core hand-held glowing Sapphire Ember Staff + orbiting arcane ring.
- **Procedural Atmospheric Sky Domes, Anti-Banding Dither, Metal Normal-Relief & Plush Sculpted Props (`famemu-play/public/js/lantern-gpu.js`, `famemu-physical-handheld-20261102/Sources/famemu/LanternMetalRenderer.swift`)**: Added synchronized procedural daytime painterly cumulus clouds + sun halo and night twinkling starfields + alpine aurora ribbons (with anti-banding dithering) across both WebGL2 and Native Apple Metal; added screen-space derivative micro-relief normal perturbation (`dfdx`/`dfdy`) and WickLab central stone sundial apron to Metal; and upgraded Metal's `makePropMesh` (`100..115`) to plush Nintendo 3DS / *Link's Awakening* multi-tiered cottages (quoins, leaded windows, teal shutters, flowerboxes), 8-ribbed bronze Sun Altars, 6-lobe oak trees, 5-lobe ruby-berry bushes, individual-plank bridges with brass finials, gold-inlaid Sun Gates, domed riveted chests, and glossy top-sprout Chu Slimes.
- **Living World Storytelling Across All 4 Flagship Games (`vale_of_embers`, `kora-night`, `bitlab`, `wicklab`)**:
  - *Vale of Embers*: Multi-page cycling lore for Bram, Orin, Elder Maren, and the Sun Gate Sentinel; 3 carved glowing Hearthhaven Trail Waystones (North Weald, West Marsh, South-East Frostspire); deterministic Orin blacksmith anvil sparks synced to his hammer strikes; Obsidian Guardian Phase 2 shell-crack taunt; and Elder Maren's victory epilogue proclamation.
  - *Kora Night*: Rotating Himalayan prayer-wheel sutras on `spin_wheel`, radiant 8-spoke spinning golden Dharma Wheel behind the Stupa crown at `merit >= 50`, twin rising sandalwood incense censers flanking the North Gate, and a warm golden 3/4 Dawn Victory orbit on completion.
  - *BitLab 8080*: Deep-space 3D Ringed Saturn framing Probe 8080, 6 illuminated Chapter-Progress Relay LEDs along the rear brass rail, and an ascending cerulean Earth-link radio beam upon rescuing Probe 8080.
  - *WickLab 3D*: Engraved golden brass Sundial Gnomon & compass ring crowning the central pedestal, 3D shimmering Starlight Aurora arcs during `tod == 2`, and poetic sky-alignment guidance.
- **Verified End-to-End**: `86/86` `famemu-play` tests, `13/13` Vale campaign tests, `145/145` Apple hardened Lantern C++ checks, `12/12` Apple `FamemuNetplayTests`, and full dual-backend `1200×720` Chromium WebGL2 + Native Apple Metal visual QA across all 4 official `.lant` cartridges.

### Lantern 2.2.0 Native Metal Box/Sphere UV Parity, Lived-In Hearthhaven Village & Cinematic Kora Night Title

- **Native Apple Metal Box/Sphere UV Parity & Refined Ember Wisps (`LanternMetalRenderer.swift`, `FamemuApp.swift`)**: Fixed `appendBox` and `appendSphere` UV generation in `LanternMetalRenderer.swift` so BitLab's copper PCB circuit traces, Kora Night's carved stone-brick stupa plinth and walkways, and Sunken Shrine's dungeon masonry render with full hand-painted texture fidelity on macOS and iOS Metal; refined Ember Wisps (`kind 23`) to delicate flame-tailed spirits; and added `--cmd <vale_cmd>` scripted snapshot support to `--lanternsnap`.
- **Lived-In Hearthhaven Village & HUD Clarity (`vale_of_embers/world_ext.wick`, `main.wick`, `online_modes.wick`)**: Added Bram's striped emerald market stall, Orin's glowing blacksmith forge & anvil, Elder Maren's north sanctuary arch with twin 5-bone GPU-skinned welcome banners, drifting village fireflies, cleaner south rift-gate plaza framing, and fixed top-center zone banner overlap when entering Zones 3–16.
- **Kora Night Cinematic Title Orbit (`famemu-play/games/kora-night/main.wick`)**: Added a gentle sinusoidal camera orbit across Mount Kora's lantern-lit courtyard and 14-bone `.glb` Keeper on the title screen.

### Lantern 2.1.0 WebGL2 Atmosphere Polish, Cross-Session Apple GPU Reset Fix & Expanded Automated Verification

- **WebGL2 Shader & WickLab Emerald Island Parity (`famemu-play/public/js/lantern-gpu.js`)**: Added soft cel hair/armor specular highlight sheen (`uMode == 6`) and warm golden sunrise horizon mist lift (`FS_SKY`), and fixed `uTerrainSeed < 10.5` island grass tinting + central sundial courtyard stonework so WickLab 3D renders with the exact lush emerald vibrancy of native Apple Metal.
- **Hardened Apple Cross-Session GPU Isolation (`famemu-physical-handheld-20261102/Sources/FamemuEngine/Lantern/src/gpu_tap.hpp`, `lantern_runtime.cpp`)**: Reset `gpuTap().skipSw = false` inside `gpuTapResetAll()` and invoked `gpuTapResetAll()` on every Lantern session open-failure and close so switching from a Metal 3DS cartridge to a software-rendered cartridge never leaks GPU fast-path state.
- **Expanded Automated Verification (`char-rig.test.mjs`, `motion-and-ext.test.mjs`, `LanternHarness/main.cpp`)**: Added automated tests verifying calm-dialogue sword sheathing (`equip | 16`), bundled 14-bone `kora_keeper.glb` parsing + embedded PNG validation, and native Apple C++ hardened runtime support for Lantern 1.4 manifests, multi-file `import`, compound operators (`+=`, `-=`, `*=`, `/=`), `tau`, `import` path-escape refusal, and GPU command-stream emission (`145/145` Apple checks, `86/86` `famemu-play` tests, `13/13` Vale campaign tests).

### Lantern 2.0.0 Complete Native Apple Metal Visual Parity (4-Channel Terrain Textures, 4-Expression Animated Faces, Full 7-Boss & NPC Cast, Volumetric Light Halos & Sunlit Butterflies)

- **Hand-Painted 4-Channel Terrain Splatting on Apple Metal (`LanternMetalRenderer.swift`)**: Bound real `.lant` `tGrass`, `tDirt`, `tStone`, and `tCliff` `MTLTexture`s across fragment slots 1–4 for `GPU_TERRAIN_SPLAT` (`mode == 1`) with tiled brushstroke grass, winding ochre paths, Sun Gate & Hearthhaven cobblestone aprons, angle-of-repose rocky cliff strata, capillary shoreline wetness, and rolling sunlit cloud shadows.
- **4-Expression Dynamic Face Atlases & Refined Anime Proportions (`LanternMetalRenderer.swift`)**: Upgraded `makePaintedFaceTex` to a `1024×256` 4-expression Nintendo face atlas (`Neutral Smile`, `Battle Focus Grit`, `Hurt Wince`, `Natural Periodic Blink`) driven live by `uvRect` uniforms, refined Iri's face proportions, swept asymmetric ginger bangs, and tailored cream mantle, and added cel hair/metal specular highlights on `mode == 6`.
- **Full Sculpted Cast & Living World FX on Metal (`LanternMetalRenderer.swift`, `FamemuApp.swift`)**: Built distinct sculpted silhouettes for all 7 dungeon & sanctum bosses (`kind 2, 30..35`: Bramble Wyrm antlers, Sunken Leviathan aquatic fins, Tempest Automaton spinning brass gears, Mirror Warden orbiting amethyst prisms, Glacier Matriarch 5-spike frost crown, Hollow Sovereign twin-realm eclipse crown), detailed horned Sentinel Knights (`40, 41`), Bram's merchant backpack/bedroll, Orin's scorched blacksmith apron + swinging iron hammer, Elder Maren's sapphire collar + glowing Ember Staff, additive volumetric point-light halos (`mode == 5`), sculpted twin-winged monarch/morpho meadow butterflies, and `--lanternsnap --pause` CLI visual verification across all 4 official `.lant` cartridges.

### Lantern 1.9.0 Studio `.glb` Himalayan Keeper, Dungeon Lighting Fix, Full-Campaign Storytelling & 3D Landmarks Across All 4 Official Games

- **Kora Night 14-Bone Studio `.glb` Keeper & 5-Bone Skinned Prayer Flags (`tools/build_studio_glb.py`, `games/kora-night/main.wick`, `assets/kora_keeper.glb`)**: Extended `build_studio_glb.py` with profile-aware smooth normals and `--style kora-keeper` (`118 KB`, `2,088` verts, `14` bones, embedded painted knitted Himalayan cap, serene face, saffron shawl & mala beads, crimson-maroon pleated kasaya robe with golden lotus brocade hem); wired live Motion Core driving (`lt.actor_drive_skel` + `lt.skel_draw`), twin 5-bone GPU-skinned wind-whipped Tibetan prayer banners, and spiraling golden lotus petals on Dharma Bell resonance.
- **Vale of Embers Full-World Storytelling, Dungeon Lighting Fix & Courier's Field Journal (`dungeons_full.wick`, `online_modes.wick`, `world_ext.wick`, `lens.wick`, `main.wick`)**: Fixed the inverted upward `hemi_light` sun direction (`+0.85` → `-0.92`) across all 7 dungeons and the Ember Arena; added first-arrival chronicles for all 6 Highvale & Undervale regions, pre-fight and post-victory lore for all 7 dungeon bosses with elemental slam danger reticles, proximity-guarded 3/4 story camera focus, unobstructed Ember Atlas zoom-out, and an upgraded Pause **Courier's Field Journal** displaying active chapter, seals, wisps, heart shards, discovered places, and latest chronicle note.
- **BitLab 3D Deep-Space Probe 8080 & WickLab Celestial Sky Rings (`games/bitlab/main.wick`, `games/wicklab/main.wick`)**: Added an orbiting 3D Deep-Space Probe 8080 miniature spacecraft (parabolic dish, solar wings, chapter-reactive distress→carrier→Earth-link telemetry beacon + pulsing signal rings + glowing copper ALU buses) to BitLab, and 3D blooming Celestial Memory Constellation Rings + drifting island fireflies to WickLab.

### Lantern 1.8.0 iOS App Store Metal Parity, UV-Painted Sculpted Metal Characters, Calm Story Sheathing & Meadow Life

- **Watertight UV-Painted Sculpted Characters on Native Apple Metal (`LanternMetalRenderer.swift`)**: Replaced primitive character spheres/cylinders with smooth cylindrical UV-mapped lofted meshes (28-segment anime head, flared-hem courier coat, shoulder mantle, stepped bracer sleeves, turned-cuff leather boots, diamond-profile tapered sword + gem crossguard, heraldic shield) textured with `512×512` CoreGraphics-painted face atlases (Iri, Bram `kind 20`, Orin `kind 21`, Elder Maren `kind 22`), tailored courier coat atlas (lapels, gold trim, brass buttons, diagonal cross-strap, belt + brass buckle), and embossed shield crest—plus Ember Wisps (`23`) and Wall-Weave mural support (`1`).
- **Full iOS App Store Native Metal Parity (`Apple/iOS/MobileSession.swift`, `project.yml`, `Famemu.xcodeproj`)**: Added zero-AppKit `renderToCGImage(...)` on `LanternMetalRenderer`, wired `1200×720` native Metal GPU rendering + `skipSw` directly into iOS `MobileEngineState` (with automatic software fallback), and regenerated `Famemu.xcodeproj` via `xcodegen` with `LanternMetalRenderer.swift` + `Metal`/`CoreText`/`ImageIO` linked into `FamemuMobile`.
- **Calm Dialogue Sword Sheathing, Landmark Lore & Meadow Butterflies (`char-rig.js`, `lantern-gpu.js`, `main.wick`, `world_ext.wick`)**: Added calm-talk bit (`equip | 16`) so Iri gently sheaths her sword across her back and relaxes her stance during story conversations across WebGL2, macOS Metal, and iOS Metal; added interactive lore inscriptions on Emerald Vale Sun Altars, Iri's Cottage, and Hearthhaven Central Fountain; and added fluttering sunlit meadow butterflies gliding above valley wildflowers.

### Lantern 1.7.0 Full Native Apple macOS/iOS Engine Parity (Vale of Embers & Kora Night Running Natively on Metal), Interactive `.glb` Sentinel Lore & Liquid Water Optics

- **Full Native Apple Engine Parity (`famemu-physical-handheld-20261102/Sources/FamemuEngine/Lantern/`)**: Ported the complete Lantern 1.0–1.2 3DS GPU, Physics, Synth, Score, and Caption C ABI (`lt_sky`, `lt_hemi_light`, `lt_toon`, `lt_camera_oblique`, `lt_mesh_terrain`, `lt_terrain_height`, `lt_prop_mesh`, `lt_terrain_splat`, `lt_water_plane`, `lt_draw_fx`, `lt_arc3d`, `lt_texture_gen`, `lt_panel9`, `lt_heart`, `lt_load_img`, `lt_draw_sprite_ui`, `lt_draw_frame`, `lt_score`, `lt_shadows`, `lt_bloom`, `lt_draw_char`, `lt_caption`, `lt_synth_tone`, `lt_synth_sfx`, `lt_phys_*`, `try_load_sound`), the 11 Wick math stdlib builtins + `tau` + compound assignments (`+=`, `-=`, `*=`, `/=`) + unqualified constant lookup, sandboxed multi-file `import "..."` expansion, and Lantern `0.7..1.7` manifest support—preserving 100% of Apple's sandboxing (`140/140` hardened runtime checks) so both `vale-of-embers.lant` and `kora-night.lant` compile, boot, and play natively at 60 FPS on Apple Silicon with zero JIT.
- **Native macOS Metal `.OBJ`, Texture, Sky Gradient & Exact Prop Parity (`LanternMetalRenderer.swift`, `EmulatorView.swift`, `FamemuApp.swift`)**: Added native Swift Wavefront `.OBJ` loading (`GPU_OBJ_REG`), `MTLTexture` binding for `.lant` PNG/JPG/WebP & procedural textures on `GPU_DRAW`, vertical sky-gradient backdrop (`GPU_SKY`), shoreline-foam caustic water, exact `100..115` sculpted world props, expressive sculpted Iri face/hair/gear, `skipSw` CPU fast-path, and headless `--lanternsnap` Metal GPU snapshot verification (verified visually at `1200×720` on both `vale-of-embers.lant` and `kora-night.lant`).
- **Interactive `.glb` Sun Gate Sentinel Lore, Reactive Story & Organic Water Sparkle (`vale_of_embers/main.wick`, `world_ext.wick`, `lens.wick`, `lantern-gpu.js`)**: Made the armored 14-bone `.glb` Sun Gate Sentinel interactive with quest-reactive lore dialogue, deep bronze voice chimes, and smooth 3/4 Nintendo story camera dollying; upgraded Elder Maren with chapter-reactive campaign guidance; and upgraded WebGL2 + Metal water shading with organic wave-crest glints and lapping shoreline foam.

### Lantern 1.6.0 Native Apple Metal Visual Parity, Armored 14-Bone `.glb` Sentinel & Story/Prop Polish

- **Full Native macOS / iOS Metal Visual Parity (`LanternMetalRenderer.swift`, `EmulatorView.swift`)**: Upgraded the native Apple Metal renderer to full WebGL2 parity at `1200×720`: added a `1024×1024` `.depth32Float` directional soft shadow map pass (`3×3` PCF), a true 2-pass quarter-res Dual-Kawase selective bloom FBO (`bloomTexA` → `bloomTexB`), `64×64` geological terrain splatting with slope-rock strata + shoreline wetness + rolling cloud shadows, animated cerulean caustic water (`GPU_WATER`), additive glowing 3D slash/shockwave arcs (`GPU_ARC3D`), soft grounding contact shadows (`GPU_SHADOW`), sculpted procedural world props (`100..115`), embedded `.glb` PNG texture extraction via `ImageIO`, articulated cast rigs (`GPU_ACTOR_POSE` / `GPU_CHAR_RIG`), and a crisp `3×` Hi-DPI CoreGraphics + CoreText HUD (`PANEL9`, sculpted ruby `HEART` icons, shadowed `PRINT`/`CAPTION`, and real PNG/WebP portraits via `GPU_UI_IMG` / `GPU_UI_FRAME`).
- **Armored Sun-Crested 14-Bone `.glb` Shrine Sentinel & `lt.skel_draw` Fix (`tools/build_studio_glb.py`, `games/vale_of_embers/main.wick`, `docs/GLB_SKINNING.md`)**: Upgraded `shrine_sentinel.glb` (`115 KB`, `2,112` verts, `14` bones) with a horned helm, recessed obsidian visor & golden eyes, layered pauldrons, fluted bronze-slate armor, and glowing cerulean chest diamond; fixed the `lt.skel_draw(...)` `tex = -1` argument position in `main.wick` and `docs/GLB_SKINNING.md` so the skinned Sun-Crest banners and Shrine Sentinel render cleanly at the Sun Gate with live Motion Core gaze-tracking.
- **NPC Hair, World Prop Architecture & Story Beat Polish (`char-textures.js`, `lantern-gpu.js`, `main.wick`, `online_modes.wick`)**: Added tinted highlight halos to `buildHairCanvas` so Orin's dark-iron hair and Bram's chestnut hair stay rich under bloom; added gilded filigree beads on Sun Altars, moss-trimmed stone fences with carved cap finials, brass bridge post finials, and gilded collars on dungeon rune pillars; added deterministic tumbling ruby-berry sparks on cut bushes, animated slide-in dialogue cards with portrait talk-bounce and gold progress underline, plus Elder Maren Sun Gate and Obsidian Guardian Zone 2 story beats.

### Lantern 1.5.0 Toy-Box Diorama Optics, Native Apple Metal Backend, Live `.glb` Sentinel & Cinematic Story Director

- **Tier 1 — Handcrafted Environment, Cottages, Plush Foliage & World Life (`lantern-gpu.js`)**: Upgraded oak trees and berry bushes from spiky polygon shards to smooth layered Nintendo *Link's Awakening* foliage clouds with root-flared oak trunks; upgraded cottages with stone plinths, corner quoins, carved plank doors with iron strap hinges, wooden flowerboxes with blossoms, layered terracotta shingles, and rising chimney smoke; added rolling sunlit cloud shadows across terrain, brazier spark motes, and drifting golden pollen fireflies.
- **Tier 2 — Real Selective Dual-Kawase Bloom & Miniature Tilt-Shift DoF (`lantern-gpu.js`)**: Added an offscreen `1200×720` Scene FBO + quarter-res separable Dual-Kawase selective bloom pass + miniature tilt-shift edge depth-of-field in overhead gameplay (disabled on low-angle close-ups so portraits stay tack-sharp) + GPU optical vignette.
- **Tier 3 — Native macOS / iOS Metal GPU Backend (`LanternMetalRenderer.swift`, `EmulatorView.swift`, `famemu_engine.h`, `lantern_runtime.cpp`)**: Exposed the `gpuTap` binary command stream (`ops 1..30`) from `FamemuEngine` and implemented a zero-WebView, App-Store-safe native Metal 3D + 24-bone GPU Linear-Blend Skinning + selective bloom + tilt-shift diorama renderer at `1200×720` directly inside `famemu-physical-handheld-20261102`.
- **Tier 4 — Live 14-Bone Skinned `.glb` Sentinel & Creator Workflow (`tools/build_studio_glb.py`, `docs/GLB_SKINNING.md`, `famemu.mjs`, `vale_of_embers`)**: Added `.glb` packing to the Famemu CLI/SDK allowlist, generated a 14-bone smoothly weighted humanoid `.glb` (`shrine_sentinel.glb`) with embedded PNG baseColor texture, and deployed it live in Vale of Embers driven by `lt.skel_load_glb` + `lt.actor_drive_skel` + `lt.skel_draw`.
- **Tier 5 — Cinematic Story Director, Cast Portraits & Distinct Voice Blips (`tools/build_npc_portraits.py`, `lens.wick`, `world_ext.wick`, `online_modes.wick`)**: Added smooth intimate 3/4 conversation camera dollying (`story_cam`) + speaker gaze-tracking when speaking with Hearthhaven villagers, a 4-frame illustrated circular medallion portrait atlas (`npc_portraits.png`: Bram, Orin, Elder Maren, Obsidian Guardian), and character-distinct musical speech chimes.
- **Tier 6 — Tactile Combat Juice (`main.wick`)**: Added multi-tiered 3D swept sword crescent ribbons tilted per 3-hit combo plane, live weapon-tip glowing spark wake (`lt.BONE_WEAPON_TIP`), and pulsing crimson-gold concentric boss slam danger reticles.

### Lantern 1.4.0 Watertight UV-Textured Characters & Studio `.glb` 24-Bone Skinned Pipeline

- **Watertight Resculpt + High-Res UV Character Atlases (`char-rig.js`, `char-textures.js`, `lantern-gpu.js`)**: Enabled per-bone character UV textures (`texKey`, `uUvOffset` expression atlas rect) and Nintendo *Link's Awakening / Wind Waker* soft cel skin wrap on `uMode == 6`. Replaced all floating cardboard lapels, shoulder plates, skirt slabs, and triangle faces with seamless cylindrical UV-mapped `512×512` Canvas2D atlases: 4-expression anime face atlases (Neutral Smile, Battle Focus Grit, Hurt Wince, Blink), tailored courier coat, razor-sharp double-ring stepped sleeve/bracer/boot cuffs, sculpted volume hair with golden highlights, flush-mounted leaf shield, refined sword grip, dedicated painted portraits & outfits for Bram, Orin, and Elder Maren, riveted steel Sentinel Knight armor, and glossy teardrop Slimes.
- **Zero-Dependency Studio `.glb` (glTF 2.0) Skinned Loader (`src/glb.hpp`, `glb-loader.js`, `lt_skel_load_glb`)**: Added binary glTF 2.0 `.glb` parsing across native C++17 (macOS/iOS/WASM) and WebGL2 (`GPU_SKEL_GLB_TEX`), extracting `POSITION`, `NORMAL`, `TEXCOORD_0`, `COLOR_0`, `JOINTS_0`, `WEIGHTS_0`, `inverseBindMatrices`, topological 24-bone hierarchies, and embedded PNG/WebP baseColor textures directly from `.lant` cartridges onto Lantern 1.4's GPU/CPU linear-blend skinning pipeline.
- **Motion Core → Humanoid 20-Bone Retargeter (`src/skeleton.hpp`, `lt_actor_drive_skel`)**: Auto-maps standard Mixamo / Blender / VRM / Unity bone names (`Pelvis/Hips`, `Spine`, `Chest`, `Neck`, `Head`, `L/R Arm`, `L/R Leg`, `Cape`, `Hair`) and drives imported `.glb` or custom skeletons directly from Lantern's 40-float Nintendo Motion Core solver.

### Lantern 1.3.3 Real-World Geological Landscapes, Slope-Rock Strata & Terrain Physics

- **Bit-Identical Geological Heightfields (`src/gfx.cpp`, `lantern-gpu.js`)**: Upgraded `sampleTerrainHeight` for Emerald Vale (`seed 11`: carved eastern river valley plunging below caustic water level, north Sun Gate terraced bluff, western hillside + leveled cottage terrace, sunken dirt road) and added sculpted amphitheater/biome geology for Zones 3–8 (`seed 13..18`: Hearthhaven village basin + hillside rim, Whispering Weald knolls, Sunsteppe Crags stepped sandstone mesas, Sapphire Marsh carved water basin + stepping islets, Frostspire alpine snowdrifts, Ashen Undervale volcanic caldera).
- **Physical Stylized Terrain Shading & Self-Shadowing (`lantern-gpu.js`)**: Upgraded terrain mesh resolution to `64×64` with baked valley-curvature AO, **angle-of-repose slope rock exposure** (`1 - N.y`) with horizontal geological strata bands, **capillary shoreline wetness** near water level, and front-face-culled terrain directional shadow casting.
- **Slope Gravity, Shallow-Water Wade & Fixed Overworld Sun (`games/vale_of_embers/main.wick`, `world_ext.wick`)**: Wired `ground_y(wx, wz)` across Zones 0 and 3–8, replaced flat `m_plane` overworld floors with `lt.terrain_splat(...)`, fixed upward-pointing `hemi_light` sun direction in Zones 3–8, grounded all village/biome architecture and NPCs on terrain height, and added steep-slope gravity modulation + shallow-water wade drag and ankle ripple rings.

### Lantern 1.3.2 Cast-Wide Character Polish (Expressions, Articulated Knights, Distinct NPCs & Unique Boss Crowns)

- **Main Character (Iri) Expressions, Combat Footwork & Ease-Out Roll (`char-rig.js`)**: Added dynamic eye expressions (battle focus squint on slash, hit wince on damage flash, dash alert), ease-out-cubic tucked somersault roll with scarf spiral whip and landing cushion, distinct 3-hit combo stance lunges, and contralateral arm swing fix in legacy `buildDrawList`.
- **Distinct Crafted Village NPCs (`char-rig.js`, `world_ext.wick`)**: Equipped Bram (merchant cap + leather traveler pack + welcoming gesture), Orin (scorched smithing apron + rhythmic forged hammer), and Elder Maren (midnight-azure sage hood + glowing sapphire Ember Staff) with unarmed forearms and smooth approach-turning toward Iri.
- **Articulated Shrine Sentinel Knights & Hopping Slimes (`char-rig.js`, `main.wick`, `engine.cpp`)**: Built a multi-part articulated Knight rig (`kind 40` Sentinel / `kind 41` Azure Cinder Trial Knight) with marching greaves, tower kite shield, and halberd telegraph/thrust/guard-break poses driven by Motion Core actors; upgraded Slimes to volume-preserving squash-and-stretch parabolic hops, trembling pancake windups, and stretched charge lunges.
- **Unique Dungeon Boss Silhouettes & Kora Keeper Polish (`char-rig.js`, `dungeons_full.wick`, `kora-night/main.wick`)**: Added distinct crown/fin/halo/prism/frost/eclipse silhouettes for all 6 dungeon bosses (`30..35`), moved `a_dboss` stepping into fixed-dt `update_dungeon` with hit/counter recoil impulses, and upgraded the Kora Night Keeper's boots and swaying brass lantern.

### Lantern 1.3.1 Nintendo-Style 3D Locomotion Overhaul & Headless WASI Speedup

- **Nintendo-Style Distance-Driven Gait Solver (`src/motion.hpp`, `char-rig.js`, `src/engine.cpp`)**: Replaced the single-foot IK stepper with a continuous world-displacement 6-knot asymmetric gait curve (Contact → Down → Mid-Stance → Push-Off → High-Tuck Passing → Reach) blended across Link-style staggered idle, walk, and heroic sprint, with exact closed-form boot outsole grounding, double-frequency spring bounce, hip-vs-shoulder S-curve counter-rotation, horizon-stabilized gaze, smooth turn banking, stop-skid braking crouch + turf dust puffs, and outward sword / braced-shield contralateral arm carriage.
- **Exact Audio-Visual Footstep Sync (`games/vale_of_embers/main.wick`)**: Synchronized footstep SFX and deterministic turf dust puffs directly to Motion Core contact events without perturbing gameplay RNG.
- **Headless WASI Startup Fix (`src/engine.cpp`)**: Guarded desktop-only software rasterizer fallbacks (`props_3ds.hpp`, `lt_load_img`, `lt_terrain_splat`, `lt_actor_draw`) with `#if !defined(__wasi__)`, trimming ~50 KB from `lantern-media.wasm` and keeping headless CLI/Node checks fast.

### Lantern 1.3 Motion Core, Lantern 1.4 24-Bone Skinning, Wick 0.8 C++ Extensions & Vale of Embers 5.2.0

- **Lantern 1.3 Deterministic Motion Core (`src/motion.hpp`, `lt_actor_*`, 40-float pose)**: Added world-space foot locking, 2-bone analytical leg IK with heel-strike/flat-plant/toe-off ankle pitch, lateral pelvis weight-shift and Trendelenburg hip roll, 2-stage coupled cloth/scarf/hair pendulum chain, in-place pivot stepping (>33° turn while idle), stop-deceleration brace, uphill/downhill slope posture, quintic inertialization, upper-body gaze tracking (`lt_actor_look`), combat hitstop/recoil (`lt_actor_impulse`), queryable world-space bones (`lt_actor_bone_x/y/z`), and 1200×720 sculpted native CPU/macOS renderer parity (`src/engine.cpp`).
- **Lantern 1.4 Data-Driven Skeletons & Linear-Blend Skinning (`src/skeleton.hpp`, `lt_skel_*`)**: Added up to 24-bone custom skeletal hierarchies with CPU linear-blend skinning and WebGL2 GPU vertex-skinning opcodes (`GPU_SKEL_MESH_REG`, `GPU_SKEL_DRAW`).
- **Wick 0.8 Extensibility (`extern`, `lt.ext_available`, `src/wasm_ext.hpp`, `sdk/lantern_ext.h`, `tools/build_ext.py`)**: Added compile-time typed `extern "module" { fn ... }` blocks, App-Store-safe zero-JIT WebAssembly MVP executor for bundled `.wasm` extensions, static native C ABI registration (`lt_register_module`), native multi-file `import "..."` expansion in `src/wick_host.cpp`, and `examples/cpp_ext/locomotion_ext.cpp` (`792` B `.wasm` exporting `stride_cadence`, `bank_curve`, `slash_envelope`, `wind_lean`, `banner_wave`).
- **Vale of Embers 5.2.0**: Upgraded Iri (including title screen), Obsidian Guardian, 6 Dungeon Bosses, and Hearthhaven NPCs to run on Lantern 1.3 Motion Core, bundled live `assets/locomotion.wasm` inside the `.lant` cartridge, and added twin 5-bone GPU/CPU skinned Sun-Crest banners driven every frame by `banner_wave(...)`.

### Vale of Embers 5.0.1 · Camera and Ember Atlas

- Use the wheel over the Play canvas or +/− to travel from close inspection to a live room overview. Press 0 to restore the encounter camera.
- Track 16 campaign discoveries separately from the current camera distance. The map opens at full pullback. Fix tracking outside the Guardian room and keep pointer aim relative to Iri in the wide view.

### Vale of Embers 5.0: The Two Hearths — Full 3DS Campaign, Online Bridge & Mode Pack Support

- Expand `games/vale_of_embers` into a modular multi-file Wick 0.7 campaign (`main.wick`, `mode_data.wick`, `mode_hooks.wick`, `tools_weave.wick`, `world_ext.wick`, `dungeons_full.wick`, `online_modes.wick`, `782 KB` `.lant`) while retaining 100% backwards-compatibility with `tests/vale_ember_relay_test.mjs`.
- Add 6 Highvale overworld regions (`Emerald Vale`, `Hearthhaven Village`, `Whispering Weald`, `Sunsteppe Crags`, `Sapphire Marsh`, `Frostspire Ridge`), the mirrored `Ashen Undervale` dual-realm, 7 full puzzle dungeons (`Hollow Root Sanctum` through the 3-phase `Obsidian Citadel` finale), 40 Ember Wisps, 16 Heart Shards, Bram's Shop, and Orin's Blacksmith.
- Add the 7-tool kit (`Ember-Slip Cloak` wall-weave mural gliding + dual-realm Ember Rift crossing, `Gale Boomerang`, `Lantern Fire-Rod`, `Spark Bombs`, `Grapple Hookshot`, `Gust Rod`, and `Hearth Bell` fast-travel).
- Add `valemode.v1` Mode Pack execution (`mode_data.wick` + `mode_hooks.wick`) and the 20 Hz online peer/hub sync bridge (`vale_net_tx` / `vale_peer_0..3`), verified end-to-end by `tests/vale_two_hearths_test.mjs`.

### Windows package and path portability

- Address the four MinGW 13.1.0 issues reported by
  [@yokamak's Lantern 0.8.0 build guide](https://qiita.com/yokamak/items/2e8932734ad7f14cde14):
  parent-directory creation, canonical paths, temporary extraction directories,
  and Windows path separators. Resolve Windows targets through native file
  handles so junctions remain subject to confinement; use atomic temporary-directory creation.
- Replace POSIX-only compile-check file flags on Windows with same-handle Win32
  reads that reject final reparse points and retain the source-size limit.
- Cover nested extraction, paths with spaces, valid asset loads and symlink
  escapes with a filesystem-only regression target. Native Windows build/demo
  validation remains outstanding; newer audio and isolated-save code also still
  use POSIX APIs, so this is not a complete Windows port of current main.

### Agentic 2D engine primitives and frame telemetry

- Add `lt_sprite_grounded` (`lt.sprite_grounded`), `lt_glow_radial` (`lt.glow_radial`), `lt_texture_has_alpha` (`lt.texture_has_alpha`), `lt_draw_count` (`lt.draw_count`), and advertise `agentic-2d-v1` in `render_capabilities`.
- `lt_sprite_grounded` splits character sprites into upper body and grounded sole slices along the integer baseline, enabling breathing and posture adjustments without hard UV edge seams or floating feet.
- `lt_glow_radial` draws smooth radial lighting and falloff quads using Lantern's built-in 64×64 radial texture.
- Add `clamp(v, lo, hi)` and `lerp(a, b, t)` builtins to the Wick standard library.
- Add `LANTERN_FRAME_JSON=<prefix>` environment contract to export structured 2D draw telemetry (`lantern.frame-scene.v1`) at `LANTERN_SHOT_FRAME`, recording quad counts, draw kinds, UV coordinates, colors, and explicit alpha flags.

### Independent desktop mouse buttons

- Add C/Wick/Lua `mouse_pressed(button)` for left/middle/right and advertise
  `mouse-buttons-v1`. Accept only owned-window DOWN inside the current projected
  content; retain fast press/release edges without held-input repetition.
- Keep accepted edges independent of hover, leave, later resize and legacy left
  mouse-as-touch snapshots. Invalid names, unavailable geometry, outside presses
  and iOS produce no desktop mouse edge.
- Extend SDL dummy-driver C/Wick checks and strict Lua argument tests. These
  establish input contracts, separately from native game validation.

### Latched press snapshots

- Add typed C/Wick `touch_press_x/y/inside` getters and `touch-press-v1`
  build information. Snapshot logical coordinates and content membership when
  processing the last accepted begin, paired with the existing press sequence.
  Motion, release, hover, leave and later resize cannot move the activation.
- Preserve existing drag coordinates and fast-click edges. Reject foreign-window
  or unscoped SDL events and unavailable projection; letterbox presses stay
  outside after dragging inward. Reset snapshots at boot/shutdown. iOS applies
  the same projection at touch-begin, separately from desktop hover.
- Extend real SDL queue/C/Wick checks across render densities and native fit,
  including same-poll down/drag/release/leave, foreign windows, letterboxing,
  multiple begins and resize. These are dummy-driver input contracts, not device
  or native display approval.

### Isolated desktop validation

- Add optional `LANTERN_SAVE_ROOT` selecting an absolute existing directory.
  Pin the directory descriptor, reject invalid selections without fallback, and
  retain the ordinary platform save destination when unset. Save names reject
  traversal; file opens refuse symlinks/nonregular objects before truncation,
  and isolated roots also refuse multiply linked files.
- Add optional `LANTERN_FRAME_STATS=1..3600`: after 30 completed warmup frames,
  collect bounded monotonic poll-to-SDL-present-return timings and separate
  presentation-return cadence. Emit one stderr JSON report at the target or
  partial shutdown; the game continues after collection stops. No game delta
  time clamp, file output, upload or new Wick ABI is involved.
- Unit/fake-clock and dummy-driver SDL integration checks establish isolation,
  failure behavior, bounded collection and JSON reporting. Actual desktop
  presentation measurements and gameplay validation remain separate checks;
  SDL return timing does not measure physical display scanout.

### Desktop pointer input

- Add independent hover coordinates and content membership in the C/Wick API,
  mapped from SDL window points through the current HiDPI presentation rectangle.
  Logical coordinates remain 400×240 at every density and in native mode;
  letterbox margins and window leave reject hover.
- Show the native desktop cursor explicitly at boot and expose cursor visibility
  without changing input tracking. iOS returns no desktop pointer and treats
  visibility as a no-op. Existing touch coordinates and click edges are unchanged.
- Advertise additive `input_capabilities: ["desktop-pointer-v1"]` in build-info.
  Bounded dummy-driver SDL/C/Wick tests cover hover, mapping, resize, cursor state,
  fast clicks and held-click edges. Native cursor appearance remains a separate
  platform check.

### Optional painted 2D compositor

- Add strict `LANTERN_PAINTED_2D=1` and optional `LANTERN_RENDER_WORKERS=1..8`,
  plus additive `painted-2d-v1` build-info metadata. Legacy rendering remains
  the default. Malformed settings fail before platform allocation.
- Expose the active mode and actual worker count through typed C/Wick getters,
  including serial fallback and unbooted state, for agents and diagnostics.
- Sample axis-aligned painted images directly, retaining alpha-weighted
  bilinear filtering, clamped atlas cells, tint and painter order. Opaque images
  and solid rectangles have dedicated paths. Small color-byte differences from
  legacy triangle interpolation are explicit; serial/parallel output matches.
- Use a persistent, bounded per-instance row pool with serial fallback on
  thread/allocation failure. Reuse workers and stack work descriptors; defer
  depth clearing until a 3D draw needs it. Transformed 2D draws synchronize with
  the reference renderer. Shutdown, resize, reset and moved instances are tested.
- Skip earlier pixels hidden by one later opaque untextured rectangle in each
  painted axis batch, retaining visible borders and exact RGBA. A true unculled
  painted reference checks 336 frame comparisons across workers 1/2/8, including fractional
  clipping, transparency, textured covers and transformed boundaries.
- Measure 120 warmed CPU frames per benchmark scene. Native presentation and
  sustained 60 FPS remain separate, unverified acceptance criteria.

### Experimental native rendering and physical framebuffer APIs

- Accept strict `LANTERN_RENDER_SCALE=1..10`, preserving the unset 400×240 default.
  Add mutually exclusive `LANTERN_RENDER_NATIVE=1` using SDL/Metal backing pixels,
  bounded 4000×2400 aspect-preserving fit, resize updates and upfront allocation.
- Add typed C/Wick physical width, height and native-mode getters, plus additive
  `native-render-v1` build-info capability metadata. Logical coordinates stay
  400×240. No new numeric width, game physics or source-art detail is implied.
- Optimize axis-aligned 2D rectangles while retaining exact legacy pixels and
  transformed-draw fallback. Differential and failure/resize tests cover both.
- Keep native rendering experimental: representative 3600×2160 CPU work measured
  181 ms before upload. Native display cadence and device behavior need review.


### Native host width

- Default Lantern/Wick to a 64-bit native pointer ABI. `WICK_HOST_BITS=32`
  explicitly permits a matching 32-bit toolchain; CMake rejects invalid values
  and compiler-width mismatches before dependency discovery. The public Wick
  header applies the same default and compile-time checks to standalone embeds,
  and the CMake target propagates the choice to consumers.
- Add `wick::HOST_BITS` and non-executing `lantern --build-info --json` output
  (`lantern.build-info.v1`) for actual pointer width, selected target width,
  compiler architecture and `num` storage/mantissa bits and radix. Invalid
  build-info arguments produce a structured usage error and exit 2.
- Preserve `num` as `double`, existing unsigned 32-bit helpers, bytecode, API
  signatures and renderer/game behavior. Tests distinguish real native compiler
  and API/build-info checks from synthetic 32/64-bit policy branches; these do
  not claim native 32-bit or Windows/Linux release verification.

### Native audio

- Add three independent SFX/music/speech buses, sample-clock gain ramps, stable
  voice handles, pause/resume, fade-stop, equal-power music replacement and
  audible-speech music ducking in the C ABI and typed Wick host. Legacy channel
  playback retains its default mix and bypasses the additive bus controls.
- Add optional `lt.try_load_sound` and bounded `sound_unload` for per-line
  dialogue caches. Unload refuses active/paused data; stale voice and sound IDs
  never alias replacements, including after reload/shutdown. Exhaustion fails.
- Harden WAV decoding with regular-file checks, exact RIFF/chunk/frame validation,
  finite normalized float samples, 8–192 kHz input, checked resampling expansion,
  64 MiB per decoded asset, 128 MiB aggregate and 256 loaded assets. Device failure
  remains nonfatal. All asset I/O/allocation/deallocation stays off the callback.
- Add deterministic signal tests against the real mixer/C ABI/Wick registry for
  bus isolation, fades/equal-power crossfades, duck attack/release, exact paused
  position, lifetime/stale handles, saturation/exhaustion, malformed/expanding
  WAV bounds, optional media and concurrent control/reset. These replace the OS
  backend only; native hardware playback and AI-authored content are not proven.
- This increment plays reviewed local WAVs; model inference, network access,
  streaming and compressed codecs are outside the runtime.

### Wick compile validation

- `lantern check --json <directory|source.wick>` validates with the real host
  signatures before engine startup, without running top-level code or natives.
  Versioned JSON diagnostics and exit codes distinguish compiler, usage and I/O
  failures. Regular source reads are capped at 8 MiB; final symlinks are refused.
- Public `wick::check` compiles in an isolated temporary VM, preserving caller
  program, globals, stack, heap and RNG. Compiler failures carry structured
  file/line/message metadata directly, alongside the legacy load error string.
- Constant indices 0–65535 remain valid; entry 65,537 now fails before wrapping
  in both check and load. Unterminated strings at EOF are rejected. A 256-entry
  recursive parser budget returns a diagnostic for excessive nesting.
- API/CLI regression tests cover non-execution and caller preservation, exact
  diagnostics, JSON escaping, source limits, file policy and constant boundaries.
  This is compile-only tooling; bounded untrusted execution is not implemented.

### Renderer

- Opt-in `LANTERN_RENDER_SCALE=1..4` sets physical raster density at startup.
  Default 1 remains 400×240; 2, 3 and 4 render at 800×480, 1200×720 and
  1600×960. Game coordinates, logical input, camera and atlas UV contracts
  stay unchanged. Invalid values fail before platform/framebuffer allocation.
- 32-bit BI_BITFIELDS BMPs with an explicit alpha mask (including BMP V4)
  preserve straight RGBA and legitimate magenta. Bilinear filtering weights
  RGB by alpha, then returns straight color for one compositing operation;
  fully transparent hidden RGB cannot fringe painted edges.
- Opaque filtering keeps its exact arithmetic; nearest sampling is unchanged.
  Alpha-less 24-bit/BGRX BMPs retain legacy magenta color-key behavior and
  atlas taps stay within their UV cell. Existing 2D coverage ≤0.004 rejection
  remains in place.
- CPU regression tests cover bounded density/stride, invalid settings,
  flips/rotation/UVs, untouched opaque-frame parity, explicit alpha, legacy
  keys and hidden-RGB invariance on dark/light backgrounds at scales 1–4.
  Native SDL/Retina and iOS/Metal presentation, touch mapping and frame cadence
  still need platform validation; no native parity is claimed for this change.

## [0.8.0] — 2026-10-06

### Wick 0.3.0

- Hexadecimal/binary integer literals (0x/0b), checked through 32 bits.
- Typed bit_and/or/xor/not/shl/shr functions with checked unsigned inputs
  and shift counts; no C++ undefined shifts or float-to-int conversion.
- Explicit u8/u16 wrapping for safe integers, including negative values.
- hex/bin display helpers: uppercase hex, minimum-width zero padding,
  no truncation, checked width and value domains.
- Bit Lab: a Wick register/ALU workbench with bit toggles, ADD/AND/XOR,
  processor flags and program-counter rollover. Not a full CPU emulator.
- Standalone compiler/VM tests exercise byte identities, 64 Ki memory,
  boundary/error cases and reload alongside existing engine regression tests.
- Book edition 0.3, reference, feature ledger and release blog updated together.

### Build

- iOS build script now links the shared path-sandbox implementation used by
  the Wick host, fixing previously unresolved symbols.

### Compatibility

- num remains double; no new operators, types or dependencies.
- The ten new built-in call names reject same-named user function declarations; rename
  collisions. Existing game/package formats and callbacks are unchanged.

## [0.7] — 2026-07-14

### wick language

- **`record` types** (flat, no methods): named fields of `num` / `bool` /
  `str`, construction with named fields, field get/set, `list<record>`.
  Admitted because KORA's kitchen props needed five parallel lists.
- Feature ledger updated: records **admitted**; string indexing still
  deferred (world baking remains the clean workaround).
- CI language suite: 12 checks (semantics + must-fail-to-compile +
  showcase_wick self-play), including record construct/get/set and
  must-fail cases for unknown fields / bad field types.

### Security & packaging

- **Path sandbox** for every game-relative load (`load_texture`,
  `load_mesh`, `load_sound`) in both wick and Lua hosts: refuses `..`,
  absolute paths, and hidden segments. Shared helper in
  `src/path_sandbox.cpp`.
- **Package-mode screenshots** confined to the extract directory
  (basename only) — store games cannot write arbitrary host paths.
- **Nested `.lant` names**: packages may contain `assets/tileset.bmp`
  (still no `..`). `lantern_pack` walks recursively; extract creates
  parent directories. Flat games (Lantern Night) pack unchanged.
- Durable tests: `tests/path_sandbox_test.sh`, existing
  `tests/package_test.sh` (folder↔package byte-identical frames).

### KORA (flagship wick game)

- Kitchen (scene 3) enterable; props use `list<Prop>` records.
- `KORA_SCENE=N` forces scene **and** skips title/prologue (CI path).
- `game.info` for store packaging; kitchen folder frame byte-identical
  to kitchen-from-`.lant`.

### Docs

- `docs/WICK.md`, `docs/PACKAGE.md`, bug journals updated in the same
  change set. Public site: [wick.famemu.aulenor.com](https://wick.famemu.aulenor.com/)
  and the [wick blog](https://wick.famemu.aulenor.com/docs/blog/).

## [0.6] and earlier

See git history for the initial software rasterizer, iOS host, Lua + wick
hosts, Lantern Night dual build, and first `.lant` packer.
