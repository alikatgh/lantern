// skeleton.hpp — Lantern 1.4 Data-Driven Skeletons (up to 24 bones),
// Linear-Blend Skinning (LBS), and Nintendo Motion Core -> Humanoid Retargeter.
// Works identically on native CPU software renderer AND WebGL2 GPU skinning.
#pragma once

#include "lantern_math.h"
#include "motion.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace lt {

constexpr int MAX_SKELETONS = 64;
constexpr int MAX_SKEL_BONES = 24;

struct BoneDef {
    int parent = -1;
    std::string name;
    // Rest / bind offset relative to parent
    float bx = 0.0f, by = 0.0f, bz = 0.0f;
    float brx = 0.0f, bry = 0.0f, brz = 0.0f;
    float bsx = 1.0f, bsy = 1.0f, bsz = 1.0f;
    // Live local pose transform
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    float rx = 0.0f, ry = 0.0f, rz = 0.0f;
    float sx = 1.0f, sy = 1.0f, sz = 1.0f;
};

struct HumanoidRigMap {
    int pelvis    = -1;
    int spine     = -1;
    int chest     = -1;
    int neck      = -1;
    int head      = -1;
    int lUpperArm = -1;
    int lForearm  = -1;
    int rUpperArm = -1;
    int rForearm  = -1;
    int lThigh    = -1;
    int lShin     = -1;
    int rThigh    = -1;
    int rShin     = -1;
    int cape      = -1;
    int hair      = -1;
    bool valid    = false;
};

struct SkinnedVert {
    float x, y, z;
    float nx, ny, nz;
    float u, v;
    float r, g, b, a;
    uint8_t j0, j1, j2, j3;
    float   w0, w1, w2, w3;
};

struct Skeleton {
    bool active = false;
    int boneCount = 0;
    std::array<BoneDef, MAX_SKEL_BONES> bones{};
    std::array<Mat4, MAX_SKEL_BONES> invBind{};
    std::array<Mat4, MAX_SKEL_BONES> world{};
    std::array<Mat4, MAX_SKEL_BONES> skin{};
    bool bindBaked = false;
    bool hasExplicitInvBind = false;
    bool hasEmbeddedTex = false;
    HumanoidRigMap humanoid{};
    std::vector<SkinnedVert> mesh;
    int gpuMeshId = -1;
};

inline Mat4 skelTRS(float x, float y, float z,
                    float rx, float ry, float rz,
                    float sx, float sy, float sz) {
    Mat4 t = translate(x, y, z);
    Mat4 r = mul(rotateY(ry), mul(rotateX(rx), rotateZ(rz)));
    Mat4 s = scale(sx, sy, sz);
    return mul(t, mul(r, s));
}

inline Mat4 invertRigidTranslate(const Mat4& m) {
    Mat4 inv{};
    inv.m[12] = -m.m[12];
    inv.m[13] = -m.m[13];
    inv.m[14] = -m.m[14];
    return inv;
}

inline std::string lowerBoneName(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c == '_' || c == '-' || c == '.' || c == ':' || c == ' ') continue;
        out.push_back((char)std::tolower(c));
    }
    return out;
}

class SkeletonWorld {
  public:
    void clear() {
        for (auto& s : skels_) {
            s.active = false;
            s.mesh.clear();
            s.gpuMeshId = -1;
            s.hasExplicitInvBind = false;
            s.hasEmbeddedTex = false;
            s.humanoid = HumanoidRigMap{};
        }
    }

    int create(int boneCount) {
        if (boneCount < 1 || boneCount > MAX_SKEL_BONES) return -1;
        for (int i = 0; i < MAX_SKELETONS; ++i) {
            if (!skels_[i].active) {
                skels_[i] = Skeleton{};
                skels_[i].active = true;
                skels_[i].boneCount = boneCount;
                for (int b = 0; b < boneCount; ++b) {
                    skels_[i].invBind[b] = Mat4{};
                    skels_[i].world[b] = Mat4{};
                    skels_[i].skin[b] = Mat4{};
                }
                return i + 1;
            }
        }
        return -1;
    }

