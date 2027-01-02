// gfx.cpp — lantern's software rasterizer. Every pixel is ours: transform,
// near clip, perspective-correct raster, depth, bilinear sampling, lighting,
// fog, blending — all computed here, no GPU API anywhere.
//
// The original triangle path remains the reference for legacy and 3D modes.
// Opt-in painted 2D uses affine quads and bounded parallel row bands; its
// physical-pixel cost must be measured on the actual target and game.
#include "gfx.hpp"
#include "render_target.hpp"
#include "lantern_font.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <new>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif

namespace lt {

// One synchronous row-band job at a time, with disjoint framebuffer ownership.
// Jobs and thread handles have fixed storage; no frame creates threads/tasks.
// A Gfx may move when idle: workers only receive its address for each job.
struct Gfx::RowWorkers {
    using Work = void (*)(void*, int, int);
    std::array<std::thread, 7> threads;
    std::mutex mutex;
    std::condition_variable ready, done;
    Work work = nullptr;
    void* context = nullptr;
    uint64_t generation = 0;
    std::atomic<int> nextRow{0};
    int count = 1, height = 0, pending = 0;
    bool stopping = false;

    explicit RowWorkers(int n) {
        try {
            for (int i = 1; i < n; ++i) {
                threads[i-1] = std::thread([this] {
                    uint64_t seen = 0;
                    std::unique_lock<std::mutex> lock(mutex);
                    for (;;) {
                        ready.wait(lock, [&] { return stopping || generation != seen; });
                        if (stopping) return;
                        seen = generation;
                        lock.unlock();
                        renderBands();
                        lock.lock();
                        if (--pending == 0) done.notify_one();
                    }
                });
                ++count;
            }
        } catch (...) {
            stop();
            throw;
        }
    }
    void stop() noexcept {
        { std::lock_guard<std::mutex> lock(mutex); stopping = true; }
        ready.notify_all();
        for (auto& t : threads) if (t.joinable()) t.join();
    }
    ~RowWorkers() { stop(); }
    void renderBands() {
        // Small bands balance panorama, foreground actors and HUD work while
        // preserving quad order within every exclusively owned row interval.
        for (;;) {
            const int y0 = nextRow.fetch_add(64,std::memory_order_relaxed);
            if (y0 >= height) return;
            work(context,y0,std::min(y0+64,height));
        }
    }
    void run(int rows, Work fn, void* ctx) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            height = rows; work = fn; context = ctx; pending = count-1; nextRow = 0;
            ++generation;
        }
        ready.notify_all();
        renderBands();
        std::unique_lock<std::mutex> lock(mutex);
        done.wait(lock, [&] { return pending == 0; });
    }
};

Gfx::Gfx() = default;
Gfx::~Gfx() = default;
Gfx::Gfx(Gfx&&) noexcept = default;
Gfx& Gfx::operator=(Gfx&&) noexcept = default;

int Gfx::painted2DWorkers() const { return rowWorkers_ ? rowWorkers_->count : 1; }

bool Gfx::setPainted2D(bool enabled, int workers) {
    if (workers < 0 || workers > 8) return false;
    flush2D(); // any queued quads retain their original mode
    rowWorkers_.reset();
    painted2D_ = enabled;
    if (!enabled) return true;
    if (workers == 0) workers = int(std::min(8u, std::max(1u, std::thread::hardware_concurrency())));
    if (workers > 1) {
        try { rowWorkers_ = std::make_unique<RowWorkers>(workers); }
        catch (const std::bad_alloc&) {} // bounded serial compositor remains usable
        catch (const std::system_error&) {}
    }
    return true;
}

// ---------------------------------------------------------------- textures

const Gfx::Tex* Gfx::texFor(int tex) const {
    if (tex >= 0 && tex < (int)textures_.size()) return &textures_[tex];
    // pre-init (whiteTex_ == -1) or invalid handle: nullptr = untextured;
    // never index textures_ with an unvalidated fallback
    if (whiteTex_ >= 0 && whiteTex_ < (int)textures_.size())
        return &textures_[whiteTex_];
    return nullptr;
}

// clamp both ends before the uint8_t cast — a float->unsigned conversion of
// a negative value is UB, and tints/lights arrive unvalidated from games
static inline uint8_t to8(float v) {
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    return (uint8_t)(v * 255.0f);
}

// integer texel bounds of a UV sub-rect, so bilinear taps never cross into
// a neighboring atlas cell (bleed fix); {0,0,1,1} = whole texture
struct TexClamp { int x0, y0, x1, y1; };
static TexClamp texClampFor(const Gfx::Tex* t, float u0, float v0, float u1,
                            float v1) {
    if (u1 < u0) std::swap(u0, u1);
    if (v1 < v0) std::swap(v0, v1);
    TexClamp c;
    c.x0 = (int)std::floor(std::clamp(u0 * t->w + 1e-4f, 0.0f, float(t->w-1)));
    c.y0 = (int)std::floor(std::clamp(v0 * t->h + 1e-4f, 0.0f, float(t->h-1)));
    c.x1 = std::max(0, (int)std::ceil(std::clamp(u1 * t->w - 1e-4f, 0.0f, float(t->w))) - 1);
    c.y1 = std::max(0, (int)std::ceil(std::clamp(v1 * t->h - 1e-4f, 0.0f, float(t->h))) - 1);
    if (c.x1 < c.x0) c.x1 = c.x0;
    if (c.y1 < c.y0) c.y1 = c.y0;
    return c;
}

// Bilinear by default — the actual 3DS look (ALBW is soft, not pixelated).
// At exact 1:1 scale bilinear lands on texel centers and is identical to
// nearest, so UI/font at native size stays crisp.
static inline const uint8_t* texelAt(const Gfx::Tex* t, int x, int y,
                                     const TexClamp& c) {
    x = x < c.x0 ? c.x0 : (x > c.x1 ? c.x1 : x);
    y = y < c.y0 ? c.y0 : (y > c.y1 ? c.y1 : y);
    return &t->px[(size_t)(y * t->w + x) * 4];
}

static inline void sampleTex(const Gfx::Tex* t, float u, float v,
                             const TexClamp& c, float* out) {
    if (t->repeat && c.x0 == 0 && c.y0 == 0 && c.x1 == t->w - 1 && c.y1 == t->h - 1) {
        u -= std::floor(u);
        v -= std::floor(v);
    }
    if (t->nearest) {
        const uint8_t* p = texelAt(t, (int)(u * t->w), (int)(v * t->h), c);
        out[0] = p[0] / 255.0f; out[1] = p[1] / 255.0f;
        out[2] = p[2] / 255.0f; out[3] = p[3] / 255.0f;
        return;
    }
    float fx = u * t->w - 0.5f, fy = v * t->h - 0.5f;
    int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
    float ax = fx - x0, ay = fy - y0;
    const uint8_t* p00 = texelAt(t, x0, y0, c);
    const uint8_t* p10 = texelAt(t, x0 + 1, y0, c);
    const uint8_t* p01 = texelAt(t, x0, y0 + 1, c);
    const uint8_t* p11 = texelAt(t, x0 + 1, y0 + 1, c);
    if (p00[3] == 255 && p10[3] == 255 && p01[3] == 255 && p11[3] == 255) {
        // Preserve the original arithmetic exactly for opaque artwork.
        for (int i = 0; i < 4; i++) {
            float top = p00[i] + (p10[i] - p00[i]) * ax;
            float bot = p01[i] + (p11[i] - p01[i]) * ax;
            out[i] = (top + (bot - top) * ay) / 255.0f;
        }
        return;
    }
    const float topA = p00[3] + (p10[3] - p00[3]) * ax;
    const float botA = p01[3] + (p11[3] - p01[3]) * ax;
    const float alpha = topA + (botA - topA) * ay;
    out[3] = alpha / 255.0f;
    if (alpha <= 0.0f) {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    // Filter premultiplied color so invisible RGB cannot fringe the edge.
    // Return straight RGB: both rasterizers apply the sampled alpha once.
    for (int i = 0; i < 3; i++) {
        const float c00 = p00[i] * p00[3], c10 = p10[i] * p10[3];
        const float c01 = p01[i] * p01[3], c11 = p11[i] * p11[3];
        const float top = c00 + (c10 - c00) * ax;
        const float bot = c01 + (c11 - c01) * ax;
        out[i] = (top + (bot - top) * ay) / (alpha * 255.0f);
    }
}

// ------------------------------------------------------------------- init

int Gfx::makeFontTexture() {
    Tex t;
    t.w = 128; t.h = 32;
    t.nearest = true;                   // glyphs are used 1:1; keep exact
    t.px.assign((size_t)t.w * t.h * 4, 0);
    for (int g = 0; g < 64; g++) {
        int gx = (g % 16) * 8, gy = (g / 16) * 8;
        for (int row = 0; row < 8; row++) {
            uint8_t bits = LT_FONT8[g][row];
            for (int col = 0; col < 8; col++) {
                if (bits & (0x80 >> col)) {
                    size_t i = ((size_t)(gy + row) * t.w + gx + col) * 4;
                    t.px[i] = t.px[i + 1] = t.px[i + 2] = t.px[i + 3] = 255;
                }
            }
        }
    }
    textures_.push_back(std::move(t));
    return (int)textures_.size() - 1;
}

// radial-falloff disc for shadowBlob: white with soft alpha edge
int Gfx::makeShadowTexture() {
    Tex t;
    t.w = 64; t.h = 64;
    t.px.resize((size_t)t.w * t.h * 4);
    for (int y = 0; y < t.h; y++)
        for (int x = 0; x < t.w; x++) {
            float dx = (x + 0.5f) / t.w - 0.5f, dy = (y + 0.5f) / t.h - 0.5f;
            float d = std::sqrt(dx * dx + dy * dy) * 2.0f; // 0 center, 1 edge
            float a = d >= 1.0f ? 0.0f : (1.0f - d * d);   // soft falloff
            size_t i = ((size_t)y * t.w + x) * 4;
            t.px[i] = t.px[i + 1] = t.px[i + 2] = 255;
            t.px[i + 3] = (uint8_t)(a * 255.0f);
        }
    textures_.push_back(std::move(t));
    return (int)textures_.size() - 1;
}

bool Gfx::init(int renderScale) {
    if (renderScale < 1 || renderScale > MAX_RENDER_SCALE) return false;
    return initTarget(SCREEN_W * renderScale, SCREEN_H * renderScale, false);
}

bool Gfx::initNative(int width, int height) {
    return initTarget(width, height, true);
}

bool Gfx::resizeNative(int width, int height) {
    if (!nativeTarget_ || !validFrameSize(width, height)) return false;
    if (width == frameW_ && height == frameH_) return true;
    // initTarget reserved both maximum bounded allocations once. Resizing a
    // native window never reallocates or retains a series of old framebuffers.
    fb_.resize(size_t(width) * height * 4);
    depth_.resize(size_t(width) * height);
    frameW_ = width; frameH_ = height;
    renderScale_ = float(width) / SCREEN_W;
    return true;
}

bool Gfx::initTarget(int width, int height, bool native) {
    if (!validFrameSize(width, height)) return false;
    try {
        nativeTarget_ = native;
        frameW_ = width; frameH_ = height;
        renderScale_ = float(width) / SCREEN_W;
        if (native) {
            fb_.reserve(MAX_FRAME_PIXELS * 4);
            depth_.reserve(MAX_FRAME_PIXELS);
        }
        fb_.assign((size_t)frameW_ * frameH_ * 4, 0);
        depth_.assign((size_t)frameW_ * frameH_, 1.0f);
        depthNeedsClear_ = false;
        textures_.clear(); meshes_.clear(); quads_.clear();
        Tex white;
        white.w = white.h = 1;
        white.nearest = true; // 1x1: bilinear's 4 taps are identical, skip them
        white.opaque = true;
        white.px = {255, 255, 255, 255};
        textures_.push_back(std::move(white));
        whiteTex_ = 0;
        fontTex_ = makeFontTexture();
        shadowTex_ = makeShadowTexture();
        setCamera({0, 3, 6}, {0, 0, 0}, 55.0f);
        return true;
    } catch (const std::bad_alloc&) {
        *this = Gfx{};
        return false;
    }
}

void Gfx::beginFrame() {
    lastDrawCount_ = 0;
    drawRecords_.clear();
    if (fb_.empty()) { quads_.clear(); depthNeedsClear_ = false; return; }
    if (painted2D_ && rowWorkers_ && frameW_*frameH_ >= 400*240) {
        rowWorkers_->run(frameH_, [](void* context,int y0,int y1) {
            auto& g=*static_cast<Gfx*>(context);
            std::memset(g.fb_.data()+size_t(y0)*g.frameW_*4,0,size_t(y1-y0)*g.frameW_*4);
        },this);
    } else std::memset(fb_.data(), 0, fb_.size());
    if (painted2D_) depthNeedsClear_ = true;
    else { std::fill(depth_.begin(), depth_.end(), 1.0f); depthNeedsClear_ = false; }
    quads_.clear();
}

void Gfx::clear(float r, float g, float b) {
    if (fb_.empty()) return;
    uint8_t cr = (uint8_t)(std::min(std::max(r, 0.0f), 1.0f) * 255);
    uint8_t cg = (uint8_t)(std::min(std::max(g, 0.0f), 1.0f) * 255);
    uint8_t cb = (uint8_t)(std::min(std::max(b, 0.0f), 1.0f) * 255);
    struct Clear { Gfx* gfx; uint8_t pixel[4]; } job{this,{cr,cg,cb,255}};
    const auto work=[](void* context,int y0,int y1) {
        const auto& j=*static_cast<Clear*>(context);
        uint8_t* start=j.gfx->fb_.data()+size_t(y0)*j.gfx->frameW_*4;
        const size_t length=size_t(y1-y0)*j.gfx->frameW_*4;
        for (size_t i=0;i<length;i+=4) std::memcpy(start+i,j.pixel,4);
    };
    if (painted2D_ && rowWorkers_ && frameW_*frameH_ >= 400*240)
        rowWorkers_->run(frameH_,work,&job);
    else work(&job,0,frameH_);
    if (painted2D_) depthNeedsClear_ = true;
    else { std::fill(depth_.begin(), depth_.end(), 1.0f); depthNeedsClear_ = false; }
}

void Gfx::clearSky(float r0, float g0, float b0, float r1, float g1, float b1) {
    if (fb_.empty() || frameH_ <= 0) return;
    auto clamp01 = [](float v) { return std::min(std::max(v, 0.0f), 1.0f); };
    r0 = clamp01(r0); g0 = clamp01(g0); b0 = clamp01(b0);
    r1 = clamp01(r1); g1 = clamp01(g1); b1 = clamp01(b1);
    for (int y = 0; y < frameH_; ++y) {
        const float t = frameH_ > 1 ? float(y) / float(frameH_ - 1) : 0.0f;
        const float s = t * t * (3.0f - 2.0f * t);
        const uint8_t px[4] = {
            uint8_t((r0 + (r1 - r0) * s) * 255.0f),
            uint8_t((g0 + (g1 - g0) * s) * 255.0f),
            uint8_t((b0 + (b1 - b0) * s) * 255.0f),
            255
        };
        uint8_t* row = fb_.data() + size_t(y) * frameW_ * 4;
        for (int x = 0; x < frameW_; ++x) std::memcpy(row + size_t(x) * 4, px, 4);
    }
    if (painted2D_) depthNeedsClear_ = true;
    else { std::fill(depth_.begin(), depth_.end(), 1.0f); depthNeedsClear_ = false; }
}

void Gfx::setCamera(Vec3 eye, Vec3 target, float fovDeg) {
    skewTan_ = 0.0f;
    view_ = lookAt(eye, target, {0, 1, 0});
    proj_ = perspective(fovDeg, (float)SCREEN_W / SCREEN_H, 0.1f, 200.0f);
    vp_ = mul(proj_, view_); // cached: constant between camera calls
    (void)eye;
    camRight_ = {view_.m[0], view_.m[4], view_.m[8]};
    camUp_ = {view_.m[1], view_.m[5], view_.m[9]};
}

void Gfx::setCameraOblique(Vec3 eye, Vec3 target, float fovDeg, float skewDeg) {
    setCamera(eye, target, fovDeg);
    skewTan_ = skewDeg > 0.1f
        ? std::tan(std::min(50.0f, skewDeg) * 3.14159265f / 180.0f) * 0.36f
        : 0.0f;
}

void Gfx::setLight(Vec3 dir, float ambient) {
    lightDir_ = dir;
    ambient_ = ambient;
    useHemi_ = false;
}

void Gfx::setHemiLight(Vec3 dir, Vec3 sunCol, Vec3 groundCol) {
    lightDir_ = dir;
    sunCol_ = sunCol;
    groundCol_ = groundCol;
    ambient_ = (groundCol.x + groundCol.y + groundCol.z) / 3.0f;
    useHemi_ = true;
}

void Gfx::setPointLight(int i, Vec3 pos, float radius, Vec3 color) {
    if (i < 0 || i >= MAX_POINT_LIGHTS) return;
    pointLights_[i] = {pos, radius, color};
}

void Gfx::setFog(float start, float end, Vec3 color) {
    fogStart_ = start;
    fogEnd_ = end;
    fogColor_ = color;
}

// ------------------------------------------------------------------ meshes

int Gfx::makeMesh(const float* verts, int vertCount) {
    Mesh m;
    m.v.assign(verts, verts + (size_t)vertCount * VERT_FLOATS);
    meshes_.push_back(std::move(m));
    return (int)meshes_.size() - 1;
}

void Gfx::updateMesh(int meshId, const float* verts, int vertCount) {
    if (meshId < 0 || (size_t)meshId >= meshes_.size()) return;
    meshes_[(size_t)meshId].v.assign(verts, verts + (size_t)vertCount * VERT_FLOATS);
}

static void vtx(std::vector<float>& v, Vec3 p, Vec3 n, float u, float uvv) {
    v.insert(v.end(), {p.x, p.y, p.z, n.x, n.y, n.z, u, uvv, 1, 1, 1, 1});
}

int Gfx::makeCube() {
    std::vector<float> v;
    auto face = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 n) {
        const Vec3 p[6] = {a, b, c, a, c, d};
        const float uv[6][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 1}, {1, 0}, {0, 0}};
        for (int i = 0; i < 6; i++) vtx(v, p[i], n, uv[i][0], uv[i][1]);
    };
    const float h = 0.5f;
    face({-h,-h, h},{ h,-h, h},{ h, h, h},{-h, h, h},{0,0,1});
    face({ h,-h,-h},{-h,-h,-h},{-h, h,-h},{ h, h,-h},{0,0,-1});
    face({ h,-h, h},{ h,-h,-h},{ h, h,-h},{ h, h, h},{1,0,0});
    face({-h,-h,-h},{-h,-h, h},{-h, h, h},{-h, h,-h},{-1,0,0});
    face({-h, h, h},{ h, h, h},{ h, h,-h},{-h, h,-h},{0,1,0});
    face({-h,-h,-h},{ h,-h,-h},{ h,-h, h},{-h,-h, h},{0,-1,0});
    return makeMesh(v.data(), (int)v.size() / VERT_FLOATS);
}

