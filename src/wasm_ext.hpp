// wasm_ext.hpp — Lantern 1.3 / Wick 0.8 Zero-Dependency, App-Store-Safe
// WebAssembly MVP Numeric Module Executor + Native C ABI Extension Registry.
// Runs freestanding C++/Rust/Zig-compiled .wasm modules inside .lant cartridges
// identically across Web (WASM-in-WASM / browser), macOS, iOS (zero JIT!), and
// Android, with strict memory bounds and per-call instruction fuel caps.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lt {

constexpr uint32_t WASM_EXT_MAX_PAGES = 16;          // 1 MiB linear memory cap
constexpr uint32_t WASM_EXT_FUEL_PER_CALL = 250000;  // deterministic fuel cap
constexpr int      WASM_EXT_MAX_DEPTH = 32;

// Static native C ABI module callback signature (matches lantern.h LtExtCallFn).
using NativeExtFn = double (*)(const double* args, int argc);

struct NativeExtModule {
    std::unordered_map<std::string, NativeExtFn> funcs;
};

struct WasmVal {
    uint8_t type = 0x7C; // 0x7F=i32, 0x7E=i64, 0x7D=f32, 0x7C=f64
    union {
        int32_t  i32;
        int64_t  i64;
        float    f32;
        double   f64;
        uint64_t bits;
    };
    WasmVal() : type(0x7C), bits(0) {}
    static WasmVal I32(int32_t v) { WasmVal x; x.type = 0x7F; x.bits = 0; x.i32 = v; return x; }
    static WasmVal I64(int64_t v) { WasmVal x; x.type = 0x7E; x.i64 = v; return x; }
    static WasmVal F32(float v)   { WasmVal x; x.type = 0x7D; x.bits = 0; x.f32 = v; return x; }
    static WasmVal F64(double v)  { WasmVal x; x.type = 0x7C; x.f64 = v; return x; }
    double asNum() const {
        switch (type) {
            case 0x7F: return (double)i32;
            case 0x7E: return (double)i64;
            case 0x7D: return (double)f32;
            default:   return f64;
        }
    }
};

