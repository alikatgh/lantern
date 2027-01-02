// engine.cpp — implements the lantern C ABI (include/lantern.h) on top of
// Gfx + the platform layer (platform.hpp). This file owns ALL engine state
// and is platform-free; hosts (the Lua runner, C games) talk only through
// lantern.h, and the OS talks only through a platform_*.cpp backend.
#include "lantern.h"
#include "audio.hpp"
#include "gpu_tap.hpp"
#include "physics.hpp"
#include "motion.hpp"
#include "skeleton.hpp"
#include "glb.hpp"
#include "wasm_ext.hpp"
#if !defined(__wasi__)
#include "props_3ds.hpp"
#endif
#include "gfx.hpp"
#include "obj.hpp"
#include "platform.hpp"
#include "render_target.hpp"
#include "save_storage.hpp"
#include "native_frame_stats.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// The canonical named-input list (lantern.h documents these). The engine
// edge-detects over this list; what each name maps to is the backend's
// business (keyboard+pad on desktop, virtual pad later on touch screens).
const char* const kInputNames[] = {"left",  "right",  "up",     "down", "z",
                                   "x",     "c",      "space",  "return",
                                   "escape", "a",     "s",      "d",    "w"};

struct Engine {
    bool booted = false;
    int scoreCue = 0, scorePlaying = 0;
    bool nativeRendering = false;
    lt::Gfx gfx;
    int swSphere = -1, swCube = -1, swCyl = -1, swCone = -1, swPlane = -1, swSkelScratch = -1;
    std::unordered_map<int, int> swPropMesh;
    std::unordered_map<int, int> swImgTex;
    double prevTime = 0;
    double dt = 1.0 / 60.0;
    bool quit = false;
    bool escapeQuits = true;          // lt_escape_quits() opts out
    // engine-owned verification contract (works for EVERY host, not just
    // the Lua runner): LANTERN_SHOT/_FRAME/_FIXED_DT env vars
    const char* shotPath = nullptr;
    const char* frameJsonPath = nullptr;
    int shotFrame = 60;
    long frame = 0;
    double fixedDt = 0;               // >0 = deterministic timing mode
    std::unordered_map<std::string, bool> prevDown; // for _pressed edges
    uint32_t prevTouchSeq = 0;                      // for lt_touch_pressed
    lt::PlatformMouseButtons prevMouseButtons;
};
Engine E;

lt::Mat4 trs(float x, float y, float z, float rx, float ry, float rz,
             float sx, float sy, float sz) {
    return lt::mul(lt::translate(x, y, z),
                   lt::mul(lt::mul(lt::rotateZ(rz),
                                   lt::mul(lt::rotateY(ry), lt::rotateX(rx))),
                           lt::scale(sx, sy, sz)));
}

} // namespace

extern "C" {

int lt_boot(const char* title, int window_scale) {
    // Validate before any platform/frame allocation. The two modes are mutually
    // exclusive; no signs, padding, leading zeros or numeric prefixes accepted.
    int renderScale = 1;
    const char* scaleValue = std::getenv("LANTERN_RENDER_SCALE");
    const char* nativeValue = std::getenv("LANTERN_RENDER_NATIVE");
    const char* paintedValue = std::getenv("LANTERN_PAINTED_2D");
    const char* workersValue = std::getenv("LANTERN_RENDER_WORKERS");
    int renderWorkers = 0;
    if (paintedValue && (paintedValue[0] != '1' || paintedValue[1] != '\0')) {
        std::fprintf(stderr, "LANTERN_PAINTED_2D must be exactly 1\n");
        return 0;
    }
    if (workersValue) {
        if (!paintedValue || workersValue[0] < '1' || workersValue[0] > '8' || workersValue[1] != '\0') {
            std::fprintf(stderr, "LANTERN_RENDER_WORKERS requires LANTERN_PAINTED_2D=1 and an integer from 1 through 8\n");
            return 0;
        }
        renderWorkers = workersValue[0] - '0';
    }
    if (nativeValue && (nativeValue[0] != '1' || nativeValue[1] != '\0' || scaleValue)) {
        std::fprintf(stderr, "LANTERN_RENDER_NATIVE must be exactly 1 and cannot accompany LANTERN_RENDER_SCALE\n");
        return 0;
    }
    if (scaleValue) {
        if (scaleValue[0] == '1' && scaleValue[1] == '0' && scaleValue[2] == '\0') renderScale = 10;
        else if (scaleValue[0] >= '1' && scaleValue[0] <= '9' && scaleValue[1] == '\0') renderScale = scaleValue[0] - '0';
        else {
            std::fprintf(stderr, "LANTERN_RENDER_SCALE must be an unpadded decimal integer from 1 through 10\n");
            return 0;
        }
    }
    if (!lt::platInit(title, window_scale)) return 0;
    E.nativeRendering = nativeValue != nullptr;
    lt::platSetNativeRendering(E.nativeRendering);
    int width = 0, height = 0, frameW = 400, frameH = 240;
    if (E.nativeRendering && lt::platOutputSize(width, height))
        lt::nativeFrameSize(width, height, frameW, frameH);
    if (!(E.nativeRendering ? E.gfx.initNative(frameW, frameH) : E.gfx.init(renderScale))) {
        std::fprintf(stderr, "gfx init failed\n");
        lt::platShutdown();
        return 0;
    }
    if (!E.gfx.setPainted2D(paintedValue != nullptr, renderWorkers)) {
        std::fprintf(stderr, "painted compositor configuration failed\n");
        lt::platShutdown();
        E = Engine{};
        return 0;
    }
    // engine-owned frame-verification contract (any host, Lua or C):
    // LANTERN_SHOT=<prefix> [LANTERN_SHOT_FRAME=N] → save <prefix>.bmp at
    // frame N (default 60) and request quit.
    E.shotPath = std::getenv("LANTERN_SHOT");
    E.frameJsonPath = std::getenv("LANTERN_FRAME_JSON");
    if (E.frameJsonPath) E.gfx.setRecordDraws(true);
    if (const char* sf = std::getenv("LANTERN_SHOT_FRAME"))
        E.shotFrame = std::atoi(sf);
    // LANTERN_FIXED_DT=<seconds|1> → deterministic dt and lt_time (CI):
    // 1 or empty numeric means 1/60.
    if (const char* fd = std::getenv("LANTERN_FIXED_DT")) {
        E.fixedDt = std::atof(fd);
        if (E.fixedDt <= 0 || E.fixedDt >= 1.0) E.fixedDt = 1.0 / 60.0;
    }
    E.prevTime = lt::platTime();
    E.booted = true;
    lt::audioInit(); // failure = silent engine, not a boot failure
    return 1;
}

void lt_shutdown(void) {
    lt::audioShutdown();
    lt::platShutdown();
    E = Engine{};
}

int lt_frame_poll(void) {
    if (!E.booted) return 0; // not booted (or boot failed): never loop
    if (lt::nativeFrameStats().collecting())
        lt::nativeFrameStats().poll(lt::NativeFrameStats::now());
    // snapshot last frame's state for _pressed edge detection
    for (const char* name : kInputNames)
        E.prevDown[name] = lt_input_down(name) != 0;
    E.prevTouchSeq = lt::platTouch().seq;
    E.prevMouseButtons = lt::platMouseButtons();
    if (!lt::platPoll()) E.quit = true;
    // default dev behavior: Escape quits; lt_escape_quits(0) opts out
    if (E.escapeQuits && lt::platInputDown("escape") && !E.prevDown["escape"])
        E.quit = true;
    double now = lt::platTime();
    E.dt = now - E.prevTime;
    E.prevTime = now;
    if (E.dt > 0.1) E.dt = 0.1;
    if (E.fixedDt > 0) E.dt = E.fixedDt; // deterministic mode
    return E.quit ? 0 : 1;
}

double lt_frame_dt(void) { return E.dt; }

void lt_frame_begin(void) {
    if (!E.booted) return;
    lt::gpuTapBeginFrame();
    if (lt::gpuTap().skipSw) return;
    if (E.nativeRendering) {
        int width = 0, height = 0, frameW = 0, frameH = 0;
        if (lt::platOutputSize(width, height) && lt::nativeFrameSize(width, height, frameW, frameH) &&
            !E.gfx.resizeNative(frameW, frameH)) {
            std::fprintf(stderr, "native framebuffer resize failed\n");
            E.quit = true;
            return;
        }
    }
    E.gfx.beginFrame();
}

void lt_frame_end(void) {
    if (!E.booted) return;
    if (lt::gpuTap().skipSw) { E.frame++; return; }
    E.gfx.endFrame(); // flush the 2D batch into our framebuffer
    if (E.frame == E.shotFrame) {
        if (E.shotPath) E.gfx.screenshot(std::string(E.shotPath) + ".bmp");
        if (E.frameJsonPath) E.gfx.writeFrameJson(std::string(E.frameJsonPath) + ".json", E.frame);
        if (E.shotPath || E.frameJsonPath) E.quit = true; // verification run: capture, then exit the loop
    }
    E.frame++;
    lt::platPresent(E.gfx.framebuffer(), E.gfx.framebufferWidth(),
                    E.gfx.framebufferHeight(), E.gfx.framebufferPitch());
}

void lt_run(lt_update_fn update, lt_draw_fn draw) {
    while (lt_frame_poll()) {
        if (update) update(E.dt);
        lt_frame_begin();
        if (draw) draw();
        lt_frame_end();
    }
}

void lt_quit(void) { E.quit = true; }

void lt_escape_quits(int enable) { E.escapeQuits = enable != 0; }

void lt_resources_reset(void) {
    E.scoreCue = E.scorePlaying = 0;
    lt::gpuTapResetAll();
    lt::physWorld().clear();
    lt::motionWorld().clear();
    lt::skeletonWorld().clear();
    lt::extRegistry().clearWasm();
    E.gfx.reset();
    E.swSphere = E.swCube = E.swCyl = E.swCone = E.swPlane = E.swSkelScratch = -1;
    E.swPropMesh.clear();
    E.swImgTex.clear();
    lt::audioReset();
}

int lt_screen_w(void) { return lt::SCREEN_W; }
int lt_screen_h(void) { return lt::SCREEN_H; }
int lt_render_width(void) { return E.booted ? E.gfx.framebufferWidth() : 0; }
int lt_render_height(void) { return E.booted ? E.gfx.framebufferHeight() : 0; }
int lt_render_native(void) { return E.booted && E.nativeRendering ? 1 : 0; }
int lt_render_painted(void) { return E.booted && E.gfx.painted2DEnabled() ? 1 : 0; }
int lt_render_workers(void) { return E.booted ? E.gfx.painted2DWorkers() : 0; }

void lt_clear(float r, float g, float b) {
    lt::gpuPush({(float)lt::GPU_CLEAR, r, g, b});
    if (!lt::gpuTap().skipSw) E.gfx.clear(r, g, b);
}
void lt_sky(float r0, float g0, float b0, float r1, float g1, float b1) {
    lt::gpuPush({(float)lt::GPU_SKY, r0, g0, b0, r1, g1, b1});
    if (!lt::gpuTap().skipSw) E.gfx.clearSky(r0, g0, b0, r1, g1, b1);
}

void lt_screenshot(const char* bmp_path) { E.gfx.screenshot(bmp_path); }

void lt_camera(float ex, float ey, float ez, float tx, float ty, float tz,
               float fov_deg) {
    lt::gpuPush({(float)lt::GPU_CAMERA, ex, ey, ez, tx, ty, tz, fov_deg, 0.0f});
    if (!lt::gpuTap().skipSw) E.gfx.setCamera({ex, ey, ez}, {tx, ty, tz}, fov_deg);
}

void lt_camera_oblique(float ex, float ey, float ez, float tx, float ty, float tz,
                       float fov_deg, float skew_deg) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_CAMERA, ex, ey, ez, tx, ty, tz, fov_deg, skew_deg});
    if (!lt::gpuTap().skipSw) E.gfx.setCameraOblique({ex, ey, ez}, {tx, ty, tz}, fov_deg, skew_deg);
}

