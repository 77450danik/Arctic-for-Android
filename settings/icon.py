"""Draws the wallpapers of the themes into F:/projects/pixel6y-build/wallpapers."""
import math, os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter


W, H = 2560, 1440
X, Y = np.meshgrid(np.linspace(0, 16 / 9, W), np.linspace(0, 1, H))


def mix(a, b, t):
    return a * (1 - t[..., None]) + b * t[..., None]


def color(text):
    return np.array([int(text[i:i + 2], 16) for i in (0, 2, 4)], float)


def smooth(t):
    t = np.clip(t, 0, 1)
    return t * t * (3 - 2 * t)


def ribbons(back, colors, seed, count=9, shade=0.35):
    """Folds of cloth over a soft background: each ribbon lit at its upper edge and dark under it."""
    rng = np.random.default_rng(seed); out = mix(color(back[0]), color(back[1]), smooth(Y * 0.9 + X * 0.12))
    for i in range(count):
        t = i / (count - 1); phase, bend = rng.uniform(0, 6.28, 2)
        line = 0.3 + 0.62 * t + 0.16 * np.sin(X * (1.5 + 0.5 * t) + phase * 0.25 + t * 2.2) + 0.05 * np.sin(X * 3.4 + bend) - 0.2 * (X - 0.9)
        depth = (Y - line) / (0.2 + 0.1 * t)
        body = smooth((Y - line) * 260) * (0.94 - 0.08 * t)
        base = mix(color(colors[i % len(colors)]), color(colors[(i + 1) % len(colors)]), smooth(X / 1.78 + 0.25 * np.sin(Y * 3 + phase)))
        light = np.exp(-np.clip(depth, 0, None) * 5.5)[..., None]
        base = base * (1 - shade + shade * np.exp(-np.clip(depth, 0, None) * 1.1)[..., None]) + (255 - base) * light * 0.34
        under = np.exp(-np.clip(line - Y, 0, None) * 26)[..., None] * (1 - body[..., None])
        out = out * (1 - under * 0.3)
        out = out * (1 - body[..., None]) + base * body[..., None]
    return out


def glow(back, spots):
    out = mix(color(back[0]), color(back[1]), smooth(Y))
    for x, y, r, c, power in spots:
        d = np.hypot((X - x) * 0.8, Y - y + 0.1 * np.sin(X * 3 + x * 5)) / r
        out = mix(out, color(c), np.exp(-d ** 2) * power)
    return out


def save(name, data):
    path = f'F:/projects/pixel6y-build/wallpapers/{name}'; os.makedirs(os.path.dirname(path), exist_ok=True)
    data = data + np.random.default_rng(1).normal(0, 0.9, (H, W, 1))  # no bands in the gradients
    Image.fromarray(np.clip(data, 0, 255).astype('uint8')).save(path, quality=88); print(name, os.path.getsize(path))


if __name__ == '__main__':
    save('Wave/img1.jpg', ribbons(('dcebfb', 'a9cdf3'), ('1f6fe0', '2f9bf5', '5cc4ff', '1657c8'), 4))
    save('Wave/img2.jpg', ribbons(('0a1226', '050810'), ('0f3fb0', '1b6be0', '3d4bd8', '0a2a7a'), 4, shade=0.6))
    save('Dawn/img3.jpg', ribbons(('ffe9d6', 'f7b9a0'), ('ff9a6b', 'f5698a', 'c65bc0', 'ffc58a'), 11))
    save('Glow/img4.jpg', glow(('0b0a1a', '05060c'), ((0.35, 0.95, 0.55, '5b2bd9', 0.95), (1.05, 1.05, 0.6, 'd6338a', 0.9), (1.6, 0.85, 0.45, 'ff8a3d', 0.75), (0.8, 0.55, 0.35, '2b6be0', 0.45))))