class WasmExtModule {
  public:
    bool load(const uint8_t* bytes, size_t len, std::string& err) {
        if (!bytes || len < 8 || std::memcmp(bytes, "\0asm\x01\0\0\0", 8) != 0) {
            err = "invalid wasm magic/version";
            return false;
        }
        size_t pos = 8;
        auto readU8 = [&](uint8_t& out) -> bool {
            if (pos >= len) return false;
            out = bytes[pos++];
            return true;
        };
        auto readULEB = [&](uint32_t& out) -> bool {
            out = 0;
            uint32_t shift = 0;
            while (shift < 35) {
                uint8_t b = 0;
                if (!readU8(b)) return false;
                out |= (uint32_t)(b & 0x7F) << shift;
                if ((b & 0x80) == 0) return true;
                shift += 7;
            }
            return false;
        };
        auto readSLEB32 = [&](int32_t& out) -> bool {
            int64_t res = 0;
            int shift = 0;
            uint8_t b = 0;
            do {
                if (!readU8(b) || shift >= 35) return false;
                res |= (int64_t)(b & 0x7F) << shift;
                shift += 7;
            } while (b & 0x80);
            if (shift < 32 && (b & 0x40)) res |= -(1LL << shift);
            out = (int32_t)res;
            return true;
        };
        auto readStr = [&](std::string& s) -> bool {
            uint32_t n = 0;
            if (!readULEB(n) || pos + n > len) return false;
            s.assign(reinterpret_cast<const char*>(bytes + pos), n);
            pos += n;
            return true;
        };

        std::vector<uint32_t> definedFuncTypes;
        while (pos < len) {
            uint8_t secId = 0;
            uint32_t secLen = 0;
            if (!readU8(secId) || !readULEB(secLen) || pos + secLen > len) {
                err = "truncated wasm section";
                return false;
            }
            const size_t secEnd = pos + secLen;

            if (secId == 1) { // Type section
                uint32_t cnt = 0;
                if (!readULEB(cnt)) return false;
                for (uint32_t i = 0; i < cnt; ++i) {
                    uint8_t form = 0;
                    if (!readU8(form) || form != 0x60) { err = "unsupported type form"; return false; }
                    FuncType ft;
                    uint32_t np = 0, nr = 0;
                    if (!readULEB(np)) return false;
                    ft.params.resize(np);
                    for (uint32_t j = 0; j < np; ++j) if (!readU8(ft.params[j])) return false;
                    if (!readULEB(nr)) return false;
                    ft.results.resize(nr);
                    for (uint32_t j = 0; j < nr; ++j) if (!readU8(ft.results[j])) return false;
                    types_.push_back(std::move(ft));
                }
            } else if (secId == 2) { // Import section (math env.* imports)
                uint32_t cnt = 0;
                if (!readULEB(cnt)) return false;
                for (uint32_t i = 0; i < cnt; ++i) {
                    std::string mod, name;
                    uint8_t kind = 0;
                    if (!readStr(mod) || !readStr(name) || !readU8(kind)) return false;
                    if (kind == 0) {
                        uint32_t tidx = 0;
                        if (!readULEB(tidx) || tidx >= types_.size()) return false;
                        ImportFn imp;
                        imp.typeIdx = tidx;
                        imp.name = name;
                        imports_.push_back(std::move(imp));
                    } else if (kind == 2) { // imported memory
                        uint8_t lim = 0; uint32_t mn = 0, mx = WASM_EXT_MAX_PAGES;
                        if (!readU8(lim) || !readULEB(mn)) return false;
                        if (lim & 1) { if (!readULEB(mx)) return false; }
                        ensureMemory(std::min(mn, WASM_EXT_MAX_PAGES));
                    } else {
                        err = "unsupported wasm import kind";
                        return false;
                    }
                }
            } else if (secId == 3) { // Function section
                uint32_t cnt = 0;
                if (!readULEB(cnt)) return false;
                definedFuncTypes.resize(cnt);
                for (uint32_t i = 0; i < cnt; ++i) {
                    if (!readULEB(definedFuncTypes[i]) || definedFuncTypes[i] >= types_.size()) return false;
                }
            } else if (secId == 5) { // Memory section
                uint32_t cnt = 0;
                if (!readULEB(cnt)) return false;
                for (uint32_t i = 0; i < cnt; ++i) {
                    uint8_t lim = 0; uint32_t mn = 0, mx = WASM_EXT_MAX_PAGES;
                    if (!readU8(lim) || !readULEB(mn)) return false;
                    if (lim & 1) { if (!readULEB(mx)) return false; }
                    if (mn > WASM_EXT_MAX_PAGES) { err = "wasm extension memory > 1 MiB"; return false; }
                    ensureMemory(mn);
                }
            } else if (secId == 6) { // Global section
                uint32_t cnt = 0;
                if (!readULEB(cnt)) return false;
                for (uint32_t i = 0; i < cnt; ++i) {
                    uint8_t vt = 0, mut = 0;
                    if (!readU8(vt) || !readU8(mut)) return false;
                    WasmVal gv;
                    gv.type = vt;
                    uint8_t op = 0;
                    while (readU8(op) && op != 0x0B) {
                        if (op == 0x41) { int32_t v = 0; if (!readSLEB32(v)) return false; gv = WasmVal::I32(v); }
                        else if (op == 0x43 && pos + 4 <= secEnd) { float v; std::memcpy(&v, bytes + pos, 4); pos += 4; gv = WasmVal::F32(v); }
                        else if (op == 0x44 && pos + 8 <= secEnd) { double v; std::memcpy(&v, bytes + pos, 8); pos += 8; gv = WasmVal::F64(v); }
                    }
                    globals_.push_back(gv);
                }
            } else if (secId == 7) { // Export section
                uint32_t cnt = 0;
                if (!readULEB(cnt)) return false;
                for (uint32_t i = 0; i < cnt; ++i) {
                    std::string ename;
                    uint8_t kind = 0;
                    uint32_t idx = 0;
                    if (!readStr(ename) || !readU8(kind) || !readULEB(idx)) return false;
                    if (kind == 0) exports_[ename] = idx;
                }
            } else if (secId == 10) { // Code section
                uint32_t cnt = 0;
                if (!readULEB(cnt) || cnt != definedFuncTypes.size()) return false;
                for (uint32_t i = 0; i < cnt; ++i) {
                    uint32_t bodySz = 0;
                    if (!readULEB(bodySz) || pos + bodySz > secEnd) return false;
                    const size_t bodyEnd = pos + bodySz;
                    FuncBody fb;
                    fb.typeIdx = definedFuncTypes[i];
                    uint32_t localGroups = 0;
                    if (!readULEB(localGroups)) return false;
                    for (uint32_t g = 0; g < localGroups; ++g) {
                        uint32_t lcnt = 0; uint8_t lt = 0;
                        if (!readULEB(lcnt) || !readU8(lt)) return false;
                        for (uint32_t k = 0; k < lcnt; ++k) fb.locals.push_back(lt);
                    }
                    fb.code.assign(bytes + pos, bytes + bodyEnd);
                    pos = bodyEnd;
                    funcs_.push_back(std::move(fb));
                }
            } else if (secId == 11) { // Data section
                uint32_t cnt = 0;
                if (!readULEB(cnt)) return false;
                for (uint32_t i = 0; i < cnt; ++i) {
                    uint32_t flags = 0;
                    if (!readULEB(flags)) return false;
                    if (flags == 0) {
                        uint8_t op = 0; int32_t off = 0;
                        if (!readU8(op) || op != 0x41 || !readSLEB32(off)) return false;
                        if (!readU8(op) || op != 0x0B) return false;
                        uint32_t dlen = 0;
                        if (!readULEB(dlen) || pos + dlen > secEnd) return false;
                        if (off >= 0 && (size_t)off + dlen <= mem_.size()) {
                            std::memcpy(mem_.data() + off, bytes + pos, dlen);
                        }
                        pos += dlen;
                    } else {
                        pos = secEnd;
                        break;
                    }
                }
            }
            pos = secEnd;
        }
        return true;
    }