void lt_light(float dx, float dy, float dz, float ambient) {
    lt::gpuPush({(float)lt::GPU_HEMI_LIGHT, dx, dy, dz, 1.0f, 0.96f, 0.88f,
                 ambient * 0.7f, ambient * 0.82f, ambient});
    if (!lt::gpuTap().skipSw) E.gfx.setLight({dx, dy, dz}, ambient);
}

void lt_hemi_light(float dx, float dy, float dz,
                   float sr, float sg, float sb,
                   float gr, float gg, float gb) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_HEMI_LIGHT, dx, dy, dz, sr, sg, sb, gr, gg, gb});
    if (!lt::gpuTap().skipSw) E.gfx.setHemiLight({dx, dy, dz}, {sr, sg, sb}, {gr, gg, gb});
}

void lt_toon(float steps, float rim, float spec) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_TOON, steps, rim, spec});
}

void lt_point_light(int i, float x, float y, float z, float radius, float r,
                    float g, float b) {
    lt::gpuPush({(float)lt::GPU_POINT_LIGHT, (float)i, x, y, z, radius, r, g, b});
    if (!lt::gpuTap().skipSw) E.gfx.setPointLight(i, {x, y, z}, radius, {r, g, b});
}

void lt_fog(float start, float end, float r, float g, float b) {
    lt::gpuPush({(float)lt::GPU_FOG, start, end, r, g, b});
    if (!lt::gpuTap().skipSw) E.gfx.setFog(start, end, {r, g, b});
}

int lt_mesh_cube(void) {
    int id = E.gfx.makeCube();
    lt::gpuPushRes({(float)lt::GPU_MESH_REG, (float)id, 0.0f, 0, 0, 0, 0});
    return id;
}
int lt_mesh_plane(int segs) {
    int id = E.gfx.makePlane(segs);
    lt::gpuPushRes({(float)lt::GPU_MESH_REG, (float)id, 1.0f, (float)segs, 0, 0, 0});
    return id;
}
int lt_mesh_sphere(int seg) {
    int id = E.gfx.makeSphere(seg);
    lt::gpuPushRes({(float)lt::GPU_MESH_REG, (float)id, 2.0f, (float)seg, 0, 0, 0});
    return id;
}
int lt_mesh_cylinder(int seg) {
    int id = E.gfx.makeCylinder(seg);
    lt::gpuPushRes({(float)lt::GPU_MESH_REG, (float)id, 3.0f, (float)seg, 0, 0, 0});
    return id;
}
int lt_mesh_cone(int seg) {
    int id = E.gfx.makeCone(seg);
    lt::gpuPushRes({(float)lt::GPU_MESH_REG, (float)id, 4.0f, (float)seg, 0, 0, 0});
    return id;
}
int lt_mesh_terrain(int segs, float amp, float freq, int seed) {
    int id = E.gfx.makeTerrain(segs, amp, freq, seed);
    lt::gpuPushRes({(float)lt::GPU_MESH_REG, (float)id, 5.0f, (float)segs, amp, freq, (float)seed});
    return id;
}
int lt_prop_mesh(int kind) {
    lt::gpuTap().has3ds = true;
    int id = lt::gpuTap().nextPropMeshId++;
    lt::gpuPushRes({(float)lt::GPU_MESH_REG, (float)id, (float)(100 + kind), 0, 0, 0, 0});
#if !defined(__wasi__)
    if (!lt::gpuTap().skipSw) {
        std::vector<float> verts;
        lt::buildProp3dsMesh(kind, verts);
        if (!verts.empty()) {
            E.swPropMesh[id] = E.gfx.makeMesh(verts.data(), (int)verts.size() / lt::VERT_FLOATS);
        }
    }
#endif
    return id;
}
float lt_terrain_height(float x, float z, float amp, float freq, int seed) {
    return lt::Gfx::sampleTerrainHeight(x, z, amp, freq, seed);
}
void lt_terrain_splat(int mesh, int t_grass, int t_dirt, int t_stone, int t_cliff, int seed) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_TERRAIN_SPLAT, (float)mesh, (float)t_grass, (float)t_dirt,
                 (float)t_stone, (float)t_cliff, (float)seed});