int Gfx::makePlane(int segs) {
    if (segs < 1) segs = 1;
    std::vector<float> v;
    const Vec3 n{0, 1, 0};
    for (int i = 0; i < segs; i++)
        for (int j = 0; j < segs; j++) {
            float x0 = -0.5f + (float)i / segs, x1 = x0 + 1.0f / segs;
            float z0 = -0.5f + (float)j / segs, z1 = z0 + 1.0f / segs;
            float u0 = x0 + 0.5f, u1 = x1 + 0.5f;
            float t0 = z0 + 0.5f, t1 = z1 + 0.5f;
            vtx(v, {x0, 0, z0}, n, u0, t0);
            vtx(v, {x0, 0, z1}, n, u0, t1);
            vtx(v, {x1, 0, z1}, n, u1, t1);
            vtx(v, {x0, 0, z0}, n, u0, t0);
            vtx(v, {x1, 0, z1}, n, u1, t1);
            vtx(v, {x1, 0, z0}, n, u1, t0);
        }
    return makeMesh(v.data(), (int)v.size() / VERT_FLOATS);
}

int Gfx::makeSphere(int seg) {
    if (seg < 3) seg = 3;
    const int rings = seg, slices = seg * 2;
    const float PI = 3.14159265f;
    auto point = [&](int r, int s, Vec3& p, float& u, float& v2) {
        float phi = PI * r / rings;
        float theta = 2 * PI * s / slices;
        p = {0.5f * std::sin(phi) * std::cos(theta), 0.5f * std::cos(phi),
             0.5f * std::sin(phi) * std::sin(theta)};
        u = (float)s / slices;
        v2 = (float)r / rings;
    };
    std::vector<float> v;
    for (int r = 0; r < rings; r++)
        for (int s = 0; s < slices; s++) {
            Vec3 p00, p01, p10, p11;
            float u00, v00, u01, v01, u10, v10, u11, v11;
            point(r, s, p00, u00, v00);
            point(r + 1, s, p01, u01, v01);
            point(r, s + 1, p10, u10, v10);
            point(r + 1, s + 1, p11, u11, v11);
            vtx(v, p00, norm(p00), u00, v00);
            vtx(v, p01, norm(p01), u01, v01);
            vtx(v, p11, norm(p11), u11, v11);
            vtx(v, p00, norm(p00), u00, v00);
            vtx(v, p11, norm(p11), u11, v11);
            vtx(v, p10, norm(p10), u10, v10);
        }
    return makeMesh(v.data(), (int)v.size() / VERT_FLOATS);
}

int Gfx::makeCylinder(int seg) {
    if (seg < 3) seg = 3;
    const float PI = 3.14159265f, h = 0.5f, r = 0.5f;
    std::vector<float> v;
    for (int s = 0; s < seg; s++) {
        float a0 = 2 * PI * s / seg, a1 = 2 * PI * (s + 1) / seg;
        Vec3 n0{std::cos(a0), 0, std::sin(a0)}, n1{std::cos(a1), 0, std::sin(a1)};
        Vec3 b0{r * n0.x, -h, r * n0.z}, b1{r * n1.x, -h, r * n1.z};
        Vec3 t0{r * n0.x, h, r * n0.z}, t1{r * n1.x, h, r * n1.z};
        float u0 = (float)s / seg, u1 = (float)(s + 1) / seg;
        vtx(v, b0, n0, u0, 1); vtx(v, t0, n0, u0, 0); vtx(v, t1, n1, u1, 0);
        vtx(v, b0, n0, u0, 1); vtx(v, t1, n1, u1, 0); vtx(v, b1, n1, u1, 1);
        vtx(v, {0, h, 0}, {0, 1, 0}, .5f, .5f);
        vtx(v, t1, {0, 1, 0}, .5f + n1.x / 2, .5f + n1.z / 2);
        vtx(v, t0, {0, 1, 0}, .5f + n0.x / 2, .5f + n0.z / 2);
        vtx(v, {0, -h, 0}, {0, -1, 0}, .5f, .5f);
        vtx(v, b0, {0, -1, 0}, .5f + n0.x / 2, .5f + n0.z / 2);
        vtx(v, b1, {0, -1, 0}, .5f + n1.x / 2, .5f + n1.z / 2);
    }
    return makeMesh(v.data(), (int)v.size() / VERT_FLOATS);
}

int Gfx::makeCone(int seg) {
    if (seg < 3) seg = 3;
    const float PI = 3.14159265f, h = 0.5f, r = 0.5f;
    std::vector<float> v;
    const Vec3 apex{0, h, 0};
    for (int s = 0; s < seg; s++) {
        float a0 = 2 * PI * s / seg, a1 = 2 * PI * (s + 1) / seg;
        Vec3 d0{std::cos(a0), 0, std::sin(a0)}, d1{std::cos(a1), 0, std::sin(a1)};
        Vec3 b0{r * d0.x, -h, r * d0.z}, b1{r * d1.x, -h, r * d1.z};
        // slant normal from d/dtheta x d/dy: (cos t, r/(2h), sin t)
        auto sn = [&](Vec3 d) { return norm({d.x, r / (2 * h), d.z}); };
        vtx(v, b0, sn(d0), (float)s / seg, 1);
        vtx(v, apex, sn(norm({d0.x + d1.x, 0, d0.z + d1.z})),
            (s + 0.5f) / seg, 0);
        vtx(v, b1, sn(d1), (float)(s + 1) / seg, 1);
        vtx(v, {0, -h, 0}, {0, -1, 0}, .5f, .5f);
        vtx(v, b0, {0, -1, 0}, .5f + d0.x / 2, .5f + d0.z / 2);
        vtx(v, b1, {0, -1, 0}, .5f + d1.x / 2, .5f + d1.z / 2);
    }
    return makeMesh(v.data(), (int)v.size() / VERT_FLOATS);
}

// ------------------------------------------------------- the 3D pipeline

// Clip a polygon against the near plane (w >= eps) in clip space,
// interpolating every attribute linearly — correct in clip space.
static int clipNear(Gfx::PVert* in, int n, Gfx::PVert* out) {
    const float EPS = 1e-3f;
    int m = 0;
    for (int i = 0; i < n; i++) {
        const Gfx::PVert& a = in[i];
        const Gfx::PVert& b = in[(i + 1) % n];
        bool ain = a.w >= EPS, bin = b.w >= EPS;
        if (ain) out[m++] = a;
        if (ain != bin) {
            float t = (EPS - a.w) / (b.w - a.w);
            Gfx::PVert v;
            v.x = a.x + (b.x - a.x) * t;
            v.y = a.y + (b.y - a.y) * t;
            v.z = a.z + (b.z - a.z) * t;
            v.w = EPS;
            v.u = a.u + (b.u - a.u) * t;
            v.v = a.v + (b.v - a.v) * t;
            v.r = a.r + (b.r - a.r) * t;
            v.g = a.g + (b.g - a.g) * t;
            v.b = a.b + (b.b - a.b) * t;
            v.a = a.a + (b.a - a.a) * t;
            v.fog = a.fog + (b.fog - a.fog) * t;
            out[m++] = v;
        }
    }
    return m;
}

