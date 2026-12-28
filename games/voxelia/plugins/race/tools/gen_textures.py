#!/usr/bin/env python3
"""Textures du plugin Course : accélérateur (chevrons) et drapeau à damier."""
from pathlib import Path

from PIL import Image

OUT = Path(__file__).resolve().parent.parent / "textures"


def boost() -> Image.Image:
    img = Image.new("RGBA", (16, 16), (58, 62, 70, 255))
    for y in range(16):
        for x in range(16):
            arm = abs(x - 7.5)
            if 1 <= x <= 14 and (y + int(arm)) % 8 in (2, 3, 4):
                img.putpixel((x, y), (255, 176 - 6 * (y % 8), 32, 255))
            elif (x * 7 + y * 13) % 11 == 0:
                img.putpixel((x, y), (68, 72, 82, 255))
    return img


def flag() -> Image.Image:
    img = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    for y in range(1, 16):
        img.putpixel((2, y), (142, 98, 58, 255))
        img.putpixel((3, y), (104, 70, 40, 255))
    for y in range(2, 10):
        for x in range(4, 15):
            light = ((x - 4) // 2 + (y - 2) // 2) % 2 == 0
            img.putpixel((x, y + (1 if 7 <= x <= 10 else 0)), (240, 242, 246, 255) if light else (30, 32, 38, 255))
    return img


OUT.mkdir(exist_ok=True)
boost().save(OUT / "boost.png")
flag().save(OUT / "flag.png")
