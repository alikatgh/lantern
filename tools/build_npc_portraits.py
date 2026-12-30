#!/usr/bin/env python3
"""
build_npc_portraits.py — Generates crisp 512x128 (4x1) illustrated Nintendo-style
dialogue portraits for Vale of Embers cast:
  Frame 0: Bram Shopkeeper (emerald beret, brass brooch, warm grin, chestnut hair)
  Frame 1: Orin Blacksmith (dark iron hair, rugged beard, warm forge glow)
  Frame 2: Elder Maren (midnight-azure sage hood, silver hair, radiant forehead rune)
  Frame 3: Obsidian Guardian (horned obsidian helm, glowing amber visor eyes)
"""
import math
import os
import struct
import sys
import zlib


def clamp8(v: float) -> int:
    return max(0, min(255, int(round(v))))


def blend(dst, src, a: float):
    if a <= 0.0:
        return dst
    if a >= 1.0:
        return (src[0], src[1], src[2], 255)
    ia = 1.0 - a
    return (
        clamp8(dst[0] * ia + src[0] * a),
        clamp8(dst[1] * ia + src[1] * a),
        clamp8(dst[2] * ia + src[2] * a),
        clamp8(min(255, dst[3] + a * 255)),
    )


def sd_ellipse(px, py, cx, cy, rx, ry):
    dx = (px - cx) / max(1e-4, rx)
    dy = (py - cy) / max(1e-4, ry)
    return (math.hypot(dx, dy) - 1.0) * min(rx, ry)


def sd_seg(px, py, ax, ay, bx, by):
    pax, pay = px - ax, py - ay
    bax, bay = bx - ax, by - ay
    h = max(0.0, min(1.0, (pax * bax + pay * bay) / max(1e-5, bax * bax + bay * bay)))
    return math.hypot(pax - bax * h, pay - bay * h)


