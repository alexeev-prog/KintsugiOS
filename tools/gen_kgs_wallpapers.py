#!/usr/bin/env python3
"""Generate the KGS kintsugi wallpaper set and 128x80 preview tiles.

The images are plain binary PPM (P6), the only raster format KGS decodes.
Everything is deterministic: running the script twice produces identical
files, so the assets can be rebuilt without churn.
"""
from __future__ import annotations

import math
import random
from pathlib import Path

W, H = 640, 400
TW, TH = 128, 80
OUT = Path("system/images/kgs")


def clamp(v: float) -> float:
    return 0.0 if v < 0 else 255.0 if v > 255 else v


def mix(a: tuple[int, int, int], b: tuple[int, int, int], t: float) -> tuple[int, int, int]:
    t = max(0.0, min(1.0, t))
    return (
        int(a[0] + (b[0] - a[0]) * t),
        int(a[1] + (b[1] - a[1]) * t),
        int(a[2] + (b[2] - a[2]) * t),
    )


class Canvas:
    def __init__(self) -> None:
        self.px = bytearray(W * H * 3)

    def put(self, x: int, y: int, color: tuple[int, int, int], alpha: float = 1.0) -> None:
        if x < 0 or y < 0 or x >= W or y >= H:
            return
        i = (y * W + x) * 3
        if alpha >= 0.999:
            self.px[i] = int(clamp(color[0]))
            self.px[i + 1] = int(clamp(color[1]))
            self.px[i + 2] = int(clamp(color[2]))
            return
        if alpha <= 0:
            return
        inv = 1.0 - alpha
        self.px[i] = int(clamp(self.px[i] * inv + color[0] * alpha))
        self.px[i + 1] = int(clamp(self.px[i + 1] * inv + color[1] * alpha))
        self.px[i + 2] = int(clamp(self.px[i + 2] * inv + color[2] * alpha))

    def disc(self, cx: float, cy: float, radius: float, color, glow: float = 0.0) -> None:
        r = int(radius + glow + 1)
        for y in range(int(cy) - r, int(cy) + r + 1):
            for x in range(int(cx) - r, int(cx) + r + 1):
                d = math.hypot(x - cx, y - cy)
                if d <= radius:
                    edge = min(1.0, radius - d + 0.5)
                    self.put(x, y, color, edge)
                elif glow > 0 and d <= radius + glow:
                    t = 1.0 - (d - radius) / glow
                    self.put(x, y, color, 0.18 * t * t)

    def line(self, x0: float, y0: float, x1: float, y1: float, color, width: float = 1.0, alpha: float = 1.0) -> None:
        steps = int(max(abs(x1 - x0), abs(y1 - y0)) * 2) + 1
        for i in range(steps + 1):
            t = i / steps
            x = x0 + (x1 - x0) * t
            y = y0 + (y1 - y0) * t
            half = width / 2
            for oy in range(int(-half), int(half) + 2):
                for ox in range(int(-half), int(half) + 2):
                    if ox * ox + oy * oy <= half * half + 0.25:
                        self.put(int(x) + ox, int(y) + oy, color, alpha)

    def vein(self, rng: random.Random, x: float, y: float, length: int, color) -> None:
        angle = rng.uniform(-0.5, 0.5) + (0 if x < W / 2 else math.pi)
        for step in range(length):
            nx = x + math.cos(angle) * 3.0
            ny = y + math.sin(angle) * 3.0
            self.line(x, y, nx, ny, color, 4.0, 0.10)
            self.line(x, y, nx, ny, color, 1.6, 0.85)
            x, y = nx, ny
            angle += rng.uniform(-0.22, 0.22)
            if x < -20 or x > W + 20 or y < -20 or y > H + 20:
                break
            if rng.random() < 0.08:
                self.line(x, y, x + rng.uniform(-22, 22), y + rng.uniform(-18, 18), color, 0.8, 0.7)

    def grain(self, amount: int = 3) -> None:
        rng = random.Random(7717)
        for i in range(0, len(self.px), 3):
            n = rng.randint(-amount, amount)
            for c in range(3):
                self.px[i + c] = int(clamp(self.px[i + c] + n))

    def save(self, name: str) -> None:
        OUT.mkdir(parents=True, exist_ok=True)
        (OUT / f"{name}.PPM").write_bytes(b"P6\n640 400\n255\n" + bytes(self.px))
        thumb = bytearray(TW * TH * 3)
        for ty in range(TH):
            for tx in range(TW):
                rs = gs = bs = 0
                for oy in range(5):
                    base = ((ty * 5 + oy) * W + tx * 5) * 3
                    for ox in range(5):
                        i = base + ox * 3
                        rs += self.px[i]
                        gs += self.px[i + 1]
                        bs += self.px[i + 2]
                o = (ty * TW + tx) * 3
                thumb[o] = rs // 25
                thumb[o + 1] = gs // 25
                thumb[o + 2] = bs // 25
        (OUT / f"T_{name}.PPM").write_bytes(b"P6\n128 80\n255\n" + bytes(thumb))


def base_gradient(c: Canvas, top, bottom, curve: float = 1.0) -> None:
    for y in range(H):
        t = (y / (H - 1)) ** curve
        color = mix(top, bottom, t)
        for x in range(W):
            c.put(x, y, color)


