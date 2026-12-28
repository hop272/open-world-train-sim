#!/usr/bin/env python3
"""Generate the small tiling surface textures used by the Open World core.
All textures are our own work (procedural noise, no external images)."""
import os
import struct
import sys
import zlib

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "core", "textures")


def vnoise(n, cells, rng):
    g = rng.random((cells, cells))
    xs = np.arange(n) * cells / n
    x0 = np.floor(xs).astype(int) % cells
    x1 = (x0 + 1) % cells
    f = xs - np.floor(xs)
    f = f * f * (3 - 2 * f)
    fy = f[:, None]
    fx = f[None, :]
    a = g[np.ix_(x0, x0)]
    b = g[np.ix_(x0, x1)]
    c = g[np.ix_(x1, x0)]
    d = g[np.ix_(x1, x1)]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def fbm(n, base, octaves, rng, gain=0.55):
    out = np.zeros((n, n))
    amp = 1.0
    tot = 0.0
    cells = base
    for _ in range(octaves):
        out += amp * vnoise(n, cells, rng)
        tot += amp
        amp *= gain
        cells *= 2
    return out / tot


def save_png(path, rgb):
    h, w, _ = rgb.shape
    raw = b"".join(b"\x00" + rgb[y].tobytes() for y in range(h))

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def to_rgb(base, var, shade=None, gain=1.0):
    v = var[..., None]
    img = np.asarray(base, dtype=float)[None, None, :] * (0.72 + 0.56 * v)
    if shade is not None:
        img = img * shade[..., None]
    return np.clip(img * gain, 0, 255).astype(np.uint8)


def main():
    os.makedirs(OUT, exist_ok=True)
    rng = np.random.default_rng(20261228)
    n = 512
    # grass: two scales of green mottling
    f = fbm(n, 6, 6, rng)
    g = fbm(n, 24, 4, rng)
    shade = 0.62 + 0.55 * g
    save_png(os.path.join(OUT, "grass.png"), to_rgb((92, 112, 58), f, shade))
    # rock: grey with strong cracks
    f = fbm(n, 5, 6, rng, 0.62)
    r = np.abs(fbm(n, 10, 5, rng, 0.6) - 0.5) * 2.0
    shade = 0.55 + 0.6 * (1.0 - r)
    save_png(os.path.join(OUT, "rock.png"), to_rgb((128, 122, 112), f, shade))
    # soil: brown mottling
    f = fbm(n, 8, 6, rng, 0.6)
    g = fbm(n, 40, 3, rng)
    save_png(os.path.join(OUT, "soil.png"), to_rgb((112, 90, 66), f, 0.7 + 0.5 * g))
    # ballast: crushed stone, higher contrast speckle
    f = fbm(n, 64, 3, rng, 0.7)
    f2 = fbm(n, 128, 2, rng, 0.6)
    shade = 0.5 + 0.75 * (0.6 * f + 0.4 * f2)
    save_png(os.path.join(OUT, "ballast.png"), to_rgb((150, 146, 138), np.ones((n, n)) * 0.6, shade))
    # sleeper: dark creosoted wood with grain along x
    xs = np.linspace(0, 1, n, endpoint=False)
    grain = fbm(n, 3, 5, rng, 0.6)
    grain = 0.5 * grain + 0.5 * vnoise(n, 32, rng)
    line = np.tile((0.5 + 0.5 * np.sin(xs * 2 * np.pi * 3 + 2.0 * np.sin(xs * 2 * np.pi * 1)))[None, :], (n, 1))
    save_png(os.path.join(OUT, "sleeper.png"), to_rgb((82, 66, 52), grain, 0.65 + 0.45 * line, 1.0))
    # metal: faint streaked grey for frog blocks and check rails
    f = fbm(n, 12, 5, rng, 0.6)
    save_png(os.path.join(OUT, "metal.png"), to_rgb((118, 114, 108), f, 0.7 + 0.5 * f))
    print("textures written to", OUT)


if __name__ == "__main__":
    sys.exit(main())
