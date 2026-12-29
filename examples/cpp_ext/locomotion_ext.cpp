// locomotion_ext.cpp — Example Portable C++ Extension for Lantern 1.3 + Wick 0.8
// Compiles BOTH to a freestanding .wasm cartridge module (Web / macOS / iOS / Android)
// AND to a static native C++ module via lt_register_module("locomotion_ext", ...).
#include "lantern_ext.h"

// Compute slope-adaptive stride cadence (slower uphill, longer downhill).
LANTERN_EXPORT double stride_cadence(double speed, double slope_dot) {
    double s = lt_ext_clamp(speed, 0.0, 2.0);
    double slope_mod = lt_ext_clamp(1.0 - slope_dot * 0.45, 0.65, 1.35);
    return (0.85 + s * 1.45) * slope_mod;
}

// Compute organic banking angle (radians) from angular velocity and speed.
LANTERN_EXPORT double bank_curve(double ang_vel, double speed) {
    double raw = -ang_vel * lt_ext_clamp(speed, 0.0, 1.5) * 0.075;
    // Soft hyperbolic-like saturation for natural weight without snapping
    return raw / (1.0 + lt_ext_fabs(raw) * 2.2);
}

// Smooth cubic anticipation + follow-through curve for melee attacks [0..1].
LANTERN_EXPORT double slash_envelope(double progress) {
    double t = lt_ext_clamp(progress, 0.0, 1.0);
    if (t < 0.22) {
        double u = t / 0.22;
        return -0.25 * lt_ext_sin(u * 3.14159265358979323846);
    }
    double u = (t - 0.22) / 0.78;
    return lt_ext_sin(u * 3.14159265358979323846);
}