def sumi() -> None:
    c = Canvas()
    base_gradient(c, (15, 14, 15), (30, 25, 21), 0.85)
    for y in range(H):
        for x in range(W):
            d = math.hypot((x - 455) / 250, (y - 115) / 210)
            if d < 1.0:
                c.put(x, y, (78, 60, 34), 0.18 * (1.0 - d) ** 2)
    c.disc(474, 112, 57, (206, 169, 96), 26)
    c.disc(474, 112, 48, (222, 189, 118))
    rng = random.Random(20261202)
    for _ in range(5):
        side = rng.randint(0, 2)
        if side == 0:
            c.vein(rng, -5, rng.uniform(40, 360), 150, (196, 156, 78))
        elif side == 1:
            c.vein(rng, rng.uniform(40, 600), H + 5, 140, (186, 146, 70))
        else:
            c.vein(rng, W + 5, rng.uniform(60, 340), 140, (206, 166, 88))
    c.grain(3)
    c.save("SUMI")


def koyo() -> None:
    c = Canvas()
    base_gradient(c, (13, 20, 44), (54, 44, 66), 0.7)
    rng = random.Random(11)
    for _ in range(90):
        x, y = rng.randrange(W), rng.randrange(0, 210)
        c.put(x, y, (226, 216, 190), rng.uniform(0.18, 0.6))
    c.disc(470, 96, 44, (214, 189, 134), 34)
    c.disc(470, 96, 37, (230, 207, 154))
    for layer, (base_y, amp, col) in enumerate(
        [(238, 26, (31, 36, 62)), (282, 22, (24, 27, 48)), (330, 16, (17, 19, 34))]
    ):
        for x in range(W):
            y = base_y + math.sin(x / (52 - layer * 8) + layer * 1.7) * amp + math.sin(x / 19.0) * 4
            for yy in range(int(y), H):
                c.put(x, yy, col)
        for x in range(W):
            y = base_y + math.sin(x / (52 - layer * 8) + layer * 1.7) * amp + math.sin(x / 19.0) * 4
            c.put(x, int(y), (150, 118, 62), 0.55)
    c.grain(2)
    c.save("KOYO")


def sakura() -> None:
    c = Canvas()
    base_gradient(c, (246, 233, 225), (222, 188, 184), 1.1)
    c.disc(486, 96, 62, (255, 246, 232), 40)
    rng = random.Random(5)
    branch = (86, 58, 54)
    pts = [(-20, 340), (90, 292), (160, 300), (238, 226), (330, 214), (410, 132), (520, 118), (600, 44)]
    for i in range(len(pts) - 1):
        c.line(pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1], branch, 5 - i * 0.4, 0.95)
    for _ in range(140):
        x = rng.uniform(0, W)
        y = rng.uniform(0, H)
        r = rng.uniform(2.0, 5.0)
        col = rng.choice([(221, 146, 156), (238, 170, 176), (206, 122, 136), (244, 196, 198)])
        for oy in range(-4, 5):
            for ox in range(-6, 7):
                if (ox / (r * 1.5)) ** 2 + (oy / r) ** 2 <= 1.0:
                    c.put(int(x) + ox, int(y) + oy, col, rng.uniform(0.55, 0.95))
    c.grain(2)
    c.save("SAKURA")


def umi() -> None:
    c = Canvas()
    horizon = 188
    for y in range(horizon):
        c.put(0, y, mix((18, 50, 82), (126, 190, 202), (y / horizon) ** 0.8))
        color = mix((18, 50, 82), (126, 190, 202), (y / horizon) ** 0.8)
        for x in range(W):
            c.put(x, y, color)
    for y in range(horizon, H):
        t = (y - horizon) / (H - horizon)
        color = mix((40, 118, 132), (8, 40, 62), t ** 0.75)
        for x in range(W):
            c.put(x, y, color)
    c.disc(486, 172, 34, (248, 228, 178), 30)
    rng = random.Random(9)
    for _ in range(120):
        y = rng.uniform(horizon + 6, H - 4)
        x = 486 + rng.uniform(-90, 90)
        length = rng.uniform(4, 26)
        c.line(x - length, y, x + length, y, (236, 214, 168), 1.0, rng.uniform(0.12, 0.5))
    for band in range(horizon + 22, H, 18):
        for x in range(W):
            y = band + math.sin(x / 38 + band) * 2
            c.put(x, int(y), (180, 226, 222), 0.10)
    c.grain(2)
    c.save("UMI")


def yuyake() -> None:
    c = Canvas()
    horizon = 274
    for y in range(horizon):
        t = y / horizon
        if t < 0.55:
            color = mix((34, 27, 62), (150, 70, 82), t / 0.55)
        else:
            color = mix((150, 70, 82), (246, 166, 104), (t - 0.55) / 0.45)
        for x in range(W):
            c.put(x, y, color)
    c.disc(330, 222, 46, (252, 214, 146), 46)
    c.disc(330, 222, 36, (255, 230, 172))
    rng = random.Random(31)
    for _ in range(26):
        y = rng.uniform(40, horizon - 40)
        x = rng.uniform(0, W)
        length = rng.uniform(40, 190)
        c.line(x, y, x + length, y + rng.uniform(-3, 3), (250, 178, 132), 2.0, rng.uniform(0.12, 0.34))
    for layer, (base_y, amp, col) in enumerate([(262, 18, (66, 42, 68)), (306, 20, (42, 30, 52)), (350, 12, (24, 19, 34))]):
        for x in range(W):
            y = base_y + math.sin(x / (60 - layer * 9) + layer * 2.0) * amp
            for yy in range(int(y), H):
                c.put(x, yy, col)
        for x in range(W):
            y = base_y + math.sin(x / (60 - layer * 9) + layer * 2.0) * amp
            c.put(x, int(y), (244, 150, 96), 0.42)
    c.grain(3)
    c.save("YUYAKE")


def main() -> None:
    sumi()
    koyo()
    sakura()
    umi()
    yuyake()
    print(f"generated 5 wallpapers and previews in {OUT}")


if __name__ == "__main__":
    main()
