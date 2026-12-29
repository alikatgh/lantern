// props_3ds.hpp — Native C++20 Sculpted 3DS Prop Builders (Lantern 1.2/1.4)
// Exact vertex-colored (pos3, norm3, uv2, rgba4 = 12 floats/vert) ports of
// all 16 sculpted 3DS props (lt.prop(0..15)) so native macOS/iOS/desktop
// matches WebGL2 instead of falling back to white cubes.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lt {

struct PropMeshBuilder {
    std::vector<float>& v;

    static constexpr float kPi = 3.14159265358979323846f;

    void tri(float ax, float ay, float az, float bx, float by, float bz,
             float cx, float cy, float cz,
             float au, float av, float bu, float bv, float cu, float cv,
             float cr, float cg, float cb, float ca = 1.0f,
             bool hasNorm = false, float onx = 0, float ony = 1, float onz = 0,
             const float* colA = nullptr, const float* colB = nullptr, const float* colC = nullptr) {
        float nx = onx, ny = ony, nz = onz;
        if (!hasNorm) {
            const float ux = bx - ax, uy = by - ay, uz = bz - az;
            const float vx = cx - ax, vy = cy - ay, vz = cz - az;
            nx = uy * vz - uz * vy;
            ny = uz * vx - ux * vz;
            nz = ux * vy - uy * vx;
            const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (l > 1e-6f) { nx /= l; ny /= l; nz /= l; } else { nx = 0; ny = 1; nz = 0; }
        }
        const float defC[4] = {cr, cg, cb, ca};
        const float* a = colA ? colA : defC;
        const float* b = colB ? colB : defC;
        const float* c = colC ? colC : defC;
        v.insert(v.end(), {
            ax, ay, az, nx, ny, nz, au, av, a[0], a[1], a[2], a[3],
            bx, by, bz, nx, ny, nz, bu, bv, b[0], b[1], b[2], b[3],
            cx, cy, cz, nx, ny, nz, cu, cv, c[0], c[1], c[2], c[3],
        });
    }

    void box(float cx, float cy, float cz, float w, float h, float d,
             float r, float g, float b, float baseAo = 0.72f, float uvTile = 1.0f) {
        const float x0 = cx - w * 0.5f, x1 = cx + w * 0.5f;
        const float y0 = cy - h * 0.5f, y1 = cy + h * 0.5f;
        const float z0 = cz - d * 0.5f, z1 = cz + d * 0.5f;
        const float bot[4] = {r * baseAo, g * baseAo, b * baseAo, 1.0f};
        const float top[4] = {r, g, b, 1.0f};
        const float uW = std::max(1.0f, w * uvTile * 0.5f);
        const float uD = std::max(1.0f, d * uvTile * 0.5f);
        const float vH = std::max(1.0f, h * uvTile * 0.5f);
        auto quad = [&](const float a[3], const float b2[3], const float c[3], const float d2[3],
                        float nx, float ny, float nz,
                        const float* cA, const float* cB, const float* cC, const float* cD,
                        float uS, float vS) {
            tri(a[0], a[1], a[2], b2[0], b2[1], b2[2], c[0], c[1], c[2],
                0, vS, uS, vS, uS, 0, r, g, b, 1.0f, true, nx, ny, nz, cA, cB, cC);
            tri(a[0], a[1], a[2], c[0], c[1], c[2], d2[0], d2[1], d2[2],
                0, vS, uS, 0, 0, 0, r, g, b, 1.0f, true, nx, ny, nz, cA, cC, cD);
        };
        const float p0[3]={x0,y0,z1}, p1[3]={x1,y0,z1}, p2[3]={x1,y1,z1}, p3[3]={x0,y1,z1};
        const float p4[3]={x1,y0,z0}, p5[3]={x0,y0,z0}, p6[3]={x0,y1,z0}, p7[3]={x1,y1,z0};
        quad(p0, p1, p2, p3,  0,  0,  1, bot, bot, top, top, uW, vH);
        quad(p4, p5, p6, p7,  0,  0, -1, bot, bot, top, top, uW, vH);
        quad(p1, p4, p7, p2,  1,  0,  0, bot, bot, top, top, uD, vH);
        quad(p5, p0, p3, p6, -1,  0,  0, bot, bot, top, top, uD, vH);
        quad(p3, p2, p7, p6,  0,  1,  0, top, top, top, top, uW, uD);
        quad(p5, p4, p1, p0,  0, -1,  0, bot, bot, bot, bot, uW, uD);
    }

