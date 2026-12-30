// wick_host.cpp — runs a wick game (main.wick) against the lantern C ABI.
// Mirrors the Lua host's dev loop exactly: hot-reload on save, in-engine
// error screen with file:line, LANTERN_SHOT handled by the engine. The
// lt.* API is registered with TYPED signatures, so a wrong argument is a
// compile error on screen, not a runtime surprise.
#include "wick_host.hpp"
#include "lantern.h"
#include "path_sandbox.hpp"
#include "../wick/wick.hpp"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <limits>
#include <fstream>
#include <memory>
#include <exception>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <vector>

using wick::Value;
using wick::VM;

static std::string g_dir;

// Resolve under g_dir or set a runtime error and return false.
static bool resolvePath(VM& vm, const std::string& rel, std::string& out) {
    std::string err;
    if (!lt::pathResolveUnder(g_dir, rel, out, err)) {
        wick::setError(vm, "path refused: " + err);
        return false;
    }
    struct stat st{};
    if (stat(out.c_str(), &st) != 0 && rel.find('/') == std::string::npos) {
        std::string alt, altErr;
        if (lt::pathResolveUnder(g_dir, "assets/" + rel, alt, altErr) && stat(alt.c_str(), &st) == 0) {
            out = alt;
        }
    }
    return true;
}

// ---- natives: thin typed shims over lt_* ----------------------------------
#define N0(name, call) \
    static Value name(VM&, const Value*, int) { call; return Value::nil(); }
#define NARG(i) (float)a[i].d

