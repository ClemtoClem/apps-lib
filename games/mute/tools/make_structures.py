#!/usr/bin/env python3
"""Portes, encadrements et gravats de MUTE, modélisés dans Sandbox par `pilot`.

Vantaux `Door_<matière>` : gond à l'origine, vantail vers +x (1,10 × 2,10 m). Encadrement
`Frame_door` : centré au sol, le mur suit l'axe x. Blocs `Rubble_<n>` : centrés, empilés par le jeu."""
import math

from palette import PALETTE
from studio import Model, Sandbox, publish

M = {}
W, H, T = 1.1, 2.1, 0.05


def model(name, seed=1):
    def wrap(build):
        def make():
            m = Model(name, seed)
            build(m)
            return m
        M[name] = make
        return build
    return wrap


def handle(m, x=W - 0.09, y=1.02):
    m.mat("Steel")
    for s in (-1, 1):
        m.box((x, y, s * (T / 2 + 0.004)), (0.045, 0.2, 0.008), 0.003)
        m.cylinder((x, y + 0.04, s * T / 2), (x, y + 0.04, s * (T / 2 + 0.055)), 0.009, n=8)
        m.tube([(x, y + 0.04, s * (T / 2 + 0.05)), (x - 0.13, y + 0.035, s * (T / 2 + 0.05))], 0.01, 8)
    for h in (0.25, 1.05, 1.85):
        m.cylinder((0.008, h - 0.05, 0), (0.008, h + 0.05, 0), 0.016, n=8)


@model("Door_wood")
def _(m):
    m.mat("Oak").box((W / 2, H / 2 + 0.005, 0), (W - 0.02, H - 0.02, T), 0.004)
    m.mat("DarkWood")
    for s in (-1, 1):
        for y, h in ((0.55, 0.72), (1.5, 0.86)):
            z = s * (T / 2 + 0.003)
            for dx in (-0.36, 0.36):
                m.box((W / 2 + dx, y, z), (0.03, h, 0.012), 0.003)
            for dy in (-h / 2, h / 2):
                m.box((W / 2, y + dy, z), (0.75, 0.03, 0.012), 0.003)
    m.mat("Steel").box((W / 2, 0.12, T / 2 + 0.002), (W - 0.08, 0.18, 0.004))
    handle(m)


@model("Door_steel")
def _(m):
    m.mat("PaintGrey").box((W / 2, H / 2 + 0.005, 0), (W - 0.02, H - 0.02, T), 0.004)
    m.mat("DarkSteel")
    for s in (-1, 1):
        z = s * (T / 2 + 0.004)
        for x, w in ((0.52, 0.03), (0.8, 0.03)):
            m.box((x, 1.56, z), (w, 0.52, 0.014), 0.003)
        for y in (1.31, 1.81):
            m.box((0.66, y, z), (0.31, 0.03, 0.014), 0.003)
        m.box((W / 2, 0.16, z), (W - 0.06, 0.26, 0.004))
    m.mat("DarkGlass").box((0.66, 1.56, 0), (0.25, 0.47, T + 0.006))
    m.mat("PaintYellow")
    for s in (-1, 1):
        m.box((W / 2, 1.14, s * (T / 2 + 0.002)), (W - 0.24, 0.05, 0.003))
    m.mat("Rust")
    for x, h in ((0.09, 0.14), (0.2, 0.08), (0.95, 0.11)):
        m.box((x, 0.03 + h / 2, T / 2 + 0.0055), (0.09, h, 0.003), 0.001)
    handle(m)


@model("Frame_door")
def _(m):
    m.mat("DarkSteel")
    for s in (-1, 1):
        m.box((s * (W / 2 + 0.025), (H + 0.05) / 2, 0), (0.05, H + 0.05, 0.25), 0.006)
    m.box((0, H + 0.025, 0), (W + 0.1, 0.05, 0.25), 0.006)
    m.box((0, 0.006, 0), (W, 0.012, 0.22))


def slab(m, size, seed, bars):
    """Bloc arraché : contour irrégulier, armatures tordues."""
    n = 9
    pts = []
    for i in range(n):
        a = math.tau * i / n
        r = 1 + 0.24 * math.sin(seed * 2.1 + i * 2.4) + 0.12 * math.sin(seed + i * 5.1)
        pts.append((size[0] / 2 * r * math.cos(a), size[2] / 2 * r * math.sin(a)))
    with m.at(rx=90):
        m.mat("Concrete").plate(pts, size[1], 0.02)
    m.mat("Rust")
    for i in range(bars):
        a = seed + i * 1.7
        x, z = size[0] * 0.36 * math.cos(a), size[2] * 0.36 * math.sin(a)
        m.tube([(x, 0, z), (x * 1.5, 0.05, z * 1.5), (x * 1.75, 0.16 + 0.05 * (i % 2), z * 1.7)], 0.008, 5)


@model("Rubble_0", 1)
def _(m): slab(m, (0.62, 0.17, 0.46), 1, 3)


@model("Rubble_1", 2)
def _(m): slab(m, (0.46, 0.22, 0.4), 4, 2)


@model("Rubble_2", 3)
def _(m):
    m.mat("BrickRed").box((0, 0, 0), (0.34, 0.2, 0.22), 0.014).box((0.13, 0.12, 0.02), (0.2, 0.07, 0.11), 0.008)


@model("Rubble_3", 4)
def _(m): m.mat("Concrete").blob((0, 0, 0), (0.17, 0.12, 0.15), 9, 6, 0.3)


@model("Rubble_4", 5)
def _(m):
    m.mat("DarkSteel").box((0, 0, 0), (1.25, 0.09, 0.09), 0.006).box((0, 0.05, 0), (1.25, 0.012, 0.14)).box((0, -0.05, 0), (1.25, 0.012, 0.14))


def main():
    with Sandbox() as sandbox:
        sandbox.new_project("structures")
        sandbox.materials(PALETTE)
        publish(sandbox, [make() for make in M.values()], "structures", "structures", 4, 2.6)


if __name__ == "__main__":
    main()
