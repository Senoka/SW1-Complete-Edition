#!/usr/bin/env python3
"""Draws the program's pictures: scene.jpg (the window's background), seal.png (the emblem), icon.ico, petal.png. Nothing here comes from the games.

  python paint.py [<folder for the store's pictures>]      needs Pillow and numpy; the finished pictures are in the repository"""
import math
import os
import random
import sys

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
INK, PAPER, RED, GOLD = (13, 13, 27), (246, 236, 221), (190, 38, 46), (222, 178, 104)


def noise(w, h, cells, seed, octaves=5):
    """Soft clouds, 0 to 1."""
    rng, out, total = np.random.default_rng(seed), np.zeros((h, w), np.float32), 0
    for o in range(octaves):
        nx, ny = max(2, int(cells * 2 ** o)), max(2, int(cells * 2 ** o * h / w) + 1)
        layer = Image.fromarray((rng.random((ny, nx)) * 255).astype(np.uint8)).resize((w, h), Image.BICUBIC)
        out += np.asarray(layer, np.float32) / 255 * 0.55 ** o
        total += 0.55 ** o
    return out / total


def mix(a, b, t):
    t = np.clip(t, 0, 1)[..., None] if isinstance(t, np.ndarray) else t
    return np.asarray(a, np.float32) * (1 - t) + np.asarray(b, np.float32) * t


