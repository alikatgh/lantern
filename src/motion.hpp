// motion.hpp — Lantern 1.3+ Deterministic Nintendo-Style Procedural Motion Core:
//   - Distance-Driven Continuous 6-Knot Asymmetric Gait Solver (Zero Foot-Sliding, Zero Limping)
//   - Exact Contact -> Down -> Mid-Stance -> Push-Off -> High-Tuck Passing -> Reach Pose Curves
//   - Closed-Form Boot Outsole Grounding + Double-Frequency Spring Bounce
//   - Pelvis vs Torso Counter-Rotation S-Twist + Horizon-Stabilized Gaze
//   - 2nd-Order Spring-Damper Dynamics (Pelvis, Torso Turn-Banking, Head, 2-Stage Coupled Cloth, Weapon)
//   - Stop-Skid Braking Crouch, In-Place Pivot Shuffle, Uphill/Downhill Slope Posture & Living Idle Stance
//   - Quintic Inertialization Blending & Combat Hitstop/Recoil
// Header-only C++20 shared identically across Web WASM, macOS, iOS, and Android.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace lt {

constexpr int MAX_ACTORS = 128;
constexpr int ACTOR_POSE_FLOATS = 40;

enum ActorArchetype : int {
    ARCH_BIPED     = 0,
    ARCH_GUARDIAN  = 1,
    ARCH_QUADRUPED = 2,
    ARCH_SPIRIT    = 3,
    ARCH_CUSTOM    = 4,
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

inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float smoothstepf(float e0, float e1, float x) {
    const float t = clampf((x - e0) / std::max(1e-5f, e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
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

    void impulse(float dv) { yd += dv; }

    float step(float dt, float x) {
        if (!init) { reset(x); return y; }
        dt = clampf(dt, 1e-4f, 0.05f);
        constexpr float kPi = 3.14159265358979323846f;
        const float k1 = z / (kPi * f);
        const float k2 = 1.0f / ((2.0f * kPi * f) * (2.0f * kPi * f));
        const float k3 = r * z / (2.0f * kPi * f);
        const float xd = (x - xp) / dt;
        xp = x;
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
        const float u3 = u * u * u;
        const float w = u3 * (1.0f + 3.0f * (1.0f - u) + 6.0f * (1.0f - u) * (1.0f - u));
        return (x0 + v0 * t * 0.35f) * w;
    }
};

struct FootIKResult {
    float hipPitch   = 0.0f;
    float hipRoll    = 0.0f;
    float kneeBend   = 0.12f;
    float anklePitch = 0.0f;
    bool  planted    = true;
};

// Retained general 2-bone analytical IK helper for custom rigs / slope probes
inline FootIKResult solve2BoneLegIK(float localX, float localY, float localZ,
                                     float hipX, float hipY,
                                     float L1, float L2) {
    FootIKResult out{};
    const float dx = localX - hipX;
    const float dy = localY - hipY;
    const float dz = localZ;

    out.hipRoll = clampf(std::atan2(dx, std::max(0.18f, -dy)), -0.34f, 0.34f);

    const float maxReach = (L1 + L2) * 0.992f;
    const float minReach = std::fabs(L1 - L2) + 0.05f;
    float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    dist = clampf(dist, minReach, maxReach);

    float cosKnee = (L1 * L1 + L2 * L2 - dist * dist) / (2.0f * L1 * L2);
    cosKnee = clampf(cosKnee, -1.0f, 1.0f);
    const float kneeInterior = std::acos(cosKnee);
    out.kneeBend = clampf(3.14159265f - kneeInterior, 0.05f, 2.08f);

    float cosAlpha = (L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist);
    cosAlpha = clampf(cosAlpha, -1.0f, 1.0f);
    const float alpha = std::acos(cosAlpha);

    const float targetFwd = std::atan2(dz, std::max(0.05f, -dy));
    out.hipPitch = clampf(-(targetFwd + alpha), -1.35f, 1.15f);
    out.anklePitch = clampf(-(out.hipPitch + out.kneeBend), -0.85f, 0.85f);
    return out;
}

// Nintendo 6-Knot Asymmetric Gait Curve (Contact -> Down -> Mid-Stance -> Push-Off -> High-Tuck Passing -> Reach)
// Convention matching m4TRS in char-rig.js & engine.cpp:
//   hipPitch < 0 swings thigh FORWARD (+Z); hipPitch > 0 drives thigh BACKWARD (-Z)
//   kneeBend > 0 folds shin BACKWARD (-Z, lifting heel crisp behind during Passing!)
inline FootIKResult evalNintendoLeg(float u, float runBlend) {
    u = u - std::floor(u); // wrap to [0, 1)
    constexpr int kN = 6;
    static constexpr float kT[kN] = {0.00f, 0.15f, 0.34f, 0.52f, 0.72f, 0.89f};
    // Walk knots (casual upright stroll)
    static constexpr float kHipWalk[kN]   = {-0.46f, -0.22f,  0.14f,  0.48f, -0.04f, -0.52f};
    static constexpr float kKneeWalk[kN]  = { 0.11f,  0.24f,  0.10f,  0.16f,  0.76f,  0.28f};
    // Heroic Sprint knots (Link ALBW / Link's Awakening / Wind Waker energetic stride + crisp high knee tuck)
    static constexpr float kHipRun[kN]    = {-0.72f, -0.34f,  0.20f,  0.76f, -0.14f, -0.82f};
    static constexpr float kKneeRun[kN]   = { 0.15f,  0.38f,  0.14f,  0.24f,  1.42f,  0.46f};
    static constexpr float kAnkle[kN]     = {-0.22f,  0.00f,  0.08f,  0.30f,  0.10f, -0.14f};

    int i0 = kN - 1;
    for (int i = 0; i < kN - 1; ++i) {
        if (u >= kT[i] && u < kT[i + 1]) { i0 = i; break; }
    }
    const int i1 = (i0 + 1) % kN;
    const float t0 = kT[i0];
    const float t1 = (i1 == 0) ? 1.0f : kT[i1];
    const float frac = clampf((u - t0) / std::max(1e-4f, t1 - t0), 0.0f, 1.0f);
    // C1 cosine interpolation: silky transitions, zero robotic snaps, zero overshoot
    const float s = 0.5f - 0.5f * std::cos(frac * 3.14159265f);

    const float hip0 = lerpf(kHipWalk[i0], kHipRun[i0], runBlend);
    const float hip1 = lerpf(kHipWalk[i1], kHipRun[i1], runBlend);
    const float kn0  = lerpf(kKneeWalk[i0], kKneeRun[i0], runBlend);
    const float kn1  = lerpf(kKneeWalk[i1], kKneeRun[i1], runBlend);

    FootIKResult r{};
    r.hipPitch   = lerpf(hip0, hip1, s);
    r.hipRoll    = 0.0f;
    r.kneeBend   = clampf(lerpf(kn0, kn1, s), 0.06f, 1.95f);
    r.anklePitch = lerpf(kAnkle[i0], kAnkle[i1], s);
    r.planted    = (u < 0.52f);
    return r;
}

// Exact lowest outsole height (in hero-local units before scale) for hero.thigh (0.295) + hero.shin (0.370)
inline float heroSoleY(float hipPitch, float kneeBend) {
    const float ankle = hipPitch + kneeBend;
    return 0.665f - 0.295f * std::cos(hipPitch) - 0.370f * std::cos(ankle)
           - 0.064f * std::sin(ankle) - 0.149f * std::fabs(std::sin(ankle));
}

struct ActorPose {
    // Packed into GPU_ACTOR_POSE (40 floats):
    // [0]  kind
    // [1]  x, [2] y, [3] z, [4] yaw
    // [5]  scale
    // [6]  pelvisDrop, [7] pelvisBounce, [8] squashY
    // [9]  torsoPitch (sprint + accel + slope lean), [10] torsoYaw (counter-twist), [11] torsoRoll (turn bank)
    // [12] headYaw, [13] headPitch, [14] eyeYaw
    // [15] clothPitch, [16] clothYaw, [17] clothRoll
    // [18] hairPitch, [19] hairYaw
    // [20] lHipPitch, [21] lHipRoll, [22] lKneeBend, [23] lFootPlant
    // [24] rHipPitch, [25] rHipRoll, [26] rKneeBend, [27] rFootPlant
    // [28] swingProg, [29] dashProg, [30] speed
    // [31] equipment, [32] flash, [33] recoil
    // [34] pelvisShiftX (lateral weight shift), [35] pelvisYaw (counter-rotating hip twist)
    // [36] lAnklePitch (heel-strike / toe-off), [37] rAnklePitch
    // [38] capeTipPitch (2nd-stage cloth wave), [39] capeTipYaw
    std::array<float, ACTOR_POSE_FLOATS> f{};
};

struct ActorState {
    bool active = false;
    int archetype = ARCH_BIPED;
    float scale = 1.12f;

    bool hasPrev = false;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float vx = 0.0f, vy = 0.0f, vz = 0.0f;
    float yaw = 0.0f, angVel = 0.0f;
    float pivotYaw = 0.0f;
    float speed = 0.0f;
    float prevSpeed = 0.0f;
    float moveBlend = 0.0f;
    float swingProg = 0.0f;
    float dashProg = 0.0f;
    int   stateCode = 0;

    // Nintendo Distance-Driven Continuous Gait State
    float gaitPhase = 0.0f;   // radians; 0 = Left heel-strike, pi = Right heel-strike
    int   lastHalfCycle = 0;
    float brakeTimer = 0.0f;  // crisp stop-skid crouch settle
    float pivotTimer = 0.0f;  // in-place idle turn foot shuffle
    int   pivotFoot = 0;

    float groundY = 0.0f;
    float groundNx = 0.0f;
    float groundNz = 0.0f;
    bool  hasGround = false;
    bool  wasAirborne = false;

    float lookX = 0.0f, lookY = 1.4f, lookZ = 4.0f;
    float lookWeight = 0.0f;

    float hitstopTimer = 0.0f;
    float timeAcc = 0.0f;

    // 2nd-Order Springs
    Spring3D torsoSpring;     // (pitch lean, yaw counter-twist, roll turn-bank)
    Spring3D headSpring;      // (yaw, pitch, eyeYaw)
    Spring3D clothSpring;     // 1st-stage upper cape/scarf
    Spring3D capeTipSpring;   // 2nd-stage trailing scarf/hair chain
    Spring1D pelvisSpring;    // vertical suspension, brake crouch & landing squash
    Spring1D pelvisLatSpring; // subtle lateral weight shift over supporting foot
    Spring1D pelvisYawSpring; // athletic hip twist with leading leg
    Spring1D weaponSpring;    // slash overshoot & impact recoil

    // Inertialization offsets
    InertialScalar inertPitch;
    InertialScalar inertTwist;
    InertialScalar inertRoll;

    std::array<std::array<float, 3>, BONE_COUNT> bones{};
    ActorPose pose{};

    void reset(int arch, float sc) {
        *this = ActorState{};
        active = true;
        archetype = arch;
        scale = clampf(sc, 0.25f, 4.0f);
        torsoSpring.config(5.4f, 0.72f, 0.50f);
        headSpring.config(6.6f, 0.80f, 0.65f);
        clothSpring.config(3.5f, 0.46f, 0.85f);
        capeTipSpring.config(2.4f, 0.36f, 1.15f);
        pelvisSpring.config(8.2f, 0.62f, 0.35f);
        pelvisLatSpring.config(6.0f, 0.78f, 0.40f);
        pelvisYawSpring.config(7.2f, 0.74f, 0.45f);
        weaponSpring.config(9.0f, 0.48f, 1.15f);
        torsoSpring.reset(0, 0, 0);
        headSpring.reset(0, 0, 0);
        clothSpring.reset(0, 0, 0);
        capeTipSpring.reset(0, 0, 0);
        pelvisSpring.reset(0);
        pelvisLatSpring.reset(0);
        pelvisYawSpring.reset(0);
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
                return i + 1;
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
            case SPRING_CLOTH:
                a->clothSpring.config(freq, damp, resp);
                a->capeTipSpring.config(std::max(1.2f, freq * 0.72f), std::max(0.22f, damp * 0.78f), resp * 1.22f);
                break;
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
        const float localFwd   =  ix * sy + iz * cy;
        const float localRight =  ix * cy - iz * sy;
        a->torsoSpring.impulse(-localFwd * 2.4f, localRight * 1.8f, -localRight * 2.2f);
        a->pelvisSpring.impulse(iy * 2.0f - std::fabs(localFwd) * 0.7f);
        a->pelvisLatSpring.impulse(localRight * 0.25f);
        a->clothSpring.impulse(-localRight * 3.6f, iy * 1.4f, -localFwd * 4.0f);
        a->capeTipSpring.impulse(-localRight * 5.0f, iy * 1.8f, -localFwd * 5.4f);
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

        if (a->hitstopTimer > 0.0f) {
            a->hitstopTimer = std::max(0.0f, a->hitstopTimer - dt);
            a->weaponSpring.step(dt, 0.0f);
            events |= EVENT_IN_HITSTOP;
            dt *= 0.12f;
        }
        a->timeAcc += dt;

        // 1. World kinematics & true horizontal displacement (for zero-slip distance-driven gait)
        float ax = 0.0f, az = 0.0f;
        float horizDist = 0.0f;
        if (!a->hasPrev) {
            a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->pivotYaw = yaw;
            a->vx = a->vy = a->vz = 0.0f;
            a->angVel = 0.0f;
            a->hasPrev = true;
        } else {
            const float dxW = x - a->x;
            const float dyW = y - a->y;
            const float dzW = z - a->z;
            if (std::fabs(dxW) + std::fabs(dzW) > 3.5f) {
                // Zone warp / teleport: cleanly reset kinematics without velocity spike
                a->x = x; a->y = y; a->z = z; a->yaw = yaw; a->pivotYaw = yaw;
                a->vx = a->vy = a->vz = 0.0f;
                a->angVel = 0.0f;
                a->moveBlend = 0.0f;
                a->brakeTimer = 0.0f;
            } else {
                horizDist = std::hypot(dxW, dzW);
                const float nvx = dxW / dt;
                const float nvy = dyW / dt;
                const float nvz = dzW / dt;
                ax = clampf((nvx - a->vx) / dt, -28.0f, 28.0f);
                az = clampf((nvz - a->vz) / dt, -28.0f, 28.0f);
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
            a->pelvisSpring.impulse(-3.2f);
            a->torsoSpring.impulse(1.6f, 0.0f, 0.0f);
            a->clothSpring.impulse(0.0f, -2.4f, -1.5f);
            a->capeTipSpring.impulse(0.0f, -3.2f, -2.2f);
        }
        a->wasAirborne = airborne;

        const float worldSpd = std::hypot(a->vx, a->vz);
        const float effSpeed = std::max(clampf(speed, 0.0f, 1.5f), clampf(worldSpd / 5.4f, 0.0f, 1.4f));

        // Nintendo Stop-Skid / Braking Settle when halting from a run
        if (a->prevSpeed > 0.48f && effSpeed < 0.16f && !airborne && dashProg <= 0.01f) {
            a->brakeTimer = 0.22f;
            a->pelvisSpring.impulse(-1.25f);
            a->torsoSpring.impulse(-0.95f, 0.0f, 0.0f);
            a->clothSpring.impulse(0.0f, 0.9f, 2.8f); // scarf & cape whip forward on sudden stop!
            a->capeTipSpring.impulse(0.0f, 1.3f, 4.0f);
        }
        if (a->brakeTimer > 0.0f) {
            a->brakeTimer = std::max(0.0f, a->brakeTimer - dt);
        }
        a->prevSpeed = effSpeed;
        a->speed = effSpeed;
        a->swingProg = clampf(swingProg, 0.0f, 1.0f);
        a->dashProg  = clampf(dashProg, 0.0f, 1.0f);

        // Smooth blend weight between Idle (0) and Moving (1)
        const float tgtMove = smoothstepf(0.04f, 0.24f, effSpeed);
        const float blendRate = (tgtMove > a->moveBlend) ? 16.0f : 11.0f;
        a->moveBlend += (tgtMove - a->moveBlend) * clampf(dt * blendRate, 0.0f, 1.0f);
        const float runBlend = smoothstepf(0.28f, 0.88f, effSpeed);

        // 2. State classification & Inertialization triggers
        const int nextState = (a->dashProg > 0.01f) ? 3
                            : (a->swingProg > 0.01f) ? 2
                            : (effSpeed > 0.12f) ? 1 : 0;
        if (nextState != a->stateCode) {
            a->inertPitch.trigger(a->torsoSpring.x.y * 0.22f, a->torsoSpring.x.yd * 0.14f, 0.15f);
            a->inertTwist.trigger(a->torsoSpring.y.y * 0.22f, a->torsoSpring.y.yd * 0.14f, 0.14f);
            a->inertRoll.trigger(a->torsoSpring.z.y * 0.22f, a->torsoSpring.z.yd * 0.14f, 0.15f);
            if (nextState == 3) {
                a->pelvisSpring.impulse(-2.0f);
                a->clothSpring.impulse(0.0f, 1.2f, -4.5f);
                a->capeTipSpring.impulse(0.0f, 2.0f, -6.2f);
            }
            a->stateCode = nextState;
        }

        const float sy = std::sin(yaw), cy = std::cos(yaw);
        const float localVx = a->vx * cy - a->vz * sy;
        const float localVz = a->vx * sy + a->vz * cy;
        const float localAx = ax * cy - az * sy;
        const float localAz = ax * sy + az * cy;
        const float slopeFwd  = a->groundNx * sy + a->groundNz * cy;
        const float slopeSide = a->groundNx * cy - a->groundNz * sy;

        // 3. Nintendo Distance-Driven Continuous Gait Cycle (Zero Foot-Sliding!)
        const float sc = a->scale;
        const float hipHalfW = 0.145f * sc;
        const float L1 = 0.295f * sc;
        const float L2 = 0.370f * sc;
        const float hipY = 0.665f * sc;
        const bool rolling = (a->dashProg > 0.01f) && ((flags & 1) == 0);
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kTwoPi = 6.28318530717958647692f;

        if (!rolling && !airborne && a->archetype != ARCH_SPIRIT) {
            // Calibrated to hero leg geometry: full L+R cycle = 1.12*sc (walk) .. 1.72*sc (heroic sprint)
            const float strideCycleLen = lerpf(1.12f, 1.72f, runBlend) * sc * (1.0f - clampf(slopeFwd * 0.18f, -0.12f, 0.16f));
            // Drive phase from true world distance traveled; tiny fallback if speed>0 on first step
            const float travel = (horizDist > 1e-4f) ? horizDist : (effSpeed > 0.2f ? effSpeed * 4.0f * dt : 0.0f);
            if (effSpeed > 0.05f && travel > 0.0f) {
                a->gaitPhase += (travel / std::max(0.4f, strideCycleLen)) * kTwoPi;
                a->pivotYaw = yaw;
                const int halfIdx = (int)std::floor(a->gaitPhase / kPi);
                if (halfIdx != a->lastHalfCycle) {
                    a->lastHalfCycle = halfIdx;
                    events |= ((halfIdx & 1) == 0) ? EVENT_LEFT_STEP : EVENT_RIGHT_STEP;
                }
            } else {
                // Idle in-place turn pivot shuffle (Nintendo ALBW / BotW foot adjustment on >32 deg turn)
                const float pivotDiff = std::fabs(wrapAngle(yaw - a->pivotYaw));
                if (pivotDiff > 0.56f && a->pivotTimer <= 0.0f) {
                    a->pivotTimer = 0.18f;
                    a->pivotFoot = 1 - a->pivotFoot;
                    a->pivotYaw = yaw;
                }
                if (a->pivotTimer > 0.0f) {
                    a->pivotTimer = std::max(0.0f, a->pivotTimer - dt);
                    if (a->pivotTimer <= 0.0f) {
                        events |= (a->pivotFoot == 0) ? EVENT_LEFT_STEP : EVENT_RIGHT_STEP;
                    }
                }
            }
        }

        // Evaluate Nintendo 6-knot asymmetric poses for both legs (180 deg out of phase)
        const float uL = a->gaitPhase / kTwoPi;
        const float uR = uL + 0.5f;
        FootIKResult gaitL = evalNintendoLeg(uL, runBlend);
        FootIKResult gaitR = evalNintendoLeg(uR, runBlend);

        // Link's balanced heroic ready stance at idle (slight staggered feet + subtle breathing)
        const float idleBreath = std::sin(a->timeAcc * 2.4f);
        float idleLHip = -0.075f, idleLKnee = 0.12f + idleBreath * 0.012f;
        float idleRHip =  0.085f, idleRKnee = 0.13f + idleBreath * 0.012f;
        if (a->brakeTimer > 0.0f) {
            const float bw = std::sin((a->brakeTimer / 0.22f) * kPi);
            idleLHip  -= 0.22f * bw;
            idleLKnee += 0.28f * bw;
            idleRHip  += 0.18f * bw;
            idleRKnee += 0.24f * bw;
        }
        if (a->pivotTimer > 0.0f) {
            const float pw = std::sin((a->pivotTimer / 0.18f) * kPi);
            if (a->pivotFoot == 0) { idleLHip -= 0.18f * pw; idleLKnee += 0.46f * pw; }
            else                   { idleRHip -= 0.18f * pw; idleRKnee += 0.46f * pw; }
        }

        // Smooth blend Idle <-> Nintendo Gait (or tuck during airborne/dash)
        FootIKResult ikL{}, ikR{};
        if (airborne && !rolling) {
            ikL.hipPitch = -0.34f; ikL.kneeBend = 0.62f; ikL.anklePitch = 0.20f; ikL.planted = false;
            ikR.hipPitch =  0.22f; ikR.kneeBend = 0.48f; ikR.anklePitch = 0.22f; ikR.planted = false;
        } else {
            const float mb = a->moveBlend;
            ikL.hipPitch   = lerpf(idleLHip,  gaitL.hipPitch, mb);
            ikL.kneeBend   = clampf(lerpf(idleLKnee, gaitL.kneeBend, mb), 0.06f, 1.95f);
            ikL.anklePitch = lerpf(0.0f, gaitL.anklePitch, mb);
            ikL.planted    = (mb < 0.2f) ? true : gaitL.planted;

            ikR.hipPitch   = lerpf(idleRHip,  gaitR.hipPitch, mb);
            ikR.kneeBend   = clampf(lerpf(idleRKnee, gaitR.kneeBend, mb), 0.06f, 1.95f);
            ikR.anklePitch = lerpf(0.0f, gaitR.anklePitch, mb);
            ikR.planted    = (mb < 0.2f) ? true : gaitR.planted;
        }
        // Subtle natural hip alignment — ZERO penguin waddle!
        ikL.hipRoll = -0.022f;
        ikR.hipRoll =  0.022f;

        // 4. Exact Grounded Sole Compensation + Nintendo Double-Frequency Vertical Bounce
        // Compute lowest boot outsole in hero space so planted foot kisses ground with 0 floating/sinking
        const float minSole = std::min(heroSoleY(ikL.hipPitch, ikL.kneeBend),
                                       heroSoleY(ikR.hipPitch, ikR.kneeBend));
        const float restSole = heroSoleY(idleLHip, idleLKnee);
        const float stanceDrop = rolling ? 0.0f : std::max(0.0f, (minSole - restSole)) * sc;
        const float brakeDrop = (a->brakeTimer > 0.0f) ? std::sin((a->brakeTimer / 0.22f) * kPi) * 0.055f * sc : 0.0f;
        const float pelvisDyn = a->pelvisSpring.step(dt, clampf(stanceDrop + brakeDrop, -0.04f * sc, 0.16f * sc));

        // Crisp Nintendo double-frequency spring bounce:
        //   Lowest at Down (u=0.14 / 0.64, phase=0.88 / 4.02), highest at Push-off/Passing!
        const float runBounce = (0.5f - 0.5f * std::cos(2.0f * (a->gaitPhase - 0.88f)))
                              * lerpf(0.018f, 0.052f, runBlend) * a->moveBlend * sc;
        const float pelvisBounce = runBounce + idleBreath * 0.008f * (1.0f - a->moveBlend) * sc;

        // Subtle pelvis lateral weight shift + athletic hip yaw twist (NO sideways leg-tilt roll!)
        const float strideFwdDiff = (-ikL.hipPitch) - (-ikR.hipPitch); // >0 when Left leg leads forward
        const float tgtShiftX = clampf(-strideFwdDiff * 0.020f * a->moveBlend * sc
                                       + std::sin(a->timeAcc * 0.9f) * 0.008f * (1.0f - a->moveBlend) * sc,
                                       -0.04f * sc, 0.04f * sc);
        const float tgtPelvisYaw = clampf(strideFwdDiff * 0.11f * a->moveBlend, -0.18f, 0.18f);
        const float pelvisShiftX = a->pelvisLatSpring.step(dt, tgtShiftX);
        const float pelvisYaw    = a->pelvisYawSpring.step(dt, tgtPelvisYaw);

        // 5. Nintendo Torso Lean, S-Curve Counter-Rotation & Smooth Turn Banking
        // Heroic Link forward sprint lean (0.06 at idle/walk -> 0.24 at full sprint + accel + uphill slope)
        const float sprintLean = lerpf(0.07f, 0.23f, runBlend) * a->moveBlend;
        const float targetPitch = clampf(
            sprintLean + localAz * 0.014f + clampf(slopeFwd * 0.24f, -0.14f, 0.18f),
            -0.22f, 0.36f);
        // Upper torso counter-rotates OPPOSITE the pelvis so opposite shoulder drives forward!
        const float targetTwist = clampf(-strideFwdDiff * 0.18f * a->moveBlend, -0.28f, 0.28f);
        // Smooth Nintendo turn banking INTO turns (Wind Waker / Mario Odyssey carving arc!)
        const float targetRoll = clampf(
            -a->angVel * std::min(1.2f, effSpeed) * 0.078f - localAx * 0.010f - slopeSide * 0.08f,
            -0.30f, 0.30f);
        a->torsoSpring.step(dt, targetPitch, targetTwist, targetRoll);

        const float torsoPitch = a->torsoSpring.x.y + a->inertPitch.step(dt);
        const float torsoYaw   = a->torsoSpring.y.y + a->inertTwist.step(dt);
        const float torsoRoll  = a->torsoSpring.z.y + a->inertRoll.step(dt);

        // 6. Gaze / Look-At Layer (eyes lead head, head leads chest, stabilizes horizon)
        float tgtHeadYaw = 0.0f, tgtHeadPitch = 0.0f, tgtEyeYaw = 0.0f;
        if (a->lookWeight > 0.001f) {
            const float dx = a->lookX - x;
            const float dy = a->lookY - (y + 1.35f * sc);
            const float dz = a->lookZ - z;
            const float horiz = std::max(0.05f, std::hypot(dx, dz));
            const float relYaw = wrapAngle(std::atan2(dx, dz) - yaw);
            const float relPitch = clampf(-std::atan2(dy, horiz), -0.45f, 0.45f);
            const float frontMask = clampf(1.0f - std::max(0.0f, std::fabs(relYaw) - 1.65f) / 1.2f, 0.0f, 1.0f);
            const float w = a->lookWeight * frontMask;
            tgtHeadYaw   = clampf(relYaw * 0.62f, -0.92f, 0.92f) * w;
            tgtHeadPitch = relPitch * 0.68f * w;
            tgtEyeYaw    = clampf(relYaw * 0.30f, -0.36f, 0.36f) * w;
        } else {
            const float ambientLook = (effSpeed < 0.12f) ? std::sin(a->timeAcc * 0.65f) * 0.10f : 0.0f;
            tgtHeadYaw = clampf(a->angVel * 0.10f + ambientLook, -0.45f, 0.45f);
            tgtEyeYaw  = clampf(a->angVel * 0.05f + ambientLook * 0.45f, -0.22f, 0.22f);
        }
        a->headSpring.step(dt, tgtHeadYaw, tgtHeadPitch, tgtEyeYaw);

        // 7. 2-Stage Coupled Scarf, Cape & Hair Follow-Through
        const float windX = std::sin(a->timeAcc * 2.1f + x * 0.4f) * 0.14f;
        const float windZ = std::cos(a->timeAcc * 1.7f + z * 0.4f) * 0.10f;
        const float spinFlare = std::min(0.42f, std::fabs(a->angVel) * 0.085f);
        const float tgtClothPitch = clampf(0.06f + localVz * 0.092f + windZ * 0.38f + spinFlare, -0.35f, 0.72f);
        const float tgtClothYaw   = clampf(-a->angVel * 0.11f - localVx * 0.065f + windX * 0.48f, -0.68f, 0.68f);
        const float tgtClothRoll  = clampf(-localVx * 0.05f + a->angVel * 0.065f, -0.45f, 0.45f);
        a->clothSpring.step(dt, tgtClothPitch, tgtClothYaw, tgtClothRoll);

        const float flutter = std::sin(a->timeAcc * 6.4f + a->gaitPhase * 0.5f) * (0.035f + effSpeed * 0.070f);
        a->capeTipSpring.step(dt,
            clampf(a->clothSpring.x.y * 1.12f + flutter, -0.52f, 0.98f),
            clampf(a->clothSpring.y.y * 1.22f - torsoYaw * 0.30f + flutter * 0.75f, -0.90f, 0.90f),
            clampf(a->clothSpring.z.y * 1.15f, -0.70f, 0.70f));

        const float recoil = a->weaponSpring.step(dt, 0.0f);

        // 8. Pack deterministic 40-float pose & compute exact world FK foot/hand bone positions
        auto& pf = a->pose.f;
        pf[1]  = x;
        pf[2]  = y;
        pf[3]  = z;
        pf[4]  = yaw;
        pf[5]  = sc;
        pf[6]  = pelvisDyn;
        pf[7]  = pelvisBounce;
        pf[8]  = clampf(1.0f - (pelvisDyn - stanceDrop) * 0.30f, 0.90f, 1.08f);
        pf[9]  = torsoPitch;
        pf[10] = torsoYaw;
        pf[11] = torsoRoll;
        pf[12] = a->headSpring.x.y;
        pf[13] = a->headSpring.y.y;
        pf[14] = a->headSpring.z.y;
        pf[15] = a->clothSpring.x.y;
        pf[16] = a->clothSpring.y.y;
        pf[17] = a->clothSpring.z.y;
        pf[18] = clampf(-0.12f - a->capeTipSpring.x.y * 0.58f, -0.82f, 0.35f);
        pf[19] = clampf(a->capeTipSpring.y.y * 0.68f - torsoYaw * 0.24f, -0.74f, 0.74f);
        pf[20] = ikL.hipPitch;
        pf[21] = ikL.hipRoll;
        pf[22] = ikL.kneeBend;
        pf[23] = ikL.planted ? 1.0f : 0.0f;
        pf[24] = ikR.hipPitch;
        pf[25] = ikR.hipRoll;
        pf[26] = ikR.kneeBend;
        pf[27] = ikR.planted ? 1.0f : 0.0f;
        pf[28] = a->swingProg;
        pf[29] = a->dashProg;
        pf[30] = effSpeed;
        pf[33] = clampf(recoil, -1.5f, 1.5f);
        pf[34] = pelvisShiftX;
        pf[35] = pelvisYaw;
        pf[36] = ikL.anklePitch;
        pf[37] = ikR.anklePitch;
        pf[38] = a->capeTipSpring.x.y;
        pf[39] = a->capeTipSpring.y.y;

        // Forward kinematics for accurate world-space boot coordinates (for dust puffs & queries)
        auto footWorld = [&](float side, float hp, float kb) -> std::array<float, 3> {
            const float shinAng = hp + kb;
            const float localZ = -L1 * std::sin(hp) - L2 * std::sin(shinAng);
            const float localY = hipY - pelvisDyn + pelvisBounce - L1 * std::cos(hp) - L2 * std::cos(shinAng);
            const float localX = pelvisShiftX + side * hipHalfW;
            return {
                x + cy * localX + sy * localZ,
                std::max(groundY, y + localY),
                z - sy * localX + cy * localZ
            };
        };

        const float solvedHipY = hipY - pelvisDyn + pelvisBounce;
        a->bones[BONE_ROOT]   = {x, y, z};
        a->bones[BONE_PELVIS] = {x + cy * pelvisShiftX, y + solvedHipY, z - sy * pelvisShiftX};
        a->bones[BONE_TORSO]  = {x + cy * pelvisShiftX + sy * torsoPitch * 0.25f, y + (0.95f * sc) - pelvisDyn + pelvisBounce, z - sy * pelvisShiftX + cy * torsoPitch * 0.25f};
        a->bones[BONE_HEAD]   = {x + cy * pelvisShiftX + sy * torsoPitch * 0.38f, y + (1.42f * sc) - pelvisDyn + pelvisBounce, z - sy * pelvisShiftX + cy * torsoPitch * 0.38f};
        a->bones[BONE_FOOT_L] = footWorld(-1.0f, ikL.hipPitch, ikL.kneeBend);
        a->bones[BONE_FOOT_R] = footWorld( 1.0f, ikR.hipPitch, ikR.kneeBend);
        a->bones[BONE_HAND_L] = {x - cy * 0.34f * sc, y + (0.86f * sc) - pelvisDyn + pelvisBounce, z + sy * 0.34f * sc};
        const float swAng = yaw + (a->swingProg > 0.01f ? (-1.1f + a->swingProg * 2.2f) : 0.15f);
        a->bones[BONE_HAND_R] = {x + cy * 0.34f * sc + std::sin(swAng) * 0.28f * sc,
                                 y + (0.86f * sc) - pelvisDyn + pelvisBounce,
                                 z - sy * 0.34f * sc + std::cos(swAng) * 0.28f * sc};
        a->bones[BONE_WEAPON_TIP] = {a->bones[BONE_HAND_R][0] + std::sin(swAng) * 1.15f * sc,
                                     a->bones[BONE_HAND_R][1] + 0.08f * sc,
                                     a->bones[BONE_HAND_R][2] + std::cos(swAng) * 1.15f * sc};
        a->bones[BONE_CAPE_TIP] = {x - sy * (0.48f + a->capeTipSpring.x.y * 0.52f) * sc,
                                   y + (0.62f * sc) - pelvisDyn + pelvisBounce,
                                   z - cy * (0.48f + a->capeTipSpring.x.y * 0.52f) * sc};
        a->bones[BONE_LANTERN] = {x - cy * 0.28f * sc - sy * 0.24f * sc,
                                  y + (0.72f * sc) - pelvisDyn + pelvisBounce,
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
