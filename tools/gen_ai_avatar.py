#!/usr/bin/env python3
"""Generate an original, anti-aliased Starlight AI Robot Buddy avatar (80x80 & 144x144)
for Pocket-E1 (zero external dependencies, pure Python).
"""
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "src"


def clamp(v, lo=0.0, hi=255.0):
    return int(max(lo, min(hi, round(v))))


def blend(dst, src):
    dr, dg, db, da = dst
    sr, sg, sb, sa = src
    if sa <= 0:
        return dst
    a = sa / 255.0
    inv = 1.0 - a
    oa = da / 255.0 * inv + a
    if oa <= 1e-6:
        return (0, 0, 0, 0)
    r = (sr * a + dr * (da / 255.0) * inv) / oa
    g = (sg * a + dg * (da / 255.0) * inv) / oa
    b = (sb * a + db * (da / 255.0) * inv) / oa
    return (clamp(r), clamp(g), clamp(b), clamp(oa * 255.0))


def sdf_round_rect(x, y, cx, cy, hw, hh, r):
    dx = abs(x - cx) - (hw - r)
    dy = abs(y - cy) - (hh - r)
    return math.hypot(max(dx, 0.0), max(dy, 0.0)) + min(max(dx, dy), 0.0) - r


def cov(d, aa=0.014):
    if d <= -aa:
        return 1.0
    if d >= aa:
        return 0.0
    return 0.5 - d / (2.0 * aa)


