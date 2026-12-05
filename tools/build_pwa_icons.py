#!/usr/bin/env python3
"""Draw the panel's app icons (panel/pwa/*.png) with Pillow. Run once after changing the design; the PNGs are
committed, so neither the Pages workflow nor build_panel.py needs Pillow.

The mark is the puck seen from above: a round body in the panel's accent green with a darker top face and a
blue status dot, on the panel's background colour. The maskable icon keeps it inside the 80% safe zone.
"""
from pathlib import Path
from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parents[1] / "panel" / "pwa"
BG, ACC, ACC2, FACE = (17, 19, 26), (91, 214, 160), (91, 155, 214), (27, 31, 43)


def draw(size, maskable):
    s = 4  # supersample, then downscale for smooth edges
    n = size * s
    img = Image.new("RGBA", (n, n), BG + (255,) if maskable else (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    if not maskable:
        d.rounded_rectangle([0, 0, n - 1, n - 1], radius=n * 0.22, fill=BG + (255,))
    c = n / 2
    r = n * (0.30 if maskable else 0.36)  # maskable: inside the 40%-radius safe circle
    d.ellipse([c - r, c - r, c + r, c + r], fill=ACC + (255,))
    fr = r * 0.74
    d.ellipse([c - fr, c - fr, c + fr, c + fr], fill=FACE + (255,))
    dr = r * 0.16
    d.ellipse([c - dr, c - dr, c + dr, c + dr], fill=ACC2 + (255,))
    return img.resize((size, size), Image.LANCZOS)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for size in (192, 512):
        draw(size, False).save(OUT / f"icon-{size}.png", optimize=True)
    draw(512, True).save(OUT / "icon-maskable-512.png", optimize=True)
    draw(180, True).convert("RGB").save(OUT / "apple-touch-icon.png", optimize=True)
    draw(32, False).save(OUT / "favicon-32.png", optimize=True)
    print("icons written to", OUT)


if __name__ == "__main__":
    main()