#if !defined(__wasi__)
    if (!lt::gpuTap().skipSw) {
        auto mapTex = [](int tid) {
            auto it = E.swImgTex.find(tid);
            return it != E.swImgTex.end() ? it->second : tid;
        };
        E.gfx.drawTerrainSplatted(mesh, mapTex(t_grass), mapTex(t_dirt), mapTex(t_stone), mapTex(t_cliff));
    }
#endif
}
void lt_water_plane(float x, float y, float z, float w, float d, float time_sec) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_WATER, x, y, z, w, d, time_sec});
    if (!lt::gpuTap().skipSw) {
        int& planeId = E.swPlane;
        if (planeId < 0) planeId = E.gfx.makePlane(4);
        E.gfx.drawMesh(planeId, -1, trs(x, y, z, 0, 0, 0, w, 1, d), 0.14f, 0.56f, 0.88f);
    }
}
void lt_arc3d(float x, float y, float z, float r_in, float r_out,
              float a0, float a1, float r, float g, float b, float a) {
    lt::gpuPush({(float)lt::GPU_ARC3D, x, y, z, r_in, r_out, a0, a1, r, g, b, a});
    if (!lt::gpuTap().skipSw) E.gfx.drawArc3D({x, y, z}, r_in, r_out, a0, a1, r, g, b, a);
}
int lt_texture_gen(int style, int seed, float r, float g, float b) {
    int id = E.gfx.genTexture(style, seed, r, g, b);
    lt::gpuPushRes({(float)lt::GPU_TEX_REG, (float)id, (float)style, (float)seed, r, g, b});
    return id;
}
void lt_synth_tone(float freq, float dur, int wave, float vol, float slide) {
    lt::audioSynthTone(freq, dur, wave, vol, slide);
}
void lt_synth_sfx(int preset, float vol) {
    lt::audioSynthSfx(preset, vol);
}

int lt_mesh_create(const float* verts, int vert_count) {
    return E.gfx.makeMesh(verts, vert_count);
}

int lt_mesh_load_obj(const char* path) {
    std::vector<float> v;
    if (!lt::loadObj(path, v)) return -1;
    int id = E.gfx.makeMesh(v.data(), (int)v.size() / lt::VERT_FLOATS);
    if (id >= 0 && path) {
        lt::gpuTap().has3ds = true;
        lt::gpuPushResStr(lt::GPU_OBJ_REG, id, path);
    }
    return id;
}

int lt_score(int slot) {
    if (slot < 0 || slot > 255) return 0;
    E.scoreCue = slot;
    return slot != 0 && E.scorePlaying == slot;
}
int lt_score_cue(void) { return E.scoreCue; }
void lt_score_ready(int slot) { E.scorePlaying = slot == E.scoreCue ? slot : 0; }

void lt_draw_frame(int tex, int index, int cols, int rows, float x, float y, float w, float h, float a) {
    if (tex < 0 || cols < 1 || cols > 256 || rows < 1 || rows > 256 ||
        index < 0 || index >= cols * rows || w <= 0 || h <= 0 || a <= 0) return;
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_UI_FRAME, (float)tex, (float)index, (float)cols, (float)rows, x, y, w, h, a});
    if (!lt::gpuTap().skipSw) {
        auto it = E.swImgTex.find(tex);
        int swTex = it != E.swImgTex.end() ? it->second : tex;
        E.gfx.drawSpriteAtlas(swTex, index, cols, rows, x, y, w, h, a);
    }
}

int lt_load_img(const char* path) {
    if (!path || !*path) return -1;
    FILE* f = std::fopen(path, "rb");
    if (!f) return -1;
    std::fclose(f);
    lt::gpuTap().has3ds = true;
    int id = lt::gpuTap().nextImgTexId++;
    lt::gpuPushResStr(lt::GPU_IMG_TEX_REG, id, path);
#if !defined(__wasi__)
    if (!lt::gpuTap().skipSw) {
        int swTex = E.gfx.loadImageFile(path);
        if (swTex >= 0) E.swImgTex[id] = swTex;
    }
#endif
    return id;
}

void lt_draw_sprite_ui(int tex, float x, float y, float w, float h, float a) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_UI_IMG, (float)tex, x, y, w, h, a});
    if (!lt::gpuTap().skipSw) {
        auto it = E.swImgTex.find(tex);
        if (it != E.swImgTex.end()) {
            E.gfx.drawSpriteRect(it->second, x, y, w, h, a);
        } else {
            E.gfx.rect(x, y, w, h, 0.85f, 0.75f, 0.52f, a);
        }
    }
}

void lt_shadows(int enabled) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_SHADOW_CFG, enabled ? 1.0f : 0.0f});
}

void lt_bloom(float strength, float vignette) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_POST_CFG, strength, vignette});
}

void lt_draw_char(int kind, float x, float y, float z, float yaw,
                  float walk_phase, float speed, float swing_prog,
                  float dash_prog, float upgrade, float flash) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_CHAR_RIG, (float)kind, x, y, z, yaw,
                 walk_phase, speed, swing_prog, dash_prog, upgrade, flash});
    if (!lt::gpuTap().skipSw) {
        // Low-poly silhouettes for the CPU renderer. Keep the same origin,
        // facing, stride and attack phases as the GPU rig.
        if (E.swSphere < 0) E.swSphere = E.gfx.makeSphere(6);
        if (E.swCube < 0) E.swCube = E.gfx.makeCube();
        const float roll = dash_prog * 6.2831853f;
        const auto root = lt::mul(trs(x, y + 0.85f + 0.3f * std::sin(roll * 0.5f), z,
                                      roll, yaw, 0, 1, 1, 1), lt::translate(0, -0.85f, 0));
        auto part = [&](int mesh, float dx, float h, float dz, float w, float height, float d,
                        float r, float g, float b) {
            E.gfx.drawMesh(mesh, -1, lt::mul(root, trs(dx, h, dz, 0, 0, 0, w, height, d)),
                           r + flash * 0.5f, g + flash * 0.5f, b + flash * 0.5f);
        };
        if (kind == 2) {
            part(E.swCube, 0, 1.55f, 0, 2, 2.1f, 1.5f, .25f, .18f, .4f);
            part(E.swCube, 0, 2, .78f, 1.4f, .2f, .1f, 1, .55f, .15f);
            for (float side : {-1.f, 1.f}) {
                part(E.swCube, side*1.36f, 1.1f, .4f, .84f, 1.2f, .9f, .38f, .29f, .52f);
                part(E.swCube, side*.8f, 2.8f, 0, .32f, .8f, .4f, .86f, .6f, .18f);
            }
        } else {
            const float stride = .22f * speed * std::sin(walk_phase);
            for (float side : {-1.f, 1.f}) {
                part(E.swCube, side*.16f, .24f, side*stride, .22f, .46f, .32f, .25f, .16f, .14f);
                part(E.swSphere, side*.34f, .74f, -side*stride, .23f, .46f, .25f, .1f, .49f, .57f);
            }
            part(E.swCube, 0, .65f, 0, .55f, .7f, .5f, .05f, .34f, .43f);
            part(E.swSphere, 0, 1.33f, 0, .72f, .67f, .69f, .93f, .61f, .36f);
            part(E.swSphere, 0, 1.52f, -.08f, .82f, .56f, .76f, .75f, .18f, .06f);
            part(E.swSphere, 0, 1.86f, -.18f, .38f, .35f, .4f, .55f, .09f, .03f);
            part(E.swCube, 0, 1, 0, .76f, .17f, .68f, 1, .57f, .07f);
            part(E.swCube, -.18f, .77f, -.36f, .24f, .34f, .18f, 1, kind == 3 ? .9f : .5f, .08f);
            const bool sunblade = std::fmod(upgrade, 2.f) > .5f;
            const float swing = std::sin(swing_prog * 3.14159265f);
            part(E.swCube, .41f - .45f*swing, .72f, .6f + .3f*swing, .13f, .14f, 1.15f,
                 sunblade ? 1.f : .58f, .86f, sunblade ? .15f : 1.f);
        }
    }
}