    bool hasExport(const std::string& name) const {
        return exports_.find(name) != exports_.end();
    }

    bool callExport(const std::string& name, const double* args, int argc,
                    double& out, std::string& err) {
        auto it = exports_.find(name);
        if (it == exports_.end()) {
            err = "wasm extension missing export '" + name + "'";
            return false;
        }
        uint32_t fuel = WASM_EXT_FUEL_PER_CALL;
        std::vector<WasmVal> callArgs;
        const uint32_t fidx = it->second;
        const FuncType* ft = getFuncType(fidx);
        if (!ft) { err = "invalid export function index"; return false; }
        callArgs.reserve(ft->params.size());
        for (size_t i = 0; i < ft->params.size(); ++i) {
            double v = ((int)i < argc) ? args[i] : 0.0;
            uint8_t pt = ft->params[i];
            if (pt == 0x7F) callArgs.push_back(WasmVal::I32((int32_t)v));
            else if (pt == 0x7E) callArgs.push_back(WasmVal::I64((int64_t)v));
            else if (pt == 0x7D) callArgs.push_back(WasmVal::F32((float)v));
            else callArgs.push_back(WasmVal::F64(v));
        }
        WasmVal ret;
        if (!execFunc(fidx, callArgs, ret, fuel, 0, err)) return false;
        out = ft->results.empty() ? 0.0 : ret.asNum();
        if (!std::isfinite(out)) out = 0.0;
        return true;
    }

  private:
    struct FuncType {
        std::vector<uint8_t> params;
        std::vector<uint8_t> results;
    };
    struct ImportFn {
        uint32_t typeIdx = 0;
        std::string name;
    };
    struct FuncBody {
        uint32_t typeIdx = 0;
        std::vector<uint8_t> locals;
        std::vector<uint8_t> code;
    };
    struct CtrlFrame {
        uint8_t kind = 0; // 0=block, 1=loop, 2=if
        size_t startIp = 0;
        size_t endIp = 0;
        size_t stackHeight = 0;
        bool hasResult = false;
    };

    std::vector<FuncType> types_;
    std::vector<ImportFn> imports_;
    std::vector<FuncBody> funcs_;
    std::vector<WasmVal> globals_;
    std::vector<uint8_t> mem_;
    std::unordered_map<std::string, uint32_t> exports_;

    void ensureMemory(uint32_t pages) {
        size_t need = (size_t)std::min(pages, WASM_EXT_MAX_PAGES) * 65536u;
        if (mem_.size() < need) mem_.resize(need, 0);
    }

    const FuncType* getFuncType(uint32_t fidx) const {
        if (fidx < imports_.size()) return &types_[imports_[fidx].typeIdx];
        uint32_t di = fidx - (uint32_t)imports_.size();
        if (di < funcs_.size()) return &types_[funcs_[di].typeIdx];
        return nullptr;
    }