    Skeleton* get(int handle) {
        if (handle < 1 || handle > MAX_SKELETONS) return nullptr;
        Skeleton& s = skels_[handle - 1];
        return s.active ? &s : nullptr;
    }

    bool defineBone(int handle, int boneIdx, int parentIdx,
                    float bx, float by, float bz,
                    float brx = 0.0f, float bry = 0.0f, float brz = 0.0f,
                    float bsx = 1.0f, float bsy = 1.0f, float bsz = 1.0f) {
        auto* s = get(handle);
        if (!s || boneIdx < 0 || boneIdx >= s->boneCount) return false;
        if (parentIdx >= boneIdx || parentIdx < -1) return false;
        BoneDef& b = s->bones[(size_t)boneIdx];
        b.parent = parentIdx;
        b.bx = bx; b.by = by; b.bz = bz;
        b.brx = brx; b.bry = bry; b.brz = brz;
        b.bsx = bsx; b.bsy = bsy; b.bsz = bsz;
        b.px = bx; b.py = by; b.pz = bz;
        b.rx = brx; b.ry = bry; b.rz = brz;
        b.sx = bsx; b.sy = bsy; b.sz = bsz;
        s->bindBaked = false;
        return true;
    }

    bool setBoneName(int handle, int boneIdx, const std::string& name) {
        auto* s = get(handle);
        if (!s || boneIdx < 0 || boneIdx >= s->boneCount) return false;
        s->bones[(size_t)boneIdx].name = name;
        return true;
    }

    bool setInvBind(int handle, int boneIdx, const float* m16) {
        auto* s = get(handle);
        if (!s || !m16 || boneIdx < 0 || boneIdx >= s->boneCount) return false;
        for (int k = 0; k < 16; ++k) s->invBind[(size_t)boneIdx].m[k] = m16[k];
        s->hasExplicitInvBind = true;
        s->bindBaked = true;
        return true;
    }

    void buildHumanoidMap(Skeleton& s) {
        HumanoidRigMap hm{};
        auto has = [](const std::string& n, const char* sub) {
            return n.find(sub) != std::string::npos;
        };
        for (int i = 0; i < s.boneCount; ++i) {
            const std::string n = lowerBoneName(s.bones[(size_t)i].name);
            if (n.empty()) continue;
            const bool isL = has(n, "left") || n.rfind("l", 0) == 0 ||
                             (n.size() > 1 && n.back() == 'l' && (has(n, "arm") || has(n, "leg") || has(n, "thigh") || has(n, "shin") || has(n, "calf") || has(n, "fore")));
            const bool isR = has(n, "right") || n.rfind("r", 0) == 0 ||
                             (n.size() > 1 && n.back() == 'r' && (has(n, "arm") || has(n, "leg") || has(n, "thigh") || has(n, "shin") || has(n, "calf") || has(n, "fore")));
            if (hm.pelvis < 0 && (has(n, "pelvis") || has(n, "hips") || n == "root")) hm.pelvis = i;
            else if (hm.chest < 0 && (has(n, "chest") || has(n, "spine2") || has(n, "upperchest"))) hm.chest = i;
            else if (hm.spine < 0 && (has(n, "spine") || has(n, "torso"))) hm.spine = i;
            else if (hm.neck < 0 && has(n, "neck")) hm.neck = i;
            else if (hm.head < 0 && has(n, "head") && !has(n, "top")) hm.head = i;
            else if (hm.lForearm < 0 && isL && (has(n, "forearm") || has(n, "lowerarm") || has(n, "elbow"))) hm.lForearm = i;
            else if (hm.rForearm < 0 && isR && (has(n, "forearm") || has(n, "lowerarm") || has(n, "elbow"))) hm.rForearm = i;
            else if (hm.lUpperArm < 0 && isL && (has(n, "upperarm") || has(n, "shoulder") || has(n, "arm"))) hm.lUpperArm = i;
            else if (hm.rUpperArm < 0 && isR && (has(n, "upperarm") || has(n, "shoulder") || has(n, "arm"))) hm.rUpperArm = i;
            else if (hm.lShin < 0 && isL && (has(n, "shin") || has(n, "calf") || has(n, "lowerleg") || has(n, "knee"))) hm.lShin = i;
            else if (hm.rShin < 0 && isR && (has(n, "shin") || has(n, "calf") || has(n, "lowerleg") || has(n, "knee"))) hm.rShin = i;
            else if (hm.lThigh < 0 && isL && (has(n, "thigh") || has(n, "upleg") || has(n, "upperleg") || has(n, "hip") || has(n, "leg"))) hm.lThigh = i;
            else if (hm.rThigh < 0 && isR && (has(n, "thigh") || has(n, "upleg") || has(n, "upperleg") || has(n, "hip") || has(n, "leg"))) hm.rThigh = i;
            else if (hm.cape < 0 && (has(n, "cape") || has(n, "cloak") || has(n, "scarf"))) hm.cape = i;
            else if (hm.hair < 0 && (has(n, "hair") || has(n, "ponytail"))) hm.hair = i;
        }
        hm.valid = (hm.pelvis >= 0 || hm.spine >= 0 || hm.lThigh >= 0 || hm.rThigh >= 0 || hm.head >= 0);
        s.humanoid = hm;
    }