def sky(w, h, moon):
    y = np.linspace(0, 1, h, dtype=np.float32)[:, None].repeat(w, 1)
    x = np.linspace(0, 1, w, dtype=np.float32)[None].repeat(h, 0)
    out = mix(np.array([10, 11, 28]), np.array([38, 31, 66]), y / 0.55)
    out = mix(out, np.array([126, 62, 88]), np.clip((y - 0.40) / 0.32, 0, 1) ** 1.4)
    out = mix(out, np.array([226, 134, 104]), np.clip((y - 0.62) / 0.2, 0, 1) ** 1.8 * 0.75)
    mx, my, r = moon
    d = np.hypot((x - mx) * w / h, y - my)
    out = mix(out, np.array([232, 190, 186]), np.exp(-(d / 0.42) ** 2) * 0.34)
    clouds = noise(w, h, 3, 7) * 0.65 + noise(w, h // 1, 9, 8) * 0.35
    bands = np.clip((clouds - 0.47) * 4.2, 0, 1) * np.clip(1.25 - y * 1.2, 0, 1)
    out = mix(out, np.array([94, 70, 112]), bands * 0.42)
    rng = np.random.default_rng(3)
    for _ in range(230):  # stars
        sx, sy = int(rng.random() * w), int(rng.random() ** 1.6 * h * 0.5)
        if d[sy, sx] > r * 1.5:
            out[sy:sy + 2, sx:sx + 2] += rng.random() * 120 * (1 - bands[sy, sx])
    edge = np.clip((r - d) * h / 2.5, 0, 1)
    face = mix(np.array([255, 243, 222]), np.array([236, 196, 178]), np.clip((y - my + r) / (2 * r), 0, 1) ** 1.5)
    seas = np.clip((noise(w, h, 7, 21) - 0.52) * 5, 0, 1)
    face = mix(face, np.array([214, 180, 172]), seas * 0.5)
    out = mix(out, face, edge)
    out = mix(out, np.array([88, 60, 98]), edge * np.clip((clouds - 0.60) * 6, 0, 1) * np.clip((y - my) / r + 0.35, 0, 1) * 0.55)  # a cloud before it
    return np.clip(out, 0, 255)


def ridge(w, h, base, rough, seed, points=9):
    """The upper edge of a chain of mountains."""
    rng = random.Random(seed)
    x = np.linspace(0, 1, w)
    line = np.zeros(w)
    for k in range(points):
        c, s, t = rng.random(), 0.03 + rng.random() * 0.13, rng.random()
        line = np.maximum(line, t * np.clip(1 - np.abs(x - c) / (s * 2.2), 0, 1) ** 1.15)
    n = np.interp(x, np.linspace(0, 1, 90), [rng.random() for _ in range(90)]) * 0.12 + np.interp(x, np.linspace(0, 1, 420), [rng.random() for _ in range(420)]) * 0.035
    return (base - (line + n) * rough) * h


def hill(image, edge, colour, haze, h):
    w = image.shape[1]
    y = np.arange(image.shape[0], dtype=np.float32)[:, None]
    inside = np.clip(y - edge[None, :], 0, 1)
    far = np.clip((y - np.median(edge) + h * 0.06) / (h * 0.17), 0, 1) * np.ones((1, w), np.float32)
    return mix(image, mix(np.array(colour, np.float32), np.array(haze, np.float32), far), inside * np.ones((1, w), np.float32))


def roof(d, x, y, half, height, colour, light, lift=0.30, over=1.22):
    """A curved roof: x the middle, y its foot, `half` half the wall under it."""
    out = half * over
    left, steps = [], 26
    for i in range(steps + 1):
        t = i / steps
        px = -out + (out - half * 0.60) * t
        py = -height * (t ** 1.75) - height * lift * (1 - t) ** 5
        left.append((px, py))
    top = left + [(-p, q) for p, q in reversed(left)]
    under = [(out, -height * lift + height * 0.16), (out * 0.86, height * 0.10), (-out * 0.86, height * 0.10), (-out, -height * lift + height * 0.16)]
    d.polygon([(x + a, y + b) for a, b in top + under], fill=colour)
    d.line([(x + a, y + b) for a, b in top], fill=light, width=max(2, int(height * 0.045)))
    for i in range(1, 12):  # rows of tiles
        a = -1 + i / 6
        d.line([(x + a * half * 0.60, y - height * 0.98), (x + a * out * 0.93, y - height * 0.10)], fill=tuple(int(c * 0.72 + l * 0.28) for c, l in zip(colour, light)), width=max(1, int(height * 0.018)))


def gable(d, x, y, half, height, colour, light, wall):
    pts = []
    for i in range(15):
        t = i / 14
        pts.append((-half + half * t, -height * t ** 1.5 - height * 0.10 * (1 - t) ** 4))
    shape = pts + [(-a, b) for a, b in reversed(pts)]
    d.polygon([(x + a, y + b) for a, b in shape], fill=colour)
    d.polygon([(x + a * 0.62, y + b * 0.62) for a, b in shape], fill=wall)
    d.line([(x + a, y + b) for a, b in shape], fill=light, width=max(2, int(height * 0.09)))


def castle(w, h, cx, foot, size):
    """A keep of five roofs on its stone base, as a picture with see-through surroundings, and its lit windows alone."""
    body, lamps = Image.new('RGBA', (w, h), (0, 0, 0, 0)), Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d, g = ImageDraw.Draw(body), ImageDraw.Draw(lamps)
    tile, rim, plaster, shade, stone = (30, 27, 50), (150, 122, 150), (176, 158, 178), (112, 98, 130), (46, 40, 64)
    u = size
    base = [(cx - 3.15 * u, foot + 0.9 * u)] + [(cx - (3.15 - 0.85 * (1 - (1 - t) ** 1.7)) * u, foot + (0.9 - 1.9 * t) * u) for t in np.linspace(0, 1, 14)]
    d.polygon([tuple(map(float, p)) for p in base + [(2 * cx - a, b) for a, b in reversed(base)]], fill=stone)
    rng = random.Random(5)
    for row in range(9):  # the stones
        yy, t = foot + (0.80 - row * 0.21) * u, row / 9
        wide = (3.05 - 0.8 * (1 - (1 - t) ** 1.7)) * u
        x = cx - wide
        while x < cx + wide:
            step = (0.24 + rng.random() * 0.26) * u
            c = rng.randint(-9, 14)
            d.rounded_rectangle([x + 2, yy - 0.19 * u, min(x + step, cx + wide) - 2, yy], 0.05 * u, fill=(stone[0] + c, stone[1] + c, stone[2] + c + 3))
            x += step
    y = foot - 1.0 * u
    for tier, (half, wall, top) in enumerate([(2.12, 0.92, 0.66), (1.72, 0.78, 0.60), (1.32, 0.70, 0.56), (0.98, 0.62, 0.50), (0.70, 0.62, 0.74)]):
        half, wall, top = half * u, wall * u, top * u
        d.rectangle([cx - half, y - wall, cx + half, y], fill=plaster)
        d.rectangle([cx - half, y - wall, cx - half * 0.18, y], fill=tuple((a * 2 + b) // 3 for a, b in zip(plaster, shade)))
        d.rectangle([cx - half, y - wall * 0.36, cx + half, y], fill=(52, 44, 66))  # the dark boards below
        count = (9, 7, 5, 5, 3)[tier]
        for i in range(count):
            wx = cx + (i - (count - 1) / 2) * half * 1.78 / count
            ww, wy = half * 0.42 / count * 1.25, y - wall * 0.80
            lit = rng.random() < (0.62 if tier < 4 else 1)
            d.rectangle([wx - ww, wy, wx + ww, wy + wall * 0.34], fill=(236, 146, 74) if lit else (40, 34, 56))
            if lit:
                g.rectangle([wx - ww, wy, wx + ww, wy + wall * 0.34], fill=(196, 92, 36, 255))
            for bar in (-0.33, 0.33):
                d.line([(wx + ww * bar, wy), (wx + ww * bar, wy + wall * 0.34)], fill=(46, 36, 52), width=max(1, int(u * 0.022)))
        y -= wall
        roof(d, cx, y + top * 0.08, half, top, tile, rim)
        if tier in (0, 2):
            for side in (-1, 1) if tier == 0 else (0,):
                gable(d, cx + side * half * 0.56, y - top * 0.02, half * (0.36 if tier == 0 else 0.44), top * 0.78, tile, rim, plaster)
        if tier == 1:
            gable(d, cx, y - top * 0.02, half * 0.40, top * 0.92, tile, rim, plaster)
        if tier < 4:
            y -= top * 0.62
    ridge_y = y - 0.66 * u
    d.rounded_rectangle([cx - 0.50 * u, ridge_y - 0.09 * u, cx + 0.50 * u, ridge_y + 0.05 * u], 0.03 * u, fill=tile, outline=rim, width=max(1, int(u * 0.02)))
    for side in (-1, 1):  # the gold fish on the ridge
        px = cx + side * 0.45 * u
        d.polygon([(px, ridge_y), (px + side * 0.09 * u, ridge_y - 0.14 * u), (px + side * 0.02 * u, ridge_y - 0.30 * u), (px - side * 0.09 * u, ridge_y - 0.40 * u),
                   (px - side * 0.03 * u, ridge_y - 0.24 * u), (px - side * 0.10 * u, ridge_y - 0.06 * u)], fill=(214, 168, 96))
    return body, lamps


def pine(d, x, y, size, colour, rng):
    lean = rng.uniform(-0.12, 0.12) * size
    d.line([(x, y), (x + lean * 0.4, y - size * 0.5), (x + lean, y - size)], fill=colour, width=max(2, int(size * 0.045)))
    for k in range(5):
        t = 0.34 + k * 0.15
        cy, cx, r = y - size * t, x + lean * t + rng.uniform(-0.12, 0.12) * size, size * (0.34 - k * 0.045)
        for _ in range(7):
            ox, oy = rng.uniform(-0.75, 0.75) * r, rng.uniform(-0.16, 0.16) * r
            d.ellipse([cx + ox - r * 0.48, cy + oy - r * 0.20, cx + ox + r * 0.48, cy + oy + r * 0.17], fill=colour)


def blossom(w, h, seed=11):
    """A cherry branch that comes in from the upper right corner."""
    big = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d, rng, tips = ImageDraw.Draw(big), random.Random(seed), []

    def grow(x, y, angle, length, width, depth):
        for _ in range(5):
            nx, ny = x + math.cos(angle) * length / 5, y + math.sin(angle) * length / 5
            d.line([(x, y), (nx, ny)], fill=(24, 17, 32), width=max(2, int(width)))
            d.ellipse([nx - width / 2, ny - width / 2, nx + width / 2, ny + width / 2], fill=(24, 17, 32))
            x, y, width = nx, ny, width * 0.93
            angle += rng.uniform(-0.17, 0.15)
            if depth < 3 and rng.random() < 0.50:
                grow(x, y, angle + rng.choice((-1, 1)) * rng.uniform(0.45, 0.95), length * rng.uniform(0.42, 0.66), width * 0.62, depth + 1)
            if depth >= 2:
                tips.append((x, y))
        if depth < 3:
            grow(x, y, angle + rng.uniform(-0.25, 0.25), length * 0.66, width * 0.72, depth + 1)
        tips.append((x, y))
    grow(w * 1.02, h * 0.045, math.radians(165), w * 0.155, w * 0.0085, 0)
    grow(w * 1.02, h * 0.20, math.radians(196), w * 0.085, w * 0.0055, 1)
    for x, y in tips:
        for _ in range(rng.randint(1, 4)):
            cx, cy, r = x + rng.gauss(0, w * 0.0085), y + rng.gauss(0, w * 0.0085), w * rng.uniform(0.0026, 0.0052)
            tone, turn = rng.random(), rng.uniform(0, 1.3)
            colour = tuple(int(a + (b - a) * tone) for a, b in zip((198, 112, 142), (255, 219, 226)))
            for k in range(5):
                a = turn + k * math.tau / 5
                px, py = cx + math.cos(a) * r * 0.62, cy + math.sin(a) * r * 0.62
                d.ellipse([px - r * 0.52, py - r * 0.52, px + r * 0.52, py + r * 0.52], fill=colour)
            d.ellipse([cx - r * 0.2, cy - r * 0.2, cx + r * 0.2, cy + r * 0.2], fill=(236, 156, 120))
    return big


def scene(w, h, castle_x=0.735, moon=(0.715, 0.345, 0.255), size=0.0475, branch=True):
    s = 2  # drawn twice as large
    W, H = w * s, h * s
    image = sky(W, H, moon)
    image = hill(image, ridge(W, H, 0.80, 0.27, 4, 11), (92, 58, 96), (206, 126, 116), H)
    image = hill(image, ridge(W, H, 0.84, 0.18, 9, 10), (62, 42, 78), (150, 88, 104), H)
    x = np.linspace(0, 1, W)
    mound = (0.885 - 0.135 * np.exp(-((x - castle_x) / 0.165) ** 2) - 0.012 * np.sin(x * 23)) * H
    picture = Image.fromarray(image.astype(np.uint8)).convert('RGBA')
    keep, lamps = castle(W, H, castle_x * W, 0.762 * H, size * W)
    glow = Image.new('RGBA', (W, H), (232, 170, 176, 0))
    glow.putalpha(keep.getchannel('A').filter(ImageFilter.GaussianBlur(W * 0.012)).point(lambda v: v // 4))
    picture.alpha_composite(glow)
    picture.alpha_composite(keep)
    lit = lamps.filter(ImageFilter.GaussianBlur(W * 0.0045))
    picture = Image.fromarray(np.clip(np.asarray(picture.convert('RGB'), np.float32) + np.asarray(lit.convert('RGB'), np.float32) * (np.asarray(lit.getchannel('A'), np.float32) / 255)[..., None] * 0.7, 0, 255).astype(np.uint8))
    image = hill(np.asarray(picture, np.float32), mound, (34, 26, 48), (78, 50, 78), H)
    picture = Image.fromarray(image.astype(np.uint8)).convert('RGBA')
    d, rng = ImageDraw.Draw(picture), random.Random(2)
    for _ in range(70):
        px = rng.random()
        if abs(px - castle_x) > 0.10 or rng.random() < 0.25:
            at = int(px * (W - 1))
            pine(d, at, mound[at] + 0.012 * H, H * rng.uniform(0.055, 0.115), (30, 23, 43), rng)
    image = np.asarray(picture.convert('RGB'), np.float32)
    y = np.linspace(0, 1, H, dtype=np.float32)[:, None].repeat(W, 1)
    fog = noise(W, H, 4, 33) * np.clip(1 - np.abs(y - 0.90) / 0.13, 0, 1)
    image = mix(image, np.array([196, 124, 128]), np.clip((fog - 0.22) * 1.5, 0, 0.55))
    front = (0.965 - 0.02 * np.sin(x * 9 + 1) - 0.030 * np.exp(-((x - 0.05) / 0.2) ** 2)) * H
    image = hill(image, front, (13, 11, 22), (9, 8, 17), H)
    picture = Image.fromarray(image.astype(np.uint8)).convert('RGBA')
    d = ImageDraw.Draw(picture)
    for _ in range(64):  # an army before the castle: banners on poles
        px = rng.random() ** 0.8
        at, tall = int(px * (W - 1)), H * rng.uniform(0.055, 0.125)
        foot, wide = front[at] + 0.02 * H, H * rng.uniform(0.011, 0.018)
        red = rng.random()
        cloth = tuple(int(c * (0.55 + 0.45 * red)) for c in (150, 32, 42)) if red > 0.35 else (25, 20, 36)
        d.line([(at, foot), (at, foot - tall)], fill=(12, 10, 20), width=max(3, int(W * 0.0011)))
        d.rectangle([at, foot - tall, at + wide, foot - tall * 0.34], fill=cloth)
        d.line([(at - 2, foot - tall), (at + wide, foot - tall)], fill=(12, 10, 20), width=max(3, int(W * 0.0011)))
        d.ellipse([at + wide * 0.22, foot - tall * 0.93, at + wide * 0.78, foot - tall * 0.93 + wide * 0.56], fill=(230, 206, 176) if red > 0.35 else (92, 74, 96))
    if branch:
        tree = blossom(W, H)
        soft = tree.filter(ImageFilter.GaussianBlur(W * 0.0009))
        picture.alpha_composite(soft)
    out = picture.convert('RGB').resize((w, h), Image.LANCZOS)
    grain = np.random.default_rng(1).normal(0, 1.5, (h, w, 1))
    return Image.fromarray(np.clip(np.asarray(out, np.float32) + grain, 0, 255).astype(np.uint8))


def seal(size):
    """The red stamp with a keep's outline and the character for a samurai's helmet crest: two horns over a disc."""
    s = size * 4
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([s * 0.03, s * 0.03, s * 0.97, s * 0.97], s * 0.13, fill=(150, 26, 34))
    d.rounded_rectangle([s * 0.045, s * 0.045, s * 0.955, s * 0.955], s * 0.12, fill=RED)
    d.rounded_rectangle([s * 0.095, s * 0.095, s * 0.905, s * 0.905], s * 0.085, outline=PAPER, width=int(s * 0.022))
    c = s / 2

    def horn(side):
        out, back = [], []
        for i in range(31):
            t = i / 30
            a = math.radians(86 - 118 * t)
            r = s * (0.325 + 0.03 * t)
            x, y = math.cos(a) * r * 0.86, math.sin(a) * r
            n = s * (0.066 * (1 - t) ** 0.75 + 0.002)
            out.append((c + side * (x + math.cos(a) * n), s * 0.455 + y + math.sin(a) * n))
            back.append((c + side * (x - math.cos(a) * n), s * 0.455 + y - math.sin(a) * n))
        d.polygon(out + back[::-1], fill=PAPER)
    horn(1), horn(-1)
    d.ellipse([c - s * 0.135, s * 0.40 - s * 0.135, c + s * 0.135, s * 0.40 + s * 0.135], fill=PAPER)
    d.ellipse([c - s * 0.075, s * 0.40 - s * 0.075, c + s * 0.075, s * 0.40 + s * 0.075], fill=RED)
    d.polygon([(c - s * 0.10, s * 0.66), (c + s * 0.10, s * 0.66), (c + s * 0.055, s * 0.86), (c - s * 0.055, s * 0.86)], fill=PAPER)
    return im.resize((size, size), Image.LANCZOS)


def petal(size=64):
    s = size * 4
    im = Image.new('RGBA', (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    pts = [(s * (0.5 + 0.27 * math.sin(t) * (1 - 0.32 * math.cos(t))), s * (0.52 - 0.40 * math.cos(t))) for t in np.linspace(0, math.tau, 60)]
    d.polygon(pts, fill=(255, 205, 216, 235))
    d.polygon([(s * 0.5, s * 0.21), (s * 0.44, s * 0.08), (s * 0.56, s * 0.08)], fill=(0, 0, 0, 0))
    return im.resize((size, size), Image.LANCZOS)


def letters(d, x, y, text, size, colour, space=0.0, middle=False, font='georgia.ttf'):
    f = ImageFont.truetype(os.path.join(os.environ.get('WINDIR', ''), 'Fonts', font), size)
    wide = sum(d.textlength(c, font=f) + size * space for c in text) - size * space
    x -= wide / 2 if middle else 0
    for c in text:
        d.text((x, y), c, font=f, fill=colour)
        x += d.textlength(c, font=f) + size * space
    return wide


def title(im, x, y, size, middle=False):
    """The name, with its shadow."""
    top = Image.new('RGBA', im.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(top)
    letters(d, x, y, 'Samurai Warriors', size, PAPER, 0, middle)
    letters(d, x + (0 if middle else size * 0.05), y + size * 1.28, 'COMPLETE EDITION', int(size * 0.30), GOLD, 0.30, middle, 'seguisb.ttf')
    dark = Image.new('RGBA', im.size, (8, 6, 18, 0))
    dark.putalpha(top.getchannel('A').filter(ImageFilter.GaussianBlur(size * 0.10)).point(lambda v: min(255, int(v * 1.7))))
    im.alpha_composite(dark)
    im.alpha_composite(top)


def shade(im, left=0, bottom=0):
    a = np.zeros((im.height, im.width), np.float32)
    a = np.maximum(a, left * np.clip(1 - np.linspace(0, 1, im.width) / 0.62, 0, 1)[None])
    a = np.maximum(a, bottom * np.clip((np.linspace(0, 1, im.height) - 0.55) / 0.35, 0, 1)[:, None])
    dark = Image.new('RGBA', im.size, (11, 11, 24, 0))
    dark.putalpha(Image.fromarray((a * 255).astype(np.uint8)))
    im.alpha_composite(dark)


def store(folder):
    """The pictures of the page on recomplauncher.com."""
    os.makedirs(folder, exist_ok=True)
    save = lambda im, name, **more: im.convert('RGB' if name.endswith('jpg') else im.mode).save(os.path.join(folder, name), optimize=True, **more)
    save(scene(1920, 620, castle_x=0.72, moon=(0.715, 0.40, 0.33), size=0.027).resize((3840, 1240), Image.LANCZOS), 'backdrop 3840x1240.jpg', quality=90)
    im = scene(1200, 1800, castle_x=0.5, moon=(0.5, 0.40, 0.235), size=0.108).convert('RGBA')
    shade(im, bottom=0.92)
    title(im, 600, 1440, 128, True)
    save(im.convert('RGB').resize((600, 900), Image.LANCZOS), 'cover 600x900.png')
    im = scene(1840, 860, castle_x=0.77, moon=(0.755, 0.37, 0.28), size=0.041).convert('RGBA')
    shade(im, left=0.75)
    stamp = seal(150)
    im.alpha_composite(stamp, (100, 200))
    title(im, 96, 385, 132)
    save(im.convert('RGB').resize((920, 430), Image.LANCZOS), 'grid 920x430.png')
    save(seal(512), 'icon 512x512.png')
    im = Image.new('RGBA', (1500, 420), (0, 0, 0, 0))
    im.alpha_composite(seal(300), (20, 50))
    title(im, 370, 70, 132)
    save(im.crop(im.getbbox()), 'logo.png')


def main():
    if len(sys.argv) > 1:
        return store(sys.argv[1])
    scene(2240, 1320).save(os.path.join(HERE, 'scene.jpg'), quality=88, optimize=True)
    seal(256).save(os.path.join(HERE, 'seal.png'), optimize=True)
    petal().save(os.path.join(HERE, 'petal.png'), optimize=True)
    seal(256).save(os.path.join(HERE, 'icon.ico'), sizes=[(n, n) for n in (16, 20, 24, 32, 40, 48, 64, 128, 256)])


if __name__ == '__main__':
    main()