    static size_t findBlockEnd(const std::vector<uint8_t>& code, size_t from, size_t* elseIp = nullptr) {
        int depth = 1;
        size_t ip = from;
        auto skipULEB = [&]() { while (ip < code.size() && (code[ip++] & 0x80)) {} };
        while (ip < code.size()) {
            uint8_t op = code[ip++];
            if (op == 0x02 || op == 0x03 || op == 0x04) {
                if (ip < code.size()) ip++; // blocktype byte
                depth++;
            } else if (op == 0x05) {
                if (depth == 1 && elseIp) *elseIp = ip;
            } else if (op == 0x0B) {
                depth--;
                if (depth == 0) return ip - 1;
            } else if (op == 0x0C || op == 0x0D || op == 0x10 || op == 0x20 || op == 0x21 ||
                       op == 0x22 || op == 0x23 || op == 0x24 || op == 0x41 || op == 0x42) {
                skipULEB();
            } else if (op == 0x0E) {
                uint32_t n = 0; uint32_t sh = 0;
                while (ip < code.size()) { uint8_t b = code[ip++]; n |= (uint32_t)(b & 0x7F) << sh; if (!(b & 0x80)) break; sh += 7; }
                for (uint32_t i = 0; i <= n; ++i) skipULEB();
            } else if (op == 0x11) {
                skipULEB(); skipULEB();
            } else if (op >= 0x28 && op <= 0x3E) {
                skipULEB(); skipULEB();
            } else if (op == 0x3F || op == 0x40) {
                if (ip < code.size()) ip++;
            } else if (op == 0x43) {
                ip += 4;
            } else if (op == 0x44) {
                ip += 8;
            }
        }
        return code.size();
    }

    bool callImport(const ImportFn& imp, const std::vector<WasmVal>& args, WasmVal& out, std::string& err) {
        double a = args.size() > 0 ? args[0].asNum() : 0.0;
        double b = args.size() > 1 ? args[1].asNum() : 0.0;
        double r = 0.0;
        if      (imp.name == "sin"   || imp.name == "sinf")   r = std::sin(a);
        else if (imp.name == "cos"   || imp.name == "cosf")   r = std::cos(a);
        else if (imp.name == "tan"   || imp.name == "tanf")   r = std::tan(a);
        else if (imp.name == "atan2" || imp.name == "atan2f") r = std::atan2(a, b);
        else if (imp.name == "sqrt"  || imp.name == "sqrtf")  r = std::sqrt(std::max(0.0, a));
        else if (imp.name == "pow"   || imp.name == "powf")   r = std::pow(a, b);
        else if (imp.name == "exp"   || imp.name == "expf")   r = std::exp(a);
        else if (imp.name == "log"   || imp.name == "logf")   r = std::log(std::max(1e-12, a));
        else if (imp.name == "fmod"  || imp.name == "fmodf")  r = (b != 0.0 ? std::fmod(a, b) : 0.0);
        else if (imp.name == "fabs"  || imp.name == "fabsf")  r = std::fabs(a);
        else { err = "unsupported wasm import '" + imp.name + "'"; return false; }
        const FuncType& ft = types_[imp.typeIdx];
        uint8_t rt = ft.results.empty() ? 0x7C : ft.results[0];
        if (rt == 0x7D) out = WasmVal::F32((float)r);
        else if (rt == 0x7F) out = WasmVal::I32((int32_t)r);
        else out = WasmVal::F64(r);
        return true;
    }