    void sphere(float cx, float cy, float cz, float rx, float ry, float rz,
                int seg, float r, float g, float b, float botAo = 0.68f) {
        const int rings = std::max(5, (int)(seg * 0.75f));
        for (int j = 0; j < rings; ++j) {
            const float t0 = (float(j) / rings) * kPi;
            const float t1 = (float(j + 1) / rings) * kPi;
            const float ao0 = botAo + (1.0f - botAo) * (1.0f - float(j) / rings);
            const float ao1 = botAo + (1.0f - botAo) * (1.0f - float(j + 1) / rings);
            const float c0[4] = {r * ao0, g * ao0, b * ao0, 1.0f};
            const float c1[4] = {r * ao1, g * ao1, b * ao1, 1.0f};
            for (int i = 0; i < seg; ++i) {
                const float p0 = (float(i) / seg) * kPi * 2.0f;
                const float p1 = (float(i + 1) / seg) * kPi * 2.0f;
                auto pt = [&](float th, float ph, float out[6]) {
                    const float st = std::sin(th), ct = std::cos(th);
                    const float cp = std::cos(ph), sp = std::sin(ph);
                    out[0] = cx + st * cp * rx;
                    out[1] = cy + ct * ry;
                    out[2] = cz + st * sp * rz;
                    out[3] = st * cp; out[4] = ct; out[5] = st * sp;
                };
                float a[6], b2[6], c[6], d[6];
                pt(t0, p0, a); pt(t1, p0, b2); pt(t1, p1, c); pt(t0, p1, d);
                const float u0 = float(i) / seg, u1 = float(i + 1) / seg;
                const float v0 = float(j) / rings, v1 = float(j + 1) / rings;
                v.insert(v.end(), {
                    a[0], a[1], a[2], a[3], a[4], a[5], u0, v0, c0[0], c0[1], c0[2], 1,
                    c[0], c[1], c[2], c[3], c[4], c[5], u1, v1, c1[0], c1[1], c1[2], 1,
                    b2[0], b2[1], b2[2], b2[3], b2[4], b2[5], u0, v1, c1[0], c1[1], c1[2], 1,
                    a[0], a[1], a[2], a[3], a[4], a[5], u0, v0, c0[0], c0[1], c0[2], 1,
                    d[0], d[1], d[2], d[3], d[4], d[5], u1, v0, c0[0], c0[1], c0[2], 1,
                    c[0], c[1], c[2], c[3], c[4], c[5], u1, v1, c1[0], c1[1], c1[2], 1,
                });
            }
        }
    }

    void cyl(float cx, float cy, float cz, float rBot, float rTop, float h,
             int seg, float r, float g, float b, float botAo = 0.65f) {
        const float y0 = cy - h * 0.5f, y1 = cy + h * 0.5f;
        const float cBot[4] = {r * botAo, g * botAo, b * botAo, 1.0f};
        const float cTop[4] = {r, g, b, 1.0f};
        for (int i = 0; i < seg; ++i) {
            const float a0 = (float(i) / seg) * kPi * 2.0f;
            const float a1 = (float(i + 1) / seg) * kPi * 2.0f;
            const float ca0 = std::cos(a0), sa0 = std::sin(a0);
            const float ca1 = std::cos(a1), sa1 = std::sin(a1);
            const float u0 = float(i) / seg, u1 = float(i + 1) / seg;
            v.insert(v.end(), {
                cx + ca0 * rBot, y0, cz + sa0 * rBot, ca0, 0.15f, sa0, u0, 1, cBot[0], cBot[1], cBot[2], 1,
                cx + ca1 * rTop, y1, cz + sa1 * rTop, ca1, 0.15f, sa1, u1, 0, cTop[0], cTop[1], cTop[2], 1,
                cx + ca1 * rBot, y0, cz + sa1 * rBot, ca1, 0.15f, sa1, u1, 1, cBot[0], cBot[1], cBot[2], 1,
                cx + ca0 * rBot, y0, cz + sa0 * rBot, ca0, 0.15f, sa0, u0, 1, cBot[0], cBot[1], cBot[2], 1,
                cx + ca0 * rTop, y1, cz + sa0 * rTop, ca0, 0.15f, sa0, u0, 0, cTop[0], cTop[1], cTop[2], 1,
                cx + ca1 * rTop, y1, cz + sa1 * rTop, ca1, 0.15f, sa1, u1, 0, cTop[0], cTop[1], cTop[2], 1,
            });
            if (rTop > 0.001f) {
                tri(cx, y1, cz, cx + ca1 * rTop, y1, cz + sa1 * rTop, cx + ca0 * rTop, y1, cz + sa0 * rTop,
                    0.5f, 0.5f, 0.5f + ca1 * 0.5f, 0.5f + sa1 * 0.5f, 0.5f + ca0 * 0.5f, 0.5f + sa0 * 0.5f,
                    r, g, b, 1.0f, true, 0, 1, 0);
            }
        }
    }

