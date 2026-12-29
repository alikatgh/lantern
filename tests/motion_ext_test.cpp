// motion_ext_test.cpp — Native C++ verification for:
//   1. Lantern 1.3 Motion Core (2-bone IK, world foot-locking, step events,
//      2nd-order springs, turn banking, gaze tracking, impact hitstop/recoil)
//   2. Lantern 1.4 Data-Driven Skeleton & CPU Linear-Blend Skinning
//   3. Wick 0.8 `extern` blocks with BOTH static native C++ modules
//      (`lt_register_module`) AND a binary .wasm MVP module (`WasmExtModule`)
#include "lantern.h"
#include "motion.hpp"
#include "skeleton.hpp"
#include "wasm_ext.hpp"
#include "wick.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        std::exit(1); \
    } \
} while (0)

static double native_bank_curve(const double* args, int argc) {
    if (argc < 2) return 0.0;
    double raw = -args[0] * args[1] * 0.08;
    return raw / (1.0 + std::fabs(raw) * 2.0);
}

static bool testExternDispatch(wick::VM&, const std::string& mod, const std::string& fn,
                               const wick::Value* args, int argc,
                               wick::Value& out, std::string& err) {
    double da[8] = {};
    int n = argc > 8 ? 8 : argc;
    for (int i = 0; i < n; ++i) da[i] = args[i].d;
    double r = 0.0;
    if (!lt_ext_call(mod.c_str(), fn.c_str(), da, n, &r)) {
        err = "ext call failed";
        return false;
    }
    out = wick::Value::num(r);
    return true;
}