def render_portrait(frame_idx: int, x: int, y: int, S: int):
    # Normalized coords u, v in [0..1]
    u = (x + 0.5) / S
    v = (y + 0.5) / S
    cx, cy = 0.5, 0.52
    r_frame = math.hypot(u - 0.5, v - 0.5)
    if r_frame > 0.48:
        return (0, 0, 0, 0)

    # Warm circular medallion background + antique brass ring
    bgs = [
        ((32, 96, 62), (16, 46, 36)),    # Bram: forest emerald
        ((108, 48, 24), (42, 18, 14)),   # Orin: forge ember
        ((28, 56, 118), (12, 22, 54)),   # Maren: starlight sapphire
        ((64, 24, 72), (20, 10, 28)),    # Guardian: obsidian violet
    ]
    top_c, bot_c = bgs[frame_idx]
    col = (
        clamp8(top_c[0] * (1 - v) + bot_c[0] * v),
        clamp8(top_c[1] * (1 - v) + bot_c[1] * v),
        clamp8(top_c[2] * (1 - v) + bot_c[2] * v),
        255,
    )

    if frame_idx == 3:
        # Obsidian Guardian horned helm + blazing furnace eyes
        d_body = sd_ellipse(u, v, 0.5, 0.96, 0.42, 0.34)
        if d_body < 0:
            col = (44, 40, 58, 255)
        d_helm = sd_ellipse(u, v, 0.5, 0.48, 0.25, 0.27)
        if d_helm < 0:
            sh = 0.8 + 0.25 * (1 - v)
            col = (clamp8(72 * sh), clamp8(68 * sh), clamp8(88 * sh), 255)
        # Sweeping brass horns
        for side in (-1, 1):
            d_h1 = sd_seg(u, v, 0.5 + side * 0.20, 0.34, 0.5 + side * 0.35, 0.14) - 0.042
            if d_h1 < 0:
                col = (232, 168, 56, 255)
        # Recessed dark visor slit + glowing golden eyes
        if abs(u - 0.5) < 0.19 and abs(v - 0.49) < 0.055:
            col = (12, 10, 18, 255)
        for side in (-1, 1):
            d_eye = sd_ellipse(u, v, 0.5 + side * 0.09, 0.49, 0.048, 0.026)
            if d_eye < 0.015:
                a = max(0.0, min(1.0, (0.015 - d_eye) / 0.018))
                col = blend(col, (255, 196, 52), a)
        # Chest ember diamond
        if abs(u - 0.5) + abs(v - 0.80) < 0.10:
            col = (255, 128, 28, 255)
    else:
        # Humanoid cast: Bram (0), Orin (1), Elder Maren (2)
        coats = [(38, 122, 64), (58, 52, 60), (30, 62, 134)]
        skins = [(236, 178, 140), (222, 158, 120), (242, 196, 166)]
        hairs = [(96, 54, 28), (44, 34, 30), (226, 234, 244)]
        irises = [(108, 70, 38), (68, 62, 56), (48, 132, 224)]
        coat, skin, hair, iris = coats[frame_idx], skins[frame_idx], hairs[frame_idx], irises[frame_idx]

        # Shoulders & collar
        d_sh = sd_ellipse(u, v, 0.5, 0.98, 0.40, 0.28)
        if d_sh < 0:
            col = (coat[0], coat[1], coat[2], 255)
            if abs(u - 0.5) < 0.10 and v > 0.72:
                col = (242, 228, 196, 255)
        # Neck
        if abs(u - 0.5) < 0.085 and 0.66 < v < 0.82:
            col = (clamp8(skin[0] * 0.88), clamp8(skin[1] * 0.86), clamp8(skin[2] * 0.84), 255)

        # Elder Maren outer midnight-azure hood behind head
        if frame_idx == 2:
            d_hood = sd_ellipse(u, v, 0.5, 0.48, 0.34, 0.36)
            if d_hood < 0:
                col = (34, 68, 144, 255)
                if d_hood > -0.025:
                    col = (236, 198, 92, 255)

        # Smooth rounded head
        d_head = sd_ellipse(u, v, 0.5, 0.50, 0.23, 0.26)
        if d_head < 0:
            sh = 1.0 - max(0.0, (v - 0.55) * 0.25)
            col = (clamp8(skin[0] * sh), clamp8(skin[1] * sh), clamp8(skin[2] * sh), 255)
            # Rosy cheeks
            for side in (-1, 1):
                dc = math.hypot(u - (0.5 + side * 0.12), v - 0.58)
                if dc < 0.075:
                    col = blend(col, (228, 108, 92), (1 - dc / 0.075) * 0.32)

        # Hair fringe & sides
        d_hair = sd_ellipse(u, v, 0.5, 0.38, 0.25, 0.19)
        if d_hair < 0 and v < 0.42 + 0.04 * math.cos((u - 0.5) * 9):
            col = (hair[0], hair[1], hair[2], 255)
        for side in (-1, 1):
            d_sl = sd_ellipse(u, v, 0.5 + side * 0.21, 0.48, 0.055, 0.14)
            if d_sl < 0:
                col = (hair[0], hair[1], hair[2], 255)

        # Bram's emerald merchant beret + brass brooch
        if frame_idx == 0:
            d_hat = sd_ellipse(u, v, 0.52, 0.26, 0.30, 0.14)
            if d_hat < 0:
                col = (40, 140, 68, 255)
            if math.hypot(u - 0.66, v - 0.29) < 0.042:
                col = (242, 186, 64, 255)

        # Orin's rugged full beard
        if frame_idx == 1:
            d_bd = sd_ellipse(u, v, 0.5, 0.64, 0.21, 0.14)
            if d_bd < 0 and v > 0.56 + 0.04 * (1 - abs(u - 0.5) * 4):
                col = (48, 32, 24, 255)

        # Elder Maren glowing cerulean forehead rune
        if frame_idx == 2:
            if abs(u - 0.5) * 1.4 + abs(v - 0.39) < 0.042:
                col = (94, 214, 255, 255)

        # Expressive Nintendo eyes + catchlights + brows
        for side in (-1, 1):
            ex, ey = 0.5 + side * 0.088, 0.50
            if sd_ellipse(u, v, ex, ey, 0.046, 0.052) < 0:
                col = (255, 253, 246, 255)
                if sd_ellipse(u, v, ex - side * 0.005, ey + 0.004, 0.030, 0.038) < 0:
                    col = (iris[0], iris[1], iris[2], 255)
                if sd_ellipse(u, v, ex - side * 0.005, ey, 0.015, 0.020) < 0:
                    col = (14, 18, 26, 255)
                if math.hypot(u - (ex - 0.012), v - (ey - 0.014)) < 0.012:
                    col = (255, 255, 255, 255)
            # Upper lash & brow
            if sd_seg(u, v, ex - 0.042, ey - 0.032, ex + 0.042, ey - 0.034) < 0.011:
                col = (28, 18, 16, 255)
            if sd_seg(u, v, ex - 0.044, ey - 0.072, ex + 0.044, ey - 0.074) < 0.012:
                col = (hair[0], hair[1], hair[2], 255)

        # Warm smile
        if sd_seg(u, v, 0.45, 0.625, 0.50, 0.642) < 0.010 or sd_seg(u, v, 0.50, 0.642, 0.55, 0.625) < 0.010:
            col = (242, 206, 184, 255) if frame_idx == 1 else (164, 78, 62, 255)

    # Gold portrait medallion rim
    if 0.445 < r_frame <= 0.48:
        col = (234, 184, 76, 255)
    elif 0.435 < r_frame <= 0.445:
        col = (94, 58, 24, 255)
    return col


def export_portraits(out_path: str):
    S = 128
    W, H = S * 4, S
    raw = bytearray()
    for y in range(H):
        raw.append(0)
        for f in range(4):
            for x in range(S):
                r, g, b, a = render_portrait(f, x, y, S)
                raw.extend((r, g, b, a))

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as fp:
        fp.write(png)
    print(f"Wrote {out_path} ({len(png)} bytes, {W}x{H})")


if __name__ == "__main__":
    dst = sys.argv[1] if len(sys.argv) > 1 else "lantern/games/vale_of_embers/assets/npc_portraits.png"
    export_portraits(dst)