void lt_phys_clear(void) { lt::physWorld().clear(); }
void lt_phys_box(float cx, float cz, float half_w, float half_d) { lt::physWorld().addBox(cx, cz, half_w, half_d); }

/* ---- Lantern 1.3 Motion Core ---- */
int lt_actor_create(int archetype, float scale) {
    return lt::motionWorld().create(archetype, scale);
}
void lt_actor_destroy(int actor) {
    lt::motionWorld().destroy(actor);
}
void lt_actor_config_spring(int actor, int channel, float freq, float damp, float resp) {
    lt::motionWorld().configSpring(actor, channel, freq, damp, resp);
}
void lt_actor_ground(int actor, float ground_y, float normal_x, float normal_z) {
    lt::motionWorld().setGround(actor, ground_y, normal_x, normal_z);
}
void lt_actor_look(int actor, float tx, float ty, float tz, float weight) {
    lt::motionWorld().setLook(actor, tx, ty, tz, weight);
}
void lt_actor_impulse(int actor, float ix, float iy, float iz, float hitstop_sec) {
    lt::motionWorld().addImpulse(actor, ix, iy, iz, hitstop_sec);
}
int lt_actor_step(int actor, float dt, float x, float y, float z, float yaw,
                  float speed, float swing_prog, float dash_prog, int flags) {
    return lt::motionWorld().step(actor, dt, x, y, z, yaw, speed, swing_prog, dash_prog, flags);
}
float lt_actor_bone_x(int actor, int bone) { return lt::motionWorld().boneCoord(actor, bone, 0); }
float lt_actor_bone_y(int actor, int bone) { return lt::motionWorld().boneCoord(actor, bone, 1); }
float lt_actor_bone_z(int actor, int bone) { return lt::motionWorld().boneCoord(actor, bone, 2); }