static Value wFramebufferW(VM&, const Value*, int) { return Value::num(lt_render_width()); }
static Value wFramebufferH(VM&, const Value*, int) { return Value::num(lt_render_height()); }
static Value wRenderNative(VM&, const Value*, int) { return Value::boolean(lt_render_native() != 0); }
static Value wRenderPainted(VM&, const Value*, int) { return Value::boolean(lt_render_painted() != 0); }
static Value wRenderWorkers(VM&, const Value*, int) { return Value::num(lt_render_workers()); }
static Value wClear(VM&, const Value* a, int) { lt_clear(NARG(0), NARG(1), NARG(2)); return Value::nil(); }
static Value wCamera(VM&, const Value* a, int) { lt_camera(NARG(0), NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6)); return Value::nil(); }
static Value wLight(VM&, const Value* a, int) { lt_light(NARG(0), NARG(1), NARG(2), NARG(3)); return Value::nil(); }
static Value wPointLight(VM&, const Value* a, int) { lt_point_light((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7)); return Value::nil(); }
static Value wFog(VM&, const Value* a, int) { lt_fog(NARG(0), NARG(1), NARG(2), NARG(3), NARG(4)); return Value::nil(); }
static Value wCube(VM&, const Value*, int) { return Value::num(lt_mesh_cube()); }
static Value wPlane(VM&, const Value* a, int) { return Value::num(lt_mesh_plane((int)a[0].d)); }
static Value wSphere(VM&, const Value* a, int) { return Value::num(lt_mesh_sphere((int)a[0].d)); }
static Value wCylinder(VM&, const Value* a, int) { return Value::num(lt_mesh_cylinder((int)a[0].d)); }
static Value wCone(VM&, const Value* a, int) { return Value::num(lt_mesh_cone((int)a[0].d)); }
static Value wMesh(VM& vm, const Value* a, int) {
    int n = wick::listLen(a[0]);
    if (n == 0 || n % 12 != 0) {
        wick::setError(vm, "lt.mesh: table length must be a multiple of "
                           "12 (pos3 normal3 uv2 rgba4 per vertex)");
        return Value::nil();
    }
    std::vector<float> v((size_t)n);
    for (int i = 0; i < n; i++) v[(size_t)i] = (float)wick::listGet(a[0], i).d;
    return Value::num(lt_mesh_create(v.data(), n / 12));
}
static Value wLoadMesh(VM& vm, const Value* a, int) {
    std::string p;
    if (!resolvePath(vm, wick::getStr(a[0]), p)) return Value::num(-1);
    int id = lt_mesh_load_obj(p.c_str());
    if (id < 0) wick::setError(vm, "load_mesh failed: " + wick::getStr(a[0]));
    return Value::num(id);
}
static Value wDraw(VM&, const Value* a, int) {
    lt_draw_mesh((int)a[0].d, (int)a[13].d, NARG(1), NARG(2), NARG(3),
                 NARG(4), NARG(5), NARG(6), NARG(7), NARG(8), NARG(9),
                 NARG(10), NARG(11), NARG(12));
    return Value::nil();
}
static Value wDrawLerp(VM&, const Value* a, int) {
    lt_draw_mesh_lerp((int)a[0].d, (int)a[1].d, NARG(2), (int)a[15].d,
                      NARG(3), NARG(4), NARG(5), NARG(6), NARG(7), NARG(8),
                      NARG(9), NARG(10), NARG(11), NARG(12), NARG(13),
                      NARG(14));
    return Value::nil();
}
static Value wShadow(VM&, const Value* a, int) { lt_shadow(NARG(0), NARG(1), NARG(2), NARG(3), NARG(4)); return Value::nil(); }
static Value wBillboard(VM&, const Value* a, int) { lt_billboard((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7), NARG(8), NARG(9)); return Value::nil(); }
static Value wRect(VM&, const Value* a, int) { lt_rect(NARG(0), NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7)); return Value::nil(); }
static Value wLoadTexture(VM& vm, const Value* a, int) {
    std::string p;
    if (!resolvePath(vm, wick::getStr(a[0]), p)) return Value::num(-1);
    int w, h;
    int id = lt_texture_load(p.c_str(), &w, &h);
    if (id < 0) wick::setError(vm, "load_texture failed: " + wick::getStr(a[0]));
    return Value::num(id);
}
static Value wSprite(VM&, const Value* a, int) { lt_sprite((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4)); return Value::nil(); }
static Value wSpriteEx(VM&, const Value* a, int) { lt_sprite_ex((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7), NARG(8), NARG(9)); return Value::nil(); }
static Value wSpriteUV(VM&, const Value* a, int) { lt_sprite_uv((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7), NARG(8)); return Value::nil(); }
static Value wSpriteUVTinted(VM&, const Value* a, int) { lt_sprite_uv_tinted((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7), NARG(8), NARG(9), NARG(10), NARG(11)); return Value::nil(); }
static Value wTextureHasAlpha(VM&, const Value* a, int) { return Value::boolean(lt_texture_has_alpha((int)a[0].d) != 0); }
static Value wSpriteGrounded(VM&, const Value* a, int) {
    lt_sprite_grounded((int)a[0].d, (int)a[1].d, (int)a[2].d, (int)a[3].d,
                       NARG(4), NARG(5), NARG(6), NARG(7),
                       NARG(8), (int)a[9].d,
                       NARG(10), NARG(11), NARG(12), NARG(13));
    return Value::nil();
}
static Value wGlowRadial(VM&, const Value* a, int) {
    lt_glow_radial(NARG(0), NARG(1), NARG(2), NARG(3),
                   NARG(4), NARG(5), NARG(6), NARG(7));
    return Value::nil();
}
static Value wDrawCount(VM&, const Value*, int) { return Value::num(lt_draw_count()); }
static Value wCaption(VM&, const Value* a, int) { lt_caption(wick::getStr(a[0]).c_str(), NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7), NARG(8)); return Value::nil(); }
static Value wPrint(VM&, const Value* a, int) { lt_print(wick::getStr(a[0]).c_str(), NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6)); return Value::nil(); }
static Value wKey(VM&, const Value* a, int) { return Value::boolean(lt_input_down(wick::getStr(a[0]).c_str()) != 0); }
static Value wPressed(VM&, const Value* a, int) { return Value::boolean(lt_input_pressed(wick::getStr(a[0]).c_str()) != 0); }
static Value wGamepad(VM&, const Value*, int) { return Value::boolean(lt_gamepad_connected() != 0); }
static Value wRumble(VM&, const Value* a, int) { lt_rumble(NARG(0), NARG(1), (int)a[2].d); return Value::nil(); }
static Value wLoadSound(VM& vm, const Value* a, int) {
    std::string p;
    if (!resolvePath(vm, wick::getStr(a[0]), p)) return Value::num(-1);
    int id = lt_sound_load(p.c_str());
    if (id < 0) wick::setError(vm, "load_sound failed: " + wick::getStr(a[0]));
    return Value::num(id);
}
// Validate doubles before narrowing to int/float. Typed signatures reject
// wrong Wick types at compile time; these guards also protect direct embedding.
static bool audioNumber(VM& vm, const Value& a, double low, double high,
                        bool integral, const char* operation) {
    if (a.tag == Value::NUM && std::isfinite(a.d) && a.d >= low && a.d <= high &&
        (!integral || std::trunc(a.d) == a.d)) return true;
    wick::setError(vm, std::string(operation) + ": invalid audio argument");
    return false;
}
static bool audioId(VM& vm, const Value& a, const char* operation) {
    return audioNumber(vm, a, -1, std::numeric_limits<int>::max(), true, operation);
}
static bool audioGain(VM& vm, const Value& a, const char* operation) {
    return audioNumber(vm, a, 0, 1, false, operation);
}
static bool audioTime(VM& vm, const Value& a, const char* operation) {
    return audioNumber(vm, a, 0, 60, false, operation);
}
static bool audioFlag(VM& vm, const Value& a, const char* operation) {
    return audioNumber(vm, a, 0, 1, true, operation);
}
static Value wTryLoadSound(VM& vm, const Value* a, int) {
    std::string p;
    if (!resolvePath(vm, wick::getStr(a[0]), p)) return Value::num(-1);
    return Value::num(lt_sound_load(p.c_str()));
}
static Value wPlay(VM& vm, const Value* a, int) {
    const double gainLimit = double(std::numeric_limits<float>::max()) / 16;
    if (!audioId(vm, a[0], "play") || !audioNumber(vm, a[1], -gainLimit, gainLimit, false, "play") ||
        !audioNumber(vm, a[2], -std::numeric_limits<double>::max(),
                     std::numeric_limits<double>::max(), false, "play")) return Value::num(-1);
    return Value::num(lt_sound_play((int)a[0].d, NARG(1), a[2].d != 0));
}
static Value wStop(VM& vm, const Value* a, int) {
    if (audioId(vm, a[0], "stop")) lt_sound_stop((int)a[0].d);
    return Value::nil();
}
static Value wChanVol(VM& vm, const Value* a, int) {
    if (audioId(vm, a[0], "channel_volume") && audioNumber(vm, a[1],
        -std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), false, "channel_volume"))
        lt_channel_volume((int)a[0].d, float(std::clamp(a[1].d, 0.0, 1.0)));
    return Value::nil();
}
static Value wVolume(VM& vm, const Value* a, int) {
    if (audioNumber(vm, a[0], -std::numeric_limits<double>::max(),
                    std::numeric_limits<double>::max(), false, "volume"))
        lt_master_volume(float(std::clamp(a[0].d, 0.0, 1.0)));
    return Value::nil();
}
static Value wUnloadSound(VM& vm, const Value* a, int) {
    return Value::boolean(audioId(vm, a[0], "sound_unload") && lt_sound_unload((int)a[0].d));
}
static Value wVoicePlay(VM& vm, const Value* a, int) {
    if (!audioId(vm, a[0], "voice_play") || !audioNumber(vm, a[1], 0, 2, true, "voice_play") ||
        !audioGain(vm, a[2], "voice_play") || !audioFlag(vm, a[3], "voice_play") ||
        !audioTime(vm, a[4], "voice_play")) return Value::num(-1);
    return Value::num(lt_voice_play((int)a[0].d, (int)a[1].d, NARG(2), (int)a[3].d, NARG(4)));
}
static Value wVoiceStop(VM& vm, const Value* a, int) {
    return Value::boolean(audioId(vm, a[0], "voice_stop") && audioTime(vm, a[1], "voice_stop") &&
                          lt_voice_stop((int)a[0].d, NARG(1)));
}
static Value wVoicePause(VM& vm, const Value* a, int) {
    return Value::boolean(audioId(vm, a[0], "voice_pause") && audioFlag(vm, a[1], "voice_pause") &&
                          lt_voice_pause((int)a[0].d, (int)a[1].d));
}
static Value wVoiceActive(VM& vm, const Value* a, int) {
    return Value::boolean(audioId(vm, a[0], "voice_active") && lt_voice_active((int)a[0].d));
}
static Value wMusic(VM& vm, const Value* a, int) {
    if (!audioId(vm, a[0], "music") || !audioGain(vm, a[1], "music") ||
        !audioFlag(vm, a[2], "music") || !audioTime(vm, a[3], "music")) return Value::num(-1);
    return Value::num(lt_music((int)a[0].d, NARG(1), (int)a[2].d, NARG(3)));
}
static Value wBusVolume(VM& vm, const Value* a, int) {
    return Value::boolean(audioNumber(vm, a[0], 0, 2, true, "bus_volume") &&
        audioGain(vm, a[1], "bus_volume") && audioTime(vm, a[2], "bus_volume") &&
        lt_bus_volume((int)a[0].d, NARG(1), NARG(2)));
}
static Value wDucking(VM& vm, const Value* a, int) {
    return Value::boolean(audioGain(vm, a[0], "ducking") && audioTime(vm, a[1], "ducking") &&
        audioTime(vm, a[2], "ducking") && lt_ducking(NARG(0), NARG(1), NARG(2)));
}
static Value wSave(VM&, const Value* a, int) {
    std::string d = wick::getStr(a[1]);
    return Value::boolean(
        lt_save_write(wick::getStr(a[0]).c_str(), d.data(), (int)d.size()) != 0);
}
static Value wLoadSave(VM& vm, const Value* a, int) {
    std::vector<char> buf(1 << 20);
    int got = lt_save_read(wick::getStr(a[0]).c_str(), buf.data(),
                           (int)buf.size());
    if (got < 0) return Value::nil();          // str? — nil means no save
    return wick::makeStr(vm, std::string(buf.data(), (size_t)got));
}
static Value wTouchDown(VM&, const Value*, int) { return Value::boolean(lt_touch_down() != 0); }
static Value wTouchPressed(VM&, const Value*, int) { return Value::boolean(lt_touch_pressed() != 0); }
static Value wMousePressed(VM&, const Value* a, int) { return Value::boolean(lt_mouse_pressed(wick::getStr(a[0]).c_str()) != 0); }
static Value wTouchX(VM&, const Value*, int) { return Value::num(lt_touch_x()); }
static Value wTouchY(VM&, const Value*, int) { return Value::num(lt_touch_y()); }
static Value wTouchPressX(VM&, const Value*, int) { return Value::num(lt_touch_press_x()); }
static Value wTouchPressY(VM&, const Value*, int) { return Value::num(lt_touch_press_y()); }
static Value wTouchPressInside(VM&, const Value*, int) { return Value::boolean(lt_touch_press_inside() != 0); }
static Value wPointerX(VM&, const Value*, int) { return Value::num(lt_pointer_x()); }
static Value wPointerY(VM&, const Value*, int) { return Value::num(lt_pointer_y()); }
static Value wPointerInside(VM&, const Value*, int) { return Value::boolean(lt_pointer_inside() != 0); }
static Value wCursorVisible(VM&, const Value* a, int) { lt_cursor_visible(a[0].b ? 1 : 0); return Value::nil(); }
static Value wQuit(VM&, const Value*, int) { lt_quit(); return Value::nil(); }
static Value wEscQuits(VM&, const Value* a, int) { lt_escape_quits(a[0].b ? 1 : 0); return Value::nil(); }
static Value wTime(VM&, const Value*, int) { return Value::num(lt_time()); }
static Value wSky(VM&, const Value* a, int) {
    lt_sky((float)a[0].d, (float)a[1].d, (float)a[2].d, (float)a[3].d, (float)a[4].d, (float)a[5].d);
    return Value::nil();
}
static Value wTerrain(VM&, const Value* a, int) {
    return Value::num(lt_mesh_terrain((int)a[0].d, (float)a[1].d, (float)a[2].d, (int)a[3].d));
}
static Value wTerrainHeight(VM&, const Value* a, int) {
    return Value::num(lt_terrain_height((float)a[0].d, (float)a[1].d, (float)a[2].d, (float)a[3].d, (int)a[4].d));
}
static Value wArc3D(VM&, const Value* a, int) {
    lt_arc3d((float)a[0].d, (float)a[1].d, (float)a[2].d, (float)a[3].d, (float)a[4].d,
             (float)a[5].d, (float)a[6].d, (float)a[7].d, (float)a[8].d, (float)a[9].d, (float)a[10].d);
    return Value::nil();
}
static Value wGenTexture(VM&, const Value* a, int) {
    return Value::num(lt_texture_gen((int)a[0].d, (int)a[1].d, (float)a[2].d, (float)a[3].d, (float)a[4].d));
}
static Value wSynthTone(VM&, const Value* a, int) {
    lt_synth_tone((float)a[0].d, (float)a[1].d, (int)a[2].d, (float)a[3].d, (float)a[4].d);
    return Value::nil();
}
static Value wSynthSfx(VM&, const Value* a, int) {
    lt_synth_sfx((int)a[0].d, (float)a[1].d);
    return Value::nil();
}
static Value wCameraOblique(VM&, const Value* a, int) {
    lt_camera_oblique(NARG(0), NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7));
    return Value::nil();
}
static Value wHemiLight(VM&, const Value* a, int) {
    lt_hemi_light(NARG(0), NARG(1), NARG(2), NARG(3), NARG(4), NARG(5), NARG(6), NARG(7), NARG(8));
    return Value::nil();
}
static Value wToon(VM&, const Value* a, int) {
    lt_toon(NARG(0), NARG(1), NARG(2));
    return Value::nil();
}
static Value wPropMesh(VM&, const Value* a, int) {
    return Value::num(lt_prop_mesh((int)a[0].d));
}
static Value wTerrainSplat(VM&, const Value* a, int) {
    lt_terrain_splat((int)a[0].d, (int)a[1].d, (int)a[2].d, (int)a[3].d, (int)a[4].d, (int)a[5].d);
    return Value::nil();
}
static Value wWater(VM&, const Value* a, int) {
    lt_water_plane(NARG(0), NARG(1), NARG(2), NARG(3), NARG(4), NARG(5));
    return Value::nil();
}
static Value wDrawFx(VM&, const Value* a, int) {
    lt_draw_fx((int)a[0].d, (int)a[13].d, NARG(1), NARG(2), NARG(3),
               NARG(4), NARG(5), NARG(6), NARG(7), NARG(8), NARG(9),
               NARG(10), NARG(11), NARG(12), NARG(14), NARG(15), NARG(16));
    return Value::nil();
}
static Value wPanel9(VM&, const Value* a, int) {
    lt_panel9(NARG(0), NARG(1), NARG(2), NARG(3), (int)a[4].d);
    return Value::nil();
}
static Value wHeart(VM&, const Value* a, int) {
    lt_heart(NARG(0), NARG(1), (int)a[2].d);
    return Value::nil();
}
static Value wLoadImg(VM& vm, const Value* a, int) {
    std::string rel = wick::getStr(a[0]);
    if (rel.empty() || rel.find("..") != std::string::npos || rel[0] == '/') return Value::num(-1);
    std::string full;
    if (!resolvePath(vm, rel, full)) return Value::num(-1);
    return Value::num(lt_load_img(full.c_str()));
}
static Value wDrawSpriteUI(VM&, const Value* a, int) {
    lt_draw_sprite_ui((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4), NARG(5));
    return Value::nil();
}
static Value wScore(VM& vm, const Value* a, int) {
    if (!audioNumber(vm, a[0], 0, 255, true, "score")) return Value::boolean(false);
    return Value::boolean(lt_score((int)a[0].d) != 0);
}
static Value wDrawFrame(VM& vm, const Value* a, int) {
    for (int i = 0; i < 9; ++i) {
        double v = a[i].d;
        if (!std::isfinite(v) || std::abs(v) > 16777216 || (i < 4 && std::trunc(v) != v)) {
            wick::setError(vm, "draw_frame: expected finite coordinates and integer grid arguments");
            return Value::nil();
        }
    }
    if (a[2].d < 1 || a[2].d > 256 || a[3].d < 1 || a[3].d > 256 ||
        a[1].d < 0 || a[1].d >= a[2].d * a[3].d) {
        wick::setError(vm, "draw_frame: invalid grid or frame index");
        return Value::nil();
    }
    lt_draw_frame((int)a[0].d, (int)a[1].d, (int)a[2].d, (int)a[3].d,
                  NARG(4), NARG(5), NARG(6), NARG(7), NARG(8));
    return Value::nil();
}
static Value wShadows(VM&, const Value* a, int) {
    lt_shadows(a[0].b ? 1 : 0);
    return Value::nil();
}
static Value wBloom(VM&, const Value* a, int) {
    lt_bloom(NARG(0), NARG(1));
    return Value::nil();
}
static Value wDrawChar(VM&, const Value* a, int) {
    lt_draw_char((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4),
                 NARG(5), NARG(6), NARG(7), NARG(8), NARG(9), NARG(10));
    return Value::nil();
}
static Value wPhysClear(VM&, const Value*, int) { lt_phys_clear(); return Value::nil(); }
static Value wPhysBox(VM&, const Value* a, int) { lt_phys_box(NARG(0), NARG(1), NARG(2), NARG(3)); return Value::nil(); }
static Value wPhysCircle(VM&, const Value* a, int) { lt_phys_circle(NARG(0), NARG(1), NARG(2)); return Value::nil(); }
static Value wPhysResolve(VM&, const Value* a, int) { return Value::boolean(lt_phys_resolve(NARG(0), NARG(1), NARG(2)) != 0); }
static Value wPhysX(VM&, const Value*, int) { return Value::num(lt_phys_x()); }
static Value wPhysZ(VM&, const Value*, int) { return Value::num(lt_phys_z()); }

