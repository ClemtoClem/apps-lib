#!/usr/bin/env python3
"""Intérieur du camion de MUTE, modélisé dans Sandbox par `pilot`.

`Vehicle_cabin` : caisse de 2,30 × 5,20 × 2,15 m, plancher à y = 0, avant vers +z. Banquettes le long
des parois ; à l'avant, une baie donne sur la cabine de conduite et le pare-brise. Les sangles
(parties `strap_<n>`) et la lampe (`lamp`) oscillent autour de leur pivot pendant le trajet."""
import math

from palette import PALETTE
from studio import Model, Sandbox, publish

W, H, L = 1.15, 2.15, 2.6  # demi-largeur, hauteur, demi-longueur
STRAPS = [(-0.42, -1.5), (0.42, -0.9), (-0.42, -0.1), (0.42, 0.6), (-0.42, 1.3)]


def shell(m):
    m.mat("DarkSteel").box((0, -0.03, 0), (2 * W, 0.06, 2 * L))
    m.mat("Rubber").box((0, 0.006, 0), (1.05, 0.012, 2 * L - 0.1), 0.004)
    m.mat("PaintGrey")
    for s in (-1, 1):
        m.box((s * (W + 0.02), H / 2, 0), (0.04, H, 2 * L))
    m.box((0, H + 0.02, 0), (2 * W + 0.08, 0.04, 2 * L))
    # Membrures et lisses : la caisse se lit comme une charpente.
    m.mat("DarkSteel")
    for i in range(8):
        z = -L + 0.12 + i * (2 * L - 0.24) / 7
        for s in (-1, 1):
            m.box((s * (W - 0.02), H / 2, z), (0.05, H, 0.06), 0.006)
        m.box((0, H - 0.025, z), (2 * W, 0.05, 0.06), 0.006)
    for s in (-1, 1):
        for y in (0.98, 1.72):
            m.box((s * (W - 0.03), y, 0), (0.035, 0.07, 2 * L), 0.006)
    m.mat("Pine")
    for s in (-1, 1):
        for y in (1.13, 1.33, 1.53):
            m.box((s * (W - 0.008), y, 0), (0.016, 0.18, 2 * L - 0.1), 0.004)
    m.mat("Rust")
    for s, z, w, h in ((-1, -2.1, 0.3, 0.34), (1, -1.2, 0.22, 0.5), (1, 1.7, 0.4, 0.22), (-1, 0.9, 0.2, 0.28)):
        m.box((s * (W - 0.002), h / 2, z), (0.006, h, w), 0.002)


def bench(m, s):
    x = s * (W - 0.27)
    m.mat("Fabric").box((x, 0.47, -0.35), (0.42, 0.08, 3.6), 0.03)
    for i in range(6):
        m.mat("Fabric").box((s * (W - 0.075), 0.82, -1.85 + i * 0.6), (0.06, 0.4, 0.52), 0.025)
    m.mat("DarkSteel").box((x, 0.415, -0.35), (0.44, 0.03, 3.62), 0.006)
    for i in range(5):
        z = -2.05 + i * 0.85
        m.tube([(s * (W - 0.09), 0.02, z), (s * (W - 0.44), 0.02, z), (s * (W - 0.44), 0.4, z)], 0.016, 8)
    m.mat("Leather")
    for i in range(6):  # ceintures qui pendent de l'assise
        z = -1.85 + i * 0.6
        m.tube([(x - s * 0.02, 0.515, z + 0.2), (x - s * 0.14, 0.52, z + 0.19), (x - s * 0.225, 0.47, z + 0.2), (x - s * 0.23, 0.3 - 0.03 * (i % 3), z + 0.21)], 0.012, 6, 0.4)