    void prismRoof(float cx, float cy, float cz, float w, float h, float d,
                   float r, float g, float b) {
        const float x0 = cx - w * 0.5f, x1 = cx + w * 0.5f;
        const float z0 = cz - d * 0.5f, z1 = cz + d * 0.5f;
        const float y0 = cy, y1 = cy + h;
        tri(x0, y0, z1, x1, y0, z1, x1, y1, cz, 0, 1, 2, 1, 2, 0, r, g, b);
        tri(x0, y0, z1, x1, y1, cz, x0, y1, cz, 0, 1, 2, 0, 0, 0, r, g, b);
        tri(x1, y0, z0, x0, y0, z0, x0, y1, cz, 0, 1, 2, 1, 2, 0, r * 0.85f, g * 0.85f, b * 0.85f);
        tri(x1, y0, z0, x0, y1, cz, x1, y1, cz, 0, 1, 2, 0, 0, 0, r * 0.85f, g * 0.85f, b * 0.85f);
        tri(x0, y0, z0, x0, y0, z1, x0, y1, cz, 0, 1, 1, 1, 0.5f, 0, r * 0.78f, g * 0.72f, b * 0.60f, 1.0f, true, -1, 0, 0);
        tri(x1, y0, z1, x1, y0, z0, x1, y1, cz, 0, 1, 1, 1, 0.5f, 0, r * 0.78f, g * 0.72f, b * 0.60f, 1.0f, true,  1, 0, 0);
    }

    void leaf(float x, float y, float z, float a, float reach, float rise, float width,
              float cr, float cg, float cb) {
        const float u = std::cos(a), vv = std::sin(a);
        const float tip[3] = {x + reach * u, y + rise, z + reach * vv};
        const float ridge[3] = {x + reach * u * 0.45f, y + rise * 0.55f + width * 0.62f, z + reach * vv * 0.45f};
        const float root[3] = {x, y, z};
        auto face = [&](const float p[3], const float q[3], const float r2[3], float k) {
            tri(p[0], p[1], p[2], q[0], q[1], q[2], r2[0], r2[1], r2[2],
                0, 0, 0.5f, 0.5f, 1, 1, cr * k, cg * k, cb * k, 1.0f, true, u * 0.34f, 0.9f, vv * 0.34f);
        };
        for (float sign : {-1.0f, 1.0f}) {
            const float side[3] = {ridge[0] + vv * width * sign, ridge[1] - width * 0.56f, ridge[2] - u * width * sign};
            face(root, ridge, side, sign < 0 ? 0.88f : 1.0f);
            face(ridge, tip, side, sign < 0 ? 1.05f : 1.18f);
        }
    }
};

struct PropRng {
    uint32_t s;
    explicit PropRng(uint32_t seed) : s((seed * 2654435761u) ? (seed * 2654435761u) : 1u) {}
    float next() {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return float(s) / 4294967296.0f;
    }
};