// Lantern 1.3 Motion Core natives
static Value wActorCreate(VM&, const Value* a, int) {
    return Value::num(lt_actor_create((int)a[0].d, NARG(1)));
}
static Value wActorDestroy(VM&, const Value* a, int) {
    lt_actor_destroy((int)a[0].d);
    return Value::nil();
}
static Value wActorSpring(VM&, const Value* a, int) {
    lt_actor_config_spring((int)a[0].d, (int)a[1].d, NARG(2), NARG(3), NARG(4));
    return Value::nil();
}
static Value wActorGround(VM&, const Value* a, int) {
    lt_actor_ground((int)a[0].d, NARG(1), NARG(2), NARG(3));
    return Value::nil();
}
static Value wActorLook(VM&, const Value* a, int) {
    lt_actor_look((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4));
    return Value::nil();
}
static Value wActorImpulse(VM&, const Value* a, int) {
    lt_actor_impulse((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4));
    return Value::nil();
}
static Value wActorStep(VM&, const Value* a, int) {
    return Value::num(lt_actor_step((int)a[0].d, NARG(1), NARG(2), NARG(3), NARG(4),
                                    NARG(5), NARG(6), NARG(7), NARG(8), (int)a[9].d));
}
static Value wActorDraw(VM&, const Value* a, int) {
    lt_actor_draw((int)a[0].d, (int)a[1].d, (int)a[2].d, NARG(3));
    return Value::nil();
}
static Value wActorBoneX(VM&, const Value* a, int) { return Value::num(lt_actor_bone_x((int)a[0].d, (int)a[1].d)); }
static Value wActorBoneY(VM&, const Value* a, int) { return Value::num(lt_actor_bone_y((int)a[0].d, (int)a[1].d)); }
static Value wActorBoneZ(VM&, const Value* a, int) { return Value::num(lt_actor_bone_z((int)a[0].d, (int)a[1].d)); }