void lt_actor_draw(int actor, int kind, int equipment, float flash) {
    auto* a = lt::motionWorld().get(actor);
    if (!a) return;
    lt::gpuTap().has3ds = true;
    a->pose.f[0]  = (float)kind;
    a->pose.f[31] = (float)equipment;
    a->pose.f[32] = flash;
    auto& cmds = lt::gpuTap().cmds;
    cmds.push_back((float)lt::GPU_ACTOR_POSE);
    cmds.insert(cmds.end(), a->pose.f.begin(), a->pose.f.end());

#if !defined(__wasi__)
    if (!lt::gpuTap().skipSw) {
        // Native macOS/desktop sculpted character renderer using all 40 Motion Core 1.3 pose floats:
        // tapered tunic, rounded shoulders, copper hair crown + bangs + ponytail, eyes with highlights,
        // 2-bone IK limbs with ankle-pitched boots, 2-stage coupled ochre scarf, round bronze buckler,
        // hip ember lantern, and properly gripped sword + crossguard + hilt!
        if (E.swSphere < 0) E.swSphere = E.gfx.makeSphere(10);
        if (E.swCube < 0) E.swCube = E.gfx.makeCube();
        if (E.swCyl < 0) E.swCyl = E.gfx.makeCylinder(10);
        if (E.swCone < 0) E.swCone = E.gfx.makeCone(10);
        const auto& f = a->pose.f;
        const float x = f[1], y = f[2], z = f[3], yaw = f[4], sc = f[5];
        const float pDrop = f[6], pBounce = f[7], squashY = f[8];
        const float tPitch = f[9], tYaw = f[10], tRoll = f[11];
        const float hYaw = f[12], hPitch = f[13], hRoll = f[14];
        const float cPitch = f[15], cYaw = f[16], wRecoil = f[33];
        const float swing = f[28], dash = f[29], spd = f[30];
        const float pShiftX = f[34], pYaw = f[35];
        const float lAnkP = f[36], rAnkP = f[37];
        const float cTipP = f[38], cTipY = f[39];
        const float roll = dash * 6.2831853f;
        const auto root = lt::mul(
            trs(x, y + 0.85f * sc - pDrop + pBounce + 0.3f * std::sin(roll * 0.5f), z,
                roll, yaw, 0, sc, sc * squashY, sc),
            lt::translate(0, -0.85f, 0));
        auto partM = [&](int mesh, const lt::Mat4& m, float r, float g, float b) {
            E.gfx.drawMesh(mesh, -1, m, r + flash * 0.5f, g + flash * 0.5f, b + flash * 0.5f);
        };
        if (kind == 2 || (kind >= 30 && kind <= 35)) {
            const float slam = std::sin(swing * 3.14159265f);
            const float telegraph = (swing > 0.01f && swing < 0.30f) ? (swing / 0.30f) : 0.0f;
            const auto torso = lt::mul(root, trs(pShiftX * 0.5f, 1.50f - telegraph * 0.22f, 0,
                                                 tPitch + slam * 0.34f - telegraph * 0.20f, tYaw, tRoll, 1, 1, 1));
            partM(E.swCube, lt::mul(torso, trs(0, 0, 0, 0, 0, 0, 1.95f, 2.05f, 1.45f)), .22f, .16f, .36f);
            partM(E.swSphere, lt::mul(torso, trs(0, 0.08f, 0.62f, 0, 0, 0, 0.78f, 0.72f, 0.42f)), 1.0f, .44f, .12f);
            partM(E.swCube, lt::mul(torso, trs(0, 0.56f, 0.76f, hPitch * 0.4f, hYaw * 0.5f, 0, 1.38f, 0.22f, 0.14f)), 1.0f, .64f, .18f);
            for (float side : {-1.f, 1.f}) {
                partM(E.swCone, lt::mul(torso, trs(side * 0.82f, 1.24f, 0.06f, 0.18f, 0, side * -0.34f, 0.34f, 0.92f, 0.34f)), .90f, .64f, .18f);
                partM(E.swSphere, lt::mul(torso, trs(side * 1.18f, 0.62f, 0.02f, 0, 0, side * 0.2f, 0.68f, 0.58f, 0.68f)), .30f, .22f, .46f);
                const float gPitch = -0.35f - telegraph * 1.05f + slam * 1.45f;
                const auto arm = lt::mul(torso, trs(side * 1.34f, 0.36f, 0.16f, gPitch, 0, side * 0.16f, 1, 1, 1));
                partM(E.swCube, lt::mul(arm, trs(0, -0.58f, 0.18f, 0, 0, 0, 0.76f, 1.12f, 0.84f)), .38f, .29f, .52f);
                partM(E.swCube, lt::mul(arm, trs(0, -1.04f, 0.34f, 0, 0, 0, 0.82f, 0.34f, 0.62f)), .96f, .46f, .16f);
            }
        } else if (kind == 40 || kind == 41) {
            // Articulated Shrine Sentinel Knight (40) & Azure Cinder Trial Knight (41)
            const float kr = (kind == 41) ? 0.34f : 0.48f, kg = (kind == 41) ? 0.72f : 0.54f, kb2 = (kind == 41) ? 0.96f : 0.64f;
            const int aiState = equipment & 3;
            const auto pelvis = lt::mul(root, trs(pShiftX / std::max(0.5f, sc), 0.665f, 0, 0, pYaw, 0, 1, 1, 1));
            for (int li = 0; li < 2; ++li) {
                const float side = li == 0 ? -1.f : 1.f;
                const auto hip = lt::mul(pelvis, trs(side * 0.16f, 0.0f, 0, f[li == 0 ? 20 : 24], 0, side * 0.03f, 1, 1, 1));
                partM(E.swCyl, lt::mul(hip, trs(0, -0.15f, 0, 0, 0, 0, 0.21f, 0.30f, 0.21f)), kr * 0.8f, kg * 0.8f, kb2 * 0.8f);
                const auto knee = lt::mul(hip, trs(0, -0.295f, 0, f[li == 0 ? 22 : 26], 0, 0, 1, 1, 1));
                partM(E.swCyl, lt::mul(knee, trs(0, -0.18f, 0.02f, 0, 0, 0, 0.22f, 0.34f, 0.24f)), kr, kg, kb2);
            }
            const float sp = tPitch + (aiState == 1 ? -0.24f : aiState == 2 ? 0.36f : aiState == 3 ? 0.18f : 0.0f);
            const auto torso = lt::mul(pelvis, trs(0, 0.02f, 0, sp, tYaw - pYaw * 0.45f, tRoll, 1, 1, 1));
            partM(E.swCyl, lt::mul(torso, trs(0, 0.28f, 0, 0, 0, 0, 0.66f, 0.56f, 0.52f)), kr, kg, kb2);
            partM(E.swSphere, lt::mul(torso, trs(0, 0.78f, 0, 0, 0, 0, 0.52f, 0.52f, 0.52f)), kr * 1.1f, kg * 1.1f, kb2 * 1.1f);
            partM(E.swCube, lt::mul(torso, trs(0, 0.74f, 0.24f, 0, 0, 0, 0.30f, 0.09f, 0.06f)), 1.0f, 0.72f, 0.18f);
            partM(E.swCube, lt::mul(torso, trs(-0.40f, 0.24f, aiState == 3 ? -0.05f : 0.22f, 0, aiState == 3 ? -0.8f : 0.2f, 0, 0.10f, 0.74f, 0.52f)), kr * 0.7f, kg * 0.7f, kb2 * 0.7f);
            const float lPitch = (aiState == 1) ? -1.15f : (aiState == 2) ? 0.36f : (aiState == 3) ? 0.55f : -0.15f;
            const auto rArm = lt::mul(torso, trs(0.40f, 0.40f, 0.04f, lPitch, 0.12f, 0.20f, 1, 1, 1));
            partM(E.swCyl, lt::mul(rArm, trs(0, -0.12f, 0.52f, 1.5708f, 0, 0, 0.07f, 1.65f, 0.07f)), 0.76f, 0.82f, 0.90f);
        } else {
            const auto pelvis = lt::mul(root, trs(pShiftX / std::max(0.5f, sc), 0.665f, 0, 0, pYaw, 0, 1, 1, 1));
            // Nintendo 6-knot asymmetric gait legs with rounded thighs/boots & ankle pitch
            for (int li = 0; li < 2; ++li) {
                const float side = li == 0 ? -1.f : 1.f;
                const float hp = f[li == 0 ? 20 : 24];
                const float hr = f[li == 0 ? 21 : 25];
                const float kb = f[li == 0 ? 22 : 26];
                const float ank = li == 0 ? lAnkP : rAnkP;
                const auto hip = lt::mul(pelvis, trs(side * 0.145f, 0.0f, 0, hp, 0, hr, 1, 1, 1));
                partM(E.swCyl, lt::mul(hip, trs(0, -0.15f, 0, 0, 0, 0, 0.19f, 0.31f, 0.19f)), .68f, .62f, .48f);
                const auto knee = lt::mul(hip, trs(0, -0.295f, 0, kb, 0, 0, 1, 1, 1));
                partM(E.swCyl, lt::mul(knee, trs(0, -0.15f, 0.01f, 0, 0, 0, 0.19f, 0.30f, 0.19f)), .30f, .17f, .11f);
                partM(E.swCyl, lt::mul(knee, trs(0, -0.02f, 0.01f, 0, 0, 0, 0.22f, 0.08f, 0.22f)), .44f, .26f, .14f);
                const auto ankle = lt::mul(knee, trs(0, -0.295f, 0.03f, ank, 0, 0, 1, 1, 1));
                partM(E.swSphere, lt::mul(ankle, trs(0, -0.03f, 0.07f, 0, 0, 0, 0.22f, 0.15f, 0.34f)), .26f, .15f, .09f);
            }
            // Sculpted rounded teal tunic + flared hem + leather belt + gold buckle
            const auto torso = lt::mul(pelvis, trs(0, 0.02f, 0, tPitch, tYaw - pYaw * 0.45f, tRoll, 1, 1, 1));
            partM(E.swCyl, lt::mul(torso, trs(0, 0.06f, 0, 0, 0, 0, 0.64f, 0.28f, 0.56f)), .05f, .33f, .43f);
            partM(E.swCyl, lt::mul(torso, trs(0, 0.32f, 0, 0, 0, 0, 0.54f, 0.42f, 0.46f)), .07f, .42f, .52f);
            partM(E.swCyl, lt::mul(torso, trs(0, 0.12f, 0, 0, 0, 0, 0.60f, 0.09f, 0.52f)), .36f, .20f, .10f);
            partM(E.swCube, lt::mul(torso, trs(0, 0.12f, 0.26f, 0, 0, 0, 0.14f, 0.11f, 0.06f)), .96f, .78f, .26f);
            // Soft rounded ochre shawl collar + 2-stage coupled flowing scarf/cape chain
            partM(E.swSphere, lt::mul(torso, trs(0, 0.54f, 0.0f, 0, 0, 0, 0.72f, 0.22f, 0.60f)), .95f, .56f, .11f);
            const auto scarf1 = lt::mul(torso, trs(0, 0.48f, -0.22f, cPitch, cYaw, 0, 1, 1, 1));
            partM(E.swSphere, lt::mul(scarf1, trs(0, -0.18f, -0.05f, 0, 0, 0, 0.50f, 0.42f, 0.12f)), .92f, .50f, .10f);
            const auto scarf2 = lt::mul(scarf1, trs(0, -0.36f, -0.06f, cTipP - cPitch * 0.45f, cTipY - cYaw * 0.4f, 0, 1, 1, 1));
            partM(E.swSphere, lt::mul(scarf2, trs(0, -0.15f, -0.03f, 0, 0, 0, 0.36f, 0.36f, 0.09f)), .84f, .42f, .08f);

            // Horizon-stabilized gaze head + sculpted copper hair + side bangs + ponytail + eyes with glints
            const auto head = lt::mul(torso, trs(0, 0.64f, 0.01f, hPitch, hYaw, hRoll, 1, 1, 1));
            partM(E.swSphere, lt::mul(head, trs(0, 0.20f, 0, 0, 0, 0, 0.64f, 0.62f, 0.62f)), .96f, .70f, .50f);
            partM(E.swSphere, lt::mul(head, trs(0, 0.34f, -0.05f, 0, 0, 0, 0.72f, 0.48f, 0.68f)), .72f, .20f, .07f);
            // Side hair locks framing the face
            for (float side : {-1.f, 1.f}) {
                partM(E.swSphere, lt::mul(head, trs(side * 0.28f, 0.22f, 0.08f, 0, 0, side * 0.12f, 0.18f, 0.34f, 0.24f)), .70f, .19f, .06f);
                // Expressive dark iris + crisp white catchlight
                partM(E.swSphere, lt::mul(head, trs(side * 0.12f, 0.20f, 0.29f, 0, 0, 0, 0.08f, 0.11f, 0.05f)), .09f, .11f, .16f);
                partM(E.swSphere, lt::mul(head, trs(side * 0.11f + 0.015f, 0.23f, 0.315f, 0, 0, 0, 0.03f, 0.035f, 0.025f)), 1.0f, 1.0f, 1.0f);
            }
            // Flowing ponytail behind head
            partM(E.swSphere, lt::mul(head, trs(0, 0.38f, -0.34f, cPitch * 0.6f, cYaw * 0.6f, 0, 0.32f, 0.36f, 0.34f)), .58f, .13f, .04f);

            // Left arm: rounded sleeve + round bronze buckler shield + hip ember lantern (contralateral Nintendo pump)
            const float contra = (f[20] - f[24]) * 0.50f; // <0 when left leg leads -> right arm swings forward
            const float brace = swing > 0.01f ? std::sin(swing * 3.14159265f) * 0.55f : 0.0f;
            const auto lArm = lt::mul(torso, trs(-0.33f, 0.44f, 0.02f, -contra * 0.72f - brace, 0.16f + brace * 0.4f, -0.22f, 1, 1, 1));
            partM(E.swSphere, lt::mul(lArm, trs(0, -0.16f, 0.03f, 0, 0, 0, 0.20f, 0.38f, 0.20f)), .09f, .47f, .56f);
            partM(E.swSphere, lt::mul(lArm, trs(0, -0.33f, 0.06f, 0, 0, 0, 0.15f, 0.15f, 0.15f)), .95f, .69f, .49f);
            // Round bronze kite buckler with gold rim
            partM(E.swCyl, lt::mul(lArm, trs(-0.11f, -0.22f, 0.15f, 0, 0.25f, 1.5708f, 0.42f, 0.06f, 0.42f)), .82f, .60f, .24f);
            partM(E.swCyl, lt::mul(lArm, trs(-0.13f, -0.22f, 0.15f, 0, 0.25f, 1.5708f, 0.28f, 0.07f, 0.28f)), .12f, .42f, .50f);
            // Hip/back ember lantern (bright glowing gold when carrying flame in rig kind 3!)
            E.gfx.drawMeshGlow(E.swCyl, -1, lt::mul(torso, trs(-0.22f, 0.14f, -0.30f, cPitch * 0.4f, 0, 0, 0.18f, 0.26f, 0.18f)),
                               1.0f, kind == 3 ? 0.88f : 0.56f, kind == 3 ? 0.24f : 0.12f, kind == 3 ? 0.85f : 0.45f);

            // Right arm: outward Nintendo Link run carry + dynamic 3-hit combo slash during swing!
            const bool sunblade = (equipment & 1) != 0;
            const int combo = (equipment >> 1) & 3;
            const float sw = std::sin(swing * 3.14159265f);
            float swYaw = 0.22f + std::min(1.0f, spd) * 0.14f;
            float swPitch = 0.26f + contra * 0.58f;
            if (swing > 0.01f) {
                swYaw = (combo == 1) ? (0.72f - sw * 2.05f) : (-0.72f + sw * 2.05f);
                swPitch = (combo == 2) ? (-0.95f + sw * 1.90f) : (-0.25f + sw * 0.55f);
            }
            const auto rArm = lt::mul(torso, trs(0.34f, 0.44f, 0.03f, swPitch + wRecoil * 0.4f, swYaw, 0.24f + std::min(1.0f, spd) * 0.08f, 1, 1, 1));
            partM(E.swSphere, lt::mul(rArm, trs(0, -0.16f, 0.03f, 0, 0, 0, 0.20f, 0.38f, 0.20f)), .09f, .47f, .56f);
            partM(E.swSphere, lt::mul(rArm, trs(0, -0.33f, 0.06f, 0, 0, 0, 0.15f, 0.15f, 0.15f)), .95f, .69f, .49f);
            // Forged sword hilt + gold crossguard + tapered blade
            partM(E.swCyl, lt::mul(rArm, trs(0.02f, -0.32f, 0.10f, 1.5708f, 0, 0, 0.07f, 0.22f, 0.07f)), .34f, .20f, .10f);
            partM(E.swCube, lt::mul(rArm, trs(0.02f, -0.32f, 0.22f, 0, 0, 0, 0.30f, 0.07f, 0.07f)), .94f, .74f, .24f);
            E.gfx.drawMeshGlow(E.swCube, -1, lt::mul(rArm, trs(0.02f, -0.32f, 0.68f, 0, 0, 0, 0.09f, 0.045f, 0.88f)),
                               sunblade ? 1.0f : 0.72f, sunblade ? 0.84f : 0.90f, sunblade ? 0.22f : 1.0f,
                               sunblade ? 0.55f : 0.18f);
        }
    }
#endif
}