void Gfx::rasterTri(const PVert& A, const PVert& B, const PVert& C,
                    const Tex* tex, const TexClamp& uvClamp,
                    RasterMode mode) {
    // to screen space; keep 1/w for perspective-correct interpolation
    struct SV { float x, y, z, iw, u, v, r, g, b, a, fog; };
    auto toScreen = [this](const PVert& p, SV& s) {
        float iw = 1.0f / p.w;
        s.x = (p.x * iw * 0.5f + 0.5f) * frameW_;
        s.y = (1.0f - (p.y * iw * 0.5f + 0.5f)) * frameH_;
        s.z = p.z * iw;                 // NDC z, affine in screen space
        s.iw = iw;
        s.u = p.u * iw; s.v = p.v * iw; // attrs pre-divided by w
        s.r = p.r * iw; s.g = p.g * iw; s.b = p.b * iw; s.a = p.a * iw;
        s.fog = p.fog * iw;
    };
    SV a, b, c;
    toScreen(A, a); toScreen(B, b); toScreen(C, c);

    float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::fabs(area) < 1e-6f) return;  // degenerate
    if (area < 0) { std::swap(b, c); area = -area; } // canonical winding
    float invArea = 1.0f / area;
    // Boundary ownership: a pixel exactly on an edge belongs to exactly ONE
    // of two triangles sharing it (else translucent quads double-blend a
    // seam down their diagonal). Include the boundary only for edges going
    // +y, or exactly horizontal going -x.
    auto owns = [](const SV& p, const SV& q) {
        float dy = q.y - p.y;
        return dy > 0 || (dy == 0 && q.x - p.x < 0);
    };
    const bool own0 = owns(b, c), own1 = owns(c, a), own2 = owns(a, b);

    int x0 = std::max(0, (int)std::floor(std::min({a.x, b.x, c.x})));
    int x1 = std::min(frameW_ - 1, (int)std::ceil(std::max({a.x, b.x, c.x})));
    int y0 = std::max(0, (int)std::floor(std::min({a.y, b.y, c.y})));
    int y1 = std::min(frameH_ - 1, (int)std::ceil(std::max({a.y, b.y, c.y})));
    if (x0 > x1 || y0 > y1) return;

    auto edge = [](const SV& p, const SV& q, float px, float py) {
        return (q.x - p.x) * (py - p.y) - (q.y - p.y) * (px - p.x);
    };

    for (int y = y0; y <= y1; y++) {
        float py = y + 0.5f;
        uint8_t* row = &fb_[((size_t)y * frameW_ + x0) * 4];
        float* drow = &depth_[(size_t)y * frameW_ + x0];
        for (int x = x0; x <= x1; x++, row += 4, drow++) {
            float px = x + 0.5f;
            float w0 = edge(b, c, px, py);
            float w1 = edge(c, a, px, py);
            float w2 = edge(a, b, px, py);
            if ((w0 < 0 || (w0 == 0 && !own0)) ||
                (w1 < 0 || (w1 == 0 && !own1)) ||
                (w2 < 0 || (w2 == 0 && !own2)))
                continue;
            float b0 = w0 * invArea, b1 = w1 * invArea, b2 = w2 * invArea;

            float z = b0 * a.z + b1 * b.z + b2 * c.z;
            if (z < -1.0f || z > 1.0f) continue;
            float zd = z * 0.5f + 0.5f;
            if (zd >= *drow) continue;   // depth test (less)

            float iw = b0 * a.iw + b1 * b.iw + b2 * c.iw;
            float wr = 1.0f / iw;
            float u = (b0 * a.u + b1 * b.u + b2 * c.u) * wr;
            float v = (b0 * a.v + b1 * b.v + b2 * c.v) * wr;
            float cr = (b0 * a.r + b1 * b.r + b2 * c.r) * wr;
            float cg = (b0 * a.g + b1 * b.g + b2 * c.g) * wr;
            float cb = (b0 * a.b + b1 * b.b + b2 * c.b) * wr;
            float ca = (b0 * a.a + b1 * b.a + b2 * c.a) * wr;
            float fog = (b0 * a.fog + b1 * b.fog + b2 * c.fog) * wr;

            float t[4] = {1, 1, 1, 1};
            if (tex) sampleTex(tex, u, v, uvClamp, t);
            float R = t[0] * cr, G = t[1] * cg, B = t[2] * cb;
            float Aa = t[3] * ca;

            if (mode == M_OPAQUE) {
                if (Aa < 0.5f) continue;             // alpha test
                R = R + (fogColor_.x - R) * fog;
                G = G + (fogColor_.y - G) * fog;
                B = B + (fogColor_.z - B) * fog;
                row[0] = to8(R);
                row[1] = to8(G);
                row[2] = to8(B);
                row[3] = 255;
                *drow = zd;                          // depth write
            } else {                                 // M_DECAL: blend, no zwrite
                if (Aa <= 0.004f) continue;
                if (Aa > 1) Aa = 1;
                row[0] = (uint8_t)(to8(R) * Aa + row[0] * (1 - Aa));
                row[1] = (uint8_t)(to8(G) * Aa + row[1] * (1 - Aa));
                row[2] = (uint8_t)(to8(B) * Aa + row[2] * (1 - Aa));
            }
        }
    }
}

// Transform + light + clip + rasterize a vertex stream. verts2/lerpT tween
// between two keyframes (drawMeshLerp); verts2 == nullptr means no tween.
void Gfx::emitTriangles(const float* verts, int vertCount, const float* verts2,
                        float lerpT, int tex, const Mat4& model, float r,
                        float g, float b, bool unlit, RasterMode mode,
                        const float* uvRect) {
    if (depthNeedsClear_) {
        std::fill(depth_.begin(), depth_.end(), 1.0f);
        depthNeedsClear_ = false;
    }
    const Tex* T = tex >= 0 ? texFor(tex) : nullptr;
    TexClamp tc{0, 0, 0, 0};
    if (T)
        tc = uvRect ? texClampFor(T, uvRect[0], uvRect[1], uvRect[2], uvRect[3])
                    : texClampFor(T, 0, 0, 1, 1);
    // constant for the whole draw call — never renormalize per vertex
    const Vec3 L = norm({-lightDir_.x, -lightDir_.y, -lightDir_.z});
    bool fogOn = fogEnd_ > fogStart_;

    PVert tri[3];
    for (int i = 0; i + 2 < vertCount; i += 3) {
        for (int k = 0; k < 3; k++) {
            const float* vv = &verts[(size_t)(i + k) * VERT_FLOATS];
            float p[3] = {vv[0], vv[1], vv[2]};
            float nrm[3] = {vv[3], vv[4], vv[5]};
            if (verts2) {
                const float* v2 = &verts2[(size_t)(i + k) * VERT_FLOATS];
                for (int j = 0; j < 3; j++) {
                    p[j] += (v2[j] - p[j]) * lerpT;
                    nrm[j] += (v2[3 + j] - nrm[j]) * lerpT;
                }
            }
            PVert& o = tri[k];
            // world position first so ALBW oblique skew applies identically to WebGL2
            float wx = model.m[0] * p[0] + model.m[4] * p[1] + model.m[8] * p[2] + model.m[12];
            float wy = model.m[1] * p[0] + model.m[5] * p[1] + model.m[9] * p[2] + model.m[13];
            float wz = model.m[2] * p[0] + model.m[6] * p[1] + model.m[10] * p[2] + model.m[14];
            if (skewTan_ > 0.001f && wy > 0.0f) {
                wz -= wy * skewTan_;
            }
            // clip position from skewed world position
            o.x = vp_.m[0] * wx + vp_.m[4] * wy + vp_.m[8] * wz + vp_.m[12];
            o.y = vp_.m[1] * wx + vp_.m[5] * wy + vp_.m[9] * wz + vp_.m[13];
            o.z = vp_.m[2] * wx + vp_.m[6] * wy + vp_.m[10] * wz + vp_.m[14];
            o.w = vp_.m[3] * wx + vp_.m[7] * wy + vp_.m[11] * wz + vp_.m[15];
            o.u = vv[6];
            o.v = vv[7];
            float lr = 1, lg = 1, lb = 1;
            if (!unlit) {
                float nx = model.m[0] * nrm[0] + model.m[4] * nrm[1] + model.m[8] * nrm[2];
                float ny = model.m[1] * nrm[0] + model.m[5] * nrm[1] + model.m[9] * nrm[2];
                float nz = model.m[2] * nrm[0] + model.m[6] * nrm[1] + model.m[10] * nrm[2];
                float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (nl > 1e-6f) { nx /= nl; ny /= nl; nz /= nl; }
                if (useHemi_) {
                    float ndl = std::clamp((nx * L.x + ny * L.y + nz * L.z) * 0.72f + 0.28f, 0.0f, 1.0f);
                    float s = ndl * ndl * (3.0f - 2.0f * ndl);
                    lr = groundCol_.x + (sunCol_.x - groundCol_.x) * s + 0.06f * (1.0f - s);
                    lg = groundCol_.y + (sunCol_.y - groundCol_.y) * s + 0.08f * (1.0f - s);
                    lb = groundCol_.z + (sunCol_.z - groundCol_.z) * s + 0.10f * (1.0f - s);
                } else {
                    float d = std::max(nx * L.x + ny * L.y + nz * L.z, 0.0f);
                    lr = lg = lb = ambient_ + d;
                }
                for (int li = 0; li < MAX_POINT_LIGHTS; li++) {
                    const PointLight& P = pointLights_[li];
                    if (P.radius <= 0) continue;
                    float tx = P.pos.x - wx, ty = P.pos.y - wy, tz = P.pos.z - wz;
                    float dist = std::sqrt(tx * tx + ty * ty + tz * tz);
                    float att = 1.0f - dist / P.radius;
                    if (att <= 0) continue;
                    att *= att;
                    float nd = std::max((nx * tx + ny * ty + nz * tz) /
                                        std::max(dist, 1e-4f), 0.0f);
                    lr += P.color.x * nd * att;
                    lg += P.color.y * nd * att;
                    lb += P.color.z * nd * att;
                }
                lr = std::min(lr, 1.6f);
                lg = std::min(lg, 1.6f);
                lb = std::min(lb, 1.6f);
            }
            o.r = r * lr * vv[8];
            o.g = g * lg * vv[9];
            o.b = b * lb * vv[10];
            o.a = vv[11];
            if (fogOn) {
                float vd = -(view_.m[2] * wx + view_.m[6] * wy +
                             view_.m[10] * wz + view_.m[14]);
                float f = (vd - fogStart_) / (fogEnd_ - fogStart_);
                o.fog = f < 0 ? 0 : (f > 1 ? 1 : f);
            } else {
                o.fog = 0;
            }
        }
        // near clip (polygon may grow to 4 verts → fan)
        PVert clipped[8];
        int n = clipNear(tri, 3, clipped);
        for (int k = 1; k + 1 < n; k++)
            rasterTri(clipped[0], clipped[k], clipped[k + 1], T, tc, mode);
    }
}

void Gfx::drawMesh(int mesh, int tex, const Mat4& model, float r, float g,
                   float b) {
    if (mesh < 0 || mesh >= (int)meshes_.size()) return;
    const Mesh& m = meshes_[mesh];
    emitTriangles(m.v.data(), (int)m.v.size() / VERT_FLOATS, nullptr, 0, tex,
                  model, r, g, b, false, M_OPAQUE, nullptr);
}

void Gfx::drawMeshGlow(int mesh, int tex, const Mat4& model, float r, float g,
                       float b, float glow) {
    if (mesh < 0 || mesh >= (int)meshes_.size()) return;
    const Mesh& m = meshes_[mesh];
    const bool unlit = glow >= 0.45f;
    const float lift = 1.0f + std::clamp(glow, 0.0f, 1.0f) * 0.45f;
    emitTriangles(m.v.data(), (int)m.v.size() / VERT_FLOATS, nullptr, 0, tex,
                  model, r * lift, g * lift, b * lift, unlit, M_OPAQUE, nullptr);
}