    // Drive any standard 20-bone humanoid .glb / custom skeleton straight from Lantern's
    // 40-float Nintendo Motion Core solver!
    bool retargetFromActor(int actorHandle, int skelHandle) {
        auto* a = motionWorld().get(actorHandle);
        auto* s = get(skelHandle);
        if (!a || !s) return false;
        if (!s->humanoid.valid) buildHumanoidMap(*s);
        const auto& hm = s->humanoid;
        const auto& pf = a->pose.f;
        const float pelvisDrop   = pf[6];
        const float pelvisBounce = pf[7];
        const float torsoPitch   = pf[9];
        const float torsoYaw     = pf[10];
        const float torsoRoll    = pf[11];
        const float headYaw      = pf[12];
        const float headPitch    = pf[13];
        const float clothPitch   = pf[15];
        const float clothYaw     = pf[16];
        const float clothRoll    = pf[17];
        const float hairPitch    = pf[18];
        const float hairYaw      = pf[19];
        const float lHipPitch    = pf[20];
        const float lHipRoll     = pf[21];
        const float lKneeBend    = pf[22];
        const float rHipPitch    = pf[24];
        const float rHipRoll     = pf[25];
        const float rKneeBend    = pf[26];
        const float swing        = pf[28];
        const float speed        = pf[30];
        const float recoil       = pf[33];
        const float pelvisShiftX = pf[34];
        const float pelvisYaw    = pf[35];

        auto applyAdd = [&](int idx, float dx, float dy, float dz, float rx, float ry, float rz) {
            if (idx < 0 || idx >= s->boneCount) return;
            BoneDef& b = s->bones[(size_t)idx];
            b.px = b.bx + dx; b.py = b.by + dy; b.pz = b.bz + dz;
            b.rx = b.brx + rx; b.ry = b.bry + ry; b.rz = b.brz + rz;
        };

        const float invSc = 1.0f / std::max(0.5f, a->scale);
        const float contra = (lHipPitch - rHipPitch) * 0.50f;
        const float runMix = clampf(speed, 0.0f, 1.0f);
        const float sw = std::sin(clampf(swing, 0.0f, 1.0f) * 3.14159265f);

        // Divide pelvis offsets by actor.scale since lt_skel_draw applies the skeleton's own scale!
        applyAdd(hm.pelvis, pelvisShiftX * invSc, (-pelvisDrop + pelvisBounce) * invSc, 0.0f, 0.0f, pelvisYaw, 0.0f);
        const float spineShare = (hm.chest >= 0) ? 0.55f : 1.0f;
        applyAdd(hm.spine, 0, 0, 0, (torsoPitch - recoil * 0.16f) * spineShare, (torsoYaw - pelvisYaw * 0.45f) * spineShare, torsoRoll * spineShare);
        applyAdd(hm.chest, 0, 0, 0, (torsoPitch - recoil * 0.16f) * 0.45f, (torsoYaw - pelvisYaw * 0.45f) * 0.45f, torsoRoll * 0.45f);
        applyAdd(hm.neck,  0, 0, 0, headPitch * 0.35f, headYaw * 0.35f, 0.0f);
        applyAdd(hm.head,  0, 0, 0, headPitch * 0.65f - torsoPitch * 0.45f, headYaw * 0.65f - torsoYaw * 0.42f, -torsoRoll * 0.55f);

        applyAdd(hm.lThigh, 0, 0, 0, lHipPitch, 0.0f, lHipRoll);
        applyAdd(hm.lShin,  0, 0, 0, lKneeBend, 0.0f, 0.0f);
        applyAdd(hm.rThigh, 0, 0, 0, rHipPitch, 0.0f, rHipRoll);
        applyAdd(hm.rShin,  0, 0, 0, rKneeBend, 0.0f, 0.0f);

        applyAdd(hm.lUpperArm, 0, 0, 0, -0.10f - contra * 0.72f - sw * 0.35f, 0.16f, -0.22f);
        applyAdd(hm.lForearm,  0, 0, 0, -0.28f - runMix * 0.36f - sw * 0.20f, 0.0f, 0.0f);
        applyAdd(hm.rUpperArm, 0, 0, 0, -0.08f + contra * 0.58f - sw * 0.80f - recoil * 0.25f, 0.16f + sw * 1.65f, 0.22f);
        applyAdd(hm.rForearm,  0, 0, 0, -0.26f - runMix * 0.30f - sw * 0.22f, 0.0f, 0.0f);

        applyAdd(hm.cape, 0, 0, 0, clothPitch * 0.72f, clothYaw * 0.65f, clothRoll * 0.55f);
        applyAdd(hm.hair, 0, 0, 0, hairPitch, hairYaw, -clothRoll * 0.45f);
        return hm.valid;
    }

