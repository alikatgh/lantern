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

// Analytical 2-bone leg IK targeting ankle joint (localX, localY, localZ) from hip (hipX, hipY, 0).
// Convention matching m4TRS in char-rig.js, engine.cpp & LanternMetalRenderer.swift:
//   hipPitch < 0 swings thigh FORWARD (+Z); hipPitch > 0 drives thigh BACKWARD (-Z)
//   kneeBend > 0 folds shin BACKWARD (-Z, lifting heel crisp behind!)
//   bootWorldPitch < 0 tilts toe UP (heel-strike); bootWorldPitch > 0 tilts toe DOWN (toe-off)
inline FootIKResult solve2BoneLegIK(float localX, float localY, float localZ,
                                     float hipX, float hipY,
                                     float L1, float L2,
                                     float bootWorldPitch = 0.0f) {
    FootIKResult out{};
    const float dx = localX - hipX;
    const float dy = localY - hipY;
    const float dz = localZ;

    out.hipRoll = clampf(std::atan2(dx, std::max(0.18f, -dy)), -0.34f, 0.34f);

    const float maxReach = (L1 + L2) * 0.992f;
    const float minReach = std::fabs(L1 - L2) + 0.04f;
    float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    dist = clampf(dist, minReach, maxReach);

    float cosKnee = (L1 * L1 + L2 * L2 - dist * dist) / (2.0f * L1 * L2);
    cosKnee = clampf(cosKnee, -1.0f, 1.0f);
    const float kneeInterior = std::acos(cosKnee);
    out.kneeBend = clampf(3.14159265f - kneeInterior, 0.05f, 1.98f);

    float cosAlpha = (L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist);
    cosAlpha = clampf(cosAlpha, -1.0f, 1.0f);
    const float alpha = std::acos(cosAlpha);

    const float targetFwd = std::atan2(dz, std::max(0.05f, -dy));
    out.hipPitch = clampf(-(targetFwd + alpha), -1.35f, 1.15f);
    // Exact local ankle pitch so boot outsole matches bootWorldPitch regardless of shin angle!
    out.anklePitch = clampf(bootWorldPitch - (out.hipPitch + out.kneeBend), -0.95f, 0.85f);
    return out;
}

struct FootTarget {
    float footZ = 0.0f;       // ankle Z relative to hip (unscaled hero units, +Z forward)
    float ankleY = 0.105f;    // ankle Y above floor (sole is 0.105 below ankle when flat)
    float bootPitch = 0.0f;   // desired ground-relative boot pitch (<0 heel-strike, 0 flat, >0 toe-off)
    bool  planted = true;
};

