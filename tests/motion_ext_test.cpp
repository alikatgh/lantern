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

    // 3b. Verify Ground-Locked Zero-Slip Stance & Drag-Decel Stop-Skid Trigger!
    {
        int runner = lt_actor_create(0, 1.12f);
        CHECK(runner > 0);
        float rx = 0.0f, rz = 0.0f, rspd = 5.2f;
        lt_actor_ground(runner, 0.0f, 0.0f, 0.0f);
        // Warm up to steady straight sprint along +Z
        for (int i = 0; i < 60; ++i) {
            rz += rspd / 60.0f;
            lt_actor_step(runner, 1.0f / 60.0f, rx, 0.0f, rz, 0.0f, 1.0f, 0.0f, 0.0f, 0);
        }
        // Measure planted left-foot world Z drift across continuous planted stance frames
        float plantStartZ = 0.0f;
        bool trackingPlant = false;
        float maxPlantDrift = 0.0f;
        int plantedSamples = 0;
        auto* rs = lt::motionWorld().get(runner);
        for (int i = 0; i < 90; ++i) {
            rz += rspd / 60.0f;
            lt_actor_step(runner, 1.0f / 60.0f, rx, 0.0f, rz, 0.0f, 1.0f, 0.0f, 0.0f, 0);
            const bool lPlanted = rs->pose.f[23] > 0.5f;
            const float fz = lt_actor_bone_z(runner, lt::BONE_FOOT_L);
            if (lPlanted) {
                if (!trackingPlant) { plantStartZ = fz; trackingPlant = true; }
                else {
                    maxPlantDrift = std::max(maxPlantDrift, std::fabs(fz - plantStartZ));
                    plantedSamples++;
                }
            } else {
                trackingPlant = false;
            }
        }
        CHECK(plantedSamples >= 8);
        CHECK(maxPlantDrift < 0.09f); // Ground-locked stance: near-zero world foot slip!

        // Decelerate with realistic exponential drag (1 - dt*14) and verify brakeTimer fires!
        bool sawBrake = false;
        for (int i = 0; i < 30; ++i) {
            rspd *= (1.0f - 14.0f / 60.0f);
            rz += rspd / 60.0f;
            lt_actor_step(runner, 1.0f / 60.0f, rx, 0.0f, rz, 0.0f, rspd / 5.35f, 0.0f, 0.0f, 0);
            if (rs->brakeTimer > 0.05f) sawBrake = true;
        }
        CHECK(sawBrake);
    }
    // 4. Lantern 1.4 Studio .glb Skinned Humanoid Loader + Motion Core Retargeting!
    {
        // Build a valid binary glTF 2.0 (.glb) with 5 humanoid bones:
        // Pelvis -> Spine -> Head, LeftUpLeg, RightUpLeg + 1 skinned triangle + embedded PNG image
        std::vector<uint8_t> bin;
        auto pushF32 = [&](float f) {
            uint8_t b[4]; std::memcpy(b, &f, 4);
            bin.insert(bin.end(), b, b + 4);
        };
        auto align4 = [&]() { while (bin.size() % 4 != 0) bin.push_back(0); };

        // BV 0: POSITION (3 x VEC3 float = 36 bytes)
        const size_t posOff = bin.size();
        const float pos[9] = {0, 0.8f, 0,  0.4f, 0.8f, 0,  0.2f, 1.5f, 0};
        for (float f : pos) pushF32(f);
        // BV 1: NORMAL (3 x VEC3 float = 36 bytes)
        const size_t nrmOff = bin.size();
        const float nrm[9] = {0, 0, 1,  0, 0, 1,  0, 0, 1};
        for (float f : nrm) pushF32(f);
        // BV 2: TEXCOORD_0 (3 x VEC2 float = 24 bytes)
        const size_t uvOff = bin.size();
        const float uvs[6] = {0, 0,  1, 0,  0.5f, 1};
        for (float f : uvs) pushF32(f);
        // BV 3: JOINTS_0 (3 x VEC4 UBYTE = 12 bytes) -> vertex 2 weighted to Spine/Head!
        const size_t jntOff = bin.size();
        const uint8_t jnts[12] = {0, 0, 0, 0,  3, 0, 0, 0,  2, 1, 0, 0};
        bin.insert(bin.end(), jnts, jnts + 12);
        // BV 4: WEIGHTS_0 (3 x VEC4 float = 48 bytes)
        const size_t wgtOff = bin.size();
        const float wgts[12] = {1, 0, 0, 0,  1, 0, 0, 0,  0.7f, 0.3f, 0, 0};
        for (float f : wgts) pushF32(f);
        // BV 5: inverseBindMatrices (5 x MAT4 float = 320 bytes)
        const size_t ibmOff = bin.size();
        const float boneY[5] = {0.70f, 1.00f, 1.40f, 0.68f, 0.68f};
        for (int b = 0; b < 5; ++b) {
            float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,-boneY[b],0,1};
            for (float f : m) pushF32(f);
        }
        // BV 6: tiny dummy embedded PNG header (8 bytes)
        const size_t imgOff = bin.size();
        const uint8_t pngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        bin.insert(bin.end(), pngSig, pngSig + 8);
        align4();

        std::string json = std::string("{")
            + "\"asset\":{\"version\":\"2.0\"},"
            + "\"nodes\":["
            + "{\"name\":\"Pelvis\",\"translation\":[0,0.7,0],\"children\":[1,3,4]},"
            + "{\"name\":\"Spine\",\"translation\":[0,0.3,0],\"children\":[2]},"
            + "{\"name\":\"Head\",\"translation\":[0,0.4,0]},"
            + "{\"name\":\"LeftUpLeg\",\"translation\":[-0.14,-0.02,0]},"
            + "{\"name\":\"RightUpLeg\",\"translation\":[0.14,-0.02,0]}"
            + "],"
            + "\"skins\":[{\"joints\":[0,1,2,3,4],\"inverseBindMatrices\":5}],"
            + "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"JOINTS_0\":3,\"WEIGHTS_0\":4}}]}],"
            + "\"images\":[{\"bufferView\":6,\"mimeType\":\"image/png\"}],"
            + "\"bufferViews\":["
            + "{\"buffer\":0,\"byteOffset\":" + std::to_string(posOff) + ",\"byteLength\":36},"
            + "{\"buffer\":0,\"byteOffset\":" + std::to_string(nrmOff) + ",\"byteLength\":36},"
            + "{\"buffer\":0,\"byteOffset\":" + std::to_string(uvOff)  + ",\"byteLength\":24},"
            + "{\"buffer\":0,\"byteOffset\":" + std::to_string(jntOff) + ",\"byteLength\":12},"
            + "{\"buffer\":0,\"byteOffset\":" + std::to_string(wgtOff) + ",\"byteLength\":48},"
            + "{\"buffer\":0,\"byteOffset\":" + std::to_string(ibmOff) + ",\"byteLength\":320},"
            + "{\"buffer\":0,\"byteOffset\":" + std::to_string(imgOff) + ",\"byteLength\":8}"
            + "],"
            + "\"accessors\":["
            + "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
            + "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
            + "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC2\"},"
            + "{\"bufferView\":3,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"},"
            + "{\"bufferView\":4,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},"
            + "{\"bufferView\":5,\"componentType\":5126,\"count\":5,\"type\":\"MAT4\"}"
            + "],"
            + "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) + "}]}";
        while (json.size() % 4 != 0) json.push_back(' ');

        std::vector<uint8_t> glb;
        auto pushU32 = [&](uint32_t v) {
            glb.push_back((uint8_t)(v & 0xFF));
            glb.push_back((uint8_t)((v >> 8) & 0xFF));
            glb.push_back((uint8_t)((v >> 16) & 0xFF));
            glb.push_back((uint8_t)((v >> 24) & 0xFF));
        };
        const uint32_t totalLen = (uint32_t)(12 + 8 + json.size() + 8 + bin.size());
        pushU32(0x46546C67u); pushU32(2u); pushU32(totalLen);
        pushU32((uint32_t)json.size()); pushU32(0x4E4F534Au);
        glb.insert(glb.end(), json.begin(), json.end());
        pushU32((uint32_t)bin.size()); pushU32(0x004E4942u);
        glb.insert(glb.end(), bin.begin(), bin.end());

        const char* tmpGlb = "/tmp/lantern_test_humanoid.glb";
        FILE* gf = std::fopen(tmpGlb, "wb");
        CHECK(gf != nullptr);
        CHECK(std::fwrite(glb.data(), 1, glb.size(), gf) == glb.size());
        std::fclose(gf);

        const int glbSkel = lt_skel_load_glb(tmpGlb);
        std::remove(tmpGlb);
        CHECK(glbSkel > 0);
        auto* gs = lt::skeletonWorld().get(glbSkel);
        CHECK(gs != nullptr);
        CHECK(gs->boneCount == 5);
        CHECK(gs->hasEmbeddedTex);
        CHECK(gs->humanoid.valid);
        CHECK(gs->humanoid.pelvis == 0 && gs->humanoid.spine == 1 && gs->humanoid.head == 2);
        CHECK(gs->humanoid.lThigh == 3 && gs->humanoid.rThigh == 4);

        // Drive the imported .glb humanoid straight from our running Motion Core actor!
        lt_actor_step(hero, 1.0f / 60.0f, x + 0.1f, 0.0f, z + 0.1f, yaw + 0.3f, 1.0f, 0.4f, 0.0f, 0);
        CHECK(lt_actor_drive_skel(hero, glbSkel) == 1);
        std::vector<float> skinned;
        lt::skeletonWorld().skinToBuffer(*gs, skinned);
        CHECK(skinned.size() == 3 * 12);
        for (float f : skinned) CHECK(std::isfinite(f));
        // Head/Spine vertex should have moved from bind pos (0.2, 1.5, 0) under running/slashing pose
        CHECK(std::fabs(skinned[2 * 12 + 0] - 0.2f) + std::fabs(skinned[2 * 12 + 1] - 1.5f) + std::fabs(skinned[2 * 12 + 2]) > 0.005f);
    }

    wick::destroy(vm);

    std::printf("motion_ext_test passed (Motion 1.3 IK/Springs/Hitstop + Skeleton 1.4 GLB LBS + Retargeting + Wick 0.8 Native & WASM extern)\n");
    return 0;
}