// Lantern 1.4 Data-Driven Skeleton & Skinning natives
static Value wSkelCreate(VM&, const Value* a, int) {
    return Value::num(lt_skel_create((int)a[0].d));
}
static Value wSkelBone(VM&, const Value* a, int) {
    return Value::boolean(lt_skel_bone((int)a[0].d, (int)a[1].d, (int)a[2].d,
                                       NARG(3), NARG(4), NARG(5)) != 0);
}
static Value wSkelBindMesh(VM& vm, const Value* a, int) {
    int n = wick::listLen(a[1]);
    if (n == 0 || n % 20 != 0) {
        wick::setError(vm, "lt.skel_bind_mesh: list length must be a multiple of 20 (pos3 norm3 uv2 rgba4 j4 w4)");
        return Value::boolean(false);
    }
    std::vector<float> v((size_t)n);
    for (int i = 0; i < n; ++i) v[(size_t)i] = (float)wick::listGet(a[1], i).d;
    return Value::boolean(lt_skel_bind_mesh((int)a[0].d, v.data(), n / 20) != 0);
}
static Value wSkelLoadGlb(VM& vm, const Value* a, int) {
    std::string resolved;
    if (!resolvePath(vm, wick::getStr(a[0]), resolved)) return Value::num(-1);
    return Value::num(lt_skel_load_glb(resolved.c_str()));
}
static Value wActorDriveSkel(VM&, const Value* a, int) {
    return Value::boolean(lt_actor_drive_skel((int)a[0].d, (int)a[1].d) != 0);
}
static Value wSkelSetBone(VM&, const Value* a, int) {
    return Value::boolean(lt_skel_set_bone((int)a[0].d, (int)a[1].d,
                                           NARG(2), NARG(3), NARG(4),
                                           NARG(5), NARG(6), NARG(7),
                                           NARG(8), NARG(9), NARG(10)) != 0);
}
static Value wSkelDraw(VM&, const Value* a, int) {
    lt_skel_draw((int)a[0].d, (int)a[13].d,
                 NARG(1), NARG(2), NARG(3),
                 NARG(4), NARG(5), NARG(6),
                 NARG(7), NARG(8), NARG(9),
                 NARG(10), NARG(11), NARG(12), NARG(14));
    return Value::nil();
}

