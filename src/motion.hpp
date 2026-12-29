// motion.hpp — Lantern 1.3 Deterministic Procedural Motion, 2-Bone Leg IK,
// World-Space Foot Locking, 2nd-Order Spring Dynamics, Inertialization,
// Gaze Tracking, and Impact Hitstop/Recoil.
// Header-only C++20 so native (macOS/iOS/Android/Linux) and WASM share the
// exact same 60 Hz deterministic solver with zero external dependencies.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace lt {

constexpr int MAX_ACTORS = 128;
constexpr int ACTOR_POSE_FLOATS = 34;

enum ActorArchetype : int {
    ARCH_BIPED    = 0,
    ARCH_GUARDIAN = 1,
    ARCH_QUADRUPED = 2,
    ARCH_SPIRIT   = 3,
    ARCH_CUSTOM   = 4,
};

enum SpringChannel : int {
    SPRING_TORSO  = 0,
    SPRING_HEAD   = 1,
    SPRING_CLOTH  = 2,
    SPRING_WEAPON = 3,
    SPRING_PELVIS = 4,
};

enum ActorBoneId : int {
    BONE_ROOT       = 0,
    BONE_PELVIS     = 1,
    BONE_TORSO      = 2,
    BONE_HEAD       = 3,
    BONE_FOOT_L     = 4,
    BONE_FOOT_R     = 5,
    BONE_HAND_L     = 6,
    BONE_HAND_R     = 7,
    BONE_WEAPON_TIP = 8,
    BONE_CAPE_TIP   = 9,
    BONE_LANTERN    = 10,
    BONE_COUNT      = 11,
};

enum ActorEventBits : int {
    EVENT_LEFT_STEP  = 1,
    EVENT_RIGHT_STEP = 2,
    EVENT_LANDED     = 4,
    EVENT_IN_HITSTOP = 8,
};