def render_avatar(size: int):
    px = []
    aa = 1.4 / size
    for py in range(size):
        ny = ((py + 0.5) / size) * 2.0 - 1.0
        for px_i in range(size):
            nx = ((px_i + 0.5) / size) * 2.0 - 1.0
            c = (0, 0, 0, 0)

            # Circular soft sky-teal badge background
            r_bg = math.hypot(nx, ny)
            a_bg = cov(r_bg - 0.94, aa)
            if a_bg > 0:
                t = max(0.0, min(1.0, (ny + 0.95) / 1.9))
                br = 18 + 18 * (1.0 - t)
                bg = 62 + 88 * (1.0 - t)
                bb = 96 + 96 * (1.0 - t)
                c = blend(c, (clamp(br), clamp(bg), clamp(bb), clamp(a_bg * 255)))
                # Crisp cyan outer ring
                ring = cov(abs(r_bg - 0.90) - 0.032, aa)
                if ring > 0:
                    c = blend(c, (56, 224, 232, clamp(ring * 235)))

            # Antenna stem & glowing golden star orb
            d_stem = sdf_round_rect(nx, ny, 0.0, -0.60, 0.035, 0.14, 0.02)
            a_stem = cov(d_stem, aa)
            if a_stem > 0:
                c = blend(c, (214, 232, 246, clamp(a_stem * 255)))
            d_orb = math.hypot(nx, ny + 0.75) - 0.095
            a_orb = cov(d_orb, aa)
            if a_orb > 0:
                c = blend(c, (255, 214, 68, clamp(a_orb * 255)))
            a_orb_hi = cov(math.hypot(nx + 0.025, ny + 0.775) - 0.035, aa)
            if a_orb_hi > 0:
                c = blend(c, (255, 252, 220, clamp(a_orb_hi * 240)))

            # Side headphones (coral-cyan cute ear cups)
            for sx in (-1.0, 1.0):
                d_ear = sdf_round_rect(nx, ny, sx * 0.63, 0.06, 0.10, 0.22, 0.07)
                a_ear = cov(d_ear, aa)
                if a_ear > 0:
                    c = blend(c, (62, 168, 255, clamp(a_ear * 255)))
                d_e2 = sdf_round_rect(nx, ny, sx * 0.65, 0.06, 0.05, 0.14, 0.04)
                a_e2 = cov(d_e2, aa)
                if a_e2 > 0:
                    c = blend(c, (152, 242, 255, clamp(a_e2 * 230)))

            # Cute shoulder silhouette
            d_body = sdf_round_rect(nx, ny, 0.0, 0.80, 0.44, 0.26, 0.18)
            a_body = cov(d_body, aa)
            if a_body > 0 and r_bg <= 0.92:
                c = blend(c, (232, 242, 252, clamp(a_body * 255)))
            d_scarf = sdf_round_rect(nx, ny, 0.0, 0.60, 0.34, 0.075, 0.06)
            a_scarf = cov(d_scarf, aa)
            if a_scarf > 0:
                c = blend(c, (255, 132, 74, clamp(a_scarf * 255)))

            # Rounded pearly-white robot head shell
            d_head = sdf_round_rect(nx, ny, 0.0, 0.06, 0.56, 0.47, 0.24)
            a_head_out = cov(d_head - 0.03, aa)
            if a_head_out > 0:
                c = blend(c, (20, 32, 46, clamp(a_head_out * 255)))
            a_head = cov(d_head, aa)
            if a_head > 0:
                sh = max(0.0, min(1.0, (ny + 0.42) / 0.95))
                hr = 248 - 22 * sh
                hg = 252 - 16 * sh
                hb = 255 - 8 * sh
                c = blend(c, (clamp(hr), clamp(hg), clamp(hb), clamp(a_head * 255)))

            # Deep navy OLED visor screen
            d_vis = sdf_round_rect(nx, ny, 0.0, 0.08, 0.44, 0.33, 0.16)
            a_vis = cov(d_vis, aa)
            if a_vis > 0:
                c = blend(c, (16, 28, 44, clamp(a_vis * 255)))

            # Subtle visor gloss highlight
            d_gl = sdf_round_rect(nx, ny, -0.14, -0.15, 0.20, 0.035, 0.03)
            a_gl = cov(d_gl, aa)
            if a_gl > 0 and d_vis < 0:
                c = blend(c, (120, 224, 255, clamp(a_gl * 55)))

            # Happy glowing cyan eyes + rosy cheeks
            for sx in (-1.0, 1.0):
                ex = sx * 0.18
                ey = 0.04
                d_eye = math.hypot((nx - ex) * 1.0, (ny - ey) * 0.88) - 0.085
                a_eye = cov(d_eye, aa)
                if a_eye > 0:
                    c = blend(c, (46, 240, 234, clamp(a_eye * 255)))
                a_spark = cov(math.hypot(nx - (ex - 0.028), ny - (ey - 0.032)) - 0.028, aa)
                if a_spark > 0:
                    c = blend(c, (245, 255, 255, clamp(a_spark * 250)))
                # Rosy cheek
                d_chk = math.hypot((nx - sx * 0.27) * 0.8, (ny - 0.18) * 1.25) - 0.055
                a_chk = cov(d_chk, aa)
                if a_chk > 0:
                    c = blend(c, (255, 126, 166, clamp(a_chk * 160)))

            # Warm cute smile arc
            r_sm = math.hypot(nx, ny - 0.14)
            if ny > 0.16 and abs(nx) < 0.14:
                a_sm = cov(abs(r_sm - 0.105) - 0.020, aa)
                if a_sm > 0:
                    c = blend(c, (132, 248, 255, clamp(a_sm * 245)))

            r, g, b, a = c
            px.append((a << 24) | (r << 16) | (g << 8) | b)
    return px


def main():
    img80 = render_avatar(80)
    img144 = render_avatar(144)
    lines = [
        "#ifndef MC_AI_AVATAR_H",
        "#define MC_AI_AVATAR_H",
        "/* Auto-generated original Starlight AI Buddy avatar (80x80 & 144x144) by tools/gen_ai_avatar.py */",
        "#include <stdint.h>",
        "",
        "static const uint32_t MC_AI_IMG_80[6400] = {",
    ]
    for i in range(0, len(img80), 12):
        lines.append("  " + ",".join(f"0x{v:08X}u" for v in img80[i : i + 12]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("static const uint32_t MC_AI_IMG_144[20736] = {")
    for i in range(0, len(img144), 12):
        lines.append("  " + ",".join(f"0x{v:08X}u" for v in img144[i : i + 12]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("#endif /* MC_AI_AVATAR_H */")
    out = SRC_DIR / "mc_ai_avatar.h"
    out.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Generated original AI Buddy avatar -> {out}")


if __name__ == "__main__":
    main()