static Value wExtAvailable(VM& vm, const Value* a, int) {
    const std::string modName = wick::getStr(a[0]);
    const std::string fnName = wick::getStr(a[1]);
    if (lt_ext_available(modName.c_str(), fnName.c_str())) return Value::boolean(true);
    if (modName.size() > 5 && modName.substr(modName.size() - 5) == ".wasm") {
        std::string resolved;
        if (resolvePath(vm, modName, resolved) && lt_ext_load_wasm_file(modName.c_str(), resolved.c_str())) {
            return Value::boolean(lt_ext_available(modName.c_str(), fnName.c_str()) != 0);
        }
        if (modName.find('/') == std::string::npos) {
            std::string alt;
            if (resolvePath(vm, "assets/" + modName, alt) && lt_ext_load_wasm_file(modName.c_str(), alt.c_str())) {
                return Value::boolean(lt_ext_available(modName.c_str(), fnName.c_str()) != 0);
            }
        }
    }
    return Value::boolean(false);
}

// Wick 0.8 extern dispatcher: tries static native C++ modules first, then lazy-loads
// sandboxed .wasm modules from the game directory / assets/ / .lant package.
static bool wExternDispatch(VM& vm, const std::string& modName, const std::string& fnName,
                            const Value* args, int argc, Value& out, std::string& err) {
    double dargs[16];
    const int n = argc > 16 ? 16 : argc;
    for (int i = 0; i < n; ++i) {
        dargs[i] = (args[i].tag == Value::BOOL) ? (args[i].b ? 1.0 : 0.0) : args[i].d;
    }
    double res = 0.0;
    if (lt_ext_call(modName.c_str(), fnName.c_str(), dargs, n, &res)) {
        out = Value::num(res);
        return true;
    }
    if (modName.size() > 5 && modName.substr(modName.size() - 5) == ".wasm") {
        std::string resolved;
        if (resolvePath(vm, modName, resolved) &&
            lt_ext_load_wasm_file(modName.c_str(), resolved.c_str()) &&
            lt_ext_call(modName.c_str(), fnName.c_str(), dargs, n, &res)) {
            out = Value::num(res);
            return true;
        }
        if (modName.find('/') == std::string::npos) {
            std::string alt;
            if (resolvePath(vm, "assets/" + modName, alt) &&
                lt_ext_load_wasm_file(modName.c_str(), alt.c_str()) &&
                lt_ext_call(modName.c_str(), fnName.c_str(), dargs, n, &res)) {
                out = Value::num(res);
                return true;
            }
        }
    }
    err = "unresolved extern '" + modName + "::" + fnName + "'";
    return false;
}
static Value wScreenshot(VM& vm, const Value* a, int) {
    std::string out, err;
    if (!lt::pathResolveScreenshot(g_dir, wick::getStr(a[0]), out, err)) {
        wick::setError(vm, "screenshot refused: " + err);
        return Value::nil();
    }
    lt_screenshot(out.c_str());
    return Value::nil();
}