void Gfx::drawTerrainSplatted(int mesh, int tGrass, int /*tDirt*/, int /*tStone*/, int /*tCliff*/) {
    if (mesh < 0 || mesh >= (int)meshes_.size()) return;
    const Mesh& src = meshes_[mesh];
    static std::vector<float> buf;
    buf = src.v;
    auto ss = [](float e0, float e1, float x) {
        float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    const size_t nVerts = buf.size() / VERT_FLOATS;
    for (size_t i = 0; i < nVerts; ++i) {
        float* vv = &buf[i * VERT_FLOATS];
        const float wx = vv[0] * 26.0f;
        const float wz = vv[2] * 26.0f;
        const float roadCurve = std::sin(wz * 0.22f) * 0.45f;
        const float dRoad = std::fabs(wx - roadCurve);
        const float wDirt = 1.0f - ss(1.15f, 2.05f, dRoad);
        const float dPlaza = std::hypot(wx, wz + 7.8f);
        const float wStone = (1.0f - ss(1.8f, 3.2f, dPlaza)) * 0.88f;
        const float wCliff = ss(5.9f, 7.1f, wx);
        // Sunlit emerald meadow -> golden dirt trail -> warm stone plaza -> terracotta cliff
        float cr = 0.56f, cg = 0.96f, cb = 0.44f;
        cr += (1.16f - cr) * wDirt; cg += (0.94f - cg) * wDirt; cb += (0.58f - cb) * wDirt;
        cr += (0.78f - cr) * wStone; cg += (0.82f - cg) * wStone; cb += (0.86f - cb) * wStone;
        cr += (1.02f - cr) * wCliff; cg += (0.56f - cg) * wCliff; cb += (0.34f - cb) * wCliff;
        // Subtle sunlit dapple along meadow edges
        const float dapple = 0.92f + 0.08f * std::sin(wx * 1.3f + wz * 1.1f);
        vv[8]  *= cr * dapple;
        vv[9]  *= cg * dapple;
        vv[10] *= cb * dapple;
    }
    const Mat4 model = scale(26.0f, 1.0f, 26.0f);
    emitTriangles(buf.data(), (int)nVerts, nullptr, 0, tGrass, model,
                  1.0f, 1.0f, 1.0f, false, M_OPAQUE, nullptr);
}

void Gfx::drawMeshLerp(int meshA, int meshB, float t, int tex,
                       const Mat4& model, float r, float g, float b) {
    if (meshA < 0 || meshA >= (int)meshes_.size() || meshB < 0 ||
        meshB >= (int)meshes_.size())
        return;
    const Mesh& a = meshes_[meshA];
    const Mesh& b2 = meshes_[meshB];
    if (a.v.size() != b2.v.size()) {
        std::fprintf(stderr,
                     "draw_lerp: meshes %d and %d have different vertex "
                     "counts (%zu vs %zu)\n",
                     meshA, meshB, a.v.size() / VERT_FLOATS,
                     b2.v.size() / VERT_FLOATS);
        return;
    }
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    emitTriangles(a.v.data(), (int)a.v.size() / VERT_FLOATS, b2.v.data(), t,
                  tex, model, r, g, b, false, M_OPAQUE, nullptr);
}

void Gfx::billboard(int tex, Vec3 pos, float w, float h, float u0, float v0,
                    float u1, float v1) {
    Vec3 fwd = norm(cross(camUp_, camRight_));
    Mat4 model;
    model.m[0] = camRight_.x * w; model.m[1] = camRight_.y * w;
    model.m[2] = camRight_.z * w;
    model.m[4] = camUp_.x * h; model.m[5] = camUp_.y * h;
    model.m[6] = camUp_.z * h;
    model.m[8] = fwd.x; model.m[9] = fwd.y; model.m[10] = fwd.z;
    model.m[12] = pos.x; model.m[13] = pos.y; model.m[14] = pos.z;
    const float P[6][2] = {{-.5f, -.5f}, {.5f, -.5f}, {.5f, .5f},
                           {-.5f, -.5f}, {.5f, .5f},  {-.5f, .5f}};
    const float UV[6][2] = {{u0, v1}, {u1, v1}, {u1, v0},
                            {u0, v1}, {u1, v0}, {u0, v0}};
    float qv[6 * VERT_FLOATS];
    for (int i = 0; i < 6; i++) {
        float* o = qv + (size_t)i * VERT_FLOATS;
        o[0] = P[i][0]; o[1] = P[i][1]; o[2] = 0;
        o[3] = 0; o[4] = 0; o[5] = 1;
        o[6] = UV[i][0]; o[7] = UV[i][1];
        o[8] = o[9] = o[10] = o[11] = 1;
    }
    const float uvRect[4] = {u0, v0, u1, v1}; // atlas cell: clamp taps to it
    emitTriangles(qv, 6, nullptr, 0, tex, model, 1, 1, 1, true, M_OPAQUE,
                  uvRect);
}

void Gfx::shadowBlob(Vec3 pos, float radius, float alpha) {
    // flat XZ decal: dark disc, alpha-blended, depth-tested but not written
    const float P[6][2] = {{-.5f, -.5f}, {.5f, -.5f}, {.5f, .5f},
                           {-.5f, -.5f}, {.5f, .5f},  {-.5f, .5f}};
    const float UV[6][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 1}, {1, 0}, {0, 0}};
    float qv[6 * VERT_FLOATS];
    for (int i = 0; i < 6; i++) {
        float* o = qv + (size_t)i * VERT_FLOATS;
        o[0] = P[i][0]; o[1] = 0; o[2] = P[i][1];
        o[3] = 0; o[4] = 1; o[5] = 0;
        o[6] = UV[i][0]; o[7] = UV[i][1];
        o[8] = o[9] = o[10] = 0;         // black
        o[11] = alpha;
    }
    Mat4 model = mul(translate(pos.x, pos.y, pos.z),
                     scale(radius * 2, 1, radius * 2));
    emitTriangles(qv, 6, nullptr, 0, shadowTex_, model, 1, 1, 1, true,
                  M_DECAL, nullptr);
}