inline void buildThicket3ds(PropMeshBuilder& mb, bool tree) {
    PropRng rng(tree ? 38u : 61u);
    if (tree) {
        mb.cyl(0, 0.34f, 0, 0.72f, 0.39f, 0.80f, 8, 0.40f, 0.20f, 0.10f, 0.48f);
        mb.cyl(0, 1.34f, 0, 0.39f, 0.25f, 1.32f, 8, 0.43f, 0.21f, 0.12f, 0.78f);
        for (int i = 0; i < 6; ++i) {
            const float a = i * 1.047f;
            const float u = std::cos(a), vv = std::sin(a);
            mb.tri(u * 1.1f, 0, vv * 1.1f, u * 0.24f + vv * 0.34f, 0, vv * 0.24f - u * 0.34f,
                   u * 0.3f, 0.84f, vv * 0.3f, 0, 0, 1, 0, 1, 1, 0.29f, 0.13f, 0.078f, 1, true, u, 0.4f, vv);
            mb.tri(u * 1.1f, 0, vv * 1.1f, u * 0.3f, 0.84f, vv * 0.3f, u * 0.24f - vv * 0.34f, 0, vv * 0.24f + u * 0.34f,
                   0, 0, 1, 1, 0, 1, 0.41f, 0.20f, 0.09f, 1, true, u, 0.4f, vv);
        }
    }
    struct Lobe { float x, y, z, w; };
    const Lobe treeLobes[] = {
        {0, 2.31f, 0, 1.53f}, {-0.96f, 2.14f, 0.58f, 0.96f}, {0.88f, 2.24f, 0.62f, 1.10f},
        {0.97f, 2.55f, -0.51f, 0.85f}, {-0.82f, 2.34f, -0.86f, 1.05f}, {-0.16f, 3.11f, -0.08f, 1.34f}
    };
    const Lobe bushLobes[] = {
        {0, 0.39f, 0, 0.61f}, {-0.35f, 0.38f, 0.14f, 0.37f}, {0.23f, 0.43f, 0.26f, 0.44f}, {0.02f, 0.65f, -0.04f, 0.44f}
    };
    const Lobe* lobes = tree ? treeLobes : bushLobes;
    const int nLobes = tree ? 6 : 4;
    for (int li = 0; li < nLobes; ++li) {
        const auto& L = lobes[li];
        const bool high = L.y > (tree ? 2.9f : 0.6f);
        const float hr = high ? 0.25f : 0.08f, hg = high ? 0.58f : 0.38f, hb = high ? 0.10f : 0.13f;
        mb.sphere(L.x, L.y, L.z, L.w, L.w * 0.68f, L.w * 0.96f, 7, hr, hg, hb, 0.48f);
        // Keep triangle count brisk for smooth 60 FPS native CPU rasterization
        const int nLeaves = tree ? 14 : 10;
        for (int i = 0; i < nLeaves; ++i) {
            const float a = i * 2.39996f;
            const float h = (float(i) / nLeaves) * 1.25f - 0.35f;
            const float rad = std::sqrt(std::max(0.0f, 1.0f - h * h)) * L.w * 0.84f;
            const float k = 0.38f + 0.45f * h + rng.next() * 0.25f + (high ? 0.20f : 0.0f);
            mb.leaf(L.x + std::cos(a) * rad, L.y + h * L.w * 0.65f, L.z + std::sin(a) * rad,
                    a + rng.next() - 0.5f,
                    L.w * (0.28f + rng.next() * 0.22f), L.w * (h * 0.25f + rng.next() * 0.20f),
                    L.w * (0.14f + rng.next() * 0.09f),
                    0.04f + 0.30f * k * k, 0.22f + 0.46f * k, 0.10f + 0.03f * k);
        }
    }
    if (!tree) {
        const float berries[4][3] = {{-0.28f, 0.78f, 0.34f}, {-0.16f, 0.85f, 0.35f}, {0.09f, 0.76f, 0.49f}, {0.48f, 0.58f, 0.24f}};
        for (auto& bp : berries) mb.sphere(bp[0], bp[1], bp[2], 0.074f, 0.088f, 0.074f, 5, 0.96f, 0.14f, 0.06f);
    }
}