static bool registerLT(VM* vm, std::string& err) {
    struct Reg { const char* sig; wick::NativeFn fn; };
    static const Reg regs[] = {
        {"render_width(): num", wFramebufferW},
        {"render_height(): num", wFramebufferH},
        {"render_native(): bool", wRenderNative},
        {"render_painted(): bool", wRenderPainted},
        {"render_workers(): num", wRenderWorkers},
        {"clear(num, num, num)", wClear},
        {"sky(num, num, num, num, num, num)", wSky},
        {"camera(num, num, num, num, num, num, num=55)", wCamera},
        {"light(num, num, num, num=0.35)", wLight},
        {"point_light(num, num, num, num, num, num=1, num=1, num=1)", wPointLight},
        {"fog(num, num, num, num, num)", wFog},
        {"cube(): num", wCube},
        {"plane(num=1): num", wPlane},
        {"sphere(num=12): num", wSphere},
        {"cylinder(num=16): num", wCylinder},
        {"cone(num=16): num", wCone},
        {"terrain(num=20, num=0.4, num=6, num=1): num", wTerrain},
        {"terrain_height(num, num, num=0.4, num=6, num=1): num", wTerrainHeight},
        {"arc3d(num, num, num, num, num, num, num, num=1, num=1, num=1, num=0.85)", wArc3D},
        {"gen_texture(num, num=1, num=1, num=1, num=1): num", wGenTexture},
        {"tone(num, num, num=0, num=0.25, num=0)", wSynthTone},
        {"sfx(num, num=0.35)", wSynthSfx},
        {"camera_oblique(num, num, num, num, num, num, num=48, num=36)", wCameraOblique},
        {"hemi_light(num, num, num, num=1, num=0.95, num=0.84, num=0.22, num=0.36, num=0.52)", wHemiLight},
        {"toon(num=3, num=0.38, num=0.28)", wToon},
        {"prop(num): num", wPropMesh},
        {"terrain_splat(num, num, num, num, num, num=1)", wTerrainSplat},
        {"water(num, num, num, num, num, num)", wWater},
        {"draw_fx(num, num, num, num, num=0, num=0, num=0, num=1, num=1, num=1, num=1, num=1, num=1, num=-1, num=0.35, num=0, num=0)", wDrawFx},
        {"panel9(num, num, num, num, num=0)", wPanel9},
        {"heart(num, num, num=2)", wHeart},
        {"load_img(str): num", wLoadImg},
        {"draw_sprite_ui(num, num, num, num, num, num=1)", wDrawSpriteUI},
        {"draw_frame(num, num, num, num, num, num, num, num, num=1)", wDrawFrame},
        {"score(num): bool", wScore},
        {"shadows(bool)", wShadows},
        {"bloom(num=0.25, num=0.18)", wBloom},
        {"draw_char(num, num, num, num, num, num=0, num=0, num=0, num=0, num=0, num=0)", wDrawChar},
        {"phys_clear()", wPhysClear},
        {"phys_box(num, num, num, num)", wPhysBox},
        {"phys_circle(num, num, num)", wPhysCircle},
        {"phys_resolve(num, num, num): bool", wPhysResolve},
        {"phys_x(): num", wPhysX},
        {"phys_z(): num", wPhysZ},
        {"actor_create(num=0, num=1.12): num", wActorCreate},
        {"actor_destroy(num)", wActorDestroy},
        {"actor_spring(num, num, num, num, num=0.5)", wActorSpring},
        {"actor_ground(num, num, num=0, num=0)", wActorGround},
        {"actor_look(num, num, num, num, num=1)", wActorLook},
        {"actor_impulse(num, num, num, num, num=0)", wActorImpulse},
        {"actor_step(num, num, num, num, num, num, num=0, num=0, num=0, num=0): num", wActorStep},
        {"actor_draw(num, num=0, num=0, num=0)", wActorDraw},
        {"actor_bone_x(num, num): num", wActorBoneX},
        {"actor_bone_y(num, num): num", wActorBoneY},
        {"actor_bone_z(num, num): num", wActorBoneZ},
        {"skel_create(num): num", wSkelCreate},
        {"skel_bone(num, num, num, num, num, num): bool", wSkelBone},
        {"skel_bind_mesh(num, list): bool", wSkelBindMesh},
        {"skel_load_glb(str): num", wSkelLoadGlb},
        {"actor_drive_skel(num, num): bool", wActorDriveSkel},
        {"skel_set_bone(num, num, num, num, num, num=0, num=0, num=0, num=1, num=1, num=1): bool", wSkelSetBone},
        {"skel_draw(num, num, num, num, num=0, num=0, num=0, num=1, num=1, num=1, num=1, num=1, num=1, num=-1, num=0)", wSkelDraw},
        {"ext_available(str, str): bool", wExtAvailable},
        {"mesh(list): num", wMesh},
        {"load_mesh(str): num", wLoadMesh},
        {"draw(num, num, num, num, num=0, num=0, num=0, num=1, num=1, num=1, num=1, num=1, num=1, num=-1)", wDraw},
        {"draw_lerp(num, num, num, num, num, num, num=0, num=0, num=0, num=1, num=1, num=1, num=1, num=1, num=1, num=-1)", wDrawLerp},
        {"shadow(num, num, num, num, num=0.35)", wShadow},
        {"billboard(num, num, num, num, num, num, num=0, num=0, num=1, num=1)", wBillboard},
        {"rect(num, num, num, num, num, num, num, num=1)", wRect},
        {"load_texture(str): num", wLoadTexture},
        {"sprite(num, num, num, num=1, num=1)", wSprite},
        {"sprite_ex(num, num, num, num=1, num=1, num=0, num=1, num=1, num=1, num=1)", wSpriteEx},
        {"sprite_uv(num, num, num, num, num, num, num, num, num)", wSpriteUV},
        {"sprite_uv_tinted(num, num, num, num, num, num, num, num, num, num, num, num)", wSpriteUVTinted},
        {"texture_has_alpha(num): bool", wTextureHasAlpha},
        {"sprite_grounded(num, num, num, num, num, num, num, num, num, num=1, num=1, num=1, num=1, num=0)", wSpriteGrounded},
        {"glow_radial(num, num, num, num, num=1, num=1, num=1, num=1)", wGlowRadial},
        {"draw_count(): num", wDrawCount},
        {"caption(str, num, num, num, num, num=1, num=1, num=1, num=1)", wCaption},
        {"print(str, num, num, num=1, num=1, num=1, num=1)", wPrint},
        {"key(str): bool", wKey},
        {"pressed(str): bool", wPressed},
        {"gamepad(): bool", wGamepad},
        {"touch_down(): bool", wTouchDown},
        {"touch_pressed(): bool", wTouchPressed},
        {"mouse_pressed(str): bool", wMousePressed},
        {"touch_x(): num", wTouchX},
        {"touch_y(): num", wTouchY},
        {"touch_press_x(): num", wTouchPressX},
        {"touch_press_y(): num", wTouchPressY},
        {"touch_press_inside(): bool", wTouchPressInside},
        {"pointer_x(): num", wPointerX},
        {"pointer_y(): num", wPointerY},
        {"pointer_inside(): bool", wPointerInside},
        {"cursor_visible(bool)", wCursorVisible},
        {"rumble(num, num, num)", wRumble},
        {"load_sound(str): num", wLoadSound},
        {"try_load_sound(str): num", wTryLoadSound},
        {"sound_unload(num): bool", wUnloadSound},
        {"voice_play(num, num=0, num=1, num=0, num=0): num", wVoicePlay},
        {"voice_stop(num, num=0): bool", wVoiceStop},
        {"voice_pause(num, num=1): bool", wVoicePause},
        {"voice_active(num): bool", wVoiceActive},
        {"music(num, num=1, num=1, num=0.5): num", wMusic},
        {"bus_volume(num, num, num=0): bool", wBusVolume},
        {"ducking(num, num=0.08, num=0.3): bool", wDucking},
        {"play(num, num=1, num=0): num", wPlay},
        {"stop(num)", wStop},
        {"channel_volume(num, num)", wChanVol},
        {"volume(num)", wVolume},
        {"save(str, str): bool", wSave},
        {"load_save(str): str?", wLoadSave},
        {"quit()", wQuit},
        {"escape_quits(bool)", wEscQuits},
        {"time(): num", wTime},
        {"screenshot(str)", wScreenshot},
    };
    for (const Reg& r : regs)
        if (!wick::addNative(vm, "lt", r.sig, r.fn, err)) return false;
    wick::addConst(vm, "lt", "W", lt_screen_w());
    wick::addConst(vm, "lt", "H", lt_screen_h());
    wick::addConst(vm, "lt", "SFX", LT_BUS_SFX);
    wick::addConst(vm, "lt", "MUSIC", LT_BUS_MUSIC);
    wick::addConst(vm, "lt", "SPEECH", LT_BUS_SPEECH);
    wick::addConst(vm, "lt", "SPRING_TORSO", 0);
    wick::addConst(vm, "lt", "SPRING_HEAD", 1);
    wick::addConst(vm, "lt", "SPRING_CLOTH", 2);
    wick::addConst(vm, "lt", "SPRING_WEAPON", 3);
    wick::addConst(vm, "lt", "SPRING_PELVIS", 4);
    wick::addConst(vm, "lt", "BONE_ROOT", 0);
    wick::addConst(vm, "lt", "BONE_PELVIS", 1);
    wick::addConst(vm, "lt", "BONE_TORSO", 2);
    wick::addConst(vm, "lt", "BONE_HEAD", 3);
    wick::addConst(vm, "lt", "BONE_FOOT_L", 4);
    wick::addConst(vm, "lt", "BONE_FOOT_R", 5);
    wick::addConst(vm, "lt", "BONE_HAND_L", 6);
    wick::addConst(vm, "lt", "BONE_HAND_R", 7);
    wick::addConst(vm, "lt", "BONE_WEAPON_TIP", 8);
    wick::addConst(vm, "lt", "BONE_CAPE_TIP", 9);
    wick::addConst(vm, "lt", "BONE_LANTERN", 10);
    wick::setExternHandler(vm, wExternDispatch);
    return true;
}

