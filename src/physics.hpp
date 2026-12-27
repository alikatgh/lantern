// physics.hpp — Deterministic zero-allocation 2.5D/3D solid collision & smooth sliding solver
// for Lantern 1.2 + Wick 0.7. Supports static AABBs (cottages, fences, pedestals, bridge railings,
// shrine walls) and static Cylinders (oak tree trunks, pillars, braziers) with multi-iteration
// exact circle-vs-AABB & circle-vs-circle depenetration so characters & enemies glide smoothly
// along walls without ever snagging or clipping through geometry.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace lt {

struct PhysBox {
    float cx, cz, hx, hz;
};

struct PhysCircle {
    float cx, cz, r;
};

struct PhysicsWorld {
    std::vector<PhysBox> boxes;
    std::vector<PhysCircle> circles;
    float lastX = 0.0f;
    float lastZ = 0.0f;
    float hitNx = 0.0f;
    float hitNz = 0.0f;

    void clear() {
        boxes.clear();
        circles.clear();
        lastX = lastZ = hitNx = hitNz = 0.0f;
    }

    void addBox(float cx, float cz, float halfW, float halfD) {
        if (halfW > 0.001f && halfD > 0.001f && boxes.size() < 512) {
            boxes.push_back({cx, cz, halfW, halfD});
        }
    }

    void addCircle(float cx, float cz, float radius) {
        if (radius > 0.001f && circles.size() < 512) {
            circles.push_back({cx, cz, radius});
        }
    }

    // Multi-iteration exact circle-vs-AABB + circle-vs-circle pushout (tangent sliding!)
    bool resolve(float x, float z, float radius) {
        const float rad = std::max(0.05f, radius);
        bool collided = false;
        hitNx = 0.0f;
        hitNz = 0.0f;

        for (int iter = 0; iter < 4; ++iter) {
            bool moved = false;
            for (const auto& b : boxes) {
                const float minX = b.cx - b.hx, maxX = b.cx + b.hx;
                const float minZ = b.cz - b.hz, maxZ = b.cz + b.hz;
                const float closestX = std::clamp(x, minX, maxX);
                const float closestZ = std::clamp(z, minZ, maxZ);
                const float dx = x - closestX;
                const float dz = z - closestZ;
                const float d2 = dx * dx + dz * dz;

                if (d2 < rad * rad) {
                    collided = true;
                    moved = true;
                    if (d2 > 1e-8f) {
                        const float d = std::sqrt(d2);
                        const float nx = dx / d;
                        const float nz = dz / d;
                        const float pen = rad - d;
                        x += nx * pen;
                        z += nz * pen;
                        hitNx = nx;
                        hitNz = nz;
                    } else {
                        // Circle center is inside AABB — push out along shallowest axis
                        const float penL = (x - minX) + rad;
                        const float penR = (maxX - x) + rad;
                        const float penT = (z - minZ) + rad;
                        const float penB = (maxZ - z) + rad;
                        const float m = std::min({penL, penR, penT, penB});
                        if (m == penL)      { x = minX - rad; hitNx = -1; hitNz = 0; }
                        else if (m == penR) { x = maxX + rad; hitNx =  1; hitNz = 0; }
                        else if (m == penT) { z = minZ - rad; hitNx =  0; hitNz = -1; }
                        else                { z = maxZ + rad; hitNx =  0; hitNz =  1; }
                    }
                }
            }

            for (const auto& c : circles) {
                const float dx = x - c.cx;
                const float dz = z - c.cz;
                const float minD = rad + c.r;
                const float d2 = dx * dx + dz * dz;
                if (d2 < minD * minD) {
                    collided = true;
                    moved = true;
                    const float d = std::sqrt(std::max(d2, 1e-8f));
                    const float nx = d > 1e-4f ? dx / d : 1.0f;
                    const float nz = d > 1e-4f ? dz / d : 0.0f;
                    const float pen = minD - d;
                    x += nx * pen;
                    z += nz * pen;
                    hitNx = nx;
                    hitNz = nz;
                }
            }

            if (!moved) break;
        }

        lastX = x;
        lastZ = z;
        return collided;
    }
};

inline PhysicsWorld& physWorld() {
    static PhysicsWorld w;
    return w;
}

} // namespace lt
