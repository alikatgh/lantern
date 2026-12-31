#!/usr/bin/env python3
"""
build_studio_glb.py — Zero-dependency glTF 2.0 (.glb) 14-bone skinned humanoid
exporter for Lantern 1.4's GPU/CPU Linear-Blend Skinning + Motion Core Retargeter.

Produces standards-compliant binary .glb files with:
  - 14 topologically ordered humanoid bones (Pelvis, Spine, Chest, Head,
    L/R UpperArm/Forearm, L/R UpLeg/Leg, Cape, Hair)
  - Smoothly weighted dual-bone skinned geometry (zero rigid joint breaks)
  - Exact column-major inverseBindMatrices
  - Embedded lossless PNG baseColor texture
"""
import json
import math
import os
import struct
import sys
import zlib


def make_png_rgba(w: int, h: int, pixel_fn) -> bytes:
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            r, g, b, a = pixel_fn(x, y, w, h)
            raw.extend((r, g, b, a))

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")


def build_sentinel_texture() -> bytes:
    # Crisp 128x128 gilded-bronze & deep cerulean ancient Sun-Sentinel armor enamel
    def px(x, y, w, h):
        u, v = x / w, y / h
        # Visor & luminous golden eyes across head band (v in 0.06..0.16, front u ~ 0.50)
        if 0.07 < v < 0.145 and abs(u - 0.50) < 0.16:
            if 0.092 < v < 0.125 and 0.035 < abs(u - 0.50) < 0.115:
                return (255, 224, 96, 255)  # blazing golden visor eyes
            return (14, 18, 28, 255)        # recessed dark obsidian visor slit
        # Gold trim bands at crown, collar, waist belt, and lower hem
        if v < 0.05 or (0.20 < v < 0.25) or (0.52 < v < 0.58) or v > 0.90:
            return (236, 180, 66, 255)
        # Radiant cerulean sun-diamond emblem on chest (u=0.50, v=0.38)
        if abs(u - 0.50) * 1.4 + abs(v - 0.38) < 0.10:
            if abs(u - 0.50) * 1.4 + abs(v - 0.38) < 0.062:
                return (110, 246, 240, 255)
            return (242, 190, 74, 255)
        # Subtle fluted bronze-slate armor plates
        flute = 0.88 + 0.12 * math.sin(u * math.tau * 8.0)
        vert = 0.90 + 0.10 * math.cos(v * math.pi * 6.0)
        sh = flute * vert
        return (int(56 * sh), int(98 * sh), int(124 * sh), 255)
    return make_png_rgba(128, 128, px)