def rear(m):
    z = -L
    m.mat("PaintGrey")
    for s in (-1, 1):
        for lo, hi in (((0.01, 0.0), (1.14, 1.2)), ((0.01, 1.7), (1.14, H)), ((0.01, 1.2), (0.3, 1.7)), ((0.86, 1.2), (1.14, 1.7))):
            m.box((s * (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, z), (hi[0] - lo[0], hi[1] - lo[1], 0.04))
    m.mat("DarkGlass")
    for s in (-1, 1):
        m.box((s * 0.58, 1.45, z), (0.56, 0.5, 0.012))
    m.mat("Rubber")
    for s in (-1, 1):
        for a, b in (((0.29, 1.2), (0.29, 1.7)), ((0.87, 1.2), (0.87, 1.7)), ((0.29, 1.2), (0.87, 1.2)), ((0.29, 1.7), (0.87, 1.7))):
            m.cylinder((s * a[0], a[1], z + 0.02), (s * b[0], b[1], z + 0.02), 0.014, n=6)
    m.mat("Steel")
    m.cylinder((0.06, 0.12, z + 0.05), (0.06, 2.02, z + 0.05), 0.013, n=8)
    m.box((0.06, 1.02, z + 0.06), (0.05, 0.2, 0.04), 0.006)
    m.tube([(0.06, 1.0, z + 0.08), (0.2, 0.98, z + 0.1), (0.24, 0.97, z + 0.09)], 0.011, 8)
    m.mat("PaintYellow").box((0, 0.07, z + 0.03), (2 * W, 0.05, 0.015), 0.003)


def front(m):
    """Cloison percée d'une baie, puis la cabine : sièges, tableau de bord, pare-brise."""
    z = L
    m.mat("PaintGrey")
    m.box((0, 0.5, z), (2 * W, 1.0, 0.04))
    m.box((0, H - 0.12, z), (2 * W, 0.24, 0.04))
    for s in (-1, 1):
        m.box((s * (W - 0.09), 1.46, z), (0.18, 0.92, 0.04))
    m.mat("DarkSteel")
    for y in (1.0, 1.91):
        m.box((0, y, z - 0.02), (2 * W - 0.34, 0.04, 0.05), 0.006)
    for s in (-1, 1):
        m.box((s * (W - 0.18), 1.455, z - 0.02), (0.04, 0.95, 0.05), 0.006)
    c = z + 1.55  # pare-brise
    m.mat("Plastic").box((0, 0.93, c - 0.34), (2 * W, 0.16, 0.5), 0.04).box((0, 0.5, c - 0.2), (2 * W, 0.8, 0.3))
    m.mat("DarkSteel").box((0, H - 0.05, z + 0.8), (2 * W, 0.05, 1.6)).box((0, 1.03, c - 0.03), (2 * W, 0.05, 0.07), 0.01)
    for s in (-1, 1):
        m.box((s * (W - 0.03), 1.5, c - 0.05), (0.09, 1.25, 0.09), 0.015)
        m.box((s * W, 0.55, z + 0.8), (0.05, 1.1, 1.6))
        m.box((s * W, 1.9, z + 0.8), (0.05, 0.4, 1.6))
    for x in (-0.55, 0.55):
        m.mat("Leather").box((x, 0.98, z + 0.36), (0.52, 0.74, 0.13), 0.05).box((x, 1.46, z + 0.36), (0.27, 0.2, 0.1), 0.04)
        m.mat("Steel")
        for s in (-1, 1):
            m.cylinder((x + s * 0.07, 1.32, z + 0.36), (x + s * 0.07, 1.42, z + 0.36), 0.008, n=6)
    # Volant et voyants : la route est tenue par le camion lui-même.
    ring = [(0.55 + 0.19 * math.cos(a), 1.12 + 0.17 * math.sin(a), z + 0.98 - 0.08 * math.sin(a)) for a in [math.tau * i / 18 for i in range(19)]]
    m.mat("Rubber").tube(ring, 0.014, 7)
    m.mat("LedAmber")
    for i in range(4):
        m.box((0.4 + 0.1 * i, 1.012, c - 0.52), (0.035, 0.012, 0.02))
    m.mat("LedRed").box((-0.2, 1.012, c - 0.5), (0.03, 0.012, 0.02))
    m.mat("Screen").box((0.02, 1.08, c - 0.42), (0.26, 0.15, 0.02), 0.004)


def gear(m):
    """Matériel arrimé : ce qui reste de la société tient dans une caisse."""
    m.mat("PaintGreen").box((-0.72, 0.21, 1.98), (0.72, 0.42, 0.62), 0.02)
    m.mat("DarkSteel")
    for x in (-0.98, -0.46):
        m.box((x, 0.42, 1.665), (0.05, 0.1, 0.02), 0.004)
    m.mat("Cardboard").box((-0.8, 0.57, 2.02), (0.44, 0.3, 0.4), 0.006)
    m.mat("PaintYellow").box((0.8, 0.17, 2.08), (0.5, 0.34, 0.46), 0.03)
    m.mat("Plastic").box((0.8, 0.355, 2.08), (0.52, 0.03, 0.48), 0.01)
    m.mat("PaintRed").lathe([(0, 0.0), (0.07, 0.0), (0.075, 0.03), (0.075, 0.38), (0.045, 0.45), (0.02, 0.47), (0, 0.47)], 16, (1.02, 0.55, 1.62))
    m.mat("DarkSteel").box((1.09, 0.78, 1.62), (0.05, 0.04, 0.17), 0.004).cylinder((1.02, 1.01, 1.62), (1.02, 1.06, 1.62), 0.018, n=8)
    m.mat("Rubber").tube([(1.02, 1.05, 1.62), (0.94, 1.03, 1.68), (0.93, 0.8, 1.7), (0.95, 0.68, 1.67)], 0.01, 7)
    # Écran de mission au mur, câbles au plafond.
    m.mat("Plastic").box((W - 0.07, 1.42, 1.05), (0.05, 0.4, 0.62), 0.012)
    m.mat("Screen").box((W - 0.098, 1.42, 1.05), (0.006, 0.32, 0.54))
    m.mat("Rubber").tube([(W - 0.08, 1.6, 1.05), (W - 0.1, 1.9, 1.0), (W - 0.2, 2.07, 0.8), (W - 0.2, 2.06, -0.6), (W - 0.22, 2.08, -2.3)], 0.013, 7)
    m.tube([(-W + 0.16, 2.08, -2.4), (-W + 0.17, 2.03, -0.9), (-W + 0.15, 2.07, 0.7), (-W + 0.16, 2.05, 2.5)], 0.016, 7)


def build():
    m = Model("Vehicle_cabin", 7)
    shell(m)
    for s in (-1, 1):
        bench(m, s)
    rear(m)
    front(m)
    gear(m)
    m.mat("Steel")
    for s in (-1, 1):  # mains courantes
        m.cylinder((s * 0.42, 2.02, -2.3), (s * 0.42, 2.02, 2.1), 0.014, n=8)
        for z in (-2.2, 0, 2.0):
            m.cylinder((s * 0.42, 2.02, z), (s * 0.42, 2.13, z), 0.01, n=6)
    for i, (x, z) in enumerate(STRAPS):
        m.part(f"strap_{i}", (x, 2.02, z)).mat("Leather")
        m.box((x, 1.9, z), (0.028, 0.22, 0.006), 0.002)
        m.mat("Rubber").tube([(x + 0.055 * math.sin(a), 1.73 + 0.06 * math.cos(a), z) for a in [math.tau * k / 14 for k in range(15)]], 0.009, 6)
    m.part("lamp", (0, 2.1, -0.4)).mat("DarkSteel").cylinder((0, 2.1, -0.4), (0, 2.0, -0.4), 0.008, n=6).cylinder((0, 2.0, -0.4), (0, 1.97, -0.4), 0.05, 0.09)
    m.mat("LedAmber").blob((0, 1.945, -0.4), (0.045, 0.05, 0.045), 12, 8)
    m.mat("Steel")
    for k in range(6):
        a = math.tau * k / 6
        m.tube([(0.085 * math.cos(a), 1.97, -0.4 + 0.085 * math.sin(a)), (0.08 * math.cos(a), 1.9, -0.4 + 0.08 * math.sin(a)), (0, 1.865, -0.4)], 0.004, 5)
    return m


def main():
    with Sandbox() as sandbox:
        sandbox.new_project("vehicle")
        sandbox.materials(PALETTE)
        publish(sandbox, [build()], "vehicle", "vehicle", 1, 6)


if __name__ == "__main__":
    main()