    bool execFunc(uint32_t fidx, const std::vector<WasmVal>& args, WasmVal& out,
                  uint32_t& fuel, int depth, std::string& err) {
        if (depth > WASM_EXT_MAX_DEPTH) { err = "wasm extension call depth limit"; return false; }
        if (fidx < imports_.size()) return callImport(imports_[fidx], args, out, err);
        const uint32_t di = fidx - (uint32_t)imports_.size();
        if (di >= funcs_.size()) { err = "invalid wasm func index"; return false; }

        const FuncBody& fb = funcs_[di];
        const FuncType& ft = types_[fb.typeIdx];
        const auto& code = fb.code;

        std::vector<WasmVal> locals;
        locals.reserve(args.size() + fb.locals.size());
        for (const auto& a : args) locals.push_back(a);
        for (uint8_t lt : fb.locals) {
            WasmVal z; z.type = lt; z.bits = 0;
            locals.push_back(z);
        }

        std::vector<WasmVal> st;
        st.reserve(64);
        std::vector<CtrlFrame> ctrl;
        ctrl.push_back({0, 0, code.size() > 0 ? code.size() - 1 : 0, 0, !ft.results.empty()});

        size_t ip = 0;
        auto pop = [&]() -> WasmVal {
            if (st.empty()) return WasmVal::F64(0.0);
            WasmVal v = st.back(); st.pop_back(); return v;
        };
        auto readULEB = [&]() -> uint32_t {
            uint32_t r = 0, sh = 0;
            while (ip < code.size()) {
                uint8_t b = code[ip++];
                r |= (uint32_t)(b & 0x7F) << sh;
                if (!(b & 0x80)) break;
                sh += 7;
            }
            return r;
        };
        auto readSLEB32 = [&]() -> int32_t {
            int64_t r = 0; int sh = 0; uint8_t b = 0;
            while (ip < code.size()) {
                b = code[ip++];
                r |= (int64_t)(b & 0x7F) << sh;
                sh += 7;
                if (!(b & 0x80)) break;
            }
            if (sh < 32 && (b & 0x40)) r |= -(1LL << sh);
            return (int32_t)r;
        };
        auto readSLEB64 = [&]() -> int64_t {
            int64_t r = 0; int sh = 0; uint8_t b = 0;
            while (ip < code.size()) {
                b = code[ip++];
                r |= (int64_t)(b & 0x7F) << sh;
                sh += 7;
                if (!(b & 0x80)) break;
            }
            if (sh < 64 && (b & 0x40)) r |= -(1LL << sh);
            return r;
        };
        auto doBranch = [&](uint32_t rel) {
            if (rel >= ctrl.size()) { ip = code.size(); return; }
            const size_t targetIdx = ctrl.size() - 1 - rel;
            CtrlFrame target = ctrl[targetIdx];
            WasmVal keep;
            bool hasKeep = false;
            if (target.kind != 1 && target.hasResult && !st.empty()) {
                keep = st.back(); hasKeep = true;
            }
            if (target.kind == 1) { // loop: jump back to loop start
                ctrl.resize(targetIdx + 1);
                if (st.size() > target.stackHeight) st.resize(target.stackHeight);
                ip = target.startIp;
            } else { // block / if / func: exit block
                ctrl.resize(targetIdx);
                if (st.size() > target.stackHeight) st.resize(target.stackHeight);
                if (hasKeep) st.push_back(keep);
                ip = target.endIp + 1;
            }
        };

        while (ip < code.size()) {
            if (fuel-- == 0) { err = "wasm extension instruction fuel exceeded"; return false; }
            uint8_t op = code[ip++];
            switch (op) {
                case 0x00: err = "wasm unreachable"; return false;
                case 0x01: break; // nop
                case 0x02: { // block
                    uint8_t bt = code[ip++];
                    size_t endIp = findBlockEnd(code, ip);
                    ctrl.push_back({0, ip, endIp, st.size(), bt != 0x40});
                    break;
                }
                case 0x03: { // loop
                    uint8_t bt = code[ip++];
                    size_t endIp = findBlockEnd(code, ip);
                    ctrl.push_back({1, ip, endIp, st.size(), bt != 0x40});
                    break;
                }
                case 0x04: { // if
                    uint8_t bt = code[ip++];
                    int32_t cond = pop().i32;
                    size_t elseIp = 0;
                    size_t endIp = findBlockEnd(code, ip, &elseIp);
                    if (cond != 0) {
                        ctrl.push_back({2, ip, endIp, st.size(), bt != 0x40});
                    } else if (elseIp != 0) {
                        ctrl.push_back({2, elseIp, endIp, st.size(), bt != 0x40});
                        ip = elseIp;
                    } else {
                        ip = endIp + 1;
                    }
                    break;
                }
                case 0x05: { // else (reached from end of true branch)
                    if (!ctrl.empty()) {
                        size_t endIp = ctrl.back().endIp;
                        ctrl.pop_back();
                        ip = endIp + 1;
                    }
                    break;
                }
                case 0x0B: { // end
                    if (ctrl.size() <= 1) {
                        ip = code.size();
                    } else {
                        ctrl.pop_back();
                    }
                    break;
                }
                case 0x0C: doBranch(readULEB()); break;
                case 0x0D: {
                    uint32_t l = readULEB();
                    if (pop().i32 != 0) doBranch(l);
                    break;
                }
                case 0x0E: { // br_table
                    uint32_t n = readULEB();
                    std::vector<uint32_t> labels(n + 1);
                    for (uint32_t i = 0; i <= n; ++i) labels[i] = readULEB();
                    uint32_t idx = (uint32_t)pop().i32;
                    doBranch(idx < n ? labels[idx] : labels[n]);
                    break;
                }
                case 0x0F: ip = code.size(); break; // return
                case 0x10: { // call
                    uint32_t callee = readULEB();
                    const FuncType* cft = getFuncType(callee);
                    if (!cft) { err = "invalid wasm call target"; return false; }
                    std::vector<WasmVal> cargs(cft->params.size());
                    for (int i = (int)cft->params.size() - 1; i >= 0; --i) cargs[(size_t)i] = pop();
                    WasmVal cret;
                    if (!execFunc(callee, cargs, cret, fuel, depth + 1, err)) return false;
                    if (!cft->results.empty()) st.push_back(cret);
                    break;
                }
                case 0x1A: pop(); break; // drop
                case 0x1B: { // select
                    int32_t c = pop().i32;
                    WasmVal b = pop(), a = pop();
                    st.push_back(c ? a : b);
                    break;
                }
                case 0x20: { uint32_t i = readULEB(); st.push_back(i < locals.size() ? locals[i] : WasmVal::F64(0)); break; }
                case 0x21: { uint32_t i = readULEB(); WasmVal v = pop(); if (i < locals.size()) locals[i] = v; break; }
                case 0x22: { uint32_t i = readULEB(); if (!st.empty() && i < locals.size()) locals[i] = st.back(); break; }
                case 0x23: { uint32_t i = readULEB(); st.push_back(i < globals_.size() ? globals_[i] : WasmVal::I32(0)); break; }
                case 0x24: { uint32_t i = readULEB(); WasmVal v = pop(); if (i < globals_.size()) globals_[i] = v; break; }

                // Linear memory loads & stores (strictly bounds-checked)
                case 0x28: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x2F: {
                    readULEB(); // align
                    uint32_t off = readULEB();
                    uint64_t addr = (uint64_t)(uint32_t)pop().i32 + off;
                    size_t sz = (op == 0x2B) ? 8 : (op == 0x28 || op == 0x2A) ? 4 : (op == 0x2E || op == 0x2F) ? 2 : 1;
                    if (addr + sz > mem_.size()) { err = "wasm memory load OOB"; return false; }
                    if (op == 0x28) { int32_t v; std::memcpy(&v, mem_.data() + addr, 4); st.push_back(WasmVal::I32(v)); }
                    else if (op == 0x2A) { float v; std::memcpy(&v, mem_.data() + addr, 4); st.push_back(WasmVal::F32(v)); }
                    else if (op == 0x2B) { double v; std::memcpy(&v, mem_.data() + addr, 8); st.push_back(WasmVal::F64(v)); }
                    else if (op == 0x2C) { int8_t v = (int8_t)mem_[addr]; st.push_back(WasmVal::I32(v)); }
                    else if (op == 0x2D) { uint8_t v = mem_[addr]; st.push_back(WasmVal::I32(v)); }
                    else if (op == 0x2E) { int16_t v; std::memcpy(&v, mem_.data() + addr, 2); st.push_back(WasmVal::I32(v)); }
                    else { uint16_t v; std::memcpy(&v, mem_.data() + addr, 2); st.push_back(WasmVal::I32(v)); }
                    break;
                }
                case 0x36: case 0x38: case 0x39: case 0x3A: case 0x3B: {
                    readULEB();
                    uint32_t off = readULEB();
                    WasmVal v = pop();
                    uint64_t addr = (uint64_t)(uint32_t)pop().i32 + off;
                    size_t sz = (op == 0x39) ? 8 : (op == 0x36 || op == 0x38) ? 4 : (op == 0x3B) ? 2 : 1;
                    if (addr + sz > mem_.size()) { err = "wasm memory store OOB"; return false; }
                    if (op == 0x36) std::memcpy(mem_.data() + addr, &v.i32, 4);
                    else if (op == 0x38) std::memcpy(mem_.data() + addr, &v.f32, 4);
                    else if (op == 0x39) std::memcpy(mem_.data() + addr, &v.f64, 8);
                    else if (op == 0x3A) mem_[addr] = (uint8_t)v.i32;
                    else { uint16_t s = (uint16_t)v.i32; std::memcpy(mem_.data() + addr, &s, 2); }
                    break;
                }
                case 0x3F: ip++; st.push_back(WasmVal::I32((int32_t)(mem_.size() / 65536u))); break;
                case 0x40: {
                    ip++;
                    uint32_t delta = (uint32_t)pop().i32;
                    uint32_t curPages = (uint32_t)(mem_.size() / 65536u);
                    if (curPages + delta > WASM_EXT_MAX_PAGES) st.push_back(WasmVal::I32(-1));
                    else { mem_.resize((size_t)(curPages + delta) * 65536u, 0); st.push_back(WasmVal::I32((int32_t)curPages)); }
                    break;
                }

                // Constants
                case 0x41: st.push_back(WasmVal::I32(readSLEB32())); break;
                case 0x42: st.push_back(WasmVal::I64(readSLEB64())); break;
                case 0x43: { float v = 0; if (ip + 4 <= code.size()) { std::memcpy(&v, &code[ip], 4); ip += 4; } st.push_back(WasmVal::F32(v)); break; }
                case 0x44: { double v = 0; if (ip + 8 <= code.size()) { std::memcpy(&v, &code[ip], 8); ip += 8; } st.push_back(WasmVal::F64(v)); break; }

                // i32 comparisons & arithmetic
                case 0x45: st.push_back(WasmVal::I32(pop().i32 == 0)); break;
                case 0x46: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a == b)); break; }
                case 0x47: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a != b)); break; }
                case 0x48: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a < b)); break; }
                case 0x49: { auto b = (uint32_t)pop().i32, a = (uint32_t)pop().i32; st.push_back(WasmVal::I32(a < b)); break; }
                case 0x4A: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a > b)); break; }
                case 0x4B: { auto b = (uint32_t)pop().i32, a = (uint32_t)pop().i32; st.push_back(WasmVal::I32(a > b)); break; }
                case 0x4C: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a <= b)); break; }
                case 0x4D: { auto b = (uint32_t)pop().i32, a = (uint32_t)pop().i32; st.push_back(WasmVal::I32(a <= b)); break; }
                case 0x4E: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a >= b)); break; }
                case 0x4F: { auto b = (uint32_t)pop().i32, a = (uint32_t)pop().i32; st.push_back(WasmVal::I32(a >= b)); break; }

                // f32 comparisons
                case 0x5B: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::I32(a == b)); break; }
                case 0x5C: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::I32(a != b)); break; }
                case 0x5D: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::I32(a < b)); break; }
                case 0x5E: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::I32(a > b)); break; }
                case 0x5F: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::I32(a <= b)); break; }
                case 0x60: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::I32(a >= b)); break; }

                // f64 comparisons
                case 0x61: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::I32(a == b)); break; }
                case 0x62: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::I32(a != b)); break; }
                case 0x63: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::I32(a < b)); break; }
                case 0x64: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::I32(a > b)); break; }
                case 0x65: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::I32(a <= b)); break; }
                case 0x66: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::I32(a >= b)); break; }

                // i32 arithmetic & bitwise
                case 0x6A: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32((int32_t)((uint32_t)a + (uint32_t)b))); break; }
                case 0x6B: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32((int32_t)((uint32_t)a - (uint32_t)b))); break; }
                case 0x6C: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32((int32_t)((uint32_t)a * (uint32_t)b))); break; }
                case 0x6D: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(b ? a / b : 0)); break; }
                case 0x6E: { auto b = (uint32_t)pop().i32, a = (uint32_t)pop().i32; st.push_back(WasmVal::I32(b ? (int32_t)(a / b) : 0)); break; }
                case 0x6F: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(b ? a % b : 0)); break; }
                case 0x70: { auto b = (uint32_t)pop().i32, a = (uint32_t)pop().i32; st.push_back(WasmVal::I32(b ? (int32_t)(a % b) : 0)); break; }
                case 0x71: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a & b)); break; }
                case 0x72: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a | b)); break; }
                case 0x73: { auto b = pop().i32, a = pop().i32; st.push_back(WasmVal::I32(a ^ b)); break; }
                case 0x74: { auto b = (uint32_t)pop().i32 & 31u, a = (uint32_t)pop().i32; st.push_back(WasmVal::I32((int32_t)(a << b))); break; }
                case 0x75: { auto b = (uint32_t)pop().i32 & 31u; auto a = pop().i32; st.push_back(WasmVal::I32(a >> b)); break; }
                case 0x76: { auto b = (uint32_t)pop().i32 & 31u, a = (uint32_t)pop().i32; st.push_back(WasmVal::I32((int32_t)(a >> b))); break; }

                // f32 math
                case 0x8B: st.push_back(WasmVal::F32(std::fabs(pop().f32))); break;
                case 0x8C: st.push_back(WasmVal::F32(-pop().f32)); break;
                case 0x8D: st.push_back(WasmVal::F32(std::ceil(pop().f32))); break;
                case 0x8E: st.push_back(WasmVal::F32(std::floor(pop().f32))); break;
                case 0x8F: st.push_back(WasmVal::F32(std::trunc(pop().f32))); break;
                case 0x90: st.push_back(WasmVal::F32(std::nearbyint(pop().f32))); break;
                case 0x91: st.push_back(WasmVal::F32(std::sqrt(std::max(0.0f, pop().f32)))); break;
                case 0x92: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::F32(a + b)); break; }
                case 0x93: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::F32(a - b)); break; }
                case 0x94: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::F32(a * b)); break; }
                case 0x95: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::F32(a / b)); break; }
                case 0x96: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::F32(std::fmin(a, b))); break; }
                case 0x97: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::F32(std::fmax(a, b))); break; }
                case 0x98: { auto b = pop().f32, a = pop().f32; st.push_back(WasmVal::F32(std::copysign(a, b))); break; }

                // f64 math
                case 0x99: st.push_back(WasmVal::F64(std::fabs(pop().f64))); break;
                case 0x9A: st.push_back(WasmVal::F64(-pop().f64)); break;
                case 0x9B: st.push_back(WasmVal::F64(std::ceil(pop().f64))); break;
                case 0x9C: st.push_back(WasmVal::F64(std::floor(pop().f64))); break;
                case 0x9D: st.push_back(WasmVal::F64(std::trunc(pop().f64))); break;
                case 0x9E: st.push_back(WasmVal::F64(std::nearbyint(pop().f64))); break;
                case 0x9F: st.push_back(WasmVal::F64(std::sqrt(std::max(0.0, pop().f64)))); break;
                case 0xA0: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::F64(a + b)); break; }
                case 0xA1: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::F64(a - b)); break; }
                case 0xA2: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::F64(a * b)); break; }
                case 0xA3: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::F64(a / b)); break; }
                case 0xA4: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::F64(std::fmin(a, b))); break; }
                case 0xA5: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::F64(std::fmax(a, b))); break; }
                case 0xA6: { auto b = pop().f64, a = pop().f64; st.push_back(WasmVal::F64(std::copysign(a, b))); break; }

                // Conversions
                case 0xA7: st.push_back(WasmVal::I32((int32_t)pop().i64)); break;
                case 0xA8: st.push_back(WasmVal::I32((int32_t)pop().f32)); break;
                case 0xA9: st.push_back(WasmVal::I32((int32_t)(uint32_t)pop().f32)); break;
                case 0xAA: st.push_back(WasmVal::I32((int32_t)pop().f64)); break;
                case 0xAB: st.push_back(WasmVal::I32((int32_t)(uint32_t)pop().f64)); break;
                case 0xB2: st.push_back(WasmVal::F32((float)pop().i32)); break;
                case 0xB3: st.push_back(WasmVal::F32((float)(uint32_t)pop().i32)); break;
                case 0xB6: st.push_back(WasmVal::F32((float)pop().f64)); break;
                case 0xB7: st.push_back(WasmVal::F64((double)pop().i32)); break;
                case 0xB8: st.push_back(WasmVal::F64((double)(uint32_t)pop().i32)); break;
                case 0xBB: st.push_back(WasmVal::F64((double)pop().f32)); break;
                case 0xBC: { float f = pop().f32; int32_t i; std::memcpy(&i, &f, 4); st.push_back(WasmVal::I32(i)); break; }
                case 0xBE: { int32_t i = pop().i32; float f; std::memcpy(&f, &i, 4); st.push_back(WasmVal::F32(f)); break; }

                default: {
                    char buf[64];
                    std::snprintf(buf, sizeof buf, "unsupported wasm opcode 0x%02X", op);
                    err = buf;
                    return false;
                }
            }
        }
        out = st.empty() ? WasmVal::F64(0.0) : st.back();
        return true;
    }
};