/* ---- Lantern 1.4 Data-Driven Skeletons & Linear-Blend Skinning ---- */
int lt_skel_create(int bone_count) {
    return lt::skeletonWorld().create(bone_count);
}
int lt_skel_bone(int skel, int bone_idx, int parent_idx, float bx, float by, float bz) {
    return lt::skeletonWorld().defineBone(skel, bone_idx, parent_idx, bx, by, bz) ? 1 : 0;
}
int lt_skel_bind_mesh(int skel, const float* verts20, int vert_count) {
    if (!lt::skeletonWorld().bindMesh(skel, verts20, vert_count)) return 0;
    lt::gpuTap().has3ds = true;
    auto& res = lt::gpuTap().resCmds;
    res.push_back((float)lt::GPU_SKEL_MESH_REG);
    res.push_back((float)skel);
    res.push_back((float)vert_count);
    res.insert(res.end(), verts20, verts20 + vert_count * 20);
    return 1;
}
int lt_skel_load_glb(const char* path) {
    if (!path || !*path) return -1;
    FILE* f = std::fopen(path, "rb");
    if (!f) return -1;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 20 || sz > 16 * 1024 * 1024) { std::fclose(f); return -1; }
    std::vector<uint8_t> buf((size_t)sz);
    size_t got = std::fread(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    if (got != buf.size()) return -1;
    std::vector<float> verts20;
    const int skel = lt::glb::loadGlbIntoSkeleton(buf.data(), buf.size(), lt::skeletonWorld(), verts20);
    if (skel < 0) return -1;
    const int vertCount = (int)(verts20.size() / 20);
    lt::gpuTap().has3ds = true;
    auto& res = lt::gpuTap().resCmds;
    res.push_back((float)lt::GPU_SKEL_MESH_REG);
    res.push_back((float)skel);
    res.push_back((float)vertCount);
    res.insert(res.end(), verts20.begin(), verts20.end());
    if (auto* s = lt::skeletonWorld().get(skel); s && s->hasEmbeddedTex) {
        lt::gpuPushResStr(lt::GPU_SKEL_GLB_TEX, skel, path);
    }
    return skel;
}
int lt_actor_drive_skel(int actor, int skel) {
    return lt::skeletonWorld().retargetFromActor(actor, skel) ? 1 : 0;
}
int lt_skel_set_bone(int skel, int bone_idx,
                     float px, float py, float pz,
                     float rx, float ry, float rz,
                     float sx, float sy, float sz) {
    return lt::skeletonWorld().setBonePose(skel, bone_idx, px, py, pz, rx, ry, rz, sx, sy, sz) ? 1 : 0;
}
void lt_skel_draw(int skel, int tex,
                  float x, float y, float z,
                  float rx, float ry, float rz,
                  float sx, float sy, float sz,
                  float r, float g, float b, float glow) {
    auto* s = lt::skeletonWorld().get(skel);
    if (!s || s->mesh.empty()) return;
    lt::skeletonWorld().solveMatrices(*s);
    lt::gpuTap().has3ds = true;
    auto& cmds = lt::gpuTap().cmds;
    cmds.push_back((float)lt::GPU_SKEL_DRAW);
    cmds.push_back((float)skel);
    cmds.push_back((float)tex);
    cmds.push_back(x); cmds.push_back(y); cmds.push_back(z);
    cmds.push_back(rx); cmds.push_back(ry); cmds.push_back(rz);
    cmds.push_back(sx); cmds.push_back(sy); cmds.push_back(sz);
    cmds.push_back(r); cmds.push_back(g); cmds.push_back(b);
    cmds.push_back(glow);
    cmds.push_back((float)s->boneCount);
    for (int i = 0; i < s->boneCount; ++i) {
        cmds.insert(cmds.end(), s->skin[(size_t)i].m, s->skin[(size_t)i].m + 16);
    }
    if (!lt::gpuTap().skipSw) {
        static std::vector<float> tmpVerts;
        lt::skeletonWorld().skinToBuffer(*s, tmpVerts);
        if (E.swSkelScratch < 0) E.swSkelScratch = E.gfx.makeMesh(tmpVerts.data(), (int)s->mesh.size());
        else E.gfx.updateMesh(E.swSkelScratch, tmpVerts.data(), (int)s->mesh.size());
        if (E.swSkelScratch >= 0) {
            E.gfx.drawMesh(E.swSkelScratch, tex, trs(x, y, z, rx, ry, rz, sx, sy, sz), r, g, b);
        }
    }
}