bool checkWickSource(const std::string& source, const std::string& chunkName,
                     wick::Diagnostic& diagnostic) {
    try {
        std::unique_ptr<VM, decltype(&wick::destroy)> environment(wick::create(),
                                                               wick::destroy);
        std::string err;
        if (!registerLT(environment.get(), err)) {
            diagnostic = {chunkName, 0, err, "host", "LANTERN_CHECK_HOST"};
            return false;
        }
        return wick::check(environment.get(), source, chunkName, diagnostic);
    } catch (const std::exception& error) {
        diagnostic = {chunkName, 0, error.what(), "host", "LANTERN_CHECK_HOST"};
        return false;
    }
}

// ---- the dev loop (mirror of the Lua host) --------------------------------

static time_t fileMtime(const std::string& path) {
    struct stat st{};
    return stat(path.c_str(), &st) == 0 ? st.st_mtime : 0;
}

static bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

static std::string g_error;

static bool expandWickImports(const std::string& relPath, std::vector<std::string>& stack,
                              std::string& out, std::string& err) {
    if (stack.size() > 16) { err = "import nesting exceeded 16 levels"; return false; }
    for (const auto& s : stack) {
        if (s == relPath) { err = "circular import: " + relPath; return false; }
    }
    std::string full, perr;
    if (!lt::pathResolveUnder(g_dir, relPath, full, perr)) {
        err = "import path refused: " + perr;
        return false;
    }
    std::string src;
    if (!readFile(full, src)) {
        err = "cannot read imported wick file: " + relPath;
        return false;
    }
    stack.push_back(relPath);
    std::size_t pos = 0;
    while (pos < src.size()) {
        std::size_t nl = src.find('\n', pos);
        if (nl == std::string::npos) nl = src.size();
        std::string line = src.substr(pos, nl - pos);
        pos = (nl < src.size()) ? nl + 1 : nl;
        std::size_t lead = line.find_first_not_of(" \t\r");
        if (lead != std::string::npos && line.compare(lead, 7, "import ") == 0) {
            std::size_t q0 = line.find('"', lead + 7);
            std::size_t q1 = (q0 != std::string::npos) ? line.find('"', q0 + 1) : std::string::npos;
            if (q0 != std::string::npos && q1 != std::string::npos && q1 > q0 + 1) {
                std::string target = line.substr(q0 + 1, q1 - q0 - 1);
                out += "// --- import " + target + " ---\n";
                if (!expandWickImports(target, stack, out, err)) return false;
                out += "\n";
                continue;
            }
        }
        out += line;
        out += '\n';
    }
    stack.pop_back();
    return true;
}

