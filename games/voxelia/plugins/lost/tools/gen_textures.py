#!/usr/bin/env python3
"""Icône de l'aiguille des égarés : un cadran pâle et une aiguille de lumière."""
from pathlib import Path

from PIL import Image

OUT = Path(__file__).resolve().parent.parent / "textures"
OUT.mkdir(exist_ok=True)
img = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
for y in range(16):
    for x in range(16):
        r = ((x - 7.5) ** 2 + (y - 7.5) ** 2) ** 0.5
        if r < 7.2:
            img.putpixel((x, y), (96, 104, 122, 255) if r > 5.9 else (226, 230, 238, 255) if (x + y) % 5 else (212, 217, 228, 255))
for k in range(-4, 5):  # aiguille : claire vers le haut, sombre vers le bas
    img.putpixel((7 - (k > 1), 7 + k), (70, 150, 235, 255) if k < 0 else (60, 66, 80, 255))
    img.putpixel((8 + (k < -1), 7 + k), (120, 190, 255, 255) if k < 0 else (44, 48, 60, 255))
img.save(OUT / "needle.png")