/* ---- Lantern 1.3 / Wick 0.8 Native & WASM Extension Registry ---- */
void lt_register_module(const char* mod_name, const LtExtEntry* entries, int count) {
    if (!mod_name || !entries || count <= 0) return;
    for (int i = 0; i < count; ++i) {
        if (entries[i].name && entries[i].fn) {
            lt::extRegistry().registerNative(mod_name, entries[i].name, entries[i].fn);
        }
    }
}
int lt_ext_load_wasm(const char* mod_name, const unsigned char* bytes, int len) {
    if (!mod_name || !bytes || len < 8) return 0;
    std::string err;
    return lt::extRegistry().loadWasmBytes(mod_name, bytes, (size_t)len, err) ? 1 : 0;
}
int lt_ext_load_wasm_file(const char* mod_name, const char* path) {
    if (!mod_name || !path || !*path) return 0;
    if (lt::extRegistry().hasWasm(mod_name, "") ) return 1;
    FILE* f = std::fopen(path, "rb");
    if (!f) return 0;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 8 || sz > 2 * 1024 * 1024) { std::fclose(f); return 0; }
    std::vector<uint8_t> buf((size_t)sz);
    size_t got = std::fread(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    if (got != buf.size()) return 0;
    std::string err;
    return lt::extRegistry().loadWasmBytes(mod_name, buf.data(), buf.size(), err) ? 1 : 0;
}
int lt_ext_available(const char* mod_name, const char* fn_name) {
    if (!mod_name || !fn_name || !*mod_name || !*fn_name) return 0;
    return (lt::extRegistry().hasNative(mod_name, fn_name) ||
            lt::extRegistry().hasWasm(mod_name, fn_name)) ? 1 : 0;
}
int lt_ext_call(const char* mod_name, const char* fn_name,
                const double* args, int argc, double* out) {
    if (!mod_name || !fn_name || !out) return 0;
    std::string err;
    return lt::extRegistry().call(mod_name, fn_name, args, argc, *out, err) ? 1 : 0;
}
void lt_phys_circle(float cx, float cz, float radius) { lt::physWorld().addCircle(cx, cz, radius); }
int  lt_phys_resolve(float x, float z, float radius) { return lt::physWorld().resolve(x, z, radius) ? 1 : 0; }
float lt_phys_x(void) { return lt::physWorld().lastX; }
float lt_phys_z(void) { return lt::physWorld().lastZ; }

void lt_billboard(int tex, float x, float y, float z, float w, float h,
                  float u0, float v0, float u1, float v1) {
    E.gfx.billboard(tex, {x, y, z}, w, h, u0, v0, u1, v1);
}

void lt_shadow(float x, float y, float z, float radius, float alpha) {
    lt::gpuPush({(float)lt::GPU_SHADOW, x, y, z, radius, alpha});
    if (!lt::gpuTap().skipSw) E.gfx.shadowBlob({x, y, z}, radius, alpha);
}

void lt_draw_mesh_lerp(int mesh_a, int mesh_b, float t, int tex, float x,
                       float y, float z, float rx, float ry, float rz,
                       float sx, float sy, float sz, float r, float g,
                       float b) {
    lt::gpuPush({(float)lt::GPU_DRAW, (float)mesh_a, (float)tex, x, y, z, rx, ry, rz, sx, sy, sz, r, g, b, 0, 0, 0});
    if (!lt::gpuTap().skipSw)
        E.gfx.drawMeshLerp(mesh_a, mesh_b, t, tex,
                           trs(x, y, z, rx, ry, rz, sx, sy, sz), r, g, b);
}

void lt_draw_mesh(int mesh, int tex, float x, float y, float z, float rx,
                  float ry, float rz, float sx, float sy, float sz, float r,
                  float g, float b) {
    lt::gpuPush({(float)lt::GPU_DRAW, (float)mesh, (float)tex, x, y, z, rx, ry, rz, sx, sy, sz, r, g, b, 0, 0, 0});
    if (!lt::gpuTap().skipSw) {
        int swMesh = mesh;
        if (swMesh >= 1000) {
            auto it = E.swPropMesh.find(swMesh);
            if (it == E.swPropMesh.end()) return;
            swMesh = it->second;
        }
        int swTex = tex;
        if (swTex >= 2000) {
            auto it = E.swImgTex.find(swTex);
            swTex = it != E.swImgTex.end() ? it->second : -1;
        }
        E.gfx.drawMesh(swMesh, swTex, trs(x, y, z, rx, ry, rz, sx, sy, sz), r, g, b);
    }
}

void lt_draw_fx(int mesh, int tex, float x, float y, float z, float rx,
                float ry, float rz, float sx, float sy, float sz, float r,
                float g, float b, float ao_base, float wind_amp, float glow) {
    (void)ao_base; (void)wind_amp;
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_DRAW, (float)mesh, (float)tex, x, y, z, rx, ry, rz, sx, sy, sz, r, g, b, ao_base, wind_amp, glow});
    if (!lt::gpuTap().skipSw) {
        int swMesh = mesh;
        if (swMesh >= 1000) {
            auto it = E.swPropMesh.find(swMesh);
            if (it != E.swPropMesh.end()) {
                swMesh = it->second;
            } else {
                if (E.swCube < 0) E.swCube = E.gfx.makeCube();
                swMesh = E.swCube;
            }
        }
        int swTex = tex;
        if (swTex >= 2000) {
            auto it = E.swImgTex.find(swTex);
            swTex = it != E.swImgTex.end() ? it->second : -1;
        }
        E.gfx.drawMeshGlow(swMesh, swTex, trs(x, y, z, rx, ry, rz, sx, sy, sz), r, g, b, glow);
    }
}

int lt_texture_load(const char* bmp_path, int* out_w, int* out_h) {
    return E.gfx.loadTexture(bmp_path, out_w, out_h);
}

void lt_rect(float x, float y, float w, float h, float r, float g, float b,
             float a) {
    lt::gpuPush({(float)lt::GPU_RECT, x, y, w, h, r, g, b, a});
    if (!lt::gpuTap().skipSw) E.gfx.rect(x, y, w, h, r, g, b, a);
}

void lt_panel9(float x, float y, float w, float h, int style) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_PANEL9, x, y, w, h, (float)style});
    if (!lt::gpuTap().skipSw) {
        if (style == 0) {
            E.gfx.rect(x, y, w, h, 0.42f, 0.28f, 0.14f, 0.96f);
            E.gfx.rect(x + 1.5f, y + 1.5f, w - 3, h - 3, 0.88f, 0.78f, 0.56f, 0.96f);
        } else if (style == 2) {
            E.gfx.rect(x, y, w, h, 0.86f, 0.66f, 0.24f, 0.96f);
            E.gfx.rect(x + 1.5f, y + 1.5f, w - 3, h - 3, 0.08f, 0.11f, 0.17f, 0.92f);
        } else {
            E.gfx.rect(x, y, w, h, 0.26f, 0.34f, 0.44f, 0.88f);
            E.gfx.rect(x + 1, y + 1, w - 2, h - 2, 0.05f, 0.08f, 0.13f, 0.86f);
        }
    }
}

void lt_heart(float x, float y, int state) {
    lt::gpuTap().has3ds = true;
    lt::gpuPush({(float)lt::GPU_HEART, x, y, (float)state});
    if (!lt::gpuTap().skipSw) {
        // Sculpted pixel-art ruby heart silhouette instead of flat red squares
        auto drawShape = [&](float ox, float oy, float s, float r, float g, float b, float a) {
            E.gfx.rect(ox + 1 * s, oy + 0 * s, 3 * s, 2 * s, r, g, b, a);
            E.gfx.rect(ox + 6 * s, oy + 0 * s, 3 * s, 2 * s, r, g, b, a);
            E.gfx.rect(ox + 0 * s, oy + 1.5f * s, 10 * s, 3 * s, r, g, b, a);
            E.gfx.rect(ox + 1 * s, oy + 4.5f * s, 8 * s, 2 * s, r, g, b, a);
            E.gfx.rect(ox + 2.5f * s, oy + 6.5f * s, 5 * s, 1.5f * s, r, g, b, a);
            E.gfx.rect(ox + 4 * s, oy + 8 * s, 2 * s, 1.5f * s, r, g, b, a);
        };
        drawShape(x, y, 1.0f, 0.16f, 0.06f, 0.09f, 0.92f);
        if (state >= 2) {
            drawShape(x + 1, y + 1, 0.8f, 0.94f, 0.18f, 0.28f, 1.0f);
            E.gfx.rect(x + 2.2f, y + 2.0f, 1.8f, 1.4f, 1.0f, 0.72f, 0.76f, 0.95f);
        } else if (state == 1) {
            E.gfx.rect(x + 1.5f, y + 1.5f, 3.5f, 5.0f, 0.94f, 0.18f, 0.28f, 1.0f);
            E.gfx.rect(x + 3.0f, y + 6.5f, 2.0f, 2.0f, 0.94f, 0.18f, 0.28f, 1.0f);
        }
    }
}