float Gfx::sampleTerrainHeight(float x, float z, float amp, float freq, int seed) {
    auto ss = [](float e0, float e1, float v) -> float {
        float t = std::clamp((v - e0) / (e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    const float sx = float(seed) * 0.731f;
    const float sz = float(seed) * 1.193f;
    const float h1 = std::sin(x * freq + sx) * std::cos(z * freq + sz);
    const float h2 = 0.45f * std::sin((x * 1.9f - z * 1.3f) * freq + sx * 1.7f);
    const float h3 = 0.22f * std::cos((x * 0.6f + z * 2.4f) * freq - sz);
    const float base = (h1 + h2 + h3) * (amp / 1.67f);
    if (seed < 11) return base;

    const float wx = x * 26.0f;
    const float wz = z * 26.0f;

    if (seed == 11) {
        // Emerald Vale: real fluvial river valley, monumental north Sun Gate bluff,
        // western hillside + leveled cottage terrace, rolling meadow & compacted dirt trail.
        const float roadX = std::sin(wz * 0.22f) * 0.45f;
        const float dRoad = std::fabs(wx - roadX);
        const float roadFlat = 1.0f - ss(1.05f, 2.35f, dRoad);
        const float meadow = (std::sin(wx * 0.42f + 0.8f) * std::cos(wz * 0.38f - 0.5f)
                            + 0.45f * std::cos(wx * 0.78f - wz * 0.62f)) * 0.30f;
        // East riverbank drops cleanly below caustic water (y=0.08) into carved riverbed
        const float riverCut = ss(4.95f, 7.15f, wx) * 1.62f;
        // North Sun Gate terraced bluff rises toward temple entrance (z=-9.2)
        const float northBluff = ss(-5.0f, -9.8f, wz) * 1.12f;
        // Western sunlit hillside & forest rim
        const float westHill = ss(-3.4f, -7.2f, wx) * 0.80f + ss(-7.2f, -11.4f, wx) * 1.45f;
        // Subtle gentle south meadow rise flanking the wooden bridge
        const float southBank = ss(6.8f, 10.6f, wz) * (1.0f - ss(1.3f, 3.0f, std::fabs(wx))) * 0.0f
                              + ss(7.2f, 11.2f, wz) * ss(1.6f, 3.8f, std::fabs(wx)) * 0.75f;
        float h = 0.44f + (base + meadow) * (1.0f - roadFlat * 0.55f) - roadFlat * 0.14f
                + northBluff + westHill + southBank - riverCut;
        // Level foundation terrace under the courier cottage (-5.6, -2.6)
        const float dCot = std::hypot(wx + 5.6f, wz + 2.6f);
        const float cotPad = 1.0f - ss(1.85f, 3.25f, dCot);
        h = h + (0.78f - h) * cotPad;
        // Smooth flat pad for wooden bridge deck (0, 7.2)
        const float dBr = std::max(std::fabs(wx) / 1.7f, std::fabs(wz - 7.2f) / 1.55f);
        const float brPad = 1.0f - ss(0.85f, 1.45f, dBr);
        h = h + (0.36f - h) * brPad;
        return h;
    }

    // Overworld Zones 3..8 (seeds 13..18): sculpted amphitheater perimeter hills with carved portal passes!
    const float edgeX = ss(8.3f, 11.6f, std::fabs(wx));
    const float edgeZ = ss(8.3f, 11.6f, std::fabs(wz));
    const float rimRaw = std::max(edgeX, edgeZ);
    const float roll = (std::sin(wx * 0.36f + sx) * std::cos(wz * 0.34f + sz)
                      + 0.42f * std::sin(wx * 0.72f - wz * 0.65f + sx)) * 0.48f;

    if (seed == 13) {
        // Zone 3: Hearthhaven Village — sunlit cobblestone basin + northern sage terrace + grassy amphitheater rim
        const float passN = (wz < 0.0f) ? (1.0f - ss(2.2f, 4.0f, std::fabs(wx))) : 0.0f;
        const float passEW = (1.0f - ss(2.4f, 4.2f, std::fabs(wz - (wx > 0.0f ? 2.0f : 0.0f))));
        const float passSE = (wz > 0.0f && wx > 1.5f) ? (1.0f - ss(1.8f, 3.6f, std::fabs(wx - 4.5f))) : 0.0f;
        const float rim = rimRaw * (1.0f - std::max({passN, passEW, passSE}) * 0.88f);
        const float sageTerrace = ss(-3.4f, -6.2f, wz) * (1.0f - ss(2.4f, 4.4f, std::fabs(wx))) * 0.34f;
        const float plazaFlat = 1.0f - ss(5.5f, 8.2f, std::hypot(wx, wz));
        return 0.14f + roll * 0.25f * (1.0f - plazaFlat * 0.85f) + sageTerrace + rim * 2.35f;
    }
    if (seed == 14) {
        // Zone 4: Whispering Weald — mossy woodland knolls & fern hollows + forested perimeter ridges
        const float passNS = 1.0f - ss(2.2f, 4.0f, std::fabs(wx));
        const float rim = rimRaw * (1.0f - passNS * 0.88f);
        return 0.26f + roll * 1.15f + base * 0.6f + rim * 2.40f;
    }
    if (seed == 15) {
        // Zone 5: Sunsteppe Crags — stepped sedimentary sandstone canyon terraces!
        const float passNS = 1.0f - ss(2.2f, 4.0f, std::fabs(wx));
        const float rim = rimRaw * (1.0f - passNS * 0.90f);
        const float rawH = 0.22f + roll * 0.85f + rim * 2.65f;
        const float stepH = std::floor(rawH * 2.0f) * 0.5f + ss(0.15f, 0.85f, rawH * 2.0f - std::floor(rawH * 2.0f)) * 0.5f;
        return stepH;
    }
    if (seed == 16) {
        // Zone 6: Sapphire Marsh — carved shallow water basin (-0.28) with dry raised stepping islets (+0.48)!
        const float passE = (wx > 0.0f) ? (1.0f - ss(2.4f, 4.2f, std::fabs(wz))) : 0.0f;
        const float passN = (wz < 0.0f) ? (1.0f - ss(2.2f, 4.0f, std::fabs(wx))) : 0.0f;
        const float rim = rimRaw * (1.0f - std::max(passE, passN) * 0.88f);
        const float basin = (1.0f - ss(1.4f, 3.6f, std::fabs(wz + 1.0f))) * (1.0f - ss(6.2f, 8.6f, std::fabs(wx)));
        const float islet1 = (1.0f - ss(1.1f, 2.2f, std::hypot(wx + 2.8f, wz + 1.0f))) * 0.68f;
        const float islet2 = (1.0f - ss(1.1f, 2.2f, std::hypot(wx - 2.6f, wz + 1.2f))) * 0.68f;
        return 0.28f + roll * 0.55f - basin * 0.54f + islet1 + islet2 + rim * 1.95f;
    }
    if (seed == 17) {
        // Zone 7: Frostspire Ridge — wind-carved alpine snowdrifts & dramatic glacier ridge rim
        const float passNS = 1.0f - ss(2.4f, 4.2f, std::fabs(wx));
        const float rim = rimRaw * (1.0f - passNS * 0.88f);
        const float drift = std::sin(wx * 0.55f + wz * 0.28f) * 0.42f + std::cos(wz * 0.45f) * 0.25f;
        return 0.30f + drift + base * 0.5f + rim * 2.55f;
    }
    // Zone 8 (seed == 18): Ashen Undervale — volcanic basalt caldera bowl + sunken rift trenches
    const float passN = (wz < 0.0f) ? (1.0f - ss(2.2f, 4.0f, std::fabs(wx))) : 0.0f;
    const float passEW = 1.0f - ss(2.2f, 4.0f, std::fabs(wz));
    const float rim = rimRaw * (1.0f - std::max(passN, passEW) * 0.88f);
    const float rawV = 0.24f + roll * 0.72f + rim * 2.55f;
    return std::floor(rawV * 2.2f) / 2.2f + ss(0.18f, 0.82f, rawV * 2.2f - std::floor(rawV * 2.2f)) / 2.2f;
}

int Gfx::makeTerrain(int segs, float amp, float freq, int seed) {
    segs = std::clamp(segs, 4, 48);
    std::vector<float> v;
    v.reserve(size_t(segs) * segs * 6 * VERT_FLOATS);
    const float eps = 0.015f;
    auto pushPt = [&](float gx, float gz) {
        const float y = sampleTerrainHeight(gx, gz, amp, freq, seed);
        const float hx = sampleTerrainHeight(gx + eps, gz, amp, freq, seed) -
                         sampleTerrainHeight(gx - eps, gz, amp, freq, seed);
        const float hz = sampleTerrainHeight(gx, gz + eps, amp, freq, seed) -
                         sampleTerrainHeight(gx, gz - eps, amp, freq, seed);
        Vec3 n = norm({-hx, 2.0f * eps, -hz});
        const float tile = std::max(1.0f, float(segs) * 0.35f);
        const float u = (gx + 0.5f) * tile;
        const float tv = (gz + 0.5f) * tile;
        const float ao = std::clamp(0.84f + (amp > 0.001f ? (y / amp) * 0.16f : 0.0f), 0.65f, 1.05f);
        v.insert(v.end(), {gx, y, gz, n.x, n.y, n.z, u, tv, ao, ao, ao, 1.0f});
    };
    for (int i = 0; i < segs; ++i) {
        for (int j = 0; j < segs; ++j) {
            const float x0 = -0.5f + float(i) / segs;
            const float x1 = -0.5f + float(i + 1) / segs;
            const float z0 = -0.5f + float(j) / segs;
            const float z1 = -0.5f + float(j + 1) / segs;
            pushPt(x0, z0); pushPt(x0, z1); pushPt(x1, z1);
            pushPt(x0, z0); pushPt(x1, z1); pushPt(x1, z0);
        }
    }
    return makeMesh(v.data(), int(v.size()) / VERT_FLOATS);
}

void Gfx::drawArc3D(Vec3 pos, float rIn, float rOut, float a0, float a1,
                    float r, float g, float b, float a) {
    if (rOut <= rIn || a <= 0.001f) return;
    constexpr int kSegs = 16;
    std::vector<float> qv;
    qv.reserve(size_t(kSegs) * 6 * VERT_FLOATS);
    auto pushV = [&](float vx, float vz, float alpha) {
        qv.insert(qv.end(), {vx, 0.0f, vz, 0, 1, 0, 0.5f, 0.5f, r, g, b, alpha});
    };
    for (int i = 0; i < kSegs; ++i) {
        const float t0 = float(i) / kSegs;
        const float t1 = float(i + 1) / kSegs;
        const float ang0 = a0 + (a1 - a0) * t0;
        const float ang1 = a0 + (a1 - a0) * t1;
        // Soft taper at trailing end for crisp sword-slash motion feel
        const float w0 = std::abs(a1 - a0) < 6.0f ? (0.25f + 0.75f * t0) : 1.0f;
        const float w1 = std::abs(a1 - a0) < 6.0f ? (0.25f + 0.75f * t1) : 1.0f;
        const float c0 = std::cos(ang0), s0 = std::sin(ang0);
        const float c1 = std::cos(ang1), s1 = std::sin(ang1);
        pushV(c0 * rIn,  s0 * rIn,  a * w0 * 0.5f);
        pushV(c0 * rOut, s0 * rOut, a * w0);
        pushV(c1 * rOut, s1 * rOut, a * w1);
        pushV(c0 * rIn,  s0 * rIn,  a * w0 * 0.5f);
        pushV(c1 * rOut, s1 * rOut, a * w1);
        pushV(c1 * rIn,  s1 * rIn,  a * w1 * 0.5f);
    }
    Mat4 model = translate(pos.x, pos.y, pos.z);
    emitTriangles(qv.data(), int(qv.size()) / VERT_FLOATS, nullptr, 0,
                  whiteTex_, model, 1, 1, 1, true, M_DECAL, nullptr);
}

int Gfx::genTexture(int style, int seed, float r, float g, float b) {
    Tex t;
    t.w = 32; t.h = 32;
    t.nearest = false;
    t.repeat = true;
    t.opaque = true;
    t.px.resize(size_t(t.w) * t.h * 4);
    auto hash2 = [seed](int x, int y) -> float {
        uint32_t h = uint32_t(x * 374761393 + y * 668265263 + seed * 1442695041);
        h = (h ^ (h >> 13)) * 1274126177u;
        return float((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
    };
    auto clampU8 = [](float v) { return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            float n = hash2(x, y);
            float shade = 1.0f;
            float cr = r, cg = g, cb = b;
            switch (style) {
                case 0: { // Emerald grass meadow with blades & sunlit clover
                    float blade = ((x + y * 3) % 7 == 0 && n > 0.45f) ? 1.15f : 0.90f + n * 0.22f;
                    shade = blade;
                    if (n > 0.94f) { cr = std::min(1.0f, r * 1.3f); cg = std::min(1.0f, g * 1.18f); }
                    break;
                }
                case 1: { // Hylian carved stone brick masonry
                    int row = y / 8;
                    int bx = (x + (row & 1) * 8) % 16;
                    int by = y % 8;
                    bool mortar = (by == 0 || bx == 0);
                    bool bevel = (by == 1 || bx == 1);
                    shade = mortar ? 0.52f : (bevel ? 1.14f : (0.86f + n * 0.18f));
                    break;
                }
                case 2: { // Ancient courtyard flagstones
                    int gx = x % 16, gy = y % 16;
                    bool seam = (gx == 0 || gy == 0 || (gx == 8 && y >= 16) || (gy == 8 && x < 16));
                    shade = seam ? 0.58f : (0.88f + hash2(x / 8, y / 8) * 0.14f + n * 0.08f);
                    break;
                }
                case 3: { // Timber wood planks & grain
                    bool seam = (y % 8 == 0);
                    float grain = 0.88f + 0.16f * std::sin(float(x) * 0.5f + float(y / 8) * 2.1f) + n * 0.08f;
                    shade = seam ? 0.54f : grain;
                    break;
                }
                case 4: { // Shimmering water caustics
                    float w1 = std::sin(float(x) * 0.39f + std::sin(float(y) * 0.39f) * 1.6f);
                    float foam = w1 > 0.65f ? 0.28f : 0.0f;
                    cr = std::min(1.0f, r + foam * 0.8f);
                    cg = std::min(1.0f, g + foam * 0.9f);
                    cb = std::min(1.0f, b + foam);
                    shade = 0.85f + 0.15f * w1;
                    break;
                }
                case 5: { // Temple marble tile with gold inlay border
                    bool border = (x == 1 || y == 1 || x == 30 || y == 30);
                    bool chk = ((x / 16 + y / 16) & 1) == 0;
                    if (border) { cr = 0.92f; cg = 0.76f; cb = 0.36f; shade = 1.0f; }
                    else shade = (chk ? 1.02f : 0.84f) + (n - 0.5f) * 0.08f;
                    break;
                }
                case 6: { // Layered sunlit tree/bush foliage
                    float dx = float((x % 8) - 4), dy = float((y % 8) - 4);
                    float leaf = (dx * dx + dy * dy < 11.0f) ? 1.12f : 0.74f;
                    shade = leaf * (0.88f + n * 0.20f);
                    break;
                }
                default: { // Style 7: Obsidian sanctum rune stone
                    bool rune = ((x == 16 && y >= 6 && y <= 25) || (y == 16 && x >= 6 && x <= 25) ||
                                 (std::abs(x - 16) + std::abs(y - 16) == 9));
                    if (rune) { cr = 0.96f; cg = 0.42f; cb = 0.18f; shade = 1.15f; }
                    else shade = 0.78f + n * 0.22f;
                    break;
                }
            }
            size_t idx = size_t(y * 32 + x) * 4;
            t.px[idx + 0] = clampU8(cr * shade);
            t.px[idx + 1] = clampU8(cg * shade);
            t.px[idx + 2] = clampU8(cb * shade);
            t.px[idx + 3] = 255;
        }
    }
    textures_.push_back(std::move(t));
    return int(textures_.size()) - 1;
}

// -------------------------------------------------------------------- 2D

// Our own BMP reader — no SDL, works on every backend. Handles what asset
// tools actually emit: BITMAPINFOHEADER+, 24-bit BI_RGB and 32-bit
// BI_RGB/BI_BITFIELDS, bottom-up or top-down. Output is RGBA top-down.
namespace {

uint32_t bmpLe32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

int maskShift(uint32_t m) { // bit offset of a channel mask; 0 mask -> -1
    if (!m) return -1;
    int s = 0;
    while (!(m & 1)) { m >>= 1; s++; }
    return s;
}

bool loadBmpFile(const std::string& path, int& w, int& h,
                 std::vector<uint8_t>& rgba, bool& explicitAlpha) {
    explicitAlpha = false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size < 54 || size > 256 * 1024 * 1024) {
        std::fclose(f);
        return false;
    }
    std::vector<uint8_t> d((size_t)size);
    size_t got = std::fread(d.data(), 1, d.size(), f);
    std::fclose(f);
    if (got != d.size() || d[0] != 'B' || d[1] != 'M') return false;

    const uint32_t dataOff = bmpLe32(&d[10]);
    const uint32_t dibSize = bmpLe32(&d[14]);
    if (dibSize < 40) return false; // BITMAPINFOHEADER or newer only
    const int32_t bw = (int32_t)bmpLe32(&d[18]);
    const int32_t bhRaw = (int32_t)bmpLe32(&d[22]);
    const int bpp = d[28] | (d[29] << 8);
    const uint32_t comp = bmpLe32(&d[30]);
    const bool topDown = bhRaw < 0;
    const int bh = topDown ? -bhRaw : bhRaw;
    if (bw <= 0 || bh <= 0 || bw > 16384 || bh > 16384) return false;
    if (!((bpp == 24 && comp == 0) || (bpp == 32 && comp == 0) ||
          (bpp == 32 && comp == 3)))
        return false;

    // channel masks: BI_BITFIELDS stores them at file offset 54 (right
    // after the 40-byte header, and at the same place inside v4/v5
    // headers); plain 32-bit BI_RGB is BGRX by spec
    uint32_t mr = 0x00ff0000, mg = 0x0000ff00, mb = 0x000000ff, ma = 0;
    if (bpp == 32 && comp == 3) {
        if (d.size() < 66) return false;
        mr = bmpLe32(&d[54]);
        mg = bmpLe32(&d[58]);
        mb = bmpLe32(&d[62]);
        if (dibSize >= 56 && d.size() >= 70) ma = bmpLe32(&d[66]);
    }
    const int sr = maskShift(mr), sg = maskShift(mg), sb = maskShift(mb),
              sa = maskShift(ma);
    explicitAlpha = ma != 0;

    const size_t rowBytes = ((size_t)bw * (bpp / 8) + 3) & ~(size_t)3;
    if ((size_t)dataOff + rowBytes * bh > d.size()) return false;

    w = bw;
    h = bh;
    rgba.assign((size_t)bw * bh * 4, 255);
    for (int y = 0; y < bh; y++) {
        const uint8_t* row = &d[dataOff + rowBytes * (topDown ? y : bh - 1 - y)];
        uint8_t* out = &rgba[(size_t)y * bw * 4];
        if (bpp == 24) {
            for (int x = 0; x < bw; x++) { // BGR -> RGBA
                out[x * 4 + 0] = row[x * 3 + 2];
                out[x * 4 + 1] = row[x * 3 + 1];
                out[x * 4 + 2] = row[x * 3 + 0];
            }
        } else {
            for (int x = 0; x < bw; x++) {
                uint32_t v = bmpLe32(&row[x * 4]);
                out[x * 4 + 0] = (uint8_t)(sr >= 0 ? (v & mr) >> sr : 0);
                out[x * 4 + 1] = (uint8_t)(sg >= 0 ? (v & mg) >> sg : 0);
                out[x * 4 + 2] = (uint8_t)(sb >= 0 ? (v & mb) >> sb : 0);
                out[x * 4 + 3] = (uint8_t)(sa >= 0 ? (v & ma) >> sa : 255);
            }
        }
    }
    return true;
}

} // namespace

int Gfx::loadTexture(const std::string& bmpPath, int* outW, int* outH) {
    Tex t;
    bool explicitAlpha = false;
    if (!loadBmpFile(bmpPath, t.w, t.h, t.px, explicitAlpha)) {
        std::fprintf(stderr, "load_texture: cannot read %s\n",
                     bmpPath.c_str());
        return -1;
    }
    // Alpha-less retro BMPs key pure magenta; explicit RGBA owns every color.
    bool keyed = false;
    if (!explicitAlpha) for (size_t i = 0; i < t.px.size(); i += 4)
        if (t.px[i] == 255 && t.px[i + 1] == 0 && t.px[i + 2] == 255) {
            t.px[i + 3] = 0;
            keyed = true;
        }
    // Alpha-bleed: give transparent texels the RGB of their opaque
    // neighbors so bilinear sampling never pulls magenta into edges.
    if (keyed) {
        for (int pass = 0; pass < 4; pass++) {
            bool changed = false;
            std::vector<uint8_t> src = t.px;
            for (int y = 0; y < t.h; y++)
                for (int x = 0; x < t.w; x++) {
                    uint8_t* p = &t.px[((size_t)y * t.w + x) * 4];
                    if (p[3] != 0 || (p[0] != 255 || p[1] != 0 || p[2] != 255))
                        continue; // opaque, or already bled
                    int sr = 0, sg = 0, sb = 0, n = 0;
                    const int off[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                    for (auto& o : off) {
                        int nx = x + o[0], ny = y + o[1];
                        if (nx < 0 || ny < 0 || nx >= t.w || ny >= t.h)
                            continue;
                        const uint8_t* q = &src[((size_t)ny * t.w + nx) * 4];
                        bool qMagenta =
                            q[0] == 255 && q[1] == 0 && q[2] == 255;
                        if (q[3] != 0 || !qMagenta) {
                            sr += q[0]; sg += q[1]; sb += q[2]; n++;
                        }
                    }
                    if (n) {
                        p[0] = (uint8_t)(sr / n);
                        p[1] = (uint8_t)(sg / n);
                        p[2] = (uint8_t)(sb / n);
                        changed = true;
                    }
                }
            if (!changed) break;
        }
    }
    t.explicitAlpha = explicitAlpha;
    t.path = bmpPath;
    t.opaque = true;
    for (size_t i = 3; i < t.px.size(); i += 4)
        if (t.px[i] != 255) { t.opaque = false; break; }
    textures_.push_back(std::move(t));
    if (outW) *outW = textures_.back().w;
    if (outH) *outH = textures_.back().h;
    return (int)textures_.size() - 1;
}

int Gfx::loadImageFile(const std::string& path) {
    if (path.empty()) return -1;
#ifdef __APPLE__
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault, reinterpret_cast<const UInt8*>(path.c_str()),
        (CFIndex)path.size(), false);
    if (!url) return -1;
    CGImageSourceRef src = CGImageSourceCreateWithURL(url, nullptr);
    CFRelease(url);
    if (!src) return -1;
    CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
    CFRelease(src);
    if (!img) return -1;
    const size_t w = CGImageGetWidth(img);
    const size_t h = CGImageGetHeight(img);
    if (w == 0 || h == 0 || w > 4096 || h > 4096) { CGImageRelease(img); return -1; }
    Tex t;
    t.w = (int)w;
    t.h = (int)h;
    t.repeat = true;
    t.explicitAlpha = true;
    t.path = path;
    t.px.assign(w * h * 4, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(
        t.px.data(), w, h, 8, w * 4, cs,
        uint32_t(kCGImageAlphaPremultipliedLast) | uint32_t(kCGBitmapByteOrder32Big));
    CGColorSpaceRelease(cs);
    if (!ctx) { CGImageRelease(img); return -1; }
    CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), img);
    CGContextRelease(ctx);
    CGImageRelease(img);
    // Unpremultiply RGB for Lantern's straight-alpha pipeline
    t.opaque = true;
    for (size_t i = 0; i < t.px.size(); i += 4) {
        const uint8_t a = t.px[i + 3];
        if (a < 255) {
            t.opaque = false;
            if (a > 0) {
                t.px[i + 0] = (uint8_t)std::min(255, (int)t.px[i + 0] * 255 / a);
                t.px[i + 1] = (uint8_t)std::min(255, (int)t.px[i + 1] * 255 / a);
                t.px[i + 2] = (uint8_t)std::min(255, (int)t.px[i + 2] * 255 / a);
            }
        }
    }
    textures_.push_back(std::move(t));
    return (int)textures_.size() - 1;
#else
    return loadTexture(path, nullptr, nullptr);
#endif
}

void Gfx::drawSpriteRect(int tex, float x, float y, float w, float h, float alpha) {
    if (tex < 0 || tex >= (int)textures_.size()) return;
    pushQuad(tex, x, y, w, h, 0, 0, 1, 1, 1, 1, 1, alpha);
}

void Gfx::drawSpriteAtlas(int tex, int index, int cols, int rows,
                          float x, float y, float w, float h, float alpha) {
    if (tex < 0 || tex >= (int)textures_.size() || cols < 1 || rows < 1) return;
    const int cx = index % cols;
    const int cy = index / cols;
    const float u0 = float(cx) / float(cols);
    const float v0 = float(cy) / float(rows);
    const float u1 = float(cx + 1) / float(cols);
    const float v1 = float(cy + 1) / float(rows);
    pushQuad(tex, x, y, w, h, u0, v0, u1, v1, 1, 1, 1, alpha);
}

bool Gfx::textureHasAlpha(int tex) const {
    return tex >= 0 && tex < (int)textures_.size() && textures_[tex].explicitAlpha;
}

void Gfx::pushQuad(int tex, float x, float y, float w, float h, float u0,
                   float v0, float u1, float v1, float r, float g, float b,
                   float a) {
    Quad2D q;
    q.tex = tex;
    const float src[6][8] = {
        {x,     y,     u0, v0, r, g, b, a}, {x + w, y,     u1, v0, r, g, b, a},
        {x + w, y + h, u1, v1, r, g, b, a}, {x,     y,     u0, v0, r, g, b, a},
        {x + w, y + h, u1, v1, r, g, b, a}, {x,     y + h, u0, v1, r, g, b, a},
    };
    std::memcpy(q.v, src, sizeof src);
    // Only raster positions change density; logical geometry and UVs do not.
    // The scale-1 branch preserves the original floating-point operation path.
    if (renderScale_ != 1)
        for (auto& v : q.v) { v[0] *= renderScale_; v[1] *= renderScale_; }
    quads_.push_back(q);
    ++lastDrawCount_;
    if (recordDraws_) {
        const char* kind = tex == whiteTex_ ? "rect"
                         : tex == fontTex_  ? "font"
                         : tex == shadowTex_ ? "glow"
                         : "sprite";
        drawRecords_.push_back({kind, tex, x, y, w, h, u0, v0, u1, v1, r, g, b, a, false});
    }
}

void Gfx::pushQuadRot(int tex, float cx, float cy, float w, float h,
                      float rot, float u0, float v0, float u1, float v1,
                      float r, float g, float b, float a) {
    float c = std::cos(rot), s = std::sin(rot);
    auto px = [&](float dx, float dy, float* out) {
        out[0] = cx + dx * c - dy * s;
        out[1] = cy + dx * s + dy * c;
    };
    float hw = w / 2, hh = h / 2;
    float p0[2], p1[2], p2[2], p3[2];
    px(-hw, -hh, p0); px(hw, -hh, p1); px(hw, hh, p2); px(-hw, hh, p3);
    Quad2D q;
    q.tex = tex;
    const float src[6][8] = {
        {p0[0], p0[1], u0, v0, r, g, b, a}, {p1[0], p1[1], u1, v0, r, g, b, a},
        {p2[0], p2[1], u1, v1, r, g, b, a}, {p0[0], p0[1], u0, v0, r, g, b, a},
        {p2[0], p2[1], u1, v1, r, g, b, a}, {p3[0], p3[1], u0, v1, r, g, b, a},
    };
    std::memcpy(q.v, src, sizeof src);
    // Only raster positions change density; logical geometry and UVs do not.
    // The scale-1 branch preserves the original floating-point operation path.
    if (renderScale_ != 1)
        for (auto& v : q.v) { v[0] *= renderScale_; v[1] *= renderScale_; }
    quads_.push_back(q);
    ++lastDrawCount_;
    if (recordDraws_) {
        drawRecords_.push_back({"sprite_rot", tex, cx - hw, cy - hh, w, h, u0, v0, u1, v1, r, g, b, a, false, rot});
    }
}

void Gfx::rect(float x, float y, float w, float h, float r, float g, float b,
               float a) {
    pushQuad(whiteTex_, x, y, w, h, 0, 0, 1, 1, r, g, b, a);
}

void Gfx::sprite(int tex, float x, float y, float sx, float sy) {
    if (tex < 0 || tex >= (int)textures_.size()) return;
    const Tex& t = textures_[tex];
    pushQuad(tex, x, y, t.w * sx, t.h * sy, 0, 0, 1, 1, 1, 1, 1, 1);
}

void Gfx::spriteEx(int tex, float x, float y, float sx, float sy, float rot,
                   float r, float g, float b, float a) {
    if (tex < 0 || tex >= (int)textures_.size()) return;
    const Tex& t = textures_[tex];
    float w = t.w * sx, h = t.h * sy;
    float u0 = 0, u1 = 1, v0 = 0, v1 = 1;
    if (w < 0) { w = -w; u0 = 1; u1 = 0; }
    if (h < 0) { h = -h; v0 = 1; v1 = 0; }
    pushQuadRot(tex, x, y, w, h, rot, u0, v0, u1, v1, r, g, b, a);
}

void Gfx::spriteUV(int tex, float x, float y, float w, float h, float u0,
                   float v0, float u1, float v1) {
    if (tex < 0 || tex >= (int)textures_.size()) return;
    pushQuad(tex, x, y, w, h, u0, v0, u1, v1, 1, 1, 1, 1);
}

// like spriteUV but multiplies each texel by (r,g,b) — a per-sprite modulate
// (Godot-style tint); texel alpha still keys transparency. r/g/b clamp to >=0.
void Gfx::spriteUVTinted(int tex, float x, float y, float w, float h, float u0,
                         float v0, float u1, float v1, float r, float g,
                         float b) {
    if (tex < 0 || tex >= (int)textures_.size()) return;
    pushQuad(tex, x, y, w, h, u0, v0, u1, v1,
             r < 0 ? 0 : r, g < 0 ? 0 : g, b < 0 ? 0 : b, 1);
}

void Gfx::spriteGrounded(int tex, int frame, int cols, int rows,
                         float x, float feet, float w, float h,
                         float baseline, int dir,
                         float r, float g, float b, float lift) {
    if (tex < 0 || tex >= (int)textures_.size() || cols <= 0 || rows <= 0 ||
        w <= 0 || h <= 0 || frame < 0 || frame / cols >= rows ||
        baseline < 0 || baseline > h || baseline + lift < 0)
        return;
    for (float value : {x, feet, w, h, baseline, r, g, b, lift})
        if (!std::isfinite(value)) return;
    // Reject inverted/overflowed geometry before either half is queued. The
    // legacy rasterizer converts scaled bounds to int before clipping them.
    const float top = feet - baseline - lift, upper = baseline + lift;
    const float lower = h - baseline, fx = std::floor(x);
    if (!std::isfinite(upper) || !std::isfinite(h * (float)rows)) return;
    for (float position : {fx, fx + w, top, top + upper, feet, feet + lower}) {
        const double scaled = position * renderScale_;
        if (!std::isfinite(scaled) ||
            std::floor(scaled) < std::numeric_limits<int>::min() ||
            std::ceil(scaled) > std::numeric_limits<int>::max()) return;
    }
    const float fCols = (float)cols, fRows = (float)rows;
    const int col = frame % cols, row = frame / cols;
    float u0 = (float)col / fCols, u1 = (float)(col + 1) / fCols;
    if (dir < 0) std::swap(u0, u1);
    const float v0 = (float)row / fRows;
    const float soleV = v0 + baseline / (h * fRows);
    const float tr = r < 0 ? 0 : r, tg = g < 0 ? 0 : g, tb = b < 0 ? 0 : b;
    pushQuad(tex, fx, top, w, upper,
             u0, v0, u1, soleV, tr, tg, tb, 1);
    if (recordDraws_ && !drawRecords_.empty()) drawRecords_.back().grounded = true;
    pushQuad(tex, fx, feet, w, lower,
             u0, soleV, u1, v0 + 1.0f / fRows, tr, tg, tb, 1);
    if (recordDraws_ && !drawRecords_.empty()) drawRecords_.back().grounded = true;
}

void Gfx::glowRadial(float cx, float cy, float rx, float ry,
                     float r, float g, float b, float a) {
    if (shadowTex_ < 0 || rx <= 0 || ry <= 0 || a <= 0) return;
    const float tr = r < 0 ? 0 : r, tg = g < 0 ? 0 : g, tb = b < 0 ? 0 : b;
    const float ta = std::clamp(a, 0.0f, 1.0f);
    pushQuad(shadowTex_, cx - rx, cy - ry, rx * 2.0f, ry * 2.0f,
             0, 0, 1, 1, tr, tg, tb, ta);
}

void Gfx::print(const char* text, float x, float y, float r, float g, float b,
                float a, float advance, float height) {
    float cx = x;
    for (const char* p = text; *p; p++) {
        unsigned char c = (unsigned char)std::toupper((unsigned char)*p);
        if (c == '\n') {
            cx = x;
            y += height + 1;
            continue;
        }
        if (c >= 32 && c < 96 && c != 32) {
            int g8 = c - 32;
            float u0 = (g8 % 16) * 8 / 128.0f, v0 = (g8 / 16) * 8 / 32.0f;
            pushQuad(fontTex_, cx, y, advance, height, u0, v0, u0 + 8 / 128.0f,
                     v0 + 8 / 32.0f, r, g, b, a);
        }
        cx += advance;
    }
}

// affine 2D triangle with alpha blending (no depth) — HUD compositing
void Gfx::raster2DTri(const float* v0, const float* v1, const float* v2,
                      const Tex* tex, const TexClamp& uvClamp) {
    float minx = std::min({v0[0], v1[0], v2[0]});
    float maxx = std::max({v0[0], v1[0], v2[0]});
    float miny = std::min({v0[1], v1[1], v2[1]});
    float maxy = std::max({v0[1], v1[1], v2[1]});
    int x0 = std::max(0, (int)std::floor(minx));
    int x1 = std::min(frameW_ - 1, (int)std::ceil(maxx));
    int y0 = std::max(0, (int)std::floor(miny));
    int y1 = std::min(frameH_ - 1, (int)std::ceil(maxy));
    if (x0 > x1 || y0 > y1) return;

    float area = (v1[0] - v0[0]) * (v2[1] - v0[1]) -
                 (v1[1] - v0[1]) * (v2[0] - v0[0]);
    if (std::fabs(area) < 1e-6f) return;
    if (area < 0) { std::swap(v1, v2); area = -area; } // canonical winding
    float invArea = 1.0f / area;
    // same boundary-ownership rule as rasterTri: shared edges shade once
    auto owns = [](const float* p, const float* q) {
        float dy = q[1] - p[1];
        return dy > 0 || (dy == 0 && q[0] - p[0] < 0);
    };
    const bool own0 = owns(v1, v2), own1 = owns(v2, v0), own2 = owns(v0, v1);

    for (int y = y0; y <= y1; y++) {
        float py = y + 0.5f;
        uint8_t* row = &fb_[((size_t)y * frameW_ + x0) * 4];
        for (int x = x0; x <= x1; x++, row += 4) {
            float px = x + 0.5f;
            float w0 = (v2[0] - v1[0]) * (py - v1[1]) -
                       (v2[1] - v1[1]) * (px - v1[0]);
            float w1 = (v0[0] - v2[0]) * (py - v2[1]) -
                       (v0[1] - v2[1]) * (px - v2[0]);
            float w2 = (v1[0] - v0[0]) * (py - v0[1]) -
                       (v1[1] - v0[1]) * (px - v0[0]);
            if ((w0 < 0 || (w0 == 0 && !own0)) ||
                (w1 < 0 || (w1 == 0 && !own1)) ||
                (w2 < 0 || (w2 == 0 && !own2)))
                continue;
            float b0 = w0 * invArea, b1 = w1 * invArea, b2 = w2 * invArea;
            float u = b0 * v0[2] + b1 * v1[2] + b2 * v2[2];
            float v = b0 * v0[3] + b1 * v1[3] + b2 * v2[3];
            float t[4] = {1, 1, 1, 1};
            if (tex) sampleTex(tex, u, v, uvClamp, t);
            float R = t[0] * (b0 * v0[4] + b1 * v1[4] + b2 * v2[4]);
            float G = t[1] * (b0 * v0[5] + b1 * v1[5] + b2 * v2[5]);
            float B = t[2] * (b0 * v0[6] + b1 * v1[6] + b2 * v2[6]);
            float Aa = t[3] * (b0 * v0[7] + b1 * v1[7] + b2 * v2[7]);
            if (Aa <= 0.004f) continue;
            if (Aa > 1) Aa = 1;
            row[0] = (uint8_t)(to8(R) * Aa + row[0] * (1 - Aa));
            row[1] = (uint8_t)(to8(G) * Aa + row[1] * (1 - Aa));
            row[2] = (uint8_t)(to8(B) * Aa + row[2] * (1 - Aa));
        }
    }
}

// Ordinary sprites/text/rectangles have two triangles sharing the same axis-
// aligned bounding box. Visit that box once and reuse constant sprite tint.
// Keep the old weight arithmetic, ownership and blend evaluation: even tiny
// float differences can change a truncated8-bit result. The generic triangle
// routine remains the reference/fallback for every transformed quad.
bool Gfx::rasterAxisQuad(const Quad2D& q, const Tex* tex, const TexClamp& uvClamp) {
    if (!(q.v[0][0] == q.v[3][0] && q.v[0][1] == q.v[3][1] &&
          q.v[1][1] == q.v[0][1] && q.v[1][0] == q.v[2][0] &&
          q.v[2][0] == q.v[4][0] && q.v[2][1] == q.v[4][1] &&
          q.v[4][1] == q.v[5][1] && q.v[5][0] == q.v[0][0])) return false;
    struct Tri {
        const float* v[3];
        float dx[3], dy[3], ox[3], oy[3], invArea;
        bool own[3];
    } tri[2];
    for (int i = 0; i < 2; ++i) {
        auto& t = tri[i];
        t.v[0] = q.v[i*3]; t.v[1] = q.v[i*3+1]; t.v[2] = q.v[i*3+2];
        float area = (t.v[1][0]-t.v[0][0])*(t.v[2][1]-t.v[0][1])-
                     (t.v[1][1]-t.v[0][1])*(t.v[2][0]-t.v[0][0]);
        if (std::fabs(area) < 1e-6f) return true;
        if (area < 0) { std::swap(t.v[1],t.v[2]); area = -area; }
        t.invArea = 1.0f/area;
        for (int e = 0; e < 3; ++e) {
            const auto* p = t.v[(e+1)%3]; const auto* z = t.v[(e+2)%3];
            t.dx[e] = z[0]-p[0]; t.dy[e] = z[1]-p[1];
            t.ox[e] = p[0]; t.oy[e] = p[1];
            t.own[e] = t.dy[e] > 0 || (t.dy[e] == 0 && t.dx[e] < 0);
        }
    }
    const int x0 = std::max(0,int(std::floor(std::min(q.v[0][0],q.v[1][0]))));
    const int x1 = std::min(frameW_-1,int(std::ceil(std::max(q.v[0][0],q.v[1][0]))));
    const int y0 = std::max(0,int(std::floor(std::min(q.v[0][1],q.v[2][1]))));
    const int y1 = std::min(frameH_-1,int(std::ceil(std::max(q.v[0][1],q.v[2][1]))));
    if (x0 > x1 || y0 > y1) return true;
    const bool unitTint = q.v[0][4] == 1 && q.v[0][5] == 1 && q.v[0][6] == 1 && q.v[0][7] == 1;
    const bool white = q.tex == whiteTex_;
    for (int y = y0; y <= y1; ++y) {
        const float py = y+0.5f;
        uint8_t* row = &fb_[(size_t(y)*frameW_+x0)*4];
        for (int x = x0; x <= x1; ++x,row+=4) {
            const float px = x+0.5f;
            for (int i = 0; i < 2; ++i) {
                const auto& z = tri[i];
                const float w0 = z.dx[0]*(py-z.oy[0])-z.dy[0]*(px-z.ox[0]);
                const float w1 = z.dx[1]*(py-z.oy[1])-z.dy[1]*(px-z.ox[1]);
                const float w2 = z.dx[2]*(py-z.oy[2])-z.dy[2]*(px-z.ox[2]);
                if ((w0 < 0 || (w0 == 0 && !z.own[0])) ||
                    (w1 < 0 || (w1 == 0 && !z.own[1])) ||
                    (w2 < 0 || (w2 == 0 && !z.own[2]))) continue;
                const float b0 = w0*z.invArea, b1 = w1*z.invArea, b2 = w2*z.invArea;
                float sampled[4] = {1,1,1,1};
                if (tex && !white) {
                    const float u = b0*z.v[0][2]+b1*z.v[1][2]+b2*z.v[2][2];
                    const float v = b0*z.v[0][3]+b1*z.v[1][3]+b2*z.v[2][3];
                    sampleTex(tex,u,v,uvClamp,sampled);
                }
                float color[4];
                if (unitTint) {
                    const float sum = b0+b1+b2;
                    for (int c = 0; c < 4; ++c) color[c] = sampled[c]*sum;
                } else {
                    for (int c = 0; c < 4; ++c)
                        color[c] = sampled[c]*(b0*z.v[0][c+4]+b1*z.v[1][c+4]+b2*z.v[2][c+4]);
                }
                float alpha = color[3];
                if (alpha <= 0.004f) continue;
                if (alpha > 1) alpha = 1;
                row[0] = uint8_t(to8(color[0])*alpha+row[0]*(1-alpha));
                row[1] = uint8_t(to8(color[1])*alpha+row[1]*(1-alpha));
                row[2] = uint8_t(to8(color[2])*alpha+row[2]*(1-alpha));
            }
        }
    }
    return true;
}

bool Gfx::isPaintedAxis(const Quad2D& q) const {
    for (const auto& v : q.v) for (float f : v) if (!std::isfinite(f)) return false;
    if (!(q.v[0][0] == q.v[3][0] && q.v[0][1] == q.v[3][1] &&
          q.v[1][1] == q.v[0][1] && q.v[1][0] == q.v[2][0] &&
          q.v[2][0] == q.v[4][0] && q.v[2][1] == q.v[4][1] &&
          q.v[4][1] == q.v[5][1] && q.v[5][0] == q.v[0][0])) return false;
    // Constant tint and independent horizontal/vertical UVs are required.
    for (int i = 1; i < 6; ++i) for (int c = 4; c < 8; ++c)
        if (q.v[i][c] != q.v[0][c]) return false;
    return q.v[0][2] == q.v[5][2] && q.v[1][2] == q.v[2][2] &&
           q.v[0][3] == q.v[1][3] && q.v[2][3] == q.v[5][3];
}

Gfx::PixelRect Gfx::paintedBounds(const Quad2D& q) const {
    const float left = std::min(q.v[0][0], q.v[1][0]);
    const float right = std::max(q.v[0][0], q.v[1][0]);
    const float top = std::min(q.v[0][1], q.v[2][1]);
    const float bottom = std::max(q.v[0][1], q.v[2][1]);
    const float width = q.v[1][0]-q.v[0][0], height = q.v[2][1]-q.v[0][1];
    if (std::fabs(width*height) < 1e-6f || q.v[0][7] <= 0.004f) return {};
    // Legacy edge ownership is (left,right] x (top,bottom] at pixel centers.
    return {int(std::floor(std::clamp(left-0.5f, -1.0f, float(frameW_-1))))+1,
            int(std::floor(std::clamp(top-0.5f, -1.0f, float(frameH_-1))))+1,
            int(std::floor(std::clamp(right-0.5f, -1.0f, float(frameW_-1)))),
            int(std::floor(std::clamp(bottom-0.5f, -1.0f, float(frameH_-1))))};
}

void Gfx::rasterPaintedQuad(const Quad2D& q, const Tex* tex,
                          const TexClamp& c, int firstRow, int lastRow,
                          const PixelRect* occlusion) {
    const auto bounds = paintedBounds(q);
    const int x0=bounds.x0, x1=bounds.x1;
    const int y0=std::max(firstRow,bounds.y0), y1=std::min(lastRow-1,bounds.y1);
    if (x0 > x1 || y0 > y1) return;
    const bool hole = occlusion && occlusion->x0 <= x1 && occlusion->x1 >= x0 &&
                                  occlusion->y0 <= y1 && occlusion->y1 >= y0;
    const int skip0=hole?std::max(x0,occlusion->x0):0;
    const int skip1=hole?std::min(x1,occlusion->x1):-1;
    const bool allRows = hole && y0 >= occlusion->y0 && y1 <= occlusion->y1;
    if (allRows && skip0 == x0 && skip1 == x1) return;
    // Subtract exactly the later opaque rectangle. Each row has at most two
    // disjoint visible spans; absolute sample coordinates remain unchanged.
    const auto spans = [&](int y, auto draw) {
        if (hole && y >= occlusion->y0 && y <= occlusion->y1) {
            if (x0 < skip0) draw(x0,skip0-1);
            if (skip1 < x1) draw(skip1+1,x1);
        } else draw(x0,x1);
    };
    const float* tint = q.v[0]+4;
    auto byte = [](float value) { return uint8_t(std::clamp(value,0.0f,255.0f)); };
    if (!tex || q.tex == whiteTex_) {
        const uint8_t rgb[3] = {to8(tint[0]),to8(tint[1]),to8(tint[2])};
        const float alpha = std::min(tint[3],1.0f), inverse = 1-alpha;
        for (int y = y0; y <= y1; ++y) {
            spans(y,[&](int start,int end) {
                uint8_t* p = &fb_[(size_t(y)*frameW_+start)*4];
                if (alpha == 1) {
                    // Preserve framebuffer alpha: 2D has always written RGB only.
                    for (int x = start; x <= end; ++x,p+=4) {
                        p[0]=rgb[0]; p[1]=rgb[1]; p[2]=rgb[2];
                    }
                } else for (int x = start; x <= end; ++x,p+=4)
                    for (int k=0;k<3;++k) p[k]=uint8_t(rgb[k]*alpha+p[k]*inverse);
            });
        }
        return;
    }
    struct Tap { int x0, x1; float fraction; };
    std::array<Tap, MAX_FRAME_W> taps;
    const float width = q.v[1][0]-q.v[0][0], height = q.v[2][1]-q.v[0][1];
    const float du = (q.v[1][2]-q.v[0][2])/width;
    const float dv = (q.v[2][3]-q.v[0][3])/height;
    for (int x = x0; x <= x1; ++x) {
        if (allRows && x == skip0) { x=skip1; continue; }
        const float u = q.v[0][2]+((x+0.5f)-q.v[0][0])*du;
        const float fx = std::clamp(u*tex->w-(tex->nearest?0.0f:0.5f),float(c.x0-1),float(c.x1+1));
        const int ix = tex->nearest ? int(fx) : int(std::floor(fx));
        taps[x] = {std::clamp(ix,c.x0,c.x1)*4,std::clamp(ix+1,c.x0,c.x1)*4,fx-ix};
    }
    const bool opaque = tex->opaque && tint[3] >= 1;
    for (int y = y0; y <= y1; ++y) {
        const float v = q.v[0][3]+((y+0.5f)-q.v[0][1])*dv;
        const float fy = std::clamp(v*tex->h-(tex->nearest?0.0f:0.5f),float(c.y0-1),float(c.y1+1));
        const int iy = tex->nearest ? int(fy) : int(std::floor(fy));
        const float ay = fy-iy;
        const uint8_t* row0 = &tex->px[size_t(std::clamp(iy,c.y0,c.y1))*tex->w*4];
        const uint8_t* row1 = &tex->px[size_t(std::clamp(iy+1,c.y0,c.y1))*tex->w*4];
        spans(y,[&](int start,int end) {
        uint8_t* dst = &fb_[(size_t(y)*frameW_+start)*4];
        for (int x = start; x <= end; ++x,dst+=4) {
            const auto tap = taps[x];
            const auto* a = row0+tap.x0; const auto* b = row0+tap.x1;
            const auto* d = row1+tap.x0; const auto* e = row1+tap.x1;
            if (tex->nearest) {
                const float alpha = std::min(a[3]*(tint[3]/255.0f),1.0f);
                if (alpha <= 0.004f) continue;
                for (int k=0;k<3;++k) {
                    const auto color = byte(a[k]*tint[k]);
                    dst[k]=alpha==1?color:uint8_t(color*alpha+dst[k]*(1-alpha));
                }
                continue;
            }
            auto bilinear = [&](float aa,float bb,float dd,float ee) {
                const float hi=aa+(bb-aa)*tap.fraction, lo=dd+(ee-dd)*tap.fraction;
                return hi+(lo-hi)*ay;
            };
            if (opaque) {
                for (int k=0;k<3;++k) dst[k]=byte(bilinear(a[k],b[k],d[k],e[k])*tint[k]);
                continue;
            }
            const float sampledAlpha=bilinear(a[3],b[3],d[3],e[3]);
            const float alpha=std::min(sampledAlpha*(tint[3]/255.0f),1.0f);
            if (alpha <= 0.004f) continue;
            for (int k=0;k<3;++k) {
                const float color=bilinear(a[k]*a[3],b[k]*b[3],d[k]*d[3],e[k]*e[3])/sampledAlpha;
                const auto value=byte(color*tint[k]);
                dst[k]=alpha==1?value:uint8_t(value*alpha+dst[k]*(1-alpha));
            }
        }
        });
    }
}

void Gfx::paintedRange(size_t first, size_t last) {
    struct Job { Gfx* gfx; size_t first,last,occluder; PixelRect bounds; } job{this,first,last,last,{}};
    size_t largest=0;
    // One bounded occluder per contiguous axis range. Only the immutable
    // untextured builtin with alpha>=1 completely replaces earlier RGB;
    // destination alpha is preserved by every 2D command.
    for (size_t i=first+1;i<last;++i) {
        const auto& q=quads_[i];
        if (q.tex != whiteTex_ || whiteTex_ < 0 || q.v[0][7] < 1) continue;
        const auto b=paintedBounds(q);
        if (b.x0>b.x1 || b.y0>b.y1) continue;
        const size_t area=size_t(b.x1-b.x0+1)*(b.y1-b.y0+1);
        if (area>=largest) { largest=area; job.occluder=i; job.bounds=b; }
    }
    const auto work = [](void* context,int y0,int y1) {
        auto& j=*static_cast<Job*>(context);
        for (size_t i=j.first;i<j.last;++i) {
            const auto& q=j.gfx->quads_[i];
            const Tex* t=j.gfx->texFor(q.tex);
            const auto clamp=t?texClampFor(t,q.v[0][2],q.v[0][3],q.v[2][2],q.v[2][3]):TexClamp{};
            j.gfx->rasterPaintedQuad(q,t,clamp,y0,y1,i<j.occluder&&j.occluder<j.last?&j.bounds:nullptr);
        }
    };
    if (rowWorkers_ && frameW_*frameH_ >= 400*240)
        rowWorkers_->run(frameH_,work,&job);
    else work(&job,0,frameH_);
}

void Gfx::flush2D() {
    size_t first=0;
    if (painted2D_) {
        for (size_t i=0;i<quads_.size();++i) {
            if (isPaintedAxis(quads_[i])) continue;
            if (first<i) paintedRange(first,i);
            // Synchronize before a transformed quad; retain legacy triangle
            // coverage/order. Subsequent bands see its completed pixels.
            const auto& q=quads_[i];
            bool finite=true;
            for (const auto& v:q.v) for (float value:v) finite=finite&&std::isfinite(value);
            if (!finite) { first=i+1; continue; }
            const Tex* t=texFor(q.tex);
            const auto c=t?texClampFor(t,q.v[0][2],q.v[0][3],q.v[2][2],q.v[2][3]):TexClamp{};
            raster2DTri(q.v[0],q.v[1],q.v[2],t,c);
            raster2DTri(q.v[3],q.v[4],q.v[5],t,c);
            first=i+1;
        }
        if (first<quads_.size()) paintedRange(first,quads_.size());
        quads_.clear();
        return;
    }
    for (const Quad2D& q : quads_) {
        const Tex* t = texFor(q.tex);
        TexClamp tc{0, 0, 0, 0};
        if (t) // corners 0 and 2 carry the quad's full UV extent
            tc = texClampFor(t, q.v[0][2], q.v[0][3], q.v[2][2], q.v[2][3]);
        if (axisFastPath_ && rasterAxisQuad(q,t,tc)) continue;
        raster2DTri(q.v[0], q.v[1], q.v[2], t, tc);
        raster2DTri(q.v[3], q.v[4], q.v[5], t, tc);
    }
    quads_.clear();
}

void Gfx::endFrame() { flush2D(); }

void Gfx::reset() {
    meshes_.clear();
    quads_.clear();
    // keep the built-ins created by init(): white(0), font(1), shadow(2)
    if ((int)textures_.size() > shadowTex_ + 1)
        textures_.erase(textures_.begin() + shadowTex_ + 1, textures_.end());
}

void Gfx::screenshot(const std::string& bmpPath) {
    // our own writer: 24-bit bottom-up BI_RGB — opens everywhere
    const int rowBytes = (frameW_ * 3 + 3) & ~3;
    const uint32_t dataSize = (uint32_t)rowBytes * frameH_;
    uint8_t hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    const uint32_t fileSize = 54 + dataSize;
    std::memcpy(&hdr[2], &fileSize, 4);
    hdr[10] = 54;               // pixel data offset
    hdr[14] = 40;               // BITMAPINFOHEADER
    const int32_t bw = frameW_, bh = frameH_;
    std::memcpy(&hdr[18], &bw, 4);
    std::memcpy(&hdr[22], &bh, 4);
    hdr[26] = 1;                // planes
    hdr[28] = 24;               // bpp
    std::memcpy(&hdr[34], &dataSize, 4);
    FILE* f = std::fopen(bmpPath.c_str(), "wb");
    if (!f) {
        std::fprintf(stderr, "LANTERN_SHOT: cannot write %s\n",
                     bmpPath.c_str());
        return;
    }
    std::fwrite(hdr, 1, sizeof hdr, f);
    std::vector<uint8_t> row((size_t)rowBytes, 0);
    for (int y = frameH_ - 1; y >= 0; y--) { // bottom-up
        const uint8_t* src = &fb_[(size_t)y * frameW_ * 4];
        for (int x = 0; x < frameW_; x++) {  // RGBA -> BGR
            row[x * 3 + 0] = src[x * 4 + 2];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + 0];
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
    std::fprintf(stderr, "LANTERN_SHOT saved %s\n", bmpPath.c_str());
}

void Gfx::writeFrameJson(const std::string& jsonPath, long frameIndex) const {
    FILE* f = std::fopen(jsonPath.c_str(), "w");
    if (!f) {
        std::fprintf(stderr, "LANTERN_FRAME_JSON: cannot write %s\n",
                     jsonPath.c_str());
        return;
    }
    int rectCount = 0, spriteCount = 0, glowCount = 0, fontCount = 0;
    for (const auto& r : drawRecords_) {
        if (std::strcmp(r.kind, "rect") == 0) rectCount++;
        else if (std::strcmp(r.kind, "glow") == 0) glowCount++;
        else if (std::strcmp(r.kind, "font") == 0) fontCount++;
        else spriteCount++;
    }
    // Streams with an explicit classic locale keep JSON decimals independent
    // of both LC_NUMERIC and the process-wide C++ locale.
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed;
    const auto number = [&](float value, int precision) {
        if (std::isfinite(value)) out << std::setprecision(precision) << value;
        else out << "null";
    };
    const auto string = [&](const std::string& value) {
        constexpr char hex[] = "0123456789abcdef";
        out << '"';
        for (unsigned char c : value) {
            if (c == '"' || c == '\\') out << '\\';
            if (c < 32) out << "\\u00" << hex[c >> 4] << hex[c & 15];
            else out << char(c);
        }
        out << '"';
    };
    out << "{\"schema\":\"lantern.frame-scene.v1\",\"frame\":" << frameIndex
        << ",\"render_width\":" << frameW_ << ",\"render_height\":" << frameH_
        << ",\"draw_count\":" << drawRecords_.size()
        << ",\"rect_count\":" << rectCount << ",\"sprite_count\":" << spriteCount
        << ",\"glow_count\":" << glowCount << ",\"font_count\":" << fontCount
        << ",\"draws\":[";
    for (size_t i = 0; i < drawRecords_.size(); ++i) {
        const auto& r = drawRecords_[i];
        bool hasAlpha = false;
        std::string path;
        if (r.tex >= 0 && r.tex < (int)textures_.size()) {
            hasAlpha = textures_[r.tex].explicitAlpha;
            path = textures_[r.tex].path;
        }
        if (i > 0) out << ',';
        out << "{\"kind\":"; string(r.kind);
        out << ",\"tex\":" << r.tex << ",\"x\":"; number(r.x, 2);
        out << ",\"y\":"; number(r.y, 2);
        out << ",\"w\":"; number(r.w, 2);
        out << ",\"h\":"; number(r.h, 2);
        out << ",\"u0\":"; number(r.u0, 4);
        out << ",\"v0\":"; number(r.v0, 4);
        out << ",\"u1\":"; number(r.u1, 4);
        out << ",\"v1\":"; number(r.v1, 4);
        out << ",\"r\":"; number(r.r, 3);
        out << ",\"g\":"; number(r.g, 3);
        out << ",\"b\":"; number(r.b, 3);
        out << ",\"a\":"; number(r.a, 3);
        out << ",\"grounded\":" << (r.grounded ? "true" : "false")
            << ",\"explicit_alpha\":" << (hasAlpha ? "true" : "false")
            << ",\"tex_path\":";
        string(path);
        out << ",\"rotation\":"; number(r.rotation, 9);
        out << '}';
    }
    out << "]}\n";
    const std::string json = out.str();
    std::fwrite(json.data(), 1, json.size(), f);
    std::fclose(f);
    std::fprintf(stderr, "LANTERN_FRAME_JSON saved %s\n", jsonPath.c_str());
}

} // namespace lt

