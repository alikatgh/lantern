/* lantern_ext.h — Portable C/C++ Extension SDK for Lantern 1.3+ & Wick 0.8+.
 *
 * Write one C/C++ extension and deploy it BOTH ways:
 *   1. Portable Cartridge Extension (.wasm inside .lant):
 *        clang++ --target=wasm32 -O2 -nostdlib -Wl,--no-entry -Wl,--export-all \
 *          -I<lantern>/sdk my_ext.cpp -o ext/my_ext.wasm
 *      Executed deterministically on Web, macOS, iOS (App Store safe, zero JIT),
 *      and Android via Wick:
 *        extern "ext/my_ext.wasm" { fn my_func(x: num, y: num): num }
 *
 *   2. Static Native C++ Module (macOS / iOS / Android native builds):
 *        Register the exact same C++ functions via lt_register_module("my_ext", ...)
 *        and bind in Wick with:
 *        extern "my_ext" { fn my_func(x: num, y: num): num }
 */
#ifndef LANTERN_EXT_H
#define LANTERN_EXT_H

#ifdef __wasm__
#  define LANTERN_EXPORT extern "C" __attribute__((visibility("default")))
#  define LANTERN_IMPORT(name) extern "C" __attribute__((import_module("env"), import_name(name)))
   LANTERN_IMPORT("sin")   double lt_ext_sin(double x);
   LANTERN_IMPORT("cos")   double lt_ext_cos(double x);
   LANTERN_IMPORT("tan")   double lt_ext_tan(double x);
   LANTERN_IMPORT("atan2") double lt_ext_atan2(double y, double x);
   LANTERN_IMPORT("sqrt")  double lt_ext_sqrt(double x);
   LANTERN_IMPORT("pow")   double lt_ext_pow(double a, double b);
   LANTERN_IMPORT("exp")   double lt_ext_exp(double x);
   LANTERN_IMPORT("log")   double lt_ext_log(double x);
   LANTERN_IMPORT("fmod")  double lt_ext_fmod(double a, double b);
   LANTERN_IMPORT("fabs")  double lt_ext_fabs(double x);
#else
#  include <cmath>
#  define LANTERN_EXPORT extern "C"
   static inline double lt_ext_sin(double x)             { return std::sin(x); }
   static inline double lt_ext_cos(double x)             { return std::cos(x); }
   static inline double lt_ext_tan(double x)             { return std::tan(x); }
   static inline double lt_ext_atan2(double y, double x) { return std::atan2(y, x); }
   static inline double lt_ext_sqrt(double x)            { return std::sqrt(x); }
   static inline double lt_ext_pow(double a, double b)   { return std::pow(a, b); }
   static inline double lt_ext_exp(double x)             { return std::exp(x); }
   static inline double lt_ext_log(double x)             { return std::log(x); }
   static inline double lt_ext_fmod(double a, double b)  { return std::fmod(a, b); }
   static inline double lt_ext_fabs(double x)            { return std::fabs(x); }
#endif

static inline double lt_ext_clamp(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

#endif /* LANTERN_EXT_H */
