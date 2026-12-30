// glb.hpp — Zero-dependency C++17 glTF 2.0 binary (.glb) skinned mesh loader
// for Lantern 1.4's 24-bone SkeletonWorld (CPU LBS + WebGL2 GPU LBS).
// Parses POSITION, NORMAL, TEXCOORD_0, COLOR_0, JOINTS_0, WEIGHTS_0, indices,
// skin joints + inverseBindMatrices, node hierarchy, and detects embedded images.
#pragma once

#include "skeleton.hpp"
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace lt {
namespace glb {

struct JVal {
    enum Type { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } type = J_NULL;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<JVal> arr;
    std::map<std::string, JVal> obj;

    const JVal* get(const char* k) const {
        if (type != J_OBJ) return nullptr;
        auto it = obj.find(k);
        return it != obj.end() ? &it->second : nullptr;
    }
    int asInt(int def = 0) const { return type == J_NUM ? (int)std::llround(num) : def; }
    float asFloat(float def = 0.0f) const { return type == J_NUM ? (float)num : def; }
    bool asBool(bool def = false) const { return type == J_BOOL ? b : def; }
    std::string asStr(const char* def = "") const { return type == J_STR ? str : std::string(def); }
};

class JParser {
  public:
    JParser(const char* s, size_t n) : s_(s), n_(n), i_(0) {}

    bool parse(JVal& out) {
        skipWs();
        return parseVal(out, 0);
    }

  private:
    const char* s_;
    size_t n_;
    size_t i_;

    void skipWs() {
        while (i_ < n_ && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n')) ++i_;
    }

    bool parseVal(JVal& out, int depth) {
        if (depth > 32 || i_ >= n_) return false;
        skipWs();
        if (i_ >= n_) return false;
        char c = s_[i_];
        if (c == '{') return parseObj(out, depth + 1);
        if (c == '[') return parseArr(out, depth + 1);
        if (c == '"') { out.type = JVal::J_STR; return parseStr(out.str); }
        if (c == 't' && i_ + 4 <= n_ && std::memcmp(s_ + i_, "true", 4) == 0) {
            i_ += 4; out.type = JVal::J_BOOL; out.b = true; return true;
        }
        if (c == 'f' && i_ + 5 <= n_ && std::memcmp(s_ + i_, "false", 5) == 0) {
            i_ += 5; out.type = JVal::J_BOOL; out.b = false; return true;
        }
        if (c == 'n' && i_ + 4 <= n_ && std::memcmp(s_ + i_, "null", 4) == 0) {
            i_ += 4; out.type = JVal::J_NULL; return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            char* end = nullptr;
            std::string tmp(s_ + i_, std::min<size_t>(48, n_ - i_));
            double v = std::strtod(tmp.c_str(), &end);
            if (!end || end == tmp.c_str()) return false;
            i_ += (size_t)(end - tmp.c_str());
            out.type = JVal::J_NUM;
            out.num = v;
            return true;
        }
        return false;
    }

    bool parseStr(std::string& out) {
        if (i_ >= n_ || s_[i_] != '"') return false;
        ++i_;
        out.clear();
        while (i_ < n_) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c == '\\' && i_ < n_) {
                char e = s_[i_++];
                if (e == 'n') out.push_back('\n');
                else if (e == 'r') out.push_back('\r');
                else if (e == 't') out.push_back('\t');
                else if (e == 'u' && i_ + 4 <= n_) { i_ += 4; out.push_back('?'); }
                else out.push_back(e);
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseArr(JVal& out, int depth) {
        out.type = JVal::J_ARR;
        ++i_;
        skipWs();
        if (i_ < n_ && s_[i_] == ']') { ++i_; return true; }
        while (i_ < n_) {
            JVal elem;
            if (!parseVal(elem, depth)) return false;
            out.arr.push_back(std::move(elem));
            skipWs();
            if (i_ < n_ && s_[i_] == ',') { ++i_; continue; }
            if (i_ < n_ && s_[i_] == ']') { ++i_; return true; }
            return false;
        }
        return false;
    }

    bool parseObj(JVal& out, int depth) {
        out.type = JVal::J_OBJ;
        ++i_;
        skipWs();
        if (i_ < n_ && s_[i_] == '}') { ++i_; return true; }
        while (i_ < n_) {
            skipWs();
            std::string key;
            if (!parseStr(key)) return false;
            skipWs();
            if (i_ >= n_ || s_[i_] != ':') return false;
            ++i_;
            JVal val;
            if (!parseVal(val, depth)) return false;
            out.obj[std::move(key)] = std::move(val);
            skipWs();
            if (i_ < n_ && s_[i_] == ',') { ++i_; continue; }
            if (i_ < n_ && s_[i_] == '}') { ++i_; return true; }
            return false;
        }
        return false;
    }
};

inline uint32_t rdU32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline uint16_t rdU16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
inline float rdF32(const uint8_t* p) {
    float f = 0.0f;
    std::memcpy(&f, p, 4);
    return f;
}

struct AccessorData {
    std::vector<float> data;
    int count = 0;
    int nComp = 0;
};

inline bool readAccessor(const JVal& gltf, const uint8_t* bin, size_t binLen, int accIdx, AccessorData& out) {
    const JVal* accs = gltf.get("accessors");
    const JVal* bvs  = gltf.get("bufferViews");
    if (!accs || !bvs || !bin || accIdx < 0 || accIdx >= (int)accs->arr.size()) return false;
    const JVal& acc = accs->arr[(size_t)accIdx];
    const JVal* bvIdxV = acc.get("bufferView");
    if (!bvIdxV) return false;
    int bvIdx = bvIdxV->asInt(-1);
    if (bvIdx < 0 || bvIdx >= (int)bvs->arr.size()) return false;
    const JVal& bv = bvs->arr[(size_t)bvIdx];

    const std::string tStr = acc.get("type") ? acc.get("type")->asStr() : "SCALAR";
    int nComp = 1;
    if (tStr == "VEC2") nComp = 2;
    else if (tStr == "VEC3") nComp = 3;
    else if (tStr == "VEC4" || tStr == "MAT2") nComp = 4;
    else if (tStr == "MAT3") nComp = 9;
    else if (tStr == "MAT4") nComp = 16;

    const int compType = acc.get("componentType") ? acc.get("componentType")->asInt(5126) : 5126;
    const int count = acc.get("count") ? acc.get("count")->asInt(0) : 0;
    const bool norm = acc.get("normalized") ? acc.get("normalized")->asBool(false) : false;
    int cBytes = 4;
    if (compType == 5120 || compType == 5121) cBytes = 1;
    else if (compType == 5122 || compType == 5123) cBytes = 2;
    const size_t stride = bv.get("byteStride") ? (size_t)bv.get("byteStride")->asInt(nComp * cBytes) : (size_t)(nComp * cBytes);
    const size_t baseOff = (size_t)(bv.get("byteOffset") ? bv.get("byteOffset")->asInt(0) : 0)
                         + (size_t)(acc.get("byteOffset") ? acc.get("byteOffset")->asInt(0) : 0);
    if (count <= 0 || count > 200000) return false;

    out.count = count;
    out.nComp = nComp;
    out.data.resize((size_t)count * (size_t)nComp, 0.0f);
    for (int i = 0; i < count; ++i) {
        const size_t row = baseOff + (size_t)i * stride;
        if (row + (size_t)(nComp * cBytes) > binLen) return false;
        for (int k = 0; k < nComp; ++k) {
            const uint8_t* ptr = bin + row + (size_t)(k * cBytes);
            float v = 0.0f;
            if (compType == 5126) v = rdF32(ptr);
            else if (compType == 5121) v = norm ? (float)(*ptr) / 255.0f : (float)(*ptr);
            else if (compType == 5120) { int8_t s = (int8_t)*ptr; v = norm ? std::max(-1.0f, (float)s / 127.0f) : (float)s; }
            else if (compType == 5123) { uint16_t u = rdU16(ptr); v = norm ? (float)u / 65535.0f : (float)u; }
            else if (compType == 5122) { int16_t s = (int16_t)rdU16(ptr); v = norm ? std::max(-1.0f, (float)s / 32767.0f) : (float)s; }
            else if (compType == 5125) v = (float)rdU32(ptr);
            out.data[(size_t)(i * nComp + k)] = v;
        }
    }
    return true;
}

inline void quatToEuler(float x, float y, float z, float w, float& rx, float& ry, float& rz) {
    const float sinr = 2.0f * (w * x + y * z);
    const float cosr = 1.0f - 2.0f * (x * x + y * y);
    rx = std::atan2(sinr, cosr);
    const float sinp = std::clamp(2.0f * (w * y - z * x), -1.0f, 1.0f);
    ry = std::asin(sinp);
    const float siny = 2.0f * (w * z + x * y);
    const float cosy = 1.0f - 2.0f * (y * y + z * z);
    rz = std::atan2(siny, cosy);
}

inline int loadGlbIntoSkeleton(const uint8_t* bytes, size_t len, SkeletonWorld& sw,
                               std::vector<float>& outVerts20) {
    if (!bytes || len < 20) return -1;
    if (rdU32(bytes) != 0x46546C67u || rdU32(bytes + 4) != 2u) return -1;
    const uint32_t totalLen = rdU32(bytes + 8);
    if (totalLen > len) return -1;

    const char* jsonPtr = nullptr;
    size_t jsonLen = 0;
    const uint8_t* binPtr = nullptr;
    size_t binLen = 0;

    size_t off = 12;
    while (off + 8 <= totalLen) {
        const uint32_t cLen = rdU32(bytes + off);
        const uint32_t cType = rdU32(bytes + off + 4);
        off += 8;
        if (off + cLen > totalLen) break;
        if (cType == 0x4E4F534Au) { jsonPtr = reinterpret_cast<const char*>(bytes + off); jsonLen = cLen; }
        else if (cType == 0x004E4942u) { binPtr = bytes + off; binLen = cLen; }
        off += cLen;
    }
    if (!jsonPtr || jsonLen == 0) return -1;

    JVal gltf;
    JParser parser(jsonPtr, jsonLen);
    if (!parser.parse(gltf) || gltf.type != JVal::J_OBJ) return -1;

    // 1. Parse nodes & skin joints (topologically sorted so parentIdx < childIdx)
    const JVal* nodesV = gltf.get("nodes");
    const JVal* skinsV = gltf.get("skins");
    std::vector<int> rawJoints;
    int ibmAccIdx = -1;
    if (skinsV && skinsV->type == JVal::J_ARR && !skinsV->arr.empty()) {
        const JVal& skin = skinsV->arr[0];
        if (const JVal* jv = skin.get("joints")) {
            for (size_t i = 0; i < jv->arr.size() && rawJoints.size() < (size_t)MAX_SKEL_BONES; ++i) {
                rawJoints.push_back(jv->arr[i].asInt(0));
            }
        }
        if (const JVal* iv = skin.get("inverseBindMatrices")) ibmAccIdx = iv->asInt(-1);
    }

    std::unordered_map<int, int> nodeParent;
    if (nodesV && nodesV->type == JVal::J_ARR) {
        for (size_t ni = 0; ni < nodesV->arr.size(); ++ni) {
            if (const JVal* ch = nodesV->arr[ni].get("children")) {
                for (const auto& c : ch->arr) nodeParent[c.asInt(-1)] = (int)ni;
            }
        }
    }
    std::unordered_map<int, int> nodeToRawJ;
    for (size_t j = 0; j < rawJoints.size(); ++j) nodeToRawJ[rawJoints[j]] = (int)j;

    std::vector<int> order;
    std::vector<uint8_t> visited(rawJoints.size(), 0);
    auto visit = [&](auto&& self, int jIdx) -> void {
        if (jIdx < 0 || jIdx >= (int)rawJoints.size() || visited[(size_t)jIdx]) return;
        visited[(size_t)jIdx] = 1;
        auto pit = nodeParent.find(rawJoints[(size_t)jIdx]);
        if (pit != nodeParent.end()) {
            auto jit = nodeToRawJ.find(pit->second);
            if (jit != nodeToRawJ.end()) self(self, jit->second);
        }
        order.push_back(jIdx);
    };
    for (int j = 0; j < (int)rawJoints.size(); ++j) visit(visit, j);

    std::unordered_map<int, int> rawToSorted;
    for (size_t s = 0; s < order.size(); ++s) rawToSorted[order[s]] = (int)s;

    const int boneCount = std::max(1, (int)order.size());
    const int skelHandle = sw.create(boneCount);
    if (skelHandle < 0) return -1;

    AccessorData ibmData;
    const bool hasIbm = (ibmAccIdx >= 0) && readAccessor(gltf, binPtr, binLen, ibmAccIdx, ibmData);

    if (order.empty()) {
        sw.defineBone(skelHandle, 0, -1, 0, 0, 0);
        sw.setBoneName(skelHandle, 0, "root");
    } else {
        for (size_t sIdx = 0; sIdx < order.size(); ++sIdx) {
            const int rawJ = order[sIdx];
            const int nIdx = rawJoints[(size_t)rawJ];
            int parent = -1;
            auto pit = nodeParent.find(nIdx);
            if (pit != nodeParent.end()) {
                auto jit = nodeToRawJ.find(pit->second);
                if (jit != nodeToRawJ.end()) parent = rawToSorted[jit->second];
            }
            float tx = 0, ty = 0, tz = 0, rx = 0, ry = 0, rz = 0, sx = 1, sy = 1, sz = 1;
            std::string bName = "bone_" + std::to_string(sIdx);
            if (nodesV && nIdx >= 0 && nIdx < (int)nodesV->arr.size()) {
                const JVal& nd = nodesV->arr[(size_t)nIdx];
                if (const JVal* nv = nd.get("name")) bName = nv->asStr();
                if (const JVal* tv = nd.get("translation"); tv && tv->arr.size() >= 3) {
                    tx = tv->arr[0].asFloat(); ty = tv->arr[1].asFloat(); tz = tv->arr[2].asFloat();
                }
                if (const JVal* rv = nd.get("rotation"); rv && rv->arr.size() >= 4) {
                    quatToEuler(rv->arr[0].asFloat(), rv->arr[1].asFloat(), rv->arr[2].asFloat(), rv->arr[3].asFloat(1.0f), rx, ry, rz);
                }
                if (const JVal* sv = nd.get("scale"); sv && sv->arr.size() >= 3) {
                    sx = sv->arr[0].asFloat(1.0f); sy = sv->arr[1].asFloat(1.0f); sz = sv->arr[2].asFloat(1.0f);
                }
            }
            sw.defineBone(skelHandle, (int)sIdx, parent, tx, ty, tz, rx, ry, rz, sx, sy, sz);
            sw.setBoneName(skelHandle, (int)sIdx, bName);
            if (hasIbm && (rawJ + 1) * 16 <= (int)ibmData.data.size()) {
                sw.setInvBind(skelHandle, (int)sIdx, ibmData.data.data() + rawJ * 16);
            }
        }
    }

    // 2. Parse mesh primitives into 20-float/vert skinned buffer
    outVerts20.clear();
    if (const JVal* meshesV = gltf.get("meshes"); meshesV && meshesV->type == JVal::J_ARR) {
        for (const JVal& mesh : meshesV->arr) {
            const JVal* prims = mesh.get("primitives");
            if (!prims || prims->type != JVal::J_ARR) continue;
            for (const JVal& prim : prims->arr) {
                if (const JVal* mv = prim.get("mode"); mv && mv->asInt(4) != 4) continue;
                const JVal* attrs = prim.get("attributes");
                if (!attrs) continue;
                const JVal* pIdx = attrs->get("POSITION");
                if (!pIdx) continue;
                AccessorData posD, nrmD, uvD, colD, jntD, wgtD, idxD;
                if (!readAccessor(gltf, binPtr, binLen, pIdx->asInt(-1), posD)) continue;
                const bool hasNrm = attrs->get("NORMAL")     && readAccessor(gltf, binPtr, binLen, attrs->get("NORMAL")->asInt(-1), nrmD);
                const bool hasUv  = attrs->get("TEXCOORD_0") && readAccessor(gltf, binPtr, binLen, attrs->get("TEXCOORD_0")->asInt(-1), uvD);
                const bool hasCol = attrs->get("COLOR_0")    && readAccessor(gltf, binPtr, binLen, attrs->get("COLOR_0")->asInt(-1), colD);
                const bool hasJnt = attrs->get("JOINTS_0")   && readAccessor(gltf, binPtr, binLen, attrs->get("JOINTS_0")->asInt(-1), jntD);
                const bool hasWgt = attrs->get("WEIGHTS_0")  && readAccessor(gltf, binPtr, binLen, attrs->get("WEIGHTS_0")->asInt(-1), wgtD);
                const bool hasIdx = prim.get("indices")      && readAccessor(gltf, binPtr, binLen, prim.get("indices")->asInt(-1), idxD);

                std::vector<int> tris;
                if (hasIdx) {
                    tris.reserve((size_t)idxD.count);
                    for (int i = 0; i < idxD.count; ++i) tris.push_back((int)std::llround(idxD.data[(size_t)i]));
                } else {
                    tris.reserve((size_t)posD.count);
                    for (int i = 0; i < posD.count; ++i) tris.push_back(i);
                }

                auto emit = [&](int vi, float fnx, float fny, float fnz) {
                    if (vi < 0 || vi >= posD.count) return;
                    const float px = posD.data[(size_t)(vi * 3 + 0)];
                    const float py = posD.data[(size_t)(vi * 3 + 1)];
                    const float pz = posD.data[(size_t)(vi * 3 + 2)];
                    float nx = fnx, ny = fny, nz = fnz;
                    if (hasNrm && vi < nrmD.count) {
                        nx = nrmD.data[(size_t)(vi * 3 + 0)];
                        ny = nrmD.data[(size_t)(vi * 3 + 1)];
                        nz = nrmD.data[(size_t)(vi * 3 + 2)];
                        float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                        if (nl > 1e-5f) { nx /= nl; ny /= nl; nz /= nl; }
                    }
                    const float u = (hasUv && vi < uvD.count) ? uvD.data[(size_t)(vi * 2 + 0)] : 0.0f;
                    const float v = (hasUv && vi < uvD.count) ? uvD.data[(size_t)(vi * 2 + 1)] : 0.0f;
                    float r = 1, g = 1, b = 1, a = 1;
                    if (hasCol && vi < colD.count) {
                        r = colD.data[(size_t)(vi * colD.nComp + 0)];
                        g = colD.data[(size_t)(vi * colD.nComp + 1)];
                        b = colD.data[(size_t)(vi * colD.nComp + 2)];
                        a = colD.nComp >= 4 ? colD.data[(size_t)(vi * colD.nComp + 3)] : 1.0f;
                    }
                    float j0 = 0, j1 = 0, j2 = 0, j3 = 0;
                    float w0 = 1, w1 = 0, w2 = 0, w3 = 0;
                    if (hasJnt && hasWgt && vi < jntD.count && vi < wgtD.count) {
                        auto mapJ = [&](float rawF) -> float {
                            int rj = (int)std::llround(rawF);
                            auto it = rawToSorted.find(rj);
                            if (it != rawToSorted.end()) return (float)it->second;
                            return (float)std::clamp(rj, 0, boneCount - 1);
                        };
                        j0 = mapJ(jntD.data[(size_t)(vi * 4 + 0)]);
                        j1 = mapJ(jntD.data[(size_t)(vi * 4 + 1)]);
                        j2 = mapJ(jntD.data[(size_t)(vi * 4 + 2)]);
                        j3 = mapJ(jntD.data[(size_t)(vi * 4 + 3)]);
                        w0 = std::max(0.0f, wgtD.data[(size_t)(vi * 4 + 0)]);
                        w1 = std::max(0.0f, wgtD.data[(size_t)(vi * 4 + 1)]);
                        w2 = std::max(0.0f, wgtD.data[(size_t)(vi * 4 + 2)]);
                        w3 = std::max(0.0f, wgtD.data[(size_t)(vi * 4 + 3)]);
                        float ws = w0 + w1 + w2 + w3;
                        if (ws > 1e-5f) { w0 /= ws; w1 /= ws; w2 /= ws; w3 /= ws; }
                        else { w0 = 1; w1 = w2 = w3 = 0; }
                    }
                    outVerts20.insert(outVerts20.end(), {
                        px, py, pz, nx, ny, nz, u, v, r, g, b, a, j0, j1, j2, j3, w0, w1, w2, w3
                    });
                };

                for (size_t t = 0; t + 2 < tris.size(); t += 3) {
                    int i0 = tris[t], i1 = tris[t + 1], i2 = tris[t + 2];
                    if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= posD.count || i1 >= posD.count || i2 >= posD.count) continue;
                    float ux = posD.data[(size_t)(i1 * 3)]     - posD.data[(size_t)(i0 * 3)];
                    float uy = posD.data[(size_t)(i1 * 3 + 1)] - posD.data[(size_t)(i0 * 3 + 1)];
                    float uz = posD.data[(size_t)(i1 * 3 + 2)] - posD.data[(size_t)(i0 * 3 + 2)];
                    float vx = posD.data[(size_t)(i2 * 3)]     - posD.data[(size_t)(i0 * 3)];
                    float vy = posD.data[(size_t)(i2 * 3 + 1)] - posD.data[(size_t)(i0 * 3 + 1)];
                    float vz = posD.data[(size_t)(i2 * 3 + 2)] - posD.data[(size_t)(i0 * 3 + 2)];
                    float fnx = uy * vz - uz * vy, fny = uz * vx - ux * vz, fnz = ux * vy - uy * vx;
                    float fl = std::sqrt(fnx * fnx + fny * fny + fnz * fnz);
                    if (fl > 1e-6f) { fnx /= fl; fny /= fl; fnz /= fl; } else { fny = 1.0f; }
                    emit(i0, fnx, fny, fnz);
                    emit(i1, fnx, fny, fnz);
                    emit(i2, fnx, fny, fnz);
                }
            }
        }
    }

    const int vertCount = (int)(outVerts20.size() / 20);
    if (vertCount < 3 || !sw.bindMesh(skelHandle, outVerts20.data(), vertCount)) return -1;
    if (auto* s = sw.get(skelHandle)) {
        sw.buildHumanoidMap(*s);
        if (const JVal* imgs = gltf.get("images"); imgs && imgs->type == JVal::J_ARR && !imgs->arr.empty()) {
            s->hasEmbeddedTex = imgs->arr[0].get("bufferView") != nullptr;
        }
    }
    return skelHandle;
}

}  // namespace glb
}  // namespace lt