    bool setBonePose(int handle, int boneIdx,
                     float px, float py, float pz,
                     float rx, float ry, float rz,
                     float sx = 1.0f, float sy = 1.0f, float sz = 1.0f) {
        auto* s = get(handle);
        if (!s || boneIdx < 0 || boneIdx >= s->boneCount) return false;
        BoneDef& b = s->bones[(size_t)boneIdx];
        b.px = px; b.py = py; b.pz = pz;
        b.rx = rx; b.ry = ry; b.rz = rz;
        b.sx = sx; b.sy = sy; b.sz = sz;
        return true;
    }

    void bakeBind(Skeleton& s) {
        if (s.bindBaked) return;
        for (int i = 0; i < s.boneCount; ++i) {
            const BoneDef& b = s.bones[(size_t)i];
            Mat4 local = translate(b.bx, b.by, b.bz);
            Mat4 w = (b.parent >= 0) ? mul(s.world[(size_t)b.parent], local) : local;
            s.world[(size_t)i] = w;
            if (!s.hasExplicitInvBind) s.invBind[(size_t)i] = invertRigidTranslate(w);
        }
        s.bindBaked = true;
    }

    void solveMatrices(Skeleton& s) {
        bakeBind(s);
        for (int i = 0; i < s.boneCount; ++i) {
            const BoneDef& b = s.bones[(size_t)i];
            Mat4 local = skelTRS(b.px, b.py, b.pz, b.rx, b.ry, b.rz, b.sx, b.sy, b.sz);
            s.world[(size_t)i] = (b.parent >= 0) ? mul(s.world[(size_t)b.parent], local) : local;
            s.skin[(size_t)i] = mul(s.world[(size_t)i], s.invBind[(size_t)i]);
        }
    }