inline float wrapAngle(float a) {
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;
    while (a >  kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// Semi-implicit 2nd-order dynamics (f = natural freq Hz, z = damping ratio,
// r = initial response: 0=sluggish, 1=immediate, >1=overshoot, <0=anticipation).
struct Spring1D {
    float f = 4.5f;
    float z = 0.65f;
    float r = 0.5f;
    float y = 0.0f;
    float yd = 0.0f;
    float xp = 0.0f;
    bool init = false;

    void config(float freq, float damp, float resp) {
        f = clampf(freq, 0.25f, 30.0f);
        z = clampf(damp, 0.05f, 3.0f);
        r = clampf(resp, -3.0f, 4.0f);
    }

    void reset(float v = 0.0f) {
        y = v;
        xp = v;
        yd = 0.0f;
        init = true;
    }

    void impulse(float dv) {
        yd += dv;
    }

    float step(float dt, float x) {
        if (!init) { reset(x); return y; }
        dt = clampf(dt, 1e-4f, 0.05f);
        constexpr float kPi = 3.14159265358979323846f;
        const float k1 = z / (kPi * f);
        const float k2 = 1.0f / ((2.0f * kPi * f) * (2.0f * kPi * f));
        const float k3 = r * z / (2.0f * kPi * f);
        const float xd = (x - xp) / dt;
        xp = x;
        // Clamp k2 for unconditional stability at any frame step.
        const float k2Stable = std::max(k2, std::max(dt * dt * 0.5f + dt * k1 * 0.5f, dt * k1));
        y += dt * yd;
        yd += dt * (x + k3 * xd - y - k1 * yd) / k2Stable;
        if (!std::isfinite(y) || !std::isfinite(yd)) { reset(x); }
        return y;
    }
};

struct Spring3D {
    Spring1D x, y, z;
    void config(float freq, float damp, float resp) {
        x.config(freq, damp, resp);
        y.config(freq, damp, resp);
        z.config(freq, damp, resp);
    }
    void reset(float vx = 0, float vy = 0, float vz = 0) {
        x.reset(vx); y.reset(vy); z.reset(vz);
    }
    void impulse(float dx, float dy, float dz) {
        x.impulse(dx); y.impulse(dy); z.impulse(dz);
    }
    void step(float dt, float tx, float ty, float tz) {
        x.step(dt, tx); y.step(dt, ty); z.step(dt, tz);
    }
};

// Quintic inertialization offset: decays a pose discontinuity smoothly to 0
// with C2 continuity so idle->run->attack->dash transitions never snap.
struct InertialScalar {
    float x0 = 0.0f;
    float v0 = 0.0f;
    float t = 1.0f;
    float dur = 0.16f;

    void trigger(float delta, float vel, float duration = 0.16f) {
        x0 = clampf(delta, -3.14f, 3.14f);
        v0 = clampf(vel, -24.0f, 24.0f);
        dur = clampf(duration, 0.04f, 0.6f);
        t = 0.0f;
    }

    float step(float dt) {
        if (t >= dur) return 0.0f;
        t = std::min(dur, t + dt);
        const float u = 1.0f - (t / dur);
        // Smoothstep-weighted damped linear projection: exact 0 at u=0, C1/C2 smooth.
        const float u3 = u * u * u;
        const float w = u3 * (1.0f + 3.0f * (1.0f - u) + 6.0f * (1.0f - u) * (1.0f - u));
        return (x0 + v0 * t * 0.35f) * w;
    }
};

struct FootIKResult {
    float hipPitch = 0.0f;
    float hipRoll  = 0.0f;
    float kneeBend = 0.065f;
    float anklePitch = 0.0f;
};

// Analytical 2-bone leg IK in actor local space (+Z forward, +Y up, +X right).
// Hip sits at (hipX, hipY, 0). Thigh length L1, shin length L2.
inline FootIKResult solve2BoneLegIK(float localX, float localY, float localZ,
                                     float hipX, float hipY,
                                     float L1, float L2) {
    FootIKResult out{};
    const float dx = localX - hipX;
    const float dy = localY - hipY;
    const float dz = localZ;

    // Slight lateral roll so feet plant naturally on uneven slopes/turns.
    out.hipRoll = clampf(std::atan2(dx, std::max(0.18f, -dy)), -0.32f, 0.32f);

    // Distance in sagittal plane (YZ) with soft upper bound to avoid knee snap.
    const float maxReach = (L1 + L2) * 0.992f;
    const float minReach = std::fabs(L1 - L2) + 0.05f;
    float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    dist = clampf(dist, minReach, maxReach);

    // Law of cosines for knee interior bend (0 = straight, + = natural knee bend backward-shin).
    float cosKnee = (L1 * L1 + L2 * L2 - dist * dist) / (2.0f * L1 * L2);
    cosKnee = clampf(cosKnee, -1.0f, 1.0f);
    const float kneeInterior = std::acos(cosKnee);
    // In char-rig.js, shin rotates around +X: positive angle bends shin backward (+kneeBend).
    out.kneeBend = clampf(3.14159265f - kneeInterior, 0.05f, 2.05f);

    // Hip angle from straight-down (-Y) toward target (+Z forward gives negative RX in char-rig
    // or positive? Let's verify char-rig convention:
    // In char-rig.js m4TRS: rotX(a) maps (0,-1,0) -> (0, -cos(a), -sin(a))!
    // Wait: m4TRS has r12 = -sin(rx), r21 = sin(rx) (when ry=rz=0):
    //   y' = y*cos(rx) - z*sin(rx)
    //   z' = y*sin(rx) + z*cos(rx)
    // So for (0, -L, 0): y' = -L*cos(rx), z' = -L*sin(rx).
    // Thus positive dz (+Z forward) corresponds to NEGATIVE rx!
    // And bending the shin BACKWARD (-Z) corresponds to POSITIVE rx on the knee!
    float cosAlpha = (L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist);
    cosAlpha = clampf(cosAlpha, -1.0f, 1.0f);
    const float alpha = std::acos(cosAlpha);

    // Base target angle from -Y toward +Z: atan2(dz, -dy) > 0 when foot is forward (+Z).
    const float targetFwd = std::atan2(dz, std::max(0.05f, -dy));
    // Knee bends forward (+Z), so thigh swings MORE forward than target by +alpha:
    // forwardAngle = targetFwd + alpha -> RX = -(targetFwd + alpha).
    out.hipPitch = clampf(-(targetFwd + alpha), -1.35f, 1.15f);
    // Keep foot sole parallel to ground: anklePitch cancels hipPitch + kneeBend.
    out.anklePitch = clampf(-(out.hipPitch + out.kneeBend), -0.85f, 0.85f);
    return out;
}

struct FootTrack {
    float wx = 0.0f, wy = 0.0f, wz = 0.0f;       // current foot world pos
    float startX = 0.0f, startY = 0.0f, startZ = 0.0f;
    float goalX = 0.0f, goalY = 0.0f, goalZ = 0.0f;
    float stepProg = 1.0f;                        // 1.0 = planted, [0..1) = stepping
    float stepDur  = 0.20f;
    bool  planted  = true;
    bool  init     = false;
};

struct ActorPose {
    // Packed into GPU_ACTOR_POSE (34 floats):
    // [0]  kind
    // [1]  x, [2] y, [3] z, [4] yaw
    // [5]  scale
    // [6]  pelvisDrop, [7] pelvisBounce, [8] squashY
    // [9]  torsoPitch (accel lean), [10] torsoYaw (twist), [11] torsoRoll (turn bank)
    // [12] headYaw, [13] headPitch, [14] eyeYaw
    // [15] clothPitch, [16] clothYaw, [17] clothRoll
    // [18] hairPitch, [19] hairYaw
    // [20] lHipPitch, [21] lHipRoll, [22] lKneeBend, [23] lFootPlant
    // [24] rHipPitch, [25] rHipRoll, [26] rKneeBend, [27] rFootPlant
    // [28] swingProg, [29] dashProg, [30] speed
    // [31] equipment, [32] flash, [33] recoil
    std::array<float, ACTOR_POSE_FLOATS> f{};
};

struct ActorState {
    bool active = false;
    int archetype = ARCH_BIPED;
    float scale = 1.12f;

    // World kinematics
    bool hasPrev = false;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float vx = 0.0f, vy = 0.0f, vz = 0.0f;
    float yaw = 0.0f, angVel = 0.0f;
    float speed = 0.0f;
    float swingProg = 0.0f;
    float dashProg = 0.0f;
    int   stateCode = 0; // 0=idle, 1=move, 2=attack, 3=dash

    // Ground & terrain normal
    float groundY = 0.0f;
    float groundNx = 0.0f;
    float groundNz = 0.0f;
    bool  hasGround = false;
    bool  wasAirborne = false;

    // Gaze / Look-At target
    float lookX = 0.0f, lookY = 1.4f, lookZ = 4.0f;
    float lookWeight = 0.0f;

    // Hitstop & impact impulse
    float hitstopTimer = 0.0f;
    float timeAcc = 0.0f;

    // 2nd-Order Springs
    Spring3D torsoSpring;   // (pitch lean, yaw twist, roll bank)
    Spring3D headSpring;    // (yaw, pitch, eyeYaw)
    Spring3D clothSpring;   // (local-space velocity lag x, y, z)
    Spring1D pelvisSpring;  // vertical suspension & landing squash
    Spring1D weaponSpring;  // slash overshoot & hit recoil

    // Inertialization offsets
    InertialScalar inertPitch;
    InertialScalar inertTwist;
    InertialScalar inertRoll;

    // Foot locking
    FootTrack footL;
    FootTrack footR;
    int lastFootMoved = 1; // alternate L/R

    // Solved world bones & latest packed pose
    std::array<std::array<float, 3>, BONE_COUNT> bones{};
    ActorPose pose{};

    void reset(int arch, float sc) {
        *this = ActorState{};
        active = true;
        archetype = arch;
        scale = clampf(sc, 0.25f, 4.0f);
        // Tuned natural feel (Zelda ALBW / Overgrowth inspired)
        torsoSpring.config(4.8f, 0.68f, 0.45f);
        headSpring.config(6.2f, 0.78f, 0.65f);
        clothSpring.config(3.2f, 0.42f, 0.85f);
        pelvisSpring.config(7.5f, 0.55f, 0.35f);
        weaponSpring.config(9.0f, 0.48f, 1.15f);
        torsoSpring.reset(0, 0, 0);
        headSpring.reset(0, 0, 0);
        clothSpring.reset(0, 0, 0);
        pelvisSpring.reset(0);
        weaponSpring.reset(0);
    }
};

class MotionWorld {
  public:
    void clear() {
        for (auto& a : actors_) a.active = false;
    }

    int create(int archetype, float scale) {
        for (int i = 0; i < MAX_ACTORS; ++i) {
            if (!actors_[i].active) {
                actors_[i].reset(archetype, scale);
                return i + 1; // 1-based handle
            }
        }
        return -1;
    }

    void destroy(int handle) {
        if (auto* a = get(handle)) a->active = false;
    }

    ActorState* get(int handle) {
        if (handle < 1 || handle > MAX_ACTORS) return nullptr;
        ActorState& a = actors_[handle - 1];
        return a.active ? &a : nullptr;
    }

    void configSpring(int handle, int channel, float freq, float damp, float resp) {
        auto* a = get(handle);
        if (!a) return;
        switch (channel) {
            case SPRING_TORSO:  a->torsoSpring.config(freq, damp, resp); break;
            case SPRING_HEAD:   a->headSpring.config(freq, damp, resp); break;
            case SPRING_CLOTH:  a->clothSpring.config(freq, damp, resp); break;
            case SPRING_WEAPON: a->weaponSpring.config(freq, damp, resp); break;
            case SPRING_PELVIS: a->pelvisSpring.config(freq, damp, resp); break;
            default: break;
        }
    }

    void setGround(int handle, float gy, float nx, float nz) {
        auto* a = get(handle);
        if (!a) return;
        a->groundY = gy;
        a->groundNx = clampf(nx, -0.7f, 0.7f);
        a->groundNz = clampf(nz, -0.7f, 0.7f);
        a->hasGround = true;
    }

    void setLook(int handle, float tx, float ty, float tz, float weight) {
        auto* a = get(handle);
        if (!a) return;
        a->lookX = tx;
        a->lookY = ty;
        a->lookZ = tz;
        a->lookWeight = clampf(weight, 0.0f, 1.0f);
    }

    void addImpulse(int handle, float ix, float iy, float iz, float hitstopSec) {
        auto* a = get(handle);
        if (!a) return;
        const float cy = std::cos(a->yaw), sy = std::sin(a->yaw);
        // Project world impulse into actor local frame (+Z forward, +X right)
        const float localFwd   =  ix * sy + iz * cy;
        const float localRight =  ix * cy - iz * sy;
        a->torsoSpring.impulse(-localFwd * 2.4f, localRight * 1.8f, -localRight * 2.2f);
        a->pelvisSpring.impulse(iy * 2.2f - std::fabs(localFwd) * 0.8f);
        a->clothSpring.impulse(-localRight * 3.8f, iy * 1.4f, -localFwd * 4.2f);
        const float mag = std::hypot(localFwd, localRight);
        const float sign = localFwd < -0.05f ? -1.0f : 1.0f;
        a->weaponSpring.impulse(clampf(sign * std::max(mag, std::fabs(iy)) * 3.8f, -10.0f, 10.0f));
        if (hitstopSec > 0.0f) {
            a->hitstopTimer = std::max(a->hitstopTimer, clampf(hitstopSec, 0.0f, 0.25f));
        }
    }

    int step(int handle, float dt, float x, float y, float z, float yaw,
             float speed, float swingProg, float dashProg, int flags) {
        auto* a = get(handle);
        if (!a) return 0;
        dt = clampf(dt, 1e-4f, 0.05f);
        int events = 0;

        // Hitstop freezes limb progression while allowing tiny vibration recoil.
        if (a->hitstopTimer > 0.0f) {
            a->hitstopTimer = std::max(0.0f, a->hitstopTimer - dt);
            a->weaponSpring.step(dt, 0.0f);
            events |= EVENT_IN_HITSTOP;
            dt *= 0.12f;
        }
        a->timeAcc += dt;

        // 1. World velocity, acceleration & turn rate
        float ax = 0.0f, az = 0.0f;
        if (!a->hasPrev) {
            a->x = x; a->y = y; a->z = z; a->yaw = yaw;
            a->vx = a->vy = a->vz = 0.0f;
            a->angVel = 0.0f;
            a->hasPrev = true;
        } else {
            const float nvx = (x - a->x) / dt;
            const float nvy = (y - a->y) / dt;
            const float nvz = (z - a->z) / dt;
            // Teleport guard (>3.5 units in one frame resets springs/feet cleanly)
            if (std::fabs(x - a->x) + std::fabs(z - a->z) > 3.5f) {
                a->x = x; a->y = y; a->z = z; a->yaw = yaw;
                a->vx = a->vy = a->vz = 0.0f;
                a->angVel = 0.0f;
                a->footL.init = false;
                a->footR.init = false;
            } else {
                ax = clampf((nvx - a->vx) / dt, -28.0f, 28.0f);
                az = clampf((nvz - a->vz) / dt, -28.0f, 28.0f);
                // Mild low-pass on velocity for crisp yet jitter-free IK prediction
                const float alpha = clampf(dt * 18.0f, 0.0f, 1.0f);
                a->vx += (nvx - a->vx) * alpha;
                a->vy += (nvy - a->vy) * alpha;
                a->vz += (nvz - a->vz) * alpha;
                const float dyaw = wrapAngle(yaw - a->yaw);
                const float nang = clampf(dyaw / dt, -14.0f, 14.0f);
                a->angVel += (nang - a->angVel) * alpha;
                a->x = x; a->y = y; a->z = z; a->yaw = yaw;
            }
        }

        const float groundY = a->hasGround ? a->groundY : y;
        const bool airborne = (y - groundY) > 0.14f;
        if (a->wasAirborne && !airborne) {
            events |= EVENT_LANDED;
            a->pelvisSpring.impulse(-3.4f);
            a->torsoSpring.impulse(1.6f, 0.0f, 0.0f);
            a->clothSpring.impulse(0.0f, -2.5f, -1.2f);
        }
        a->wasAirborne = airborne;

        const float worldSpd = std::sqrt(a->vx * a->vx + a->vz * a->vz);
        const float effSpeed = std::max(clampf(speed, 0.0f, 1.5f), clampf(worldSpd / 5.2f, 0.0f, 1.4f));
        a->speed = effSpeed;
        a->swingProg = clampf(swingProg, 0.0f, 1.0f);
        a->dashProg  = clampf(dashProg, 0.0f, 1.0f);

        // 2. State classification & Inertialization triggers
        const int nextState = (a->dashProg > 0.01f) ? 3
                            : (a->swingProg > 0.01f) ? 2
                            : (effSpeed > 0.12f) ? 1 : 0;
        if (nextState != a->stateCode) {
            // Smoothly absorb state transition deltas over 140-180ms
            a->inertPitch.trigger(a->torsoSpring.x.y * 0.25f, a->torsoSpring.x.yd * 0.15f, 0.16f);
            a->inertTwist.trigger(a->torsoSpring.y.y * 0.25f, a->torsoSpring.y.yd * 0.15f, 0.14f);
            a->inertRoll.trigger(a->torsoSpring.z.y * 0.25f, a->torsoSpring.z.yd * 0.15f, 0.16f);
            if (nextState == 3) {
                a->pelvisSpring.impulse(-2.2f);
                a->clothSpring.impulse(0.0f, 1.0f, -4.5f);
            }
            a->stateCode = nextState;
        }

        // Local basis: forward = (sin(yaw), 0, cos(yaw)), right = (cos(yaw), 0, -sin(yaw))
        const float sy = std::sin(yaw), cy = std::cos(yaw);
        const float localVx = a->vx * cy - a->vz * sy;
        const float localVz = a->vx * sy + a->vz * cy;
        const float localAx = ax * cy - az * sy;
        const float localAz = ax * sy + az * cy;

        // 3. World-Space Foot Locking + Predictive Stride + 2-Bone Analytical Leg IK
        const float sc = a->scale;
        const float hipHalfW = 0.145f * sc;
        const float L1 = 0.295f * sc;
        const float L2 = 0.370f * sc;
        const float hipY = 0.665f * sc;
        const bool  rolling = (a->dashProg > 0.01f) && ((flags & 1) == 0);

        auto initFoot = [&](FootTrack& f, float side) {
            f.wx = x + cy * (side * hipHalfW);
            f.wz = z - sy * (side * hipHalfW);
            f.wy = groundY;
            f.startX = f.goalX = f.wx;
            f.startY = f.goalY = f.wy;
            f.startZ = f.goalZ = f.wz;
            f.stepProg = 1.0f;
            f.planted = true;
            f.init = true;
        };
        if (!a->footL.init) initFoot(a->footL, -1.0f);
        if (!a->footR.init) initFoot(a->footR,  1.0f);

        // Ideal rest/predicted foot positions in world space
        const float leadT = clampf(0.11f + effSpeed * 0.045f, 0.08f, 0.17f);
        auto idealFoot = [&](float side, float& ox, float& oy, float& oz) {
            const float stanceW = hipHalfW * (1.0f + 0.14f * std::min(1.0f, effSpeed));
            const float rx = cy * (side * stanceW);
            const float rz = -sy * (side * stanceW);
            ox = x + rx + clampf(a->vx * leadT, -0.42f * sc, 0.42f * sc);
            oz = z + rz + clampf(a->vz * leadT, -0.42f * sc, 0.42f * sc);
            // Approximate local terrain slope around character
            oy = groundY - (ox - x) * a->groundNx - (oz - z) * a->groundNz;
        };

        float idealLx, idealLy, idealLz, idealRx, idealRy, idealRz;
        idealFoot(-1.0f, idealLx, idealLy, idealLz);
        idealFoot( 1.0f, idealRx, idealRy, idealRz);

        const float distL = std::hypot(idealLx - a->footL.wx, idealLz - a->footL.wz);
        const float distR = std::hypot(idealRx - a->footR.wx, idealRz - a->footR.wz);
        const float stepThresh = (effSpeed > 0.15f ? 0.24f : 0.16f) * sc;
        const float stepDur = clampf(0.24f - effSpeed * 0.08f, 0.13f, 0.26f);

        auto startStep = [&](FootTrack& f, float gx, float gy, float gz, int which) {
            f.startX = f.wx; f.startY = f.wy; f.startZ = f.wz;
            f.goalX = gx;    f.goalY = gy;    f.goalZ = gz;
            f.stepProg = 0.0f;
            f.stepDur = stepDur;
            f.planted = false;
            a->lastFootMoved = which;
        };

        if (!rolling && !airborne && a->archetype != ARCH_SPIRIT) {
            // Only lift one foot at a time so at least one boot grips the ground!
            if (a->footL.planted && a->footR.planted) {
                const bool wantL = distL > stepThresh;
                const bool wantR = distR > stepThresh;
                if (wantL && wantR) {
                    if (a->lastFootMoved == 1 || distL > distR * 1.15f)
                        startStep(a->footL, idealLx, idealLy, idealLz, 0);
                    else
                        startStep(a->footR, idealRx, idealRy, idealRz, 1);
                } else if (wantL) {
                    startStep(a->footL, idealLx, idealLy, idealLz, 0);
                } else if (wantR) {
                    startStep(a->footR, idealRx, idealRy, idealRz, 1);
                }
            }
            auto advanceFoot = [&](FootTrack& f, float gx, float gy, float gz, int evtBit) {
                if (!f.planted) {
                    // Continuously refine landing target while foot is in mid-air
                    f.goalX += (gx - f.goalX) * clampf(dt * 12.0f, 0.0f, 1.0f);
                    f.goalY += (gy - f.goalY) * clampf(dt * 12.0f, 0.0f, 1.0f);
                    f.goalZ += (gz - f.goalZ) * clampf(dt * 12.0f, 0.0f, 1.0f);
                    f.stepProg += dt / std::max(0.08f, f.stepDur);
                    if (f.stepProg >= 1.0f) {
                        f.stepProg = 1.0f;
                        f.planted = true;
                        f.wx = f.goalX; f.wy = f.goalY; f.wz = f.goalZ;
                        events |= evtBit;
                        // Subtle physical weight transfer into pelvis on boot contact
                        a->pelvisSpring.impulse(-0.42f * std::min(1.0f, effSpeed));
                    } else {
                        const float u = f.stepProg;
                        const float s = u * u * (3.0f - 2.0f * u);
                        const float lift = std::sin(u * 3.14159265f) * (0.14f + 0.11f * std::min(1.0f, effSpeed)) * sc;
                        f.wx = f.startX + (f.goalX - f.startX) * s;
                        f.wz = f.startZ + (f.goalZ - f.startZ) * s;
                        f.wy = f.startY + (f.goalY - f.startY) * s + lift;
                    }
                } else {
                    // Planted foot stays locked in world space, clamping extreme leash drift
                    const float maxLeash = 0.62f * sc;
                    const float dx = f.wx - x, dz = f.wz - z;
                    const float d = std::hypot(dx, dz);
                    if (d > maxLeash) {
                        const float k = maxLeash / d;
                        f.wx = x + dx * k;
                        f.wz = z + dz * k;
                    }
                    f.wy = groundY - (f.wx - x) * a->groundNx - (f.wz - z) * a->groundNz;
                }
            };
            advanceFoot(a->footL, idealLx, idealLy, idealLz, EVENT_LEFT_STEP);
            advanceFoot(a->footR, idealRx, idealRy, idealRz, EVENT_RIGHT_STEP);
        } else {
            // Rolling / airborne: keep feet tucked beneath root
            a->footL.wx = idealLx; a->footL.wy = y + 0.12f * sc; a->footL.wz = idealLz; a->footL.planted = false;
            a->footR.wx = idealRx; a->footR.wy = y + 0.12f * sc; a->footR.wz = idealRz; a->footR.planted = false;
        }

        // Convert world feet into actor local space and run 2-bone IK
        auto worldToLocal = [&](float wx, float wy, float wz, float& lx, float& ly, float& lz) {
            const float dx = wx - x, dy = wy - y, dz = wz - z;
            lx = dx * cy - dz * sy;
            ly = dy;
            lz = dx * sy + dz * cy;
        };
        float lLx, lLy, lLz, rLx, rLy, rLz;
        worldToLocal(a->footL.wx, a->footL.wy, a->footL.wz, lLx, lLy, lLz);
        worldToLocal(a->footR.wx, a->footR.wy, a->footR.wz, rLx, rLy, rLz);

        // Pelvis lowers naturally when feet are wide apart or on slopes
        const float minFootY = std::min(lLy, rLy);
        const float strideSpan = std::hypot(lLx - rLx, lLz - rLz);
        const float targetPelvisDrop = clampf(
            -minFootY * 0.55f + std::max(0.0f, strideSpan - 0.30f * sc) * 0.16f,
            -0.06f * sc, 0.22f * sc);
        const float pelvisDyn = a->pelvisSpring.step(dt, targetPelvisDrop);

        const float solvedHipY = hipY - pelvisDyn;
        FootIKResult ikL = solve2BoneLegIK(lLx, lLy, lLz, -hipHalfW, solvedHipY, L1, L2);
        FootIKResult ikR = solve2BoneLegIK(rLx, rLy, rLz,  hipHalfW, solvedHipY, L1, L2);

        // 4. Torso Acceleration Lean, Turn-Banking Roll, & Stride Counter-Twist
        const float strideDiffZ = (lLz - rLz) / std::max(0.2f, sc);
        const float targetPitch = clampf(
            0.10f * std::min(1.0f, effSpeed) + localAz * 0.014f + clampf(localVz * 0.012f, -0.05f, 0.14f),
            -0.24f, 0.36f);
        // Lean into turns: turning left (angVel > 0) banks body inward!
        const float targetRoll = clampf(
            -a->angVel * std::min(1.2f, effSpeed) * 0.065f - localAx * 0.011f - strideDiffZ * 0.07f,
            -0.34f, 0.34f);
        // Natural hip-shoulder counter-rotation during gait
        const float targetTwist = clampf(strideDiffZ * 0.24f, -0.28f, 0.28f);
        a->torsoSpring.step(dt, targetPitch, targetTwist, targetRoll);

        const float torsoPitch = a->torsoSpring.x.y + a->inertPitch.step(dt);
        const float torsoYaw   = a->torsoSpring.y.y + a->inertTwist.step(dt);
        const float torsoRoll  = a->torsoSpring.z.y + a->inertRoll.step(dt);

        // 5. Gaze / Look-At Layer (eyes lead head, head leads chest)
        float tgtHeadYaw = 0.0f, tgtHeadPitch = 0.0f, tgtEyeYaw = 0.0f;
        if (a->lookWeight > 0.001f) {
            const float dx = a->lookX - x;
            const float dy = a->lookY - (y + 1.35f * sc);
            const float dz = a->lookZ - z;
            const float horiz = std::max(0.05f, std::hypot(dx, dz));
            const float relYaw = wrapAngle(std::atan2(dx, dz) - yaw);
            const float relPitch = clampf(-std::atan2(dy, horiz), -0.45f, 0.45f);
            // Smoothly fall off when target is directly behind
            const float frontMask = clampf(1.0f - std::max(0.0f, std::fabs(relYaw) - 1.65f) / 1.2f, 0.0f, 1.0f);
            const float w = a->lookWeight * frontMask;
            tgtHeadYaw   = clampf(relYaw * 0.62f, -0.95f, 0.95f) * w;
            tgtHeadPitch = relPitch * 0.72f * w;
            tgtEyeYaw    = clampf(relYaw * 0.28f, -0.35f, 0.35f) * w;
        } else {
            // Subtle natural anticipation into turns even without an explicit look target
            tgtHeadYaw = clampf(a->angVel * 0.08f, -0.45f, 0.45f);
            tgtEyeYaw  = clampf(a->angVel * 0.04f, -0.20f, 0.20f);
        }
        a->headSpring.step(dt, tgtHeadYaw, tgtHeadPitch, tgtEyeYaw);

        // 6. Real World-Velocity Cloth / Scarf / Hair Follow-Through Spring
        const float windX = std::sin(a->timeAcc * 2.1f + x * 0.4f) * 0.14f;
        const float windZ = std::cos(a->timeAcc * 1.7f + z * 0.4f) * 0.10f;
        const float tgtClothPitch = clampf(0.08f + localVz * 0.095f + windZ * 0.4f, -0.35f, 0.72f);
        const float tgtClothYaw   = clampf(-a->angVel * 0.11f - localVx * 0.07f + windX * 0.5f, -0.65f, 0.65f);
        const float tgtClothRoll  = clampf(-localVx * 0.055f + a->angVel * 0.06f, -0.45f, 0.45f);
        a->clothSpring.step(dt, tgtClothPitch, tgtClothYaw, tgtClothRoll);

        const float recoil = a->weaponSpring.step(dt, 0.0f);

        // 7. Pack deterministic 34-float pose & update queryable world bone positions
        auto& pf = a->pose.f;
        pf[1]  = x;
        pf[2]  = y;
        pf[3]  = z;
        pf[4]  = yaw;
        pf[5]  = sc;
        pf[6]  = pelvisDyn;
        pf[7]  = std::sin(a->timeAcc * 2.5f) * 0.009f; // breathing micro-motion
        pf[8]  = clampf(1.0f - pelvisDyn * 0.22f, 0.86f, 1.14f); // squashY
        pf[9]  = torsoPitch;
        pf[10] = torsoYaw;
        pf[11] = torsoRoll;
        pf[12] = a->headSpring.x.y;
        pf[13] = a->headSpring.y.y;
        pf[14] = a->headSpring.z.y;
        pf[15] = a->clothSpring.x.y;
        pf[16] = a->clothSpring.y.y;
        pf[17] = a->clothSpring.z.y;
        pf[18] = clampf(-0.12f - a->clothSpring.x.y * 0.65f, -0.75f, 0.35f);
        pf[19] = clampf(a->clothSpring.y.y * 0.72f - torsoYaw * 0.25f, -0.65f, 0.65f);
        pf[20] = ikL.hipPitch;
        pf[21] = ikL.hipRoll;
        pf[22] = ikL.kneeBend;
        pf[23] = a->footL.planted ? 1.0f : 0.0f;
        pf[24] = ikR.hipPitch;
        pf[25] = ikR.hipRoll;
        pf[26] = ikR.kneeBend;
        pf[27] = a->footR.planted ? 1.0f : 0.0f;
        pf[28] = a->swingProg;
        pf[29] = a->dashProg;
        pf[30] = effSpeed;
        pf[33] = clampf(recoil, -1.5f, 1.5f);

        // Populate queryable world bone positions for Wick hitboxes, dust, & lights
        a->bones[BONE_ROOT]   = {x, y, z};
        a->bones[BONE_PELVIS] = {x, y + solvedHipY, z};
        a->bones[BONE_TORSO]  = {x + sy * torsoPitch * 0.25f, y + (0.95f * sc) - pelvisDyn, z + cy * torsoPitch * 0.25f};
        a->bones[BONE_HEAD]   = {x + sy * torsoPitch * 0.38f, y + (1.42f * sc) - pelvisDyn, z + cy * torsoPitch * 0.38f};
        a->bones[BONE_FOOT_L] = {a->footL.wx, a->footL.wy, a->footL.wz};
        a->bones[BONE_FOOT_R] = {a->footR.wx, a->footR.wy, a->footR.wz};
        a->bones[BONE_HAND_L] = {x - cy * 0.34f * sc, y + (0.86f * sc) - pelvisDyn, z + sy * 0.34f * sc};
        const float swAng = yaw + (a->swingProg > 0.01f ? (-1.1f + a->swingProg * 2.2f) : 0.15f);
        a->bones[BONE_HAND_R] = {x + cy * 0.34f * sc + std::sin(swAng) * 0.28f * sc,
                                 y + (0.86f * sc) - pelvisDyn,
                                 z - sy * 0.34f * sc + std::cos(swAng) * 0.28f * sc};
        a->bones[BONE_WEAPON_TIP] = {a->bones[BONE_HAND_R][0] + std::sin(swAng) * 1.15f * sc,
                                     a->bones[BONE_HAND_R][1] + 0.08f * sc,
                                     a->bones[BONE_HAND_R][2] + std::cos(swAng) * 1.15f * sc};
        a->bones[BONE_CAPE_TIP] = {x - sy * (0.48f + a->clothSpring.x.y * 0.45f) * sc,
                                   y + (0.62f * sc) - pelvisDyn,
                                   z - cy * (0.48f + a->clothSpring.x.y * 0.45f) * sc};
        a->bones[BONE_LANTERN] = {x - cy * 0.28f * sc - sy * 0.24f * sc,
                                  y + (0.72f * sc) - pelvisDyn,
                                  z + sy * 0.28f * sc - cy * 0.24f * sc};
        return events;
    }

    float boneCoord(int handle, int bone, int axis) {
        auto* a = get(handle);
        if (!a || bone < 0 || bone >= BONE_COUNT || axis < 0 || axis > 2) return 0.0f;
        return a->bones[(size_t)bone][(size_t)axis];
    }

  private:
    std::array<ActorState, MAX_ACTORS> actors_{};
};

inline MotionWorld& motionWorld() {
    static MotionWorld mw;
    return mw;
}

}  // namespace lt