void lt_sprite(int tex, float x, float y, float sx, float sy) {
    E.gfx.sprite(tex, x, y, sx, sy);
}

void lt_sprite_ex(int tex, float x, float y, float sx, float sy, float rot,
                  float r, float g, float b, float a) {
    E.gfx.spriteEx(tex, x, y, sx, sy, rot, r, g, b, a);
}

void lt_sprite_uv(int tex, float x, float y, float w, float h, float u0,
                  float v0, float u1, float v1) {
    E.gfx.spriteUV(tex, x, y, w, h, u0, v0, u1, v1);
}

void lt_sprite_uv_tinted(int tex, float x, float y, float w, float h, float u0,
                         float v0, float u1, float v1, float r, float g,
                         float b) {
    E.gfx.spriteUVTinted(tex, x, y, w, h, u0, v0, u1, v1, r, g, b);
}

void lt_print(const char* text, float x, float y, float r, float g, float b,
              float a) {
    lt::gpuPushPrint(text, x, y, r, g, b, a);
    if (!lt::gpuTap().skipSw) E.gfx.print(text, x, y, r, g, b, a);
}

void lt_caption(const char* text, float cx, float y, float width, float size,
                float r, float g, float b, float a) {
    if (!text || !*text || !std::isfinite(cx) || !std::isfinite(y) ||
        !std::isfinite(size) || !std::isfinite(width) || width <= 0 || size <= 0) return;
    size = std::min(128.f, size);
    width = std::min(4096.f, width);
    lt::gpuPushPrint(text, cx, y, r, g, b, a, width, size);
    if (!lt::gpuTap().skipSw) {
        const float count = (float)std::strlen(text);
        const float advance = std::min(size * 0.8f, width / count);
        E.gfx.print(text, cx - advance * count * 0.5f, y, r, g, b, a, advance, size);
    }
}

int lt_texture_has_alpha(int tex) {
    return E.booted && E.gfx.textureHasAlpha(tex) ? 1 : 0;
}

void lt_sprite_grounded(int tex, int frame, int cols, int rows,
                        float x, float feet, float w, float h,
                        float baseline, int dir,
                        float r, float g, float b, float lift) {
    if (E.booted)
        E.gfx.spriteGrounded(tex, frame, cols, rows, x, feet, w, h, baseline, dir, r, g, b, lift);
}

void lt_glow_radial(float cx, float cy, float rx, float ry,
                    float r, float g, float b, float a) {
    if (E.booted)
        E.gfx.glowRadial(cx, cy, rx, ry, r, g, b, a);
}

int lt_draw_count(void) {
    return E.booted ? E.gfx.drawCount() : 0;
}

int lt_input_down(const char* name) { return lt::platInputDown(name); }

int lt_input_pressed(const char* name) {
    if (!lt_input_down(name)) return 0;
    auto it = E.prevDown.find(name);
    return (it == E.prevDown.end() || !it->second) ? 1 : 0;
}

int lt_gamepad_connected(void) { return lt::platGamepadConnected(); }

void lt_rumble(float low, float high, int duration_ms) {
    lt::platRumble(low, high, duration_ms);
}

int lt_touch_down(void) { return lt::platTouch().down ? 1 : 0; }

int lt_mouse_pressed(const char* button) {
    if (!E.booted || !button) return 0;
    const auto now = lt::platMouseButtons();
    if (std::strcmp(button, "left") == 0) return now.left != E.prevMouseButtons.left;
    if (std::strcmp(button, "middle") == 0) return now.middle != E.prevMouseButtons.middle;
    if (std::strcmp(button, "right") == 0) return now.right != E.prevMouseButtons.right;
    return 0;
}

int lt_touch_pressed(void) {
    // seq-based, not level-based: a tap shorter than one frame (fast click,
    // synthetic tap) still bumps seq even though down is already false again
    return lt::platTouch().seq != E.prevTouchSeq ? 1 : 0;
}

float lt_touch_x(void) { return lt::platTouch().x; }
float lt_touch_y(void) { return lt::platTouch().y; }
float lt_touch_press_x(void) { return E.booted ? lt::platTouch().pressX : 0; }
float lt_touch_press_y(void) { return E.booted ? lt::platTouch().pressY : 0; }
int lt_touch_press_inside(void) { return E.booted && lt::platTouch().pressInside ? 1 : 0; }

float lt_pointer_x(void) { return lt::platPointer().x; }
float lt_pointer_y(void) { return lt::platPointer().y; }
int lt_pointer_inside(void) { return lt::platPointer().inside ? 1 : 0; }
void lt_cursor_visible(int visible) { lt::platCursorVisible(visible != 0); }

int lt_sound_load(const char* wav_path) { return lt::audioLoad(wav_path); }

int lt_sound_play(int sound, float volume, int loop) {
    return lt::audioPlay(sound, volume, loop != 0);
}

void lt_sound_stop(int channel) { lt::audioStop(channel); }

void lt_channel_volume(int channel, float volume) {
    lt::audioChannelVolume(channel, volume);
}

void lt_master_volume(float volume) { lt::audioMaster(volume); }
int lt_sound_unload(int sound) { return lt::audioUnload(sound); }
int lt_voice_play(int sound, int bus, float volume, int loop, float fade) {
    if (loop != 0 && loop != 1) return -1;
    return lt::audioVoicePlay(sound, bus, volume, loop != 0, fade);
}
int lt_voice_stop(int voice, float fade) { return lt::audioVoiceStop(voice, fade); }
int lt_voice_pause(int voice, int paused) {
    if (paused != 0 && paused != 1) return 0;
    return lt::audioVoicePause(voice, paused != 0);
}
int lt_voice_active(int voice) { return lt::audioVoiceActive(voice); }
int lt_music(int sound, float volume, int loop, float fade) {
    if (loop != 0 && loop != 1) return -1;
    return lt::audioMusic(sound, volume, loop != 0, fade);
}
int lt_bus_volume(int bus, float volume, float ramp) {
    return lt::audioBusVolume(bus, volume, ramp);
}
int lt_ducking(float level, float attack, float release) {
    return lt::audioDucking(level, attack, release);
}

int lt_save_write(const char* name, const void* data, int len) {
    if (!lt::saveNameOk(name) || len < 0 || (len && !data)) return 0;
    const auto& root = lt::desktopSaveRoot();
    std::string p = root.selected() ? std::string{} : lt::platSavePath(name);
    if (!root.selected() && p.empty()) return 0;
    FILE* f = root.openFile(name, p, true);
    if (!f) return 0;
    size_t wrote = len ? std::fwrite(data, 1, (size_t)len, f) : 0;
    const int closed = std::fclose(f);
    return wrote == (size_t)len && closed == 0 ? 1 : 0;
}

int lt_save_read(const char* name, void* buf, int buf_len) {
    if (!lt::saveNameOk(name) || buf_len < 0 || (buf_len && !buf)) return -1;
    const auto& root = lt::desktopSaveRoot();
    std::string p = root.selected() ? std::string{} : lt::platSavePath(name);
    if (!root.selected() && p.empty()) return -1;
    FILE* f = root.openFile(name, p, false);
    if (!f) return -1;
    int got = (int)std::fread(buf, 1, (size_t)buf_len, f);
    const bool failed = std::ferror(f) != 0;
    const int closed = std::fclose(f);
    return failed || closed != 0 ? -1 : got;
}

double lt_time(void) {
    if (E.fixedDt > 0) return E.frame * E.fixedDt; // deterministic mode
    return lt::platTime();
}

} // extern "C"