    // Bind a procedural vertex array with 20 floats/vert:
    // pos(3) norm(3) uv(2) rgba(4) joints(4) weights(4)
    bool bindMesh(int handle, const float* data, int vertCount) {
        auto* s = get(handle);
        if (!s || !data || vertCount < 3 || vertCount % 3 != 0 || vertCount > 18000) return false;
        s->mesh.resize((size_t)vertCount);
        for (int i = 0; i < vertCount; ++i) {
            const float* p = data + i * 20;
            SkinnedVert& v = s->mesh[(size_t)i];
            v.x = p[0]; v.y = p[1]; v.z = p[2];
            v.nx = p[3]; v.ny = p[4]; v.nz = p[5];
            v.u = p[6]; v.v = p[7];
            v.r = p[8]; v.g = p[9]; v.b = p[10]; v.a = p[11];
            auto clampJ = [&](float f) -> uint8_t {
                int idx = (int)std::round(f);
                return (uint8_t)std::clamp(idx, 0, s->boneCount - 1);
            };
            v.j0 = clampJ(p[12]); v.j1 = clampJ(p[13]);
            v.j2 = clampJ(p[14]); v.j3 = clampJ(p[15]);
            float wsum = std::max(0.0f, p[16]) + std::max(0.0f, p[17]) +
                         std::max(0.0f, p[18]) + std::max(0.0f, p[19]);
            if (wsum < 1e-5f) {
                v.w0 = 1.0f; v.w1 = v.w2 = v.w3 = 0.0f;
            } else {
                v.w0 = std::max(0.0f, p[16]) / wsum;
                v.w1 = std::max(0.0f, p[17]) / wsum;
                v.w2 = std::max(0.0f, p[18]) / wsum;
                v.w3 = std::max(0.0f, p[19]) / wsum;
            }
        }
        return true;
    }

    // CPU linear-blend skinning into 12-float Lantern vertex buffer (for software renderer)
    void skinToBuffer(Skeleton& s, std::vector<float>& out12) {
        solveMatrices(s);
        out12.resize(s.mesh.size() * 12);
        for (size_t i = 0; i < s.mesh.size(); ++i) {
            const SkinnedVert& v = s.mesh[i];
            float px = 0, py = 0, pz = 0;
            float nx = 0, ny = 0, nz = 0;
            const uint8_t js[4] = {v.j0, v.j1, v.j2, v.j3};
            const float   ws[4] = {v.w0, v.w1, v.w2, v.w3};
            for (int k = 0; k < 4; ++k) {
                if (ws[k] <= 1e-5f) continue;
                const float* m = s.skin[js[k]].m;
                px += ws[k] * (m[0] * v.x + m[4] * v.y + m[8]  * v.z + m[12]);
                py += ws[k] * (m[1] * v.x + m[5] * v.y + m[9]  * v.z + m[13]);
                pz += ws[k] * (m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14]);
                nx += ws[k] * (m[0] * v.nx + m[4] * v.ny + m[8]  * v.nz);
                ny += ws[k] * (m[1] * v.nx + m[5] * v.ny + m[9]  * v.nz);
                nz += ws[k] * (m[2] * v.nx + m[6] * v.ny + m[10] * v.nz);
            }
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (nl > 1e-5f) { nx /= nl; ny /= nl; nz /= nl; } else { ny = 1.0f; }
            float* o = out12.data() + i * 12;
            o[0] = px; o[1] = py; o[2] = pz;
            o[3] = nx; o[4] = ny; o[5] = nz;
            o[6] = v.u; o[7] = v.v;
            o[8] = v.r; o[9] = v.g; o[10] = v.b; o[11] = v.a;
        }
    }

  private:
    std::array<Skeleton, MAX_SKELETONS> skels_{};
};

inline SkeletonWorld& skeletonWorld() {
    static SkeletonWorld sw;
    return sw;
}

}  // namespace lt