def build_kora_keeper_texture() -> bytes:
    # Crisp 128x128 Himalayan Butter-Lamp Keeper texture:
    # knitted ivory wool prayer cap, serene painted face, saffron shawl & mala beads,
    # deep maroon-crimson kasaya monastic robe with gold lotus brocade trim, alpine yak boots.
    def px(x, y, w, h):
        u, v = x / w, y / h
        # 1. Cream-ivory knitted Himalayan wool cap (v < 0.085) + crimson-gold woven border
        if v < 0.082:
            if v > 0.062:
                check = ((x // 3) + (y // 3)) % 2
                return (238, 184, 54, 255) if check == 0 else (152, 34, 38, 255)
            knit = 0.92 + 0.08 * math.sin(u * math.tau * 22.0) * math.cos(v * math.pi * 18.0)
            return (int(242 * knit), int(234 * knit), int(214 * knit), 255)
        # 2. Head & Serene Painted Face (v in 0.082..0.22)
        if v < 0.22:
            du = u - 0.50
            # Soft rosy cheeks
            if 0.065 < abs(du) < 0.125 and 0.145 < v < 0.175:
                return (236, 166, 136, 255)
            # Compassionate dark eyes + crisp white catchlight (du ~ +-0.055, v ~ 0.132)
            for side in (-1.0, 1.0):
                ex = du - side * 0.054
                ey = (v - 0.132) * 1.4
                d2 = ex * ex + ey * ey
                if d2 < 0.00046:
                    if ex < -0.004 and ey < -0.002:
                        return (255, 252, 246, 255)
                    return (26, 22, 30, 255)
                # Gentle arched brow
                if abs(du - side * 0.054) < 0.028 and 0.104 < v < 0.114:
                    return (58, 36, 28, 255)
            # Peaceful slight smile
            if abs(du) < 0.032 and abs((v - 0.180) - du * du * 4.5) < 0.0055:
                return (168, 86, 68, 255)
            # Warm skin tone with gentle hair framing back of head
            if abs(du) > 0.24:
                return (46, 36, 34, 255)
            return (238, 190, 152, 255)
        # 3. Saffron monastic scarf & diagonal draped shoulder shawl (v in 0.22..0.44)
        diag = (v - 0.22) - (u - 0.34) * 0.52
        if v < 0.285 or (0.0 <= diag < 0.135 and 0.22 < u < 0.78):
            # Wooden mala prayer beads along collar edge
            if 0.265 < v < 0.285 and abs(u - 0.50) < 0.16 and ((x // 4) % 2 == 0):
                return (112, 62, 26, 255)
            fold = 0.90 + 0.10 * math.sin(u * math.tau * 10.0 + v * 12.0)
            return (int(244 * fold), int(166 * fold), int(44 * fold), 255)
        # 4. Golden saffron waist sash & knot (v in 0.51..0.57)
        if 0.51 < v < 0.57:
            sh = 0.92 + 0.08 * math.cos(u * math.tau * 12.0)
            return (int(246 * sh), int(178 * sh), int(52 * sh), 255)
        # 5. Insulated dark yak-leather alpine boots (v > 0.87)
        if v > 0.87:
            if v < 0.905:
                return (226, 162, 52, 255)  # warm wool cuff
            sh = 0.88 + 0.12 * math.sin(u * math.tau * 6.0)
            return (int(62 * sh), int(42 * sh), int(34 * sh), 255)
        # 6. Golden lotus brocade lower robe trim (v in 0.81..0.87)
        if v > 0.815:
            wave = math.sin(u * math.tau * 16.0)
            if v > 0.848 or wave > 0.25:
                return (236, 184, 62, 255)
            return (124, 24, 34, 255)
        # 7. Deep Himalayan maroon-crimson pleated monastic kasaya robe
        pleat = 0.84 + 0.16 * math.sin(u * math.tau * 14.0)
        depth = 0.92 + 0.08 * math.cos(v * math.pi * 5.0)
        sh = pleat * depth
        return (int(156 * sh), int(32 * sh), int(44 * sh), 255)
    return make_png_rgba(128, 128, px)


def build_elder_maren_texture() -> bytes:
    # Crisp 128x128 Hearthhaven Sage Elder Maren texture:
    # midnight-azure pointed sage hood with gold trim, silver hair, serene face with
    # glowing cyan forehead diamond sigil, gilded sapphire stole, starry azure sage robe.
    def px(x, y, w, h):
        u, v = x / w, y / h
        # 1. Midnight-azure sage hood with braided gold edge (v < 0.085)
        if v < 0.082:
            if v > 0.064:
                return (240, 192, 68, 255)
            sh = 0.88 + 0.12 * math.sin(u * math.tau * 10.0)
            return (int(34 * sh), int(64 * sh), int(136 * sh), 255)
        # 2. Serene Elder Face + Glowing Cyan Forehead Diamond + Silver Hair Framing (v in 0.082..0.22)
        if v < 0.22:
            du = u - 0.50
            if abs(du) > 0.20:
                sh = 0.90 + 0.10 * math.sin(v * math.pi * 14.0)
                return (int(222 * sh), int(228 * sh), int(238 * sh), 255)
            # Glowing sapphire forehead sigil (du ~ 0, v ~ 0.102)
            if abs(du) * 1.4 + abs(v - 0.102) < 0.022:
                return (84, 224, 255, 255)
            # Compassionate sapphire eyes + catchlights
            for side in (-1.0, 1.0):
                ex = du - side * 0.056
                ey = (v - 0.138) * 1.45
                d2 = ex * ex + ey * ey
                if d2 < 0.00050:
                    if ex < -0.004 and ey < -0.003:
                        return (255, 255, 255, 255)
                    if d2 < 0.00018:
                        return (18, 28, 48, 255)
                    return (52, 146, 228, 255)
                if abs(du - side * 0.056) < 0.028 and 0.112 < v < 0.120:
                    return (186, 194, 208, 255)
            # Soft blush & serene smile
            if 0.068 < abs(du) < 0.122 and 0.152 < v < 0.178:
                return (236, 174, 152, 255)
            if abs(du) < 0.030 and abs((v - 0.184) - du * du * 4.5) < 0.005:
                return (168, 92, 78, 255)
            return (242, 198, 166, 255)
        # 3. Gilded Sun-Hearth Collar & Stole (v in 0.22..0.32)
        if v < 0.30:
            if abs(u - 0.50) * 1.5 + abs(v - 0.26) < 0.045:
                return (96, 232, 255, 255)  # sapphire brooch clasp
            sh = 0.90 + 0.10 * math.cos(u * math.tau * 12.0)
            return (int(238 * sh), int(186 * sh), int(64 * sh), 255)
        # 4. Central vertical gold-embroidered sage stole & celestial hem (v in 0.30..0.88)
        if v > 0.88:
            return (54, 42, 46, 255)  # soft slate-leather slippers
        if v > 0.815:
            if v > 0.848 or math.sin(u * math.tau * 12.0) > 0.3:
                return (238, 190, 68, 255)
            return (46, 126, 202, 255)
        if abs(u - 0.50) < 0.068:
            if abs(u - 0.50) < 0.018 and ((y // 6) % 2 == 0):
                return (96, 224, 255, 255)
            return (236, 184, 62, 255)
        # 5. Deep midnight-azure starry sage robe with soft vertical pleats
        pleat = 0.84 + 0.16 * math.sin(u * math.tau * 14.0)
        star = ((x * 17 + y * 31) % 97) == 0
        if star and v > 0.38:
            return (246, 222, 134, 255)
        return (int(34 * pleat), int(70 * pleat), int(146 * pleat), 255)
    return make_png_rgba(128, 128, px)


def add_tube(verts, rings, seg=12):
    """Add a smoothly skinned multi-ring cylinder/loft with profile-aware normals:
    each ring = (x,y,z,rx,rz,j0,j1,w0,w1,v)."""
    ring_pts = []
    n_rings = len(rings)
    for r_i, rk in enumerate(rings):
        cx, cy, cz, rx, rz, j0, j1, w0, w1, vc = rk
        r_prev = rings[max(0, r_i - 1)]
        r_next = rings[min(n_rings - 1, r_i + 1)]
        dy = max(0.001, r_next[1] - r_prev[1])
        dr = ((r_next[3] + r_next[4]) - (r_prev[3] + r_prev[4])) * 0.5
        pts = []
        for i in range(seg + 1):
            a = (i / seg) * math.tau - math.pi * 0.5
            ca, sa = math.cos(a), math.sin(a)
            px, py, pz = cx + ca * rx, cy, cz + sa * rz
            nx, ny, nz = ca * dy, -dr, sa * dy
            nl = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
            pts.append((px, py, pz, nx / nl, ny / nl, nz / nl, 1.0 - i / seg, vc, j0, j1, w0, w1))
        ring_pts.append(pts)
    for r_idx in range(len(ring_pts) - 1):
        A, B = ring_pts[r_idx], ring_pts[r_idx + 1]
        for i in range(seg):
            p00, p01, p10, p11 = A[i], A[i + 1], B[i], B[i + 1]
            verts.extend([p00, p11, p01, p00, p10, p11])


def export_humanoid_glb(out_path: str, style: str = "sentinel"):
    # 14 standard humanoid bones (topologically ordered parent < child)
    bones = [
        ("Pelvis",        -1, ( 0.00, 0.68,  0.00)),  # 0
        ("Spine",          0, ( 0.00, 0.16,  0.00)),  # 1
        ("Chest",          1, ( 0.00, 0.20,  0.00)),  # 2
        ("Head",           2, ( 0.00, 0.24,  0.00)),  # 3
        ("LeftUpperArm",   2, (-0.28, 0.12,  0.00)),  # 4
        ("LeftForearm",    4, ( 0.00,-0.24,  0.00)),  # 5
        ("RightUpperArm",  2, ( 0.28, 0.12,  0.00)),  # 6
        ("RightForearm",   6, ( 0.00,-0.24,  0.00)),  # 7
        ("LeftUpLeg",      0, (-0.14,-0.02,  0.00)),  # 8
        ("LeftLeg",        8, ( 0.00,-0.30,  0.00)),  # 9
        ("RightUpLeg",     0, ( 0.14,-0.02,  0.00)),  # 10
        ("RightLeg",      10, ( 0.00,-0.30,  0.00)),  # 11
        ("Cape",           2, ( 0.00, 0.14, -0.16)),  # 12
        ("Hair",           3, ( 0.00, 0.26, -0.14)),  # 13
    ]

    # Compute world rest positions for exact inverseBindMatrices
    world_pos = []
    for idx, (_name, parent, (tx, ty, tz)) in enumerate(bones):
        if parent < 0:
            world_pos.append((tx, ty, tz))
        else:
            px, py, pz = world_pos[parent]
            world_pos.append((px + tx, py + ty, pz + tz))

    verts = []
    if style == "kora-keeper":
        # Continuous flared pleated monastic kasaya robe -> warm shawl -> smooth head -> knitted cap!
        add_tube(verts, [
            (0.0, 0.16, 0.0, 0.36, 0.30, 0, 8, 0.7, 0.3, 0.86),
            (0.0, 0.36, 0.0, 0.31, 0.26, 0, 10, 0.7, 0.3, 0.72),
            (0.0, 0.60, 0.0, 0.26, 0.22, 0, 1, 0.65, 0.35, 0.54),
            (0.0, 0.84, 0.0, 0.29, 0.24, 1, 2, 0.45, 0.55, 0.40),
            (0.0, 1.06, 0.0, 0.34, 0.26, 2, 2, 1.0, 0.0, 0.26),
            (0.0, 1.20, 0.0, 0.15, 0.14, 2, 3, 0.5, 0.5, 0.21),
            (0.0, 1.33, 0.0, 0.24, 0.24, 3, 3, 1.0, 0.0, 0.15),
            (0.0, 1.46, 0.0, 0.25, 0.25, 3, 3, 1.0, 0.0, 0.10),
            (0.0, 1.57, 0.0, 0.24, 0.24, 3, 3, 1.0, 0.0, 0.06),
            (0.0, 1.66, 0.0, 0.17, 0.17, 3, 3, 1.0, 0.0, 0.03),
            (0.0, 1.72, 0.0, 0.01, 0.01, 3, 3, 1.0, 0.0, 0.01),
        ], seg=18)
        # Soft knitted wool pom-pom crowning the Himalayan prayer cap (bone 3 -> 13 Hair spring!)
        add_tube(verts, [
            (0.0, 1.71, -0.02, 0.05, 0.05, 3, 13, 0.7, 0.3, 0.03),
            (0.0, 1.77, -0.03, 0.08, 0.08, 13, 3, 0.6, 0.4, 0.02),
            (0.0, 1.82, -0.03, 0.01, 0.01, 13, 13, 1.0, 0.0, 0.01),
        ], seg=8)
        # Draped saffron monastic shoulder shawl collar (Chest bone 2)
        add_tube(verts, [
            (0.0, 0.96, 0.0, 0.39, 0.30, 2, 1, 0.7, 0.3, 0.25),
            (0.0, 1.12, 0.0, 0.37, 0.28, 2, 2, 1.0, 0.0, 0.24),
            (0.0, 1.21, 0.0, 0.20, 0.19, 2, 3, 0.8, 0.2, 0.23),
        ], seg=16)
        # Insulated yak-leather alpine boots peeking below the flared robe (bones 8..11)
        for side, j_up, j_lo in [(-1, 8, 9), (1, 10, 11)]:
            cx = side * 0.14
            add_tube(verts, [
                (cx, 0.01, 0.05, 0.10, 0.15, j_lo, j_lo, 1.0, 0.0, 0.97),
                (cx, 0.13, 0.01, 0.09, 0.10, j_lo, j_lo, 1.0, 0.0, 0.91),
                (cx, 0.26, 0.00, 0.09, 0.09, j_up, j_lo, 0.4, 0.6, 0.88),
            ], seg=10)
        # Flowing wide crimson monastic sleeves & warm hands (bones 4..7)
        for side, j_up, j_lo in [(-1, 4, 5), (1, 6, 7)]:
            cx = side * 0.31
            add_tube(verts, [
                (cx, 0.67, 0.02, 0.055, 0.055, j_lo, j_lo, 1.0, 0.0, 0.16),
                (cx, 0.76, 0.01, 0.088, 0.088, j_lo, j_lo, 1.0, 0.0, 0.54),
                (cx, 0.94, 0.00, 0.102, 0.102, j_up, j_lo, 0.5, 0.5, 0.44),
                (cx, 1.12, 0.00, 0.095, 0.095, 2,    j_up, 0.45, 0.55, 0.25),
            ], seg=10)
        # Trailing saffron-gold prayer sash fluttering in Mount Kora's gale (Cape bone 12)
        add_tube(verts, [
            (0.0, 0.48, -0.30, 0.22, 0.03, 12, 12, 1.0, 0.0, 0.25),
            (0.0, 0.80, -0.25, 0.24, 0.03, 12,  2, 0.7, 0.3, 0.24),
            (0.0, 1.10, -0.18, 0.22, 0.03,  2, 12, 0.6, 0.4, 0.24),
        ], seg=10)
        png_bytes = build_kora_keeper_texture()
        mesh_name = "KoraKeeper"
    elif style == "elder-maren":
        # Continuous graceful midnight-azure sage robe -> gilded collar -> serene head -> pointed sage hood!
        add_tube(verts, [
            (0.0, 0.10, 0.0, 0.38, 0.32, 0, 8, 0.7, 0.3, 0.87),
            (0.0, 0.34, 0.0, 0.32, 0.27, 0, 10, 0.7, 0.3, 0.72),
            (0.0, 0.60, 0.0, 0.25, 0.21, 0, 1, 0.65, 0.35, 0.54),
            (0.0, 0.84, 0.0, 0.27, 0.22, 1, 2, 0.45, 0.55, 0.40),
            (0.0, 1.04, 0.0, 0.32, 0.24, 2, 2, 1.0, 0.0, 0.28),
            (0.0, 1.18, 0.0, 0.14, 0.13, 2, 3, 0.5, 0.5, 0.21),
            (0.0, 1.31, 0.0, 0.22, 0.22, 3, 3, 1.0, 0.0, 0.15),
            (0.0, 1.44, 0.0, 0.23, 0.23, 3, 3, 1.0, 0.0, 0.10),
            (0.0, 1.54, 0.0, 0.25, 0.25, 3, 3, 1.0, 0.0, 0.06),
            (0.0, 1.72, -0.06, 0.14, 0.15, 3, 13, 0.7, 0.3, 0.03),
            (0.0, 1.88, -0.14, 0.01, 0.01, 13, 13, 1.0, 0.0, 0.01),
        ], seg=16)
        # Gilded sage shoulder mantle collar (Chest bone 2)
        add_tube(verts, [
            (0.0, 0.94, 0.0, 0.38, 0.29, 2, 1, 0.7, 0.3, 0.27),
            (0.0, 1.10, 0.0, 0.36, 0.27, 2, 2, 1.0, 0.0, 0.25),
            (0.0, 1.18, 0.0, 0.18, 0.17, 2, 3, 0.8, 0.2, 0.23),
        ], seg=14)
        # Soft slippers beneath sage robe hem (bones 8..11)
        for side, j_up, j_lo in [(-1, 8, 9), (1, 10, 11)]:
            cx = side * 0.13
            add_tube(verts, [
                (cx, 0.01, 0.04, 0.085, 0.13, j_lo, j_lo, 1.0, 0.0, 0.95),
                (cx, 0.14, 0.00, 0.080, 0.085, j_up, j_lo, 0.4, 0.6, 0.89),
            ], seg=8)
        # Wide flowing starry sage sleeves & hands (bones 4..7)
        for side, j_up, j_lo in [(-1, 4, 5), (1, 6, 7)]:
            cx = side * 0.29
            add_tube(verts, [
                (cx, 0.66, 0.02, 0.052, 0.052, j_lo, j_lo, 1.0, 0.0, 0.16),
                (cx, 0.76, 0.01, 0.105, 0.105, j_lo, j_lo, 1.0, 0.0, 0.83),
                (cx, 0.94, 0.00, 0.095, 0.095, j_up, j_lo, 0.5, 0.5, 0.55),
                (cx, 1.10, 0.00, 0.088, 0.088, 2,    j_up, 0.45, 0.55, 0.26),
            ], seg=10)
        # Flowing midnight-azure sage mantle cape (Cape bone 12)
        add_tube(verts, [
            (0.0, 0.36, -0.32, 0.29, 0.03, 12, 12, 1.0, 0.0, 0.84),
            (0.0, 0.74, -0.26, 0.27, 0.03, 12,  2, 0.7, 0.3, 0.56),
            (0.0, 1.08, -0.18, 0.23, 0.03,  2, 12, 0.6, 0.4, 0.26),
        ], seg=10)
        png_bytes = build_elder_maren_texture()
        mesh_name = "ElderMaren"
    else:
        # Continuous soft-weighted torso -> armored breastplate -> gorget -> great helm (zero joint seams!)
        add_tube(verts, [
            (0.0, 0.44, 0.0, 0.30, 0.23, 0, 0, 1.0, 0.0, 0.94),
            (0.0, 0.66, 0.0, 0.24, 0.19, 0, 1, 0.7, 0.3, 0.56),
            (0.0, 0.86, 0.0, 0.28, 0.22, 1, 2, 0.5, 0.5, 0.42),
            (0.0, 1.10, 0.0, 0.34, 0.25, 2, 2, 1.0, 0.0, 0.26),
            (0.0, 1.24, 0.0, 0.15, 0.14, 2, 3, 0.5, 0.5, 0.22),
            (0.0, 1.38, 0.0, 0.24, 0.24, 3, 3, 1.0, 0.0, 0.12),
            (0.0, 1.56, 0.0, 0.22, 0.22, 3, 3, 1.0, 0.0, 0.06),
            (0.0, 1.69, 0.0, 0.01, 0.01, 3, 3, 1.0, 0.0, 0.01),
        ], seg=16)
        # Sculpted curved sun-crest horns attached to Head bone (bone 3)
        for side in (-1, 1):
            add_tube(verts, [
                (side * 0.19, 1.50, 0.02, 0.055, 0.055, 3, 3, 1.0, 0.0, 0.02),
                (side * 0.34, 1.70, 0.06, 0.042, 0.042, 3, 3, 1.0, 0.0, 0.02),
                (side * 0.38, 1.88, 0.10, 0.008, 0.008, 3, 3, 1.0, 0.0, 0.01),
            ], seg=8)
        # Broad armored shoulder pauldrons softly weighted between Chest (2) & UpperArm (4/6)
        for side, j_arm in [(-1, 4), (1, 6)]:
            add_tube(verts, [
                (side * 0.34, 1.02, 0.0, 0.15, 0.16, j_arm, 2, 0.6, 0.4, 0.24),
                (side * 0.36, 1.15, 0.0, 0.17, 0.18, 2, j_arm, 0.6, 0.4, 0.21),
                (side * 0.32, 1.24, 0.0, 0.01, 0.01, 2, 2, 1.0, 0.0, 0.02),
            ], seg=10)
        # Continuous soft-weighted legs (pelvis -> thigh -> knee -> boot)
        for side, j_up, j_lo in [(-1, 8, 9), (1, 10, 11)]:
            cx = side * 0.14
            add_tube(verts, [
                (cx, 0.02, 0.04, 0.09, 0.13, j_lo, j_lo, 1.0, 0.0, 0.96),
                (cx, 0.18, 0.00, 0.08, 0.08, j_lo, j_lo, 1.0, 0.0, 0.80),
                (cx, 0.36, 0.00, 0.08, 0.08, j_up, j_lo, 0.5, 0.5, 0.60),
                (cx, 0.54, 0.00, 0.09, 0.09, j_up, j_up, 1.0, 0.0, 0.40),
                (cx, 0.68, 0.00, 0.09, 0.09, 0,    j_up, 0.4, 0.6, 0.25),
            ], seg=10)
        # Continuous soft-weighted arms (chest -> shoulder -> elbow -> gauntlet)
        for side, j_up, j_lo in [(-1, 4, 5), (1, 6, 7)]:
            cx = side * 0.30
            add_tube(verts, [
                (cx, 0.68, 0.02, 0.055, 0.055, j_lo, j_lo, 1.0, 0.0, 0.92),
                (cx, 0.84, 0.01, 0.065, 0.065, j_up, j_lo, 0.5, 0.5, 0.65),
                (cx, 1.04, 0.00, 0.080, 0.080, j_up, j_up, 1.0, 0.0, 0.35),
                (cx, 1.14, 0.00, 0.075, 0.075, 2,    j_up, 0.4, 0.6, 0.18),
            ], seg=10)
        # Flowing soft-weighted cape behind shoulders
        add_tube(verts, [
            (0.0, 0.56, -0.26, 0.26, 0.03, 12, 12, 1.0, 0.0, 0.92),
            (0.0, 0.86, -0.22, 0.24, 0.03, 12,  2, 0.7, 0.3, 0.55),
            (0.0, 1.14, -0.16, 0.20, 0.03,  2, 12, 0.6, 0.4, 0.16),
        ], seg=10)
        # Flowing hair crest plume
        add_tube(verts, [
            (0.0, 1.38, -0.28, 0.05, 0.05, 13, 13, 1.0, 0.0, 0.12),
            (0.0, 1.54, -0.16, 0.09, 0.08,  3, 13, 0.5, 0.5, 0.08),
        ], seg=8)
        png_bytes = build_sentinel_texture()
        mesh_name = "ShrineSentinel"

    # Indexed glTF 2.0 deduplication + normalized UNSIGNED_BYTE weights (~4x smaller with zero geometric loss!)
    unique_verts = []
    vert_map = {}
    indices = []
    for vt in verts:
        key = (
            round(vt[0], 4), round(vt[1], 4), round(vt[2], 4),
            round(vt[3], 3), round(vt[4], 3), round(vt[5], 3),
            round(vt[6], 4), round(vt[7], 4),
            vt[8], vt[9], round(vt[10], 3), round(vt[11], 3),
        )
        idx_v = vert_map.get(key)
        if idx_v is None:
            idx_v = len(unique_verts)
            vert_map[key] = idx_v
            unique_verts.append(vt)
        indices.append(idx_v)

    v_count = len(unique_verts)
    i_count = len(indices)
    bin_buf = bytearray()
    def align4():
        while len(bin_buf) % 4 != 0:
            bin_buf.append(0)

    def push_chunk(raw: bytes) -> tuple[int, int]:
        align4()
        off = len(bin_buf)
        bin_buf.extend(raw)
        return off, len(raw)

    pos_raw = bytearray()
    nrm_raw = bytearray()
    uv_raw  = bytearray()
    jnt_raw = bytearray()
    wgt_raw = bytearray()
    idx_raw = bytearray()
    min_p = [1e9, 1e9, 1e9]
    max_p = [-1e9, -1e9, -1e9]
    for px, py, pz, nx, ny, nz, u, v, j0, j1, w0, w1 in unique_verts:
        pos_raw.extend(struct.pack("<fff", px, py, pz))
        nrm_raw.extend(struct.pack("<fff", nx, ny, nz))
        uv_raw.extend(struct.pack("<ff", u, v))
        jnt_raw.extend(struct.pack("<BBBB", j0, j1, 0, 0))
        bw0 = max(0, min(255, int(round(w0 * 255))))
        bw1 = max(0, min(255 - bw0, int(round(w1 * 255))))
        if bw0 + bw1 == 0:
            bw0 = 255
        elif bw0 + bw1 != 255:
            bw0 += 255 - (bw0 + bw1)
        wgt_raw.extend(struct.pack("<BBBB", bw0, bw1, 0, 0))
        for k, val in enumerate((px, py, pz)):
            min_p[k] = min(min_p[k], val)
            max_p[k] = max(max_p[k], val)
    for iv in indices:
        idx_raw.extend(struct.pack("<H", iv))

    ibm_raw = bytearray()
    for wx, wy, wz in world_pos:
        ibm_raw.extend(struct.pack("<16f",
            1, 0, 0, 0,
            0, 1, 0, 0,
            0, 0, 1, 0,
            -wx, -wy, -wz, 1))

    pos_off, pos_len = push_chunk(bytes(pos_raw))
    nrm_off, nrm_len = push_chunk(bytes(nrm_raw))
    uv_off,  uv_len  = push_chunk(bytes(uv_raw))
    jnt_off, jnt_len = push_chunk(bytes(jnt_raw))
    wgt_off, wgt_len = push_chunk(bytes(wgt_raw))
    ibm_off, ibm_len = push_chunk(bytes(ibm_raw))
    idx_off, idx_len = push_chunk(bytes(idx_raw))
    img_off, img_len = push_chunk(png_bytes)
    align4()

    children_map = {i: [] for i in range(len(bones))}
    for i, (_n, p, _t) in enumerate(bones):
        if p >= 0:
            children_map[p].append(i)

    nodes = []
    for i, (name, _p, (tx, ty, tz)) in enumerate(bones):
        nd = {"name": name, "translation": [round(tx, 4), round(ty, 4), round(tz, 4)]}
        if children_map[i]:
            nd["children"] = children_map[i]
        nodes.append(nd)
    nodes.append({"name": mesh_name + "Mesh", "mesh": 0, "skin": 0})

    gltf = {
        "asset": {"version": "2.0", "generator": "Lantern 2.3 Indexed Studio GLB Builder"},
        "scene": 0,
        "scenes": [{"nodes": [0, len(bones)]}],
        "nodes": nodes,
        "skins": [{"joints": list(range(len(bones))), "inverseBindMatrices": 5}],
        "meshes": [{"name": mesh_name, "primitives": [{
            "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2, "JOINTS_0": 3, "WEIGHTS_0": 4},
            "indices": 6,
            "material": 0,
        }]}],
        "materials": [{"name": "Enamel", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}],
        "textures": [{"source": 0}],
        "images": [{"bufferView": 7, "mimeType": "image/png"}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": pos_off, "byteLength": pos_len},
            {"buffer": 0, "byteOffset": nrm_off, "byteLength": nrm_len},
            {"buffer": 0, "byteOffset": uv_off,  "byteLength": uv_len},
            {"buffer": 0, "byteOffset": jnt_off, "byteLength": jnt_len},
            {"buffer": 0, "byteOffset": wgt_off, "byteLength": wgt_len},
            {"buffer": 0, "byteOffset": ibm_off, "byteLength": ibm_len},
            {"buffer": 0, "byteOffset": idx_off, "byteLength": idx_len},
            {"buffer": 0, "byteOffset": img_off, "byteLength": img_len},
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": v_count, "type": "VEC3", "min": min_p, "max": max_p},
            {"bufferView": 1, "componentType": 5126, "count": v_count, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": v_count, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5121, "count": v_count, "type": "VEC4"},
            {"bufferView": 4, "componentType": 5121, "normalized": True, "count": v_count, "type": "VEC4"},
            {"bufferView": 5, "componentType": 5126, "count": len(bones), "type": "MAT4"},
            {"bufferView": 6, "componentType": 5123, "count": i_count, "type": "SCALAR"},
        ],
        "buffers": [{"byteLength": len(bin_buf)}],
    }

    json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    while len(json_bytes) % 4 != 0:
        json_bytes += b" "

    total_len = 12 + 8 + len(json_bytes) + 8 + len(bin_buf)
    glb = bytearray()
    glb.extend(struct.pack("<III", 0x46546C67, 2, total_len))
    glb.extend(struct.pack("<II", len(json_bytes), 0x4E4F534A))
    glb.extend(json_bytes)
    glb.extend(struct.pack("<II", len(bin_buf), 0x004E4942))
    glb.extend(bin_buf)

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(glb)
    print(f"Wrote {out_path} ({len(glb)} bytes, {v_count} unique verts / {i_count} indices, {len(bones)} bones, style={style})")


if __name__ == "__main__":
    style = "sentinel"
    args = sys.argv[1:]
    if "--style" in args:
        idx = args.index("--style")
        if idx + 1 < len(args):
            style = args[idx + 1]
            args = args[:idx] + args[idx + 2:]
    dst = args[0] if args else "lantern/games/vale_of_embers/assets/shrine_sentinel.glb"
    export_humanoid_glb(dst, style=style)
