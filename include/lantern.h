/* lantern.h — the lantern engine C ABI (v0.3).
 *
 * This is the complete engine surface. C/C++ games link lantern_core and call
 * these; the bundled Lua host is itself a client of this header (dogfooding).
 *
 * Conventions:
 *  - Logical coordinates are ALWAYS 400x240 (lt_screen_w/h), y-down.
 *    Opt-in raster density changes only framebuffer resolution. 3D is
 *    right-handed, y-up; gameplay, cameras and touch stay in logical space.
 *  - Handles (mesh, texture, sound) are non-negative ints; -1 = none/failure.
 *  - Colors are floats 0..1.
 *  - Lighting is PER-VERTEX (gouraud) — the PICA200 idiom. Transparency in 3D
 *    is alpha-TEST (texel alpha < 0.5 discards), so no depth sorting needed.
 *
 * Minimal C game:
 *    #include <lantern.h>
 *    static void update(double dt) { ... }
 *    static void draw(void)        { lt_clear(0,0,0); ... }
 *    int main(void) { lt_boot("my game", 3); lt_run(update, draw); lt_shutdown(); }
 */
#ifndef LANTERN_H
#define LANTERN_H

#ifdef __cplusplus
extern "C" {
#endif

/* ---- lifecycle ------------------------------------------------------- */
/* 1 ok; 0 failed (everything partially created is torn down again —
 * check this before calling lt_run!).                                     */
int    lt_boot(const char* title, int window_scale);
void   lt_shutdown(void);
/* Request a clean exit: the current/next lt_frame_poll returns 0.         */
void   lt_quit(void);
/* By default the keyboard Escape key quits (dev convenience). Games that
 * handle "escape" themselves (pause menus) call lt_escape_quits(0).       */
void   lt_escape_quits(int enable);
/* Free every game-created mesh, texture, and sound (built-ins survive).
 * Existing handles become invalid (draws with them are safe no-ops).
 * The Lua host calls this on hot-reload so reloads don't leak.            */
void   lt_resources_reset(void);
/* Convenience fixed loop: calls update(dt)/draw() until quit.             */
typedef void (*lt_update_fn)(double dt);
typedef void (*lt_draw_fn)(void);
void   lt_run(lt_update_fn update, lt_draw_fn draw);
/* Or drive the loop yourself:                                             */
int    lt_frame_poll(void);       /* pump events; 0 = quit requested       */
void   lt_frame_begin(void);      /* begin target at selected raster density */
void   lt_frame_end(void);        /* flush 2D, integer-blit, swap          */
double lt_frame_dt(void);         /* seconds since previous poll (<=0.1)   */

/* Environment contract (read at lt_boot, honored for EVERY host):
 *   LANTERN_RENDER_SCALE=1..10 physical raster density; default 1. Only an
 *                             unpadded decimal integer is accepted; invalid
 *                             values make boot fail before allocation.
 *   LANTERN_RENDER_NATIVE=1   actual backing-pixel target, bounded 4000x2400,
 *                             exact 5:3 aspect; follows resizes. Mutually
 *                             exclusive with LANTERN_RENDER_SCALE.
 *   LANTERN_PAINTED_2D=1      opt-in direct painted 2D image compositor.
 *   LANTERN_RENDER_WORKERS=1..8 optional bounded painted compositor workers;
 *                             requires LANTERN_PAINTED_2D=1. Unset chooses
 *                             a hardware-bounded count including the caller.
 *   LANTERN_SHOT=<prefix>     save <prefix>.bmp of the physical frame at
 *                             frame N, then request quit (CI screenshots)
 *   LANTERN_SHOT_FRAME=N      which frame to capture (default 60)
 *   LANTERN_FIXED_DT=<sec|1>  deterministic mode: lt_frame_dt and lt_time
 *                             advance by a fixed step — REQUIRED for
 *                             cross-machine-reproducible screenshots
 *   LANTERN_NOVSYNC=1         uncap the frame rate (benchmarks)
 *   LANTERN_FRAME_JSON=<pfx>  save <pfx>.json (lantern.frame-scene.v1) of
 *                             the 2D draw telemetry at LANTERN_SHOT_FRAME   */

/* ---- screen ----------------------------------------------------------- */
int    lt_screen_w(void);         /* 400 */
int    lt_screen_h(void);         /* 240 */
int    lt_render_width(void);    /* current physical target;0 before boot */
int    lt_render_height(void);
int    lt_render_native(void);    /* 1 native-output mode;0 explicit/default */
int    lt_render_painted(void);   /* 1 direct painted compositor;0 legacy/unbooted */
int    lt_render_workers(void);   /* actual count incl caller;0 before boot */
void   lt_clear(float r, float g, float b);
void   lt_sky(float r0, float g0, float b0, float r1, float g1, float b1);
/* Save the physical frame: 400*s by 240*s (call after lt_frame_end). */
void   lt_screenshot(const char* bmp_path);

/* ---- 3D camera / environment ------------------------------------------ */
void   lt_camera(float ex, float ey, float ez,
                 float tx, float ty, float tz, float fov_deg);
/* One directional light + flat ambient floor.                             */
void   lt_light(float dx, float dy, float dz, float ambient);
/* Up to 4 point lights (PICA200 had 4 hardware lights). radius <= 0 turns
 * slot i off. Attenuation: (1 - d/radius)^2, clamped.                     */
void   lt_point_light(int i, float x, float y, float z, float radius,
                      float r, float g, float b);
/* Linear fog by view depth; disable with end <= start. Applies to meshes
 * AND billboards — it is the 3DS-era depth cue.                           */
void   lt_fog(float start, float end, float r, float g, float b);

/* ---- 3D meshes --------------------------------------------------------- */
/* Vertex format: 12 floats — pos(3) normal(3) uv(2) color(4 RGBA).
 * Vertex color multiplies texture and tint; it is the low-poly gradient
 * tool. GL_TRIANGLES. */
int    lt_mesh_create(const float* verts, int vert_count);
int    lt_mesh_cube(void);        /* unit cube, per-face normals, 0..1 UVs */
int    lt_mesh_plane(int segs);   /* unit XZ plane, y=0, segs x segs quads */
int    lt_mesh_sphere(int seg);   /* unit-diameter UV sphere               */
int    lt_mesh_cylinder(int seg); /* unit diameter/height, capped, y axis  */
int    lt_mesh_cone(int seg);     /* unit base diameter/height, y axis     */
int    lt_mesh_terrain(int segs, float amp, float freq, int seed);
float  lt_terrain_height(float x, float z, float amp, float freq, int seed);
void   lt_arc3d(float x, float y, float z, float r_in, float r_out,
                float a0, float a1, float r, float g, float b, float a);
int    lt_texture_gen(int style, int seed, float r, float g, float b);
void   lt_synth_tone(float freq, float dur, int wave, float vol, float slide);
void   lt_synth_sfx(int preset, float vol);
/* Lantern 1.0 3DS-Zelda (ALBW / PICA200) rendering extensions */
void   lt_camera_oblique(float ex, float ey, float ez,
                         float tx, float ty, float tz,
                         float fov_deg, float skew_deg);
void   lt_hemi_light(float dx, float dy, float dz,
                     float sr, float sg, float sb,
                     float gr, float gg, float gb);
void   lt_toon(float steps, float rim, float spec);
int    lt_prop_mesh(int kind);
void   lt_terrain_splat(int mesh, int t_grass, int t_dirt, int t_stone, int t_cliff, int seed);
void   lt_water_plane(float x, float y, float z, float w, float d, float time_sec);
void   lt_draw_fx(int mesh, int tex,
                  float x, float y, float z,
                  float rx, float ry, float rz,
                  float sx, float sy, float sz,
                  float r, float g, float b,
                  float ao_base, float wind_amp, float glow);
void   lt_panel9(float x, float y, float w, float h, int style);
void   lt_heart(float x, float y, int state);
/* Lantern 1.1 Real Asset + Soft Shadow + Post-Process extensions */
int    lt_load_img(const char* path);
void   lt_draw_sprite_ui(int tex, float x, float y, float w, float h, float a);
// Row-major atlas frames. Coordinates are in HUD units, index starts at zero.
void   lt_draw_frame(int tex, int index, int cols, int rows, float x, float y, float w, float h, float a);
// Scene music is optional. The host owns the mapping from slots to local media.
int    lt_score(int slot);
int    lt_score_cue(void);
void   lt_score_ready(int slot);
void   lt_shadows(int enabled);
void   lt_bloom(float strength, float vignette);
/* Lantern 1.2 Articulated Character Rig & Solid 2.5D/3D Physics */
/* Kind 0 draws the courier, 2 the guardian, 3 the courier carrying a flame. */
void   lt_draw_char(int kind, float x, float y, float z, float yaw,
                    float walk_phase, float speed, float swing_prog,
                    float dash_prog, float upgrade, float flash);
void   lt_phys_clear(void);
void   lt_phys_box(float cx, float cz, float half_w, float half_d);
void   lt_phys_circle(float cx, float cz, float radius);
int    lt_phys_resolve(float x, float z, float radius);
float  lt_phys_x(void);
float  lt_phys_z(void);

/* Lantern 1.3 Deterministic Motion Core (2-Bone Leg IK, World Foot Locking,
 * 2nd-Order Springs, Inertialization, Gaze Tracking & Impact Hitstop/Recoil) */
#define LT_MOTION_V1 1
int    lt_actor_create(int archetype, float scale);
void   lt_actor_destroy(int actor);
void   lt_actor_config_spring(int actor, int channel, float freq, float damp, float resp);
void   lt_actor_ground(int actor, float ground_y, float normal_x, float normal_z);
void   lt_actor_look(int actor, float tx, float ty, float tz, float weight);
void   lt_actor_impulse(int actor, float ix, float iy, float iz, float hitstop_sec);
int    lt_actor_step(int actor, float dt, float x, float y, float z, float yaw,
                     float speed, float swing_prog, float dash_prog, int flags);
void   lt_actor_draw(int actor, int kind, int equipment, float flash);
float  lt_actor_bone_x(int actor, int bone);
float  lt_actor_bone_y(int actor, int bone);
float  lt_actor_bone_z(int actor, int bone);

/* Lantern 1.4 Data-Driven Skeletons (up to 24 bones) & Linear-Blend Skinning */
#define LT_SKELETON_V1 1
#define LT_GLB_SKINNING_V1 1
int    lt_skel_create(int bone_count);
int    lt_skel_bone(int skel, int bone_idx, int parent_idx, float bx, float by, float bz);
int    lt_skel_bind_mesh(int skel, const float* verts20, int vert_count);
int    lt_skel_load_glb(const char* path);
int    lt_actor_drive_skel(int actor, int skel);
int    lt_skel_set_bone(int skel, int bone_idx,
                        float px, float py, float pz,
                        float rx, float ry, float rz,
                        float sx, float sy, float sz);
void   lt_skel_draw(int skel, int tex,
                    float x, float y, float z,
                    float rx, float ry, float rz,
                    float sx, float sy, float sz,
                    float r, float g, float b, float glow);

/* Lantern 1.3 / Wick 0.8 Native & Portable WASM Extension Registry (App Store safe) */
#define LT_EXT_V1 1
typedef double (*LtExtCallFn)(const double* args, int argc);
typedef struct LtExtEntry {
    const char* name;
    LtExtCallFn fn;
} LtExtEntry;
void   lt_register_module(const char* mod_name, const LtExtEntry* entries, int count);
int    lt_ext_load_wasm(const char* mod_name, const unsigned char* bytes, int len);
int    lt_ext_load_wasm_file(const char* mod_name, const char* path);
int    lt_ext_available(const char* mod_name, const char* fn_name);
int    lt_ext_call(const char* mod_name, const char* fn_name,
                   const double* args, int argc, double* out);
/* Wavefront OBJ (v/vt/vn/f, fan-triangulated). Missing normals get flat
 * face normals. Materials are ignored — texture via lt_draw_mesh.        */
int    lt_mesh_load_obj(const char* path);
/* tex -1 = untextured. Gouraud-lit, tinted by r,g,b.                      */
void   lt_draw_mesh(int mesh, int tex,
                    float x, float y, float z,
                    float rx, float ry, float rz,
                    float sx, float sy, float sz,
                    float r, float g, float b);
/* Keyframe animation (Quake-style tweening): draw with vertices lerped
 * between two meshes of identical vertex count, t = 0..1.                 */
void   lt_draw_mesh_lerp(int mesh_a, int mesh_b, float t, int tex,
                         float x, float y, float z,
                         float rx, float ry, float rz,
                         float sx, float sy, float sz,
                         float r, float g, float b);
/* ALBW-style grounding shadow: a soft dark disc flat on XZ at height y
 * (pass the floor height + a small epsilon). Depth-tested, not written.   */
void   lt_shadow(float x, float y, float z, float radius, float alpha);
/* Camera-facing textured quad in the 3D pass (sprite characters in a
 * diorama). Fullbright (no lighting), fogged, alpha-tested. w,h in world
 * units; u/v select an atlas sub-rect (0,0,1,1 = whole texture).          */
void   lt_billboard(int tex, float x, float y, float z, float w, float h,
                    float u0, float v0, float u1, float v1);

/* ---- 2D (batched, composited over 3D at frame end) -------------------- */
/* BMP; pure magenta (255,0,255) texels become transparent (color key).    */
int    lt_texture_load(const char* bmp_path, int* out_w, int* out_h);
void   lt_rect(float x, float y, float w, float h,
               float r, float g, float b, float a);
void   lt_sprite(int tex, float x, float y, float sx, float sy);
/* Full-control sprite: rotation (radians, around the sprite center),
 * tint+alpha. Negative sx/sy flips.                                       */
void   lt_sprite_ex(int tex, float x, float y, float sx, float sy,
                    float rot, float r, float g, float b, float a);
/* Atlas/tilemap workhorse: draw a sub-rect (UVs 0..1) into x,y,w,h.       */
void   lt_sprite_uv(int tex, float x, float y, float w, float h,
                    float u0, float v0, float u1, float v1);
/* As lt_sprite_uv, but multiplies each texel by (r,g,b) — a per-sprite    */
/* modulate/tint (e.g. season tinting a tile). Texel alpha still keys.     */
void   lt_sprite_uv_tinted(int tex, float x, float y, float w, float h,
                           float u0, float v0, float u1, float v1,
                           float r, float g, float b);
/* Grounded 2D atlas cell: keeps feet planted at `feet` while lifting the
 * upper body above `baseline` by `lift` logical pixels.                   */
#define LT_AGENTIC_2D_V1 1
int    lt_texture_has_alpha(int tex);
void   lt_sprite_grounded(int tex, int frame, int cols, int rows,
                          float x, float feet, float w, float h,
                          float baseline, int dir,
                          float r, float g, float b, float lift);
/* Smooth radial 2D glow quad centered at (cx,cy) with radii (rx,ry).      */
void   lt_glow_radial(float cx, float cy, float rx, float ry,
                      float r, float g, float b, float a);
/* Number of 2D quads recorded in the current/last completed frame.        */
int    lt_draw_count(void);
/* Built-in 8x8 debug font (uppercase; lowercase is upcased). 8px advance. */
void   lt_print(const char* text, float x, float y,
                float r, float g, float b, float a);

/* Centered, width-limited single line. Coordinates and size in logical pixels. */
void lt_caption(const char* text, float cx, float y, float width, float size,
                float r, float g, float b, float a);

/* ---- audio (48 kHz stereo mixer, 16 channels) -------------------------- */
int    lt_sound_load(const char* wav_path);
/* loop 0/1; returns a channel handle, or -1 if none free.                 */
int    lt_sound_play(int sound, float volume, int loop);
void   lt_sound_stop(int channel);
/* Live per-channel volume (0..1) — music crossfades between looping beds. */
void   lt_channel_volume(int channel, float volume);
void   lt_master_volume(float volume);
/* Optional loading uses the same lt_sound_load result; Wick also offers
 * try_load_sound without turning missing/invalid optional media into an error.
 * Unload refuses any active/paused user; all decoded assets are bounded. */
int    lt_sound_unload(int sound);
enum { LT_BUS_SFX = 0, LT_BUS_MUSIC = 1, LT_BUS_SPEECH = 2 };
/* Stable positive voice handles, never reused across reload/shutdown; -1
 * on invalid input, device failure, exhaustion or a full shared 16-slot pool.
 * New gains are 0..1; ramp/fade times are 0..60 seconds. Loop/paused: 0 or 1.
 * Invalid controls return 0 without changing state. Paused voices stay active. */
int    lt_voice_play(int sound, int bus, float volume, int loop, float fade_seconds);
int    lt_voice_stop(int voice, float fade_seconds);
int    lt_voice_pause(int voice, int paused);
int    lt_voice_active(int voice);
/* Atomic sample-clock equal-power replacement of new music-bus voices.
 * Failure leaves old music intact. Paused outgoing music retires immediately. */
int    lt_music(int sound, float volume, int loop, float crossfade_seconds);
int    lt_bus_volume(int bus, float volume, float ramp_seconds);
int    lt_ducking(float music_level, float attack_seconds, float release_seconds);

/* ---- input ------------------------------------------------------------ */
/* Merged keyboard + first gamepad. Names: left right up down z x c space
 * return escape a s d w.  Pad: dpad/left-stick=dirs, A=z, B=x, Y=c,
 * Start=return.  _down = held now; _pressed = went down this frame.       */
int    lt_input_down(const char* name);
int    lt_input_pressed(const char* name);
int    lt_gamepad_connected(void);
/* Rumble the connected pad (no-op without one). Intensities 0..1.          */
void   lt_rumble(float low, float high, int duration_ms);

/* Desktop left/middle/right mouse DOWN accepted inside the projected game.
 * Edge-only, including a DOWN+UP between polls. Hover, release, leave and later
 * resize cannot change an accepted edge. Unknown/null names and iOS return 0.
 * Unlike legacy mouse-as-touch, an outside/letterbox DOWN is rejected here. */
#define LT_MOUSE_BUTTONS_V1 1
int    lt_mouse_pressed(const char* button);

/* ---- touch (single point, 3DS-style) ----------------------------------- */
/* One touch point, like the 3DS touchscreen — deliberately not multitouch.
 * Coordinates are 400x240 screen pixels (the letterbox is undone for you),
 * clamped to the screen. While nothing is touching, _x/_y keep the last
 * touched position. On desktop the left mouse button is the finger.        */
int    lt_touch_down(void);       /* held now */
int    lt_touch_pressed(void);    /* went down this frame */
float  lt_touch_x(void);
float  lt_touch_y(void);
/* Last accepted press/begin snapshot, paired with the existing _pressed edge.
 * Coordinates are clamped logical 400x240 pixels, projected at begin rather
 * than at read time. _inside rejects letterbox/outside presses. Drag, release,
 * hover, window leave and resize cannot change it. Before boot/after shutdown:
 * x=y=0, inside=0. Several begins in one poll select the last begin.         */
#define LT_TOUCH_PRESS_V1 1
float  lt_touch_press_x(void);
float  lt_touch_press_y(void);
int    lt_touch_press_inside(void);

/* ---- desktop pointer ------------------------------------------------- */
/* Hover position, independent of the last touched position. Coordinates
 * use the same clamped 400x240 logical space at every render density.
 * _inside is true only over the presented game content, not the letterbox
 * or outside the window. Use touch_pressed with touch_press_x/y/inside for left-click
 * activation snapshots. No desktop pointer on iOS: _inside is always 0.
 * The native desktop cursor is visible by default; visibility has no effect
 * on hover/click tracking and is a no-op on iOS.                           */
// Compile-time feature guard for external platform backends supporting both
// older Lantern headers and the additive desktop pointer interface.
#define LT_DESKTOP_POINTER_V1 1
float  lt_pointer_x(void);
float  lt_pointer_y(void);
int    lt_pointer_inside(void);
void   lt_cursor_visible(int visible);

/* ---- save data --------------------------------------------------------- */
/* Persistent per-game storage (binary-safe). Files live under the user's
 * application-support dir: <support>/lantern/saves/<name>. Names:
 * [A-Za-z0-9_.-] only (anything else is rejected).                         */
int    lt_save_write(const char* name, const void* data, int len); /* 1 ok  */
/* Returns bytes read (0..buf_len; 0 = an existing empty save), or -1 when
 * the save can't be read: missing, unreadable, or an invalid name.         */
int    lt_save_read(const char* name, void* buf, int buf_len);

/* ---- misc -------------------------------------------------------------- */
double lt_time(void);             /* seconds since boot */

#ifdef __cplusplus
}
#endif
#endif /* LANTERN_H */