int main() {
    // 1. Lantern 1.3 Motion Core: Foot Locking, 2-Bone IK, Springs, Gaze, Hitstop
    int hero = lt_actor_create(0, 1.12f);
    CHECK(hero > 0);
    lt_actor_config_spring(hero, 0, 5.0f, 0.65f, 0.5f);
    lt_actor_ground(hero, 0.25f, 0.05f, 0.0f);
    lt_actor_look(hero, 4.0f, 1.6f, 6.0f, 1.0f);

    int leftSteps = 0, rightSteps = 0;
    float x = 0.0f, z = 0.0f, yaw = 0.0f;
    for (int i = 0; i < 90; ++i) {
        yaw += 0.015f;
        x += std::sin(yaw) * 0.08f;
        z += std::cos(yaw) * 0.08f;
        lt_actor_ground(hero, 0.25f + x * 0.04f, 0.04f, 0.0f);
        int ev = lt_actor_step(hero, 1.0f / 60.0f, x, 0.25f + x * 0.04f, z, yaw, 1.0f, 0.0f, 0.0f, 0);
        if (ev & 1) leftSteps++;
        if (ev & 2) rightSteps++;
    }
    CHECK(leftSteps >= 2 && rightSteps >= 2);
    auto* st = lt::motionWorld().get(hero);
    CHECK(st != nullptr);
    // Turning left (positive angVel) must produce non-zero banking roll and forward lean
    CHECK(std::fabs(st->pose.f[11]) > 0.01f); // torsoRoll (banking)
    CHECK(st->pose.f[9] > 0.02f);             // torsoPitch (lean)
    // Gaze tracking must turn head toward look target
    CHECK(std::fabs(st->pose.f[12]) > 0.01f); // headYaw
    // 2-bone IK knee bend must remain anatomically valid
    CHECK(st->pose.f[22] >= 0.05f && st->pose.f[22] <= 2.05f);
    CHECK(st->pose.f[26] >= 0.05f && st->pose.f[26] <= 2.05f);
    // World bone queries must return finite positions near the actor
    float lx = lt_actor_bone_x(hero, lt::BONE_FOOT_L);
    float ly = lt_actor_bone_y(hero, lt::BONE_FOOT_L);
    float lz = lt_actor_bone_z(hero, lt::BONE_FOOT_L);
    CHECK(std::isfinite(lx) && std::isfinite(ly) && std::isfinite(lz));
    CHECK(std::hypot(lx - x, lz - z) < 0.8f);

    // Impact impulse + hitstop event bit
    lt_actor_impulse(hero, 0.0f, -0.5f, -3.0f, 0.06f);
    int hitEv = lt_actor_step(hero, 1.0f / 60.0f, x, 0.25f, z, yaw, 0.5f, 0.4f, 0.0f, 0);
    CHECK((hitEv & lt::EVENT_IN_HITSTOP) != 0);
    CHECK(std::fabs(st->pose.f[33]) > 0.01f); // weapon recoil active

    // 2. Lantern 1.4 Data-Driven Skeleton & Linear-Blend Skinning
    int skel = lt_skel_create(3);
    CHECK(skel > 0);
    CHECK(lt_skel_bone(skel, 0, -1, 0.0f, 0.0f, 0.0f) == 1);
    CHECK(lt_skel_bone(skel, 1,  0, 0.0f, 1.0f, 0.0f) == 1);
    CHECK(lt_skel_bone(skel, 2,  1, 0.0f, 1.0f, 0.0f) == 1);
    // Single skinned triangle weighted 100% to tip bone 2 at (0, 2, 0)
    const float tri[3 * 20] = {
        0, 2, 0,  0, 0, 1,  0, 0,  1, 1, 1, 1,  2, 0, 0, 0,  1, 0, 0, 0,
        1, 2, 0,  0, 0, 1,  1, 0,  1, 1, 1, 1,  2, 0, 0, 0,  1, 0, 0, 0,
        0, 3, 0,  0, 0, 1,  0, 1,  1, 1, 1, 1,  2, 0, 0, 0,  1, 0, 0, 0,
    };
    CHECK(lt_skel_bind_mesh(skel, tri, 3) == 1);
    // Rotate bone 1 by +90 deg around Z: tip (0,2,0) swings left to (-1, 1, 0)
    CHECK(lt_skel_set_bone(skel, 1, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.5707963f, 1, 1, 1) == 1);
    auto* sk = lt::skeletonWorld().get(skel);
    CHECK(sk != nullptr);
    std::vector<float> skinned;
    lt::skeletonWorld().skinToBuffer(*sk, skinned);
    CHECK(skinned.size() == 36);
    CHECK(std::fabs(skinned[0] - (-1.0f)) < 0.01f);
    CHECK(std::fabs(skinned[1] - ( 1.0f)) < 0.01f);

    // 3. Wick 0.8 `extern` with BOTH static native C++ module AND binary .wasm module
    const LtExtEntry entries[] = {{"bank_curve", native_bank_curve}};
    lt_register_module("native_motion", entries, 1);

    // Minimal valid WebAssembly MVP module exporting `add_scaled(f64 a, f64 b) -> f64 = a + b * 2.0`
    // (type 0: (f64,f64)->f64; func 0 -> type 0; export "add_scaled" -> func 0;
    //  code: local.get 0, local.get 1, f64.const 2.0, f64.mul, f64.add, end)
    const unsigned char wasmBytes[] = {
        0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00,
        // Type section (id=1, len=7): 1 type: 0x60 2 [f64, f64] 1 [f64]
        0x01, 0x07, 0x01, 0x60, 0x02, 0x7C, 0x7C, 0x01, 0x7C,
        // Function section (id=3, len=2): 1 func -> type 0
        0x03, 0x02, 0x01, 0x00,
        // Export section (id=7, len=14): 1 export "add_scaled" kind=0 idx=0
        0x07, 0x0E, 0x01, 0x0A, 'a','d','d','_','s','c','a','l','e','d', 0x00, 0x00,
        // Code section (id=10, len=19): 1 body len=17, 0 locals, body=16 bytes
        0x0A, 0x13, 0x01, 0x11, 0x00,
        0x20, 0x00,                                                 // local.get 0
        0x20, 0x01,                                                 // local.get 1
        0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40,       // f64.const 2.0
        0xA2,                                                       // f64.mul
        0xA0,                                                       // f64.add
        0x0B                                                        // end
    };
    CHECK(lt_ext_load_wasm("ext/math_demo.wasm", wasmBytes, (int)sizeof(wasmBytes)) == 1);

    wick::VM* vm = wick::create();
    wick::setExternHandler(vm, testExternDispatch);
    std::string err;
    const std::string src = R"(
extern "native_motion" {
  fn bank_curve(ang_vel: num, speed: num): num
}
extern "ext/math_demo.wasm" {
  fn add_scaled(a: num, b: num): num
}
let out_native = bank_curve(2.0, 1.0)
let out_wasm = add_scaled(3.5, 4.0)
fn check_results(): num {
  if out_native < -0.05 and out_wasm == 11.5 { return 1 }
  return 0
}
)";
    bool ok = wick::load(vm, src, "motion_ext_test.wick", err);
    if (!ok) { std::fprintf(stderr, "wick load error: %s\n", err.c_str()); }
    CHECK(ok);
    ok = wick::call(vm, "check_results", 0.0, false, err);
    CHECK(ok);
    double outCheck = 0.0;
    const double args2[2] = {3.5, 4.0};
    CHECK(lt_ext_available("native_motion", "bank_curve") == 1);
    CHECK(lt_ext_available("ext/math_demo.wasm", "add_scaled") == 1);
    CHECK(lt_ext_available("ext/math_demo.wasm", "nonexistent") == 0);
    CHECK(lt_ext_call("ext/math_demo.wasm", "add_scaled", args2, 2, &outCheck) == 1);
    CHECK(std::fabs(outCheck - 11.5) < 1e-6);
    // Verify 40-float extended biomechanics (pelvis lateral shift, ankle pitch, 2-stage cloth tip, pivot stepping)
    auto* aCheck = lt::motionWorld().get(hero);
    CHECK(aCheck != nullptr);
    CHECK(aCheck->pose.f.size() == 40);
    CHECK(std::isfinite(aCheck->pose.f[34]) && std::isfinite(aCheck->pose.f[38]));
    // Test in-place pivot stepping (> 35 deg turn while idle triggers step)
    int pivotSteps = 0;
    for (int i = 0; i < 45; ++i) {
        pivotSteps |= lt_actor_step(hero, 1.0f / 60.0f, x, 0.0f, z, yaw + 1.25f, 0.0f, 0.0f, 0.0f, 0);
    }
    CHECK(pivotSteps != 0);
    wick::destroy(vm);

    std::printf("motion_ext_test passed (Motion 1.3 IK/Springs/Hitstop + Skeleton 1.4 LBS + Wick 0.8 Native & WASM extern)\n");
    return 0;
}
