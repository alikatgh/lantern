// skeleton.hpp — Lantern 1.4 Data-Driven Skeletons (up to 24 bones) &
// Linear-Blend Skinning (LBS) for arbitrary custom characters (biped,
// quadruped, serpent, bird, spirit, or imported rigs) — zero hardcoded kinds.
// Works identically on native CPU software renderer AND WebGL2 GPU skinning.
#pragma once

#include "lantern_math.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lt {

constexpr int MAX_SKELETONS = 64;
constexpr int MAX_SKEL_BONES = 24;

struct BoneDef {
    int parent = -1;
    // Rest / bind offset relative to parent
    float bx = 0.0f, by = 0.0f, bz = 0.0f;
    // Live local pose transform
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    float rx = 0.0f, ry = 0.0f, rz = 0.0f;
    float sx = 1.0f, sy = 1.0f, sz = 1.0f;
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
    // Bind poses are pure translations in rest frame; exact inverse is -translation.
    Mat4 inv{};
    inv.m[12] = -m.m[12];
    inv.m[13] = -m.m[13];
    inv.m[14] = -m.m[14];
    return inv;
}

class SkeletonWorld {
  public:
    void clear() {
        for (auto& s : skels_) {
            s.active = false;
            s.mesh.clear();
            s.gpuMeshId = -1;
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
                    float bx, float by, float bz) {
        auto* s = get(handle);
        if (!s || boneIdx < 0 || boneIdx >= s->boneCount) return false;
        if (parentIdx >= boneIdx || parentIdx < -1) return false; // DAG order guaranteed
        BoneDef& b = s->bones[(size_t)boneIdx];
        b.parent = parentIdx;
        b.bx = bx; b.by = by; b.bz = bz;
        b.px = bx; b.py = by; b.pz = bz;
        b.rx = b.ry = b.rz = 0.0f;
        b.sx = b.sy = b.sz = 1.0f;
        s->bindBaked = false;
        return true;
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
            s.invBind[(size_t)i] = invertRigidTranslate(w);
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
