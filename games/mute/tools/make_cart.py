#!/usr/bin/env python3
"""Chariot de récupération de MUTE, modélisé dans Sandbox par `pilot`.

`Cart` : bac de 0,86 × 1,40 m, assez long pour deux robots repliés, plancher à y = 0,36, avant vers +z ; la poignée et l'écran sont à
l'arrière, vers celui qui pousse. L'écran est une plaque noire : le jeu y dessine les chiffres
(`WorldView::DrawCart`, mêmes cotes que `SCREEN`). Les roues (`wheel_<n>`) tournent autour de leur axe."""
import math

from palette import PALETTE
from studio import Model, Sandbox, publish

W, L, FLOOR, TOP = 0.43, 0.70, 0.36, 0.66  # demi-largeur, demi-longueur, plancher, bord du bac
SCREEN = {"center": (0, 1.09, -0.74), "size": (0.5, 0.23), "tilt": 38}  # incliné vers les yeux du pousseur


def build():
    m = Model("Cart")
    m.mat("DarkSteel").box((0, FLOOR - 0.035, 0), (2 * W, 0.05, 2 * L), 0.008)
    m.box((0, 0.24, 0.42), (0.6, 0.05, 0.08), 0.006).box((0, 0.24, -0.42), (0.6, 0.05, 0.08), 0.006)
    m.mat("Rubber").box((0, FLOOR - 0.004, 0), (2 * W - 0.08, 0.008, 2 * L - 0.08), 0.003)
    m.mat("Steel")
    for x in (-W, W):
        for z in (-L, 0, L):
            m.box((x, (FLOOR + TOP) / 2, z), (0.034, TOP - FLOOR + 0.06, 0.034), 0.004)
        for y in (0.47, 0.57):
            m.box((x, y, 0), (0.016, 0.035, 2 * L), 0.003)
    for z in (-L, L):
        for y in (0.47, 0.57):
            m.box((0, y, z), (2 * W, 0.035, 0.016), 0.003)
    m.mat("PaintYellow")
    for x in (-W, W):
        m.box((x, TOP, 0), (0.042, 0.03, 2 * L + 0.04), 0.006)
    m.box((0, TOP, L), (2 * W, 0.03, 0.042), 0.006).box((0, TOP, -L), (2 * W, 0.03, 0.042), 0.006)
    # Poignée, montants et boîtier de l'écran.
    m.mat("Steel")
    for x in (-0.34, 0.34):
        m.tube([(x, TOP, -L), (x, 0.86, -L - 0.02), (x, 0.97, -L - 0.09)], 0.016, 8)
    m.mat("Rubber").cylinder((-0.4, 0.98, -L - 0.1), (0.4, 0.98, -L - 0.1), 0.021, n=12)
    cx, cy, cz = SCREEN["center"]
    w, h = SCREEN["size"]
    with m.at((cx, cy, cz), rx=SCREEN["tilt"]):
        m.mat("DarkSteel").box((0, 0, 0.026), (w + 0.05, h + 0.05, 0.04), 0.008)
        m.mat("DarkGlass").box((0, 0, 0.003), (w, h, 0.006), 0.002)
    m.mat("DarkSteel").box((0, 0.98, cz + 0.05), (0.07, 0.16, 0.03), 0.005)
    for i, (x, z) in enumerate([(-0.36, 0.54), (0.36, 0.54), (-0.36, -0.54), (0.36, -0.54)]):
        m.part("").mat("DarkSteel").box((x, 0.24, z), (0.075, 0.1, 0.05), 0.006)
        m.part(f"wheel_{i}", (x, 0.12, z)).mat("Rubber").cylinder((x - 0.026, 0.12, z), (x + 0.026, 0.12, z), 0.12, n=18, bevel=0.008)
        m.mat("Steel").cylinder((x - 0.031, 0.12, z), (x + 0.031, 0.12, z), 0.045, n=10)
        for k in range(3):
            a = math.tau * k / 3
            m.box((x, 0.12 + 0.07 * math.sin(a), z + 0.07 * math.cos(a)), (0.058, 0.014, 0.014))
    return m


def main():
    with Sandbox() as sandbox:
        sandbox.new_project("cart")
        sandbox.materials(PALETTE)
        publish(sandbox, [build()], "cart", "cart", 1, 3)


if __name__ == "__main__":
    main()