// Ground-Locked Nintendo Foot Trajectory (Zero Foot-Sliding!):
//   - Stance [0, duty): strictly LINEAR backward footZ sweep at exact -v_ground so planted boot
//     stays glued to the exact world pixel from heel-strike -> flat mid-stance -> toe-off!
//   - Swing  [duty, 1): crisp high-knee passing arc with natural heel-to-toe ankle articulation.
inline FootTarget evalGroundLockedFoot(float u, float runBlend, float slopePitch) {
    u = u - std::floor(u); // wrap to [0, 1)
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kAnkleRestY = 0.105f;

    // Walk: double-support (duty = 0.54, both feet overlap briefly on ground).
    // Run:  athletic flight phase (duty = 0.32, crisp springy airborne bound between steps).
    const float duty   = lerpf(0.54f, 0.32f, runBlend);
    const float zFront = lerpf(0.225f, 0.295f, runBlend);
    const float zBack  = lerpf(-0.265f, -0.355f, runBlend);

    FootTarget ft{};
    if (u < duty) {
        const float s = u / std::max(0.05f, duty); // strictly linear 0..1!
        ft.footZ = lerpf(zFront, zBack, s);
        ft.planted = true;

        // Heel-strike -> Flat-foot -> Toe-off roll (keeps sole planted on terrain slope!)
        const float heelRoll = clampf(1.0f - s / 0.18f, 0.0f, 1.0f);
        const float toeOff   = smoothstepf(0.70f, 1.00f, s);
        const float strikePitch = lerpf(-0.18f, -0.26f, runBlend) * heelRoll;
        const float pushPitch   = lerpf( 0.34f,  0.46f, runBlend) * toeOff;
        ft.bootPitch = clampf(slopePitch + strikePitch + pushPitch, -0.55f, 0.65f);
        // Raise ankle accurately as heel strikes or lifts onto ball of foot so outsole stays at y=0
        ft.ankleY = kAnkleRestY + 0.008f * heelRoll + lerpf(0.028f, 0.044f, runBlend) * toeOff;
    } else {
        const float w = (u - duty) / std::max(0.05f, 1.0f - duty); // 0..1 swing
        ft.planted = false;

        // Crisp forward swing whip: brisk acceleration out of toe-off, smooth reach into heel-strike
        const float wp = std::pow(clampf(w, 0.0f, 1.0f), 0.86f);
        const float sZ = wp * wp * (3.0f - 2.0f * wp);
        ft.footZ = lerpf(zBack, zFront, sZ);

        // Asymmetric high-knee passing arc peaking cleanly near mid-swing
        const float liftPeak = lerpf(0.095f, 0.215f, runBlend);
        const float liftArc  = std::sin(kPi * std::pow(clampf(w, 0.0f, 1.0f), 0.80f));
        const float toeCarry = lerpf(0.028f, 0.044f, runBlend) * (1.0f - smoothstepf(0.0f, 0.24f, w));
        const float strikePrep = 0.008f * smoothstepf(0.82f, 1.0f, w);
        ft.ankleY = kAnkleRestY + toeCarry + strikePrep + liftPeak * std::pow(std::max(0.0f, liftArc), 1.10f);

        // Ankle flows smoothly from toe-off follow-through -> relaxed passing -> cocked heel-strike prep
        const float pushPitch   = lerpf( 0.34f,  0.46f, runBlend);
        const float strikePitch = lerpf(-0.18f, -0.26f, runBlend);
        if (w < 0.45f) {
            ft.bootPitch = lerpf(pushPitch, 0.14f, smoothstepf(0.0f, 0.45f, w));
        } else {
            ft.bootPitch = lerpf(0.14f, slopePitch + strikePitch, smoothstepf(0.45f, 1.0f, w));
        }
    }
    return ft;
}