static void loadWickGame(VM* vm, const std::string& mainWick) {
    lt_resources_reset();
    wick::reset(vm);
    std::string src, err;
    std::vector<std::string> stack;
    if (!expandWickImports("main.wick", stack, src, err)) {
        g_error = err;
        std::fprintf(stderr, "wick: %s\n", err.c_str());
        return;
    }
    if (!wick::load(vm, src, mainWick, err)) {
        g_error = err;
        std::fprintf(stderr, "wick: %s\n", err.c_str());
    } else {
        g_error.clear();
    }
}

static void drawErrorScreen() {
    lt_clear(0.25f, 0.05f, 0.07f);
    lt_print("WICK ERROR - FIX THE FILE AND SAVE TO RELOAD", 4, 4, 1, 0.8f,
             0.6f, 1);
    const int cols = 49;
    int y = 20;
    for (size_t i = 0; i < g_error.size() && y < lt_screen_h() - 10;
         i += cols) {
        lt_print(g_error.substr(i, cols).c_str(), 4, (float)y, 1, 1, 1, 1);
        y += 10;
    }
}

// ---- host state (shared by the desktop loop and the embedded stepper) ----

static VM* g_vm = nullptr;
static std::string g_mainWick;
static time_t g_mtime = 0;
static double g_nextCheck = 0.5;

bool wickHostInit(const std::string& gameDir) {
    g_dir = gameDir;
    g_vm = wick::create();
    std::string err;
    if (!registerLT(g_vm, err)) {
        std::fprintf(stderr, "wick natives: %s\n", err.c_str());
        wick::destroy(g_vm);
        g_vm = nullptr;
        return false;
    }
    g_mainWick = gameDir + "/main.wick";
    loadWickGame(g_vm, g_mainWick);
    g_mtime = fileMtime(g_mainWick);
    g_nextCheck = 0.5;
    return true;
}

void wickHostFrame() {
    if (!g_vm) return;
    std::string err;
    // hot-reload: poll mtime twice a second
    g_nextCheck -= lt_frame_dt();
    if (g_nextCheck <= 0) {
        g_nextCheck = 0.5;
        time_t m = fileMtime(g_mainWick);
        if (m != g_mtime) {
            g_mtime = m;
            std::fprintf(stderr, "lantern: reloading %s\n",
                         g_mainWick.c_str());
            loadWickGame(g_vm, g_mainWick);
        }
    }
    if (g_error.empty() &&
        !wick::call(g_vm, "update", lt_frame_dt(), true, err)) {
        g_error = err;
        std::fprintf(stderr, "wick: %s\n", err.c_str());
    }
    lt_frame_begin();
    if (g_error.empty() && !wick::call(g_vm, "draw", 0, false, err)) {
        g_error = err;
        std::fprintf(stderr, "wick: %s\n", err.c_str());
    }
    if (!g_error.empty()) drawErrorScreen();
    lt_frame_end();
    wick::collect(g_vm); // GC only ever runs here, between frames
}

void wickHostShutdown() {
    if (g_vm) wick::destroy(g_vm);
    g_vm = nullptr;
}

const char* wickHostError() {
    return g_error.c_str();
}

int runWickHost(const std::string& gameDir) {
    if (!lt_boot("lantern (wick)", 3)) return 1;
    if (!wickHostInit(gameDir)) return 1;
    while (lt_frame_poll()) wickHostFrame();
    int rc = g_error.empty() ? 0 : 1;
    wickHostShutdown();
    lt_shutdown();
    return rc;
}