inline void buildProp3dsMesh(int kind, std::vector<float>& out) {
    out.clear();
    PropMeshBuilder mb{out};
    switch (kind) {
        case 0: { // Hyrule Stone Cottage
            mb.box(0, 1.35f, 0, 5.2f, 2.7f, 3.2f, 0.96f, 0.90f, 0.78f, 0.56f, 1.0f);
            mb.box(-2.5f, 1.35f, 1.55f, 0.42f, 2.7f, 0.32f, 0.82f, 0.74f, 0.60f, 0.56f);
            mb.box( 2.5f, 1.35f, 1.55f, 0.42f, 2.7f, 0.32f, 0.82f, 0.74f, 0.60f, 0.56f);
            mb.box(0, 1.05f, 1.58f, 1.54f, 2.1f, 0.32f, 0.56f, 0.33f, 0.15f, 0.60f);
            mb.box(0, 0.98f, 1.69f, 1.08f, 1.85f, 0.22f, 0.12f, 0.08f, 0.06f, 0.85f);
            mb.box(0, 2.68f, 1.58f, 5.4f, 0.22f, 0.28f, 0.48f, 0.28f, 0.13f, 0.70f);
            for (float x : {-2.3f, -1.08f, 1.08f, 2.3f}) mb.box(x, 1.44f, 1.66f, 0.13f, 2.59f, 0.18f, 0.28f, 0.12f, 0.06f);
            mb.prismRoof(0, 2.72f, -0.05f, 5.9f, 1.75f, 4.0f, 0.86f, 0.32f, 0.19f);
            mb.box(0, 4.46f, -0.05f, 5.98f, 0.20f, 0.34f, 0.74f, 0.26f, 0.15f, 0.85f);
            mb.box(1.85f, 3.85f, -0.55f, 0.78f, 1.65f, 0.78f, 0.76f, 0.70f, 0.62f, 0.62f);
            mb.box(1.85f, 4.72f, -0.55f, 0.94f, 0.20f, 0.94f, 0.66f, 0.60f, 0.52f, 0.75f);
            for (float wx : {-1.68f, 1.68f}) {
                mb.box(wx, 1.68f, 1.59f, 0.82f, 0.72f, 0.16f, 0.48f, 0.28f, 0.14f, 0.75f);
                mb.box(wx, 1.68f, 1.66f, 0.62f, 0.52f, 0.10f, 1.00f, 0.82f, 0.42f, 0.95f);
            }
            break;
        }
        case 1: { // Octagonal carved altar pedestal
            mb.cyl(0, 0.14f, 0, 0.83f, 0.73f, 0.28f, 8, 0.40f, 0.51f, 0.55f);
            mb.cyl(0, 0.36f, 0, 0.69f, 0.53f, 0.19f, 8, 0.86f, 0.68f, 0.33f);
            mb.cyl(0, 0.77f, 0, 0.51f, 0.46f, 0.72f, 8, 0.21f, 0.39f, 0.44f);
            mb.cyl(0, 1.12f, 0, 0.50f, 0.73f, 0.22f, 8, 0.78f, 0.58f, 0.24f);
            mb.cyl(0, 1.28f, 0, 0.76f, 0.76f, 0.16f, 8, 0.56f, 0.67f, 0.64f);
            mb.cyl(0, 1.38f, 0, 0.62f, 0.57f, 0.10f, 12, 0.05f, 0.38f, 0.36f);
            mb.cyl(0, 1.44f, 0, 0.34f, 0.31f, 0.04f, 10, 1.00f, 0.74f, 0.24f);
            break;
        }
        case 2: { // Beveled mossy stone fence
            mb.box(0, 0.38f, 0, 2.2f, 0.76f, 0.56f, 0.78f, 0.82f, 0.84f, 0.55f);
            mb.box(0, 0.82f, 0, 2.34f, 0.20f, 0.68f, 0.88f, 0.90f, 0.90f, 0.82f);
            mb.box(-0.96f, 0.56f, 0, 0.54f, 1.12f, 0.70f, 0.82f, 0.86f, 0.88f, 0.58f);
            mb.box( 0.96f, 0.56f, 0, 0.54f, 1.12f, 0.70f, 0.82f, 0.86f, 0.88f, 0.58f);
            break;
        }
        case 3: // Wind-shaped Oak Tree
            buildThicket3ds(mb, true);
            break;
        case 4: { // Wooden Plank Bridge
            for (int i = -3; i <= 3; ++i)
                mb.box(0, 0.09f, i * 0.36f, 2.6f, 0.16f, 0.30f, 0.74f, 0.50f, 0.28f, 0.70f);
            mb.box(-1.26f, 0.36f, 0, 0.22f, 0.46f, 2.6f, 0.56f, 0.35f, 0.18f, 0.60f);
            mb.box( 1.26f, 0.36f, 0, 0.22f, 0.46f, 2.6f, 0.56f, 0.35f, 0.18f, 0.60f);
            for (float sx : {-1.26f, 1.26f})
                for (float sz : {-1.1f, 1.1f})
                    mb.box(sx, 0.58f, sz, 0.28f, 0.62f, 0.28f, 0.48f, 0.28f, 0.14f, 0.65f);
            break;
        }
        case 5: { // Hero statue
            mb.cyl(0, 0.46f, 0, 0.44f, 0.30f, 0.48f, 10, 0.15f, 0.72f, 0.26f, 0.62f);
            mb.cyl(0, 0.80f, 0, 0.31f, 0.29f, 0.40f, 10, 0.18f, 0.78f, 0.30f, 0.78f);
            mb.sphere(0, 1.24f, 0.02f, 0.35f, 0.33f, 0.34f, 10, 1.0f, 0.85f, 0.68f, 0.80f);
            mb.cyl(0, 1.64f, -0.14f, 0.36f, 0.04f, 0.62f, 10, 0.14f, 0.70f, 0.25f, 0.72f);
            break;
        }
        case 6: { // Stepped Broken Sun Temple Archway
            for (float x : {-2.2f, 2.2f}) {
                mb.box(x, 0.25f, 0, 1.72f, 0.50f, 1.72f, 0.42f, 0.53f, 0.56f);
                mb.box(x, 0.59f, 0, 1.54f, 0.18f, 1.56f, 0.84f, 0.57f, 0.21f);
                mb.box(x, 1.95f, 0, 1.26f, 2.68f, 1.26f, 0.42f, 0.53f, 0.56f);
                mb.box(x, 1.96f, 0.64f, 0.83f, 2.50f, 0.12f, 0.10f, 0.17f, 0.22f);
                mb.box(x, 3.22f, 0, 1.57f, 0.26f, 1.56f, 0.84f, 0.57f, 0.21f);
                mb.box(x, 3.40f, 0, 1.83f, 0.22f, 1.84f, 0.10f, 0.17f, 0.22f);
                mb.cyl(x, 4.42f, 0, 0.35f, 0.08f, 0.93f, 8, 0.84f, 0.57f, 0.21f);
            }
            mb.box(0, 3.74f, 0, 6.45f, 0.54f, 1.56f, 0.42f, 0.53f, 0.56f);
            mb.box(0, 4.08f, 0, 6.72f, 0.16f, 1.77f, 0.84f, 0.57f, 0.21f);
            mb.prismRoof(0, 4.39f, 0, 4.0f, 0.65f, 1.67f, 0.08f, 0.39f, 0.42f);
            mb.sphere(0, 3.95f, 0.94f, 0.65f, 0.65f, 0.18f, 10, 0.84f, 0.57f, 0.21f);
            mb.sphere(0, 3.95f, 1.09f, 0.38f, 0.42f, 0.14f, 8, 0.25f, 1.00f, 0.81f);
            break;
        }
        case 7: { // Ornate Treasure Chest
            mb.box(0, 0.36f, 0, 1.44f, 0.72f, 0.92f, 0.46f, 0.18f, 0.07f);
            for (int j = 0; j < 3; ++j)
                mb.box(0, 0.76f + j * 0.103f, 0, 1.45f, 0.14f, 0.98f - j * 0.19f, 0.65f, 0.28f, 0.09f);
            for (float x : {-0.54f, 0.54f}) {
                mb.box(x, 0.49f, 0, 0.13f, 0.98f, 1.01f, 0.16f, 0.19f, 0.26f);
                mb.box(x, 0.99f, 0, 0.14f, 0.13f, 0.69f, 1.00f, 0.68f, 0.18f);
            }
            mb.box(0, 0.67f, 0.48f, 1.49f, 0.09f, 0.10f, 0.92f, 0.64f, 0.18f);
            mb.box(0, 0.54f, 0.54f, 0.32f, 0.32f, 0.065f, 1.00f, 0.78f, 0.23f);
            break;
        }
        case 8: { // Terraced Terracotta Cliff Edge
            mb.box(0, -0.60f, 0, 1.0f, 1.2f, 1.0f, 0.82f, 0.44f, 0.26f, 0.56f);
            mb.box(0,  0.06f, 0, 1.06f, 0.14f, 1.06f, 0.26f, 0.78f, 0.28f, 0.85f);
            break;
        }
        case 9: // Sculpted Leafy Berry Bush
            buildThicket3ds(mb, false);
            break;
        case 10: { // Horned Obsidian Guardian Golem
            mb.cyl(0, 0.38f, 0, 0.52f, 0.92f, 0.76f, 8, 0.20f, 0.16f, 0.28f, 0.55f);
            mb.box(0, 1.25f, 0, 1.75f, 1.18f, 1.24f, 0.24f, 0.20f, 0.32f, 0.60f);
            mb.box(0, 1.25f, 0.64f, 0.78f, 0.78f, 0.16f, 0.88f, 0.66f, 0.20f, 0.85f);
            mb.sphere(0, 1.25f, 0.72f, 0.32f, 0.36f, 0.22f, 8, 1.0f, 0.46f, 0.12f, 1.0f);
            mb.box(0, 2.22f, 0.04f, 0.96f, 0.84f, 0.92f, 0.26f, 0.22f, 0.36f, 0.68f);
            mb.box(0, 2.20f, 0.52f, 0.72f, 0.22f, 0.08f, 1.0f, 0.72f, 0.18f, 1.0f);
            mb.cyl(-0.62f, 2.62f, 0.02f, 0.18f, 0.04f, 0.78f, 7, 0.92f, 0.72f, 0.28f, 0.78f);
            mb.cyl( 0.62f, 2.62f, 0.02f, 0.18f, 0.04f, 0.78f, 7, 0.92f, 0.72f, 0.28f, 0.78f);
            break;
        }
        case 11: { // Expressive Chu / Jelly Slime with cartoon eyes & golden sprout
            mb.sphere(0, 0.44f, 0, 0.56f, 0.48f, 0.54f, 10, 1.0f, 1.0f, 1.0f, 0.64f);
            mb.cyl(0, 0.92f, 0, 0.18f, 0.04f, 0.28f, 7, 1.0f, 1.0f, 1.0f, 0.82f);
            for (float a : {0.0f, 2.1f, 4.2f}) mb.leaf(0, 0.94f, 0, a, 0.37f, 0.12f, 0.12f, 1.0f, 0.82f, 0.20f);
            mb.sphere(-0.18f, 0.50f, 0.44f, 0.13f, 0.14f, 0.08f, 6, 1.0f, 0.98f, 0.90f, 1.0f);
            mb.sphere( 0.18f, 0.50f, 0.44f, 0.13f, 0.14f, 0.08f, 6, 1.0f, 0.98f, 0.90f, 1.0f);
            mb.sphere(-0.17f, 0.50f, 0.50f, 0.06f, 0.07f, 0.05f, 5, 0.08f, 0.06f, 0.12f, 1.0f);
            mb.sphere( 0.17f, 0.50f, 0.50f, 0.06f, 0.07f, 0.05f, 5, 0.08f, 0.06f, 0.12f, 1.0f);
            break;
        }
        case 12: { // Armored Shrine Sentinel Knight
            mb.box(-0.20f, 0.16f, 0, 0.22f, 0.32f, 0.30f, 0.36f, 0.40f, 0.48f, 0.60f);
            mb.box( 0.20f, 0.16f, 0, 0.22f, 0.32f, 0.30f, 0.36f, 0.40f, 0.48f, 0.60f);
            mb.cyl(0, 0.54f, 0, 0.46f, 0.36f, 0.46f, 8, 0.32f, 0.20f, 0.38f, 0.60f);
            mb.box(0, 0.96f, 0, 0.66f, 0.56f, 0.46f, 0.48f, 0.52f, 0.62f, 0.68f);
            mb.box(0, 1.48f, 0, 0.54f, 0.50f, 0.52f, 0.52f, 0.56f, 0.66f, 0.72f);
            mb.box(0, 1.46f, 0.29f, 0.30f, 0.08f, 0.06f, 1.00f, 0.24f, 0.18f, 1.0f);
            mb.cyl(0, 1.84f, -0.06f, 0.12f, 0.02f, 0.38f, 6, 0.90f, 0.20f, 0.22f, 0.85f);
            mb.cyl(-0.32f, 1.72f, 0, 0.08f, 0.02f, 0.32f, 5, 0.90f, 0.76f, 0.30f, 0.85f);
            mb.cyl( 0.32f, 1.72f, 0, 0.08f, 0.02f, 0.32f, 5, 0.90f, 0.76f, 0.30f, 0.85f);
            mb.box(-0.48f, 0.88f, 0.26f, 0.14f, 0.74f, 0.54f, 0.26f, 0.32f, 0.46f, 0.75f);
            mb.box(-0.56f, 0.88f, 0.26f, 0.06f, 0.38f, 0.28f, 0.96f, 0.78f, 0.24f, 0.95f);
            mb.cyl(0.48f, 1.15f, 0.22f, 0.05f, 0.05f, 1.75f, 5, 0.52f, 0.34f, 0.18f, 0.75f);
            mb.cyl(0.48f, 2.15f, 0.22f, 0.12f, 0.01f, 0.44f, 5, 0.88f, 0.92f, 0.98f, 0.95f);
            break;
        }
        case 13: { // Blooming Meadow Wildflower & Grass Clump
            PropRng rng(27u);
            for (int i = 0; i < 14; ++i) {
                const float a = i * 2.4f, rad = rng.next() * 0.72f;
                mb.leaf(std::cos(a) * rad, -0.02f, std::sin(a) * rad, a,
                        0.12f + rng.next() * 0.16f, 0.16f + rng.next() * 0.18f, 0.05f,
                        0.18f + rng.next() * 0.22f, 0.52f + rng.next() * 0.26f, 0.08f + rng.next() * 0.08f);
            }
            for (int j = 0; j < 5; ++j) {
                const float a = j * 2.4f, rad = 0.12f + rng.next() * 0.48f;
                const float fx = std::cos(a) * rad, fz = std::sin(a) * rad;
                const float fy = 0.22f + rng.next() * 0.18f;
                mb.cyl(fx, fy * 0.5f, fz, 0.022f, 0.016f, fy, 4, 0.30f, 0.62f, 0.12f);
                mb.sphere(fx, fy + 0.02f, fz, 0.075f, 0.055f, 0.075f, 5,
                          1.0f, (j % 2 == 0) ? 0.90f : 0.48f, (j % 2 == 0) ? 0.68f : 0.18f);
            }
            break;
        }
        case 14: { // Carved Stone Torch Brazier with 3D Flame
            mb.cyl(0, 0.13f, 0, 0.57f, 0.51f, 0.26f, 8, 0.36f, 0.32f, 0.35f);
            mb.cyl(0, 0.60f, 0, 0.32f, 0.19f, 0.76f, 8, 0.34f, 0.28f, 0.32f);
            mb.cyl(0, 1.06f, 0, 0.25f, 0.60f, 0.37f, 8, 0.74f, 0.42f, 0.14f);
            mb.cyl(0, 1.28f, 0, 0.62f, 0.59f, 0.13f, 8, 0.16f, 0.14f, 0.20f);
            mb.cyl(0, 1.38f, 0, 0.58f, 0.60f, 0.07f, 8, 1.00f, 0.64f, 0.12f);
            mb.cyl(0, 1.77f, 0, 0.32f, 0.01f, 0.85f, 6, 1.00f, 0.52f, 0.08f, 1.0f);
            mb.cyl(0, 1.65f, 0, 0.20f, 0.01f, 0.55f, 6, 1.00f, 0.88f, 0.28f, 1.0f);
            break;
        }
        case 15: { // Carved Dungeon Rune Pillar
            mb.box(0, 0.22f, 0, 1.38f, 0.44f, 1.38f, 0.58f, 0.60f, 0.68f, 0.50f);
            mb.cyl(0, 1.65f, 0, 0.48f, 0.44f, 2.55f, 8, 0.72f, 0.75f, 0.82f, 0.62f);
            mb.cyl(0, 1.75f, 0, 0.52f, 0.52f, 0.22f, 8, 0.38f, 0.82f, 1.00f, 0.95f);
            mb.box(0, 3.04f, 0, 1.34f, 0.34f, 1.34f, 0.78f, 0.80f, 0.86f, 0.82f);
            break;
        }
        default:
            mb.box(0, 0, 0, 1, 1, 1, 1, 1, 1, 0.85f);
            break;
    }
}

} // namespace lt