// Exact stride cycle length (world units) matching evalGroundLockedFoot for ZERO ground slip!
inline float groundLockedStrideLen(float runBlend, float sc, float slopeFwd) {
    const float duty   = lerpf(0.54f, 0.32f, runBlend);
    const float zFront = lerpf(0.225f, 0.295f, runBlend);
    const float zBack  = lerpf(-0.265f, -0.355f, runBlend);
    const float sweep  = (zFront - zBack) * sc;
    return (sweep / std::max(0.15f, duty)) * (1.0f - clampf(slopeFwd * 0.12f, -0.10f, 0.14f));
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
    float peakRecentSpeed = 0.0f; // rolling peak over ~0.25s for reliable stop-skid detection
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

        // Rolling recent peak speed (~0.25s window) so stop-skid reliably fires on drag-braked halts!
        a->peakRecentSpeed = std::max(effSpeed, std::max(0.0f, a->peakRecentSpeed - dt * 2.2f));

        // Nintendo Stop-Skid / Braking Settle when halting from a sprint
        if (a->peakRecentSpeed > 0.62f && effSpeed < 0.22f && a->brakeTimer <= 0.0f && !airborne && dashProg <= 0.01f) {
            a->brakeTimer = 0.24f;
            a->peakRecentSpeed = effSpeed;
            a->pelvisSpring.impulse(-1.45f);
            a->torsoSpring.impulse(-1.10f, 0.0f, 0.0f);
            a->clothSpring.impulse(0.0f, 0.9f, 3.0f); // scarf & cape whip forward on sudden stop!
            a->capeTipSpring.impulse(0.0f, 1.3f, 4.2f);
        }
        if (a->brakeTimer > 0.0f) {
            a->brakeTimer = std::max(0.0f, a->brakeTimer - dt);
        }
        a->prevSpeed = effSpeed;
        a->speed = effSpeed;
        a->swingProg = clampf(swingProg, 0.0f, 1.0f);
        a->dashProg  = clampf(dashProg, 0.0f, 1.0f);

        // Smooth blend weight between Idle (0) and Moving (1)
        const float tgtMove = smoothstepf(0.04f, 0.22f, effSpeed);
        const float blendRate = (tgtMove > a->moveBlend) ? 14.0f : 10.0f;
        a->moveBlend += (tgtMove - a->moveBlend) * clampf(dt * blendRate, 0.0f, 1.0f);
        const float runBlend = smoothstepf(0.32f, 0.86f, effSpeed);

        // 2. State classification & Inertialization triggers (ONLY on discrete combat/dash switches,
        //    never injecting a twitch spike on continuous idle <-> run spring transitions!)
        const int nextState = (a->dashProg > 0.01f) ? 3
                            : (a->swingProg > 0.01f) ? 2
                            : (effSpeed > 0.12f) ? 1 : 0;
        if (nextState != a->stateCode) {
            if (nextState == 3) {
                a->pelvisSpring.impulse(-2.0f);
                a->clothSpring.impulse(0.0f, 1.2f, -4.5f);
                a->capeTipSpring.impulse(0.0f, 2.0f, -6.2f);
            } else if (a->stateCode == 2 || a->stateCode == 3) {
                // Smoothly decay residual combat/dash torso offset without spiking idle <-> walk
                a->inertPitch.trigger(a->torsoSpring.x.y * 0.12f, a->torsoSpring.x.yd * 0.08f, 0.14f);
                a->inertTwist.trigger(a->torsoSpring.y.y * 0.12f, a->torsoSpring.y.yd * 0.08f, 0.14f);
                a->inertRoll.trigger(a->torsoSpring.z.y * 0.12f, a->torsoSpring.z.yd * 0.08f, 0.14f);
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
        const float slopePitch = clampf(-std::atan(slopeFwd), -0.35f, 0.35f);

        // 3. Exact Ground-Locked Analytical 2-Bone IK Gait (Zero Foot-Sliding!)
        const float sc = a->scale;
        const float hipHalfW = 0.145f * sc;
        const float L1u = 0.295f;        // unscaled thigh length
        const float L2u = 0.265f;        // unscaled shin length (knee -> ankle joint)
        const float soleOffU = 0.105f;   // unscaled ankle -> outsole height (L1u + L2u + soleOffU = 0.665)
        const float L1 = L1u * sc;
        const float hipY = 0.665f * sc;
        const bool rolling = (a->dashProg > 0.01f) && ((flags & 1) == 0);
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kTwoPi = 6.28318530717958647692f;

        if (!rolling && !airborne && a->archetype != ARCH_SPIRIT) {
            // Exact zero-slip stride cycle length matching evalGroundLockedFoot's linear stance sweep!
            const float strideCycleLen = groundLockedStrideLen(runBlend, sc, slopeFwd);
            // Drive phase from true world distance traveled; tiny fallback if speed>0 on first step
            const float travel = (horizDist > 1e-4f) ? horizDist : (effSpeed > 0.2f ? effSpeed * 4.0f * dt : 0.0f);
            if (effSpeed > 0.04f && travel > 0.0f) {
                a->gaitPhase += (travel / std::max(0.55f, strideCycleLen)) * kTwoPi;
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

        // Evaluate exact ground-locked foot targets (180 deg out of phase)
        const float uL = a->gaitPhase / kTwoPi;
        const float uR = uL + 0.5f;
        FootTarget gaitL = evalGroundLockedFoot(uL, runBlend, slopePitch);
        FootTarget gaitR = evalGroundLockedFoot(uR, runBlend, slopePitch);

        // Idle heroic ready stance targets (staggered boots flat on ground + brake brace + turn shuffle)
        const float idleBreath = std::sin(a->timeAcc * 2.4f);
        FootTarget idleL{ 0.055f, soleOffU, slopePitch, true };
        FootTarget idleR{-0.065f, soleOffU, slopePitch, true };
        float brakeDropU = 0.0f;
        if (a->brakeTimer > 0.0f) {
            const float bw = std::sin((a->brakeTimer / 0.24f) * kPi);
            idleL.footZ += 0.13f * bw;
            idleL.bootPitch = clampf(slopePitch - 0.14f * bw, -0.45f, 0.45f);
            idleR.footZ -= 0.09f * bw;
            brakeDropU = 0.068f * bw;
        }
        if (a->pivotTimer > 0.0f) {
            const float pw = std::sin((a->pivotTimer / 0.18f) * kPi);
            if (a->pivotFoot == 0) { idleL.ankleY += 0.09f * pw; idleL.footZ += 0.05f * pw; idleL.planted = false; }
            else                   { idleR.ankleY += 0.09f * pw; idleR.footZ += 0.05f * pw; idleR.planted = false; }
        }

        // Blend foot TARGETS in Cartesian space BEFORE 2-bone IK so start/stop/braking NEVER clips y=0!
        const float mb = a->moveBlend;
        FootTarget tgtL{}, tgtR{};
        tgtL.footZ     = lerpf(idleL.footZ,     gaitL.footZ,     mb);
        tgtL.ankleY    = lerpf(idleL.ankleY,    gaitL.ankleY,    mb);
        tgtL.bootPitch = lerpf(idleL.bootPitch, gaitL.bootPitch, mb);
        tgtL.planted   = (mb < 0.22f) ? idleL.planted : gaitL.planted;

        tgtR.footZ     = lerpf(idleR.footZ,     gaitR.footZ,     mb);
        tgtR.ankleY    = lerpf(idleR.ankleY,    gaitR.ankleY,    mb);
        tgtR.bootPitch = lerpf(idleR.bootPitch, gaitR.bootPitch, mb);
        tgtR.planted   = (mb < 0.22f) ? idleR.planted : gaitR.planted;

        // 4. Biomechanical Pelvis Suspension:
        //    - Walk: inverted-pendulum vault (highest at mid-stance u=0.25/0.75)
        //    - Run:  spring-mass pogo (compresses at mid-stance u=0.17/0.67, springs into flight at u=0.42/0.92!)
        const float baseHipU = lerpf(0.648f, lerpf(0.606f, 0.562f, runBlend), mb);
        const float walkVaultU = std::cos(2.0f * (a->gaitPhase - 1.5707963f)) * 0.014f * (1.0f - runBlend) * mb;
        const float runPogoU   = -std::cos(2.0f * (a->gaitPhase - 1.07f)) * 0.032f * runBlend * mb;
        const float rawHipU    = baseHipU + walkVaultU + runPogoU - brakeDropU;

        // Exact geometric reach ceiling for any planted foot: guarantees ZERO foot-lift & ZERO knee-pop during stance!
        const float maxLegReachU = (L1u + L2u) - 0.008f; // 0.552
        float hipCeilingU = 0.654f;
        auto clampByPlanted = [&](const FootTarget& ft) {
            if (!ft.planted) return;
            const float fz2 = ft.footZ * ft.footZ;
            const float maxDy = std::sqrt(std::max(0.04f, maxLegReachU * maxLegReachU - fz2));
            hipCeilingU = std::min(hipCeilingU, ft.ankleY + maxDy);
        };
        if (!rolling && !airborne) {
            clampByPlanted(tgtL);
            clampByPlanted(tgtR);
        }

        // Smooth vertical pelvis spring (landing/dash/brake dynamics) + crisp airborne run flight lift
        const float clampedHipU = std::min(rawHipU, hipCeilingU);
        const float targetDrop  = rolling ? 0.0f : (0.665f - clampedHipU) * sc;
        const float pelvisDyn   = a->pelvisSpring.step(dt, clampf(targetDrop, -0.02f * sc, 0.18f * sc));
        const bool  inRunFlight = (!rolling && !airborne && mb > 0.45f && !tgtL.planted && !tgtR.planted);
        const float flightLiftU = inRunFlight ? std::max(0.0f, rawHipU - hipCeilingU) : 0.0f;
        const float pelvisBounce = (flightLiftU + idleBreath * 0.005f * (1.0f - mb)) * sc;

        // Exact hip height that char-rig.js / engine.cpp / Metal will render (100% single source of truth!)
        const float solvedHipU = clampf(0.665f - (pelvisDyn - pelvisBounce) / std::max(0.5f, sc), 0.44f, 0.68f);

        // Subtle lateral stride deflection during carving turns so boots step along actual velocity
        const float turnLat = clampf(localVx * 0.012f, -0.045f, 0.045f) * mb;

        FootIKResult ikL{}, ikR{};
        if (airborne && !rolling) {
            ikL.hipPitch = -0.34f; ikL.kneeBend = 0.62f; ikL.anklePitch = 0.18f; ikL.planted = false;
            ikR.hipPitch =  0.22f; ikR.kneeBend = 0.48f; ikR.anklePitch = 0.22f; ikR.planted = false;
            ikL.hipRoll = -0.022f; ikR.hipRoll = 0.022f;
        } else {
            const float fLx = -0.145f + turnLat * clampf(tgtL.footZ / 0.28f, -1.0f, 1.0f);
            const float fRx =  0.145f + turnLat * clampf(tgtR.footZ / 0.28f, -1.0f, 1.0f);
            ikL = solve2BoneLegIK(fLx, tgtL.ankleY, tgtL.footZ, -0.145f, solvedHipU, L1u, L2u, tgtL.bootPitch);
            ikR = solve2BoneLegIK(fRx, tgtR.ankleY, tgtR.footZ,  0.145f, solvedHipU, L1u, L2u, tgtR.bootPitch);
            ikL.planted = tgtL.planted;
            ikR.planted = tgtR.planted;
            ikL.hipRoll = clampf(ikL.hipRoll - 0.018f, -0.18f, 0.14f);
            ikR.hipRoll = clampf(ikR.hipRoll + 0.018f, -0.14f, 0.18f);
        }

        // Subtle pelvis lateral weight shift over the supporting leg + athletic hip yaw twist
        const float strideFwdDiff = (-ikL.hipPitch) - (-ikR.hipPitch); // >0 when Left leg leads forward
        const float supportBias = (tgtL.planted ? -1.0f : 0.0f) + (tgtR.planted ? 1.0f : 0.0f);
        const float tgtShiftX = clampf(
            (supportBias * 0.016f - strideFwdDiff * 0.012f) * mb * sc
            + std::sin(a->timeAcc * 0.9f) * 0.006f * (1.0f - mb) * sc,
            -0.036f * sc, 0.036f * sc);
        const float tgtPelvisYaw = clampf(strideFwdDiff * 0.12f * mb, -0.19f, 0.19f);
        const float pelvisShiftX = a->pelvisLatSpring.step(dt, tgtShiftX);
        const float pelvisYaw    = a->pelvisYawSpring.step(dt, tgtPelvisYaw);

        // 5. Nintendo Torso Lean, S-Curve Counter-Rotation & Smooth Turn Banking
        // Heroic Link forward sprint lean (0.05 at walk -> 0.21 at full sprint + accel + uphill slope)
        const float sprintLean = lerpf(0.05f, 0.21f, runBlend) * mb;
        const float targetPitch = clampf(
            sprintLean + localAz * 0.012f + clampf(slopeFwd * 0.22f, -0.14f, 0.18f),
            -0.20f, 0.34f);
        // Upper torso counter-rotates OPPOSITE the pelvis so opposite shoulder drives forward!
        const float targetTwist = clampf(-strideFwdDiff * 0.19f * mb, -0.28f, 0.28f);
        // Smooth Nintendo turn banking INTO turns (Wind Waker / Mario Odyssey carving arc!)
        const float targetRoll = clampf(
            -a->angVel * std::min(1.2f, effSpeed) * 0.072f - localAx * 0.009f - slopeSide * 0.07f,
            -0.28f, 0.28f);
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
        pf[8]  = clampf(1.0f - (pelvisDyn - targetDrop) * 0.28f, 0.91f, 1.07f);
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

        // Forward kinematics for accurate world-space boot coordinates (matching articulated ankle joint!)
        auto footWorld = [&](float side, float hp, float kb, float ap) -> std::array<float, 3> {
            const float shinAng = hp + kb;
            const float bootAng = shinAng + ap;
            const float L2a = L2u * sc;
            const float soleS = soleOffU * sc;
            const float localZ = -L1 * std::sin(hp) - L2a * std::sin(shinAng) - soleS * std::sin(bootAng);
            const float localY = hipY - pelvisDyn + pelvisBounce - L1 * std::cos(hp) - L2a * std::cos(shinAng) - soleS * std::cos(bootAng);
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
        a->bones[BONE_FOOT_L] = footWorld(-1.0f, ikL.hipPitch, ikL.kneeBend, ikL.anklePitch);
        a->bones[BONE_FOOT_R] = footWorld( 1.0f, ikR.hipPitch, ikR.kneeBend, ikR.anklePitch);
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
