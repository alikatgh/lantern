// gpu_tap.hpp — Zero-allocation binary render command stream for Lantern 1.0
// hardware GPU backends (WebGL2 / Metal / GLES3) alongside the deterministic
// software rasterizer fallback.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace lt {

enum GpuCmdOp : int {
    GPU_CLEAR         = 1,  // 3 floats: r,g,b
    GPU_SKY           = 2,  // 6 floats: r0,g0,b0,r1,g1,b1
    GPU_CAMERA        = 3,  // 8 floats: ex,ey,ez,tx,ty,tz,fov,skewDeg
    GPU_HEMI_LIGHT    = 4,  // 9 floats: dx,dy,dz,sr,sg,sb,gr,gg,gb
    GPU_TOON          = 5,  // 3 floats: steps,rim,spec
    GPU_POINT_LIGHT   = 6,  // 8 floats: slot,x,y,z,radius,r,g,b
    GPU_FOG           = 7,  // 5 floats: start,end,r,g,b
    GPU_DRAW          = 8,  // 17 floats: mesh,tex, x,y,z, rx,ry,rz, sx,sy,sz, r,g,b, aoBase,wind,glow
    GPU_TERRAIN_SPLAT = 9,  // 6 floats: mesh,tGrass,tDirt,tStone,tCliff,seed
    GPU_WATER         = 10, // 6 floats: x,y,z,w,d,timeSec
    GPU_ARC3D         = 11, // 11 floats: x,y,z,rIn,rOut,a0,a1,r,g,b,a
    GPU_SHADOW        = 12, // 5 floats: x,y,z,radius,alpha
    GPU_RECT          = 13, // 8 floats: x,y,w,h,r,g,b,a
    GPU_PANEL9        = 14, // 5 floats: x,y,w,h,style
    GPU_HEART         = 15, // 3 floats: x,y,state
    GPU_PRINT         = 16, // 8 floats: strOff,strLen,x,y,r,g,b,a
    GPU_MESH_REG      = 17, // 6 floats: meshId,kind,p0,p1,p2,p3
    GPU_TEX_REG       = 18, // 6 floats: texId,style,seed,r,g,b
    GPU_IMG_TEX_REG   = 19, // 3 floats: texId,strOff,strLen (real PNG/JPG/WebP in .lant)
    GPU_UI_IMG        = 20, // 6 floats: texId,x,y,w,h,a (2D HUD image draw)
    GPU_OBJ_REG       = 21, // 3 floats: meshId,strOff,strLen (real .OBJ in .lant)
    GPU_SHADOW_CFG    = 22, // 1 float:  enabled (0 or 1)
    GPU_POST_CFG      = 23, // 2 floats: bloom, vignette
    GPU_CAPTION       = 25, // 10 floats: strOff,strLen,cx,y,width,size,r,g,b,a
    GPU_UI_FRAME      = 26, // 9 floats: texId,index,cols,rows,x,y,w,h,a
    GPU_CHAR_RIG      = 24, // 11 floats: kind, x,y,z, yaw, walkPhase, speed, swingProg, dashProg, upgrade, flash
    GPU_ACTOR_POSE    = 27, // 40 floats: solved Lantern 1.3+ ActorPose (IK, ankle, weight-shift, 2-stage cloth, gaze, recoil)
    GPU_SKEL_MESH_REG = 28, // variable: skelId, vertCount, then 20*vertCount floats (pos3,norm3,uv2,rgba4,j4,w4)
    GPU_SKEL_DRAW     = 29, // variable: skelId,tex,x,y,z,rx,ry,rz,sx,sy,sz,r,g,b,glow,boneCount, then 16*boneCount floats
    GPU_SKEL_GLB_TEX  = 30, // 3 floats: skelId, strOff, strLen (extract embedded texture from .glb in .lant)
};

struct GpuTapState {
    std::vector<float> cmds;
    std::vector<uint8_t> strs;
    std::vector<float> resCmds;   // persistent mesh/tex registrations for current loaded pkg
    std::vector<uint8_t> resStrs; // persistent strings (filenames) for resCmds
    bool has3ds = false;
    bool skipSw = false;
    int nextPropMeshId = 1000;
    int nextImgTexId = 2000;
};

inline GpuTapState& gpuTap() {
    static GpuTapState s;
    return s;
}

inline void gpuTapResetAll() {
    auto& s = gpuTap();
    s.cmds.clear();
    s.strs.clear();
    s.resCmds.clear();
    s.resStrs.clear();
    s.has3ds = false;
    s.nextPropMeshId = 1000;
    s.nextImgTexId = 2000;
}

inline void gpuTapBeginFrame() {
    auto& s = gpuTap();
    s.cmds.clear();
    s.strs.clear();
    if (!s.resStrs.empty()) {
        s.strs.insert(s.strs.end(), s.resStrs.begin(), s.resStrs.end());
    }
    if (!s.resCmds.empty()) {
        s.cmds.insert(s.cmds.end(), s.resCmds.begin(), s.resCmds.end());
    }
}

inline void gpuPush(std::initializer_list<float> vals) {
    auto& c = gpuTap().cmds;
    c.insert(c.end(), vals.begin(), vals.end());
}

inline void gpuPushRes(std::initializer_list<float> vals) {
    auto& c = gpuTap().resCmds;
    c.insert(c.end(), vals.begin(), vals.end());
}

inline void gpuPushResStr(GpuCmdOp op, int id, const char* text) {
    if (!text) return;
    auto& s = gpuTap();
    uint32_t off = (uint32_t)s.resStrs.size();
    uint32_t len = (uint32_t)std::strlen(text);
    s.resStrs.insert(s.resStrs.end(), reinterpret_cast<const uint8_t*>(text),
                     reinterpret_cast<const uint8_t*>(text) + len);
    gpuPushRes({(float)op, (float)id, (float)off, (float)len});
}

inline void gpuPushPrint(const char* text, float x, float y, float r, float g, float b, float a,
                         float width = 0, float size = 8) {
    if (!text) return;
    auto& s = gpuTap();
    uint32_t off = (uint32_t)s.strs.size();
    uint32_t len = (uint32_t)std::strlen(text);
    s.strs.insert(s.strs.end(), reinterpret_cast<const uint8_t*>(text),
                  reinterpret_cast<const uint8_t*>(text) + len);
    if (width > 0) {
        gpuPush({(float)GPU_CAPTION, (float)off, (float)len, x, y, width, size, r, g, b, a});
        return;
    }
    gpuPush({(float)GPU_PRINT, (float)off, (float)len, x, y, r, g, b, a});
}

}  // namespace lt