class ExtRegistry {
  public:
    void clearWasm() { wasmMods_.clear(); }

    void registerNative(const char* modName, const char* fnName, NativeExtFn fn) {
        if (!modName || !*modName || !fnName || !*fnName || !fn) return;
        nativeMods_[modName].funcs[fnName] = fn;
    }

    bool loadWasmBytes(const std::string& modName, const uint8_t* bytes, size_t len, std::string& err) {
        auto m = std::make_unique<WasmExtModule>();
        if (!m->load(bytes, len, err)) return false;
        wasmMods_[modName] = std::move(m);
        return true;
    }

    bool hasNative(const std::string& modName, const std::string& fnName) const {
        auto it = nativeMods_.find(modName);
        return it != nativeMods_.end() && it->second.funcs.find(fnName) != it->second.funcs.end();
    }

    bool hasWasm(const std::string& modName, const std::string& fnName) const {
        auto it = wasmMods_.find(modName);
        return it != wasmMods_.end() && it->second && it->second->hasExport(fnName);
    }

    bool call(const std::string& modName, const std::string& fnName,
              const double* args, int argc, double& out, std::string& err) {
        auto nit = nativeMods_.find(modName);
        if (nit != nativeMods_.end()) {
            auto fit = nit->second.funcs.find(fnName);
            if (fit != nit->second.funcs.end()) {
                out = fit->second(args, argc);
                if (!std::isfinite(out)) out = 0.0;
                return true;
            }
        }
        auto wit = wasmMods_.find(modName);
        if (wit != wasmMods_.end() && wit->second) {
            return wit->second->callExport(fnName, args, argc, out, err);
        }
        err = "unresolved extern function '" + modName + "::" + fnName + "'";
        return false;
    }

  private:
    std::unordered_map<std::string, NativeExtModule> nativeMods_;
    std::unordered_map<std::string, std::unique_ptr<WasmExtModule>> wasmMods_;
};

inline ExtRegistry& extRegistry() {
    static ExtRegistry reg;
    return reg;
}

}  // namespace lt
