#!/usr/bin/env python3
"""Machines de MUTE, modélisées dans Sandbox par `pilot` : plateforme du camion et sa borne,
monte-charge, serrure de la porte de sécurité.

`Platform_tile` et `Platform_edge` couvrent 1 m : le jeu les répète à la taille de la zone. `Console` :
bouton à y = 0,95 et écran noir à y = 1,24 sur ses deux faces (`WorldView::DrawPlatform` y écrit).
`Lift_cabin` : 3,3 × 2,8 m, plancher à y = 0, entrée vers -z. `Lift_gate` : 1 × 1 m, gond à l'origine,
étirée puis repliée par le jeu. `Lift_panel`, `Lock_reader` : dos à z = 0, face vers -z."""
import math
import sys

from palette import PALETTE
from studio import Model, Sandbox, publish

M = {}


def model(name, seed=1):
    def wrap(build):
        def make():
            m = Model(name, seed)
            build(m)
            return m
        M[name] = make
        return build
    return wrap


@model("Platform_tile")
def _(m):
    # Tôle larmée : une grille de larmes en relief, tête-bêche.
    m.mat("DarkSteel").box((0, 0.004, 0), (0.994, 0.008, 0.994), 0.002)
    m.mat("Steel")
    for i in range(7):
        for j in range(7):
            with m.at((-0.42 + 0.14 * i, 0.0085, -0.42 + 0.14 * j), ry=45 if (i + j) % 2 else -45):
                m.box((0, 0, 0), (0.075, 0.005, 0.014))


@model("Platform_edge")
def _(m):
    # Bord de 1 m le long de x : bandes jaunes et noires inclinées, sur une cornière.
    m.mat("Rubber").box((0, 0.006, 0), (1.0, 0.012, 0.14), 0.002)
    m.mat("PaintYellow")
    for k in range(5):
        x = -0.4 + 0.2 * k
        m.add([(x - 0.08, 0.0135, 0.066), (x + 0.02, 0.0135, 0.066), (x + 0.08, 0.0135, -0.066), (x - 0.02, 0.0135, -0.066)], [[0, 1, 2, 3]])


@model("Platform_beacon")
def _(m):
    # Feu de coin : un dôme bas sous une cage.
    m.mat("DarkSteel").cylinder((0, 0, 0), (0, 0.025, 0), 0.085, n=16, bevel=0.006)
    for a in range(3):
        c, s = 0.066 * math.cos(a * math.pi / 3), 0.066 * math.sin(a * math.pi / 3)
        m.tube([(c, 0.02, s), (c * 0.8, 0.07, s * 0.8), (0, 0.088, 0), (-c * 0.8, 0.07, -s * 0.8), (-c, 0.02, -s)], 0.005, 5)
    m.mat("LedAmber").lathe([(0.05, 0.024), (0.048, 0.045), (0.03, 0.068), (0, 0.074)], 14)


@model("Console")
def _(m):
    m.mat("DarkSteel").box((0, 0.02, 0), (0.36, 0.04, 0.36), 0.008)
    m.mat("PaintYellow").box((0, 0.52, 0), (0.2, 0.98, 0.15), 0.012)
    m.mat("DarkSteel").box((0, 0.95, 0), (0.3, 0.22, 0.24), 0.014)
    m.box((0, 1.24, 0), (0.46, 0.29, 0.09), 0.014).box((0, 1.075, 0), (0.12, 0.05, 0.08))
    m.mat("Rubber").tube([(0.07, 0.03, 0), (0.12, 0.2, 0.03), (0.09, 0.5, 0.02), (0.1, 0.84, 0)], 0.014, 7)
    for s in (-1, 1):
        m.mat("DarkGlass").box((0, 1.24, s * 0.046), (0.42, 0.25, 0.004))
        m.mat("Steel").cylinder((0, 0.95, s * 0.118), (0, 0.95, s * 0.13), 0.078, n=22)
        m.mat("PaintYellow").box((0, 0.7, s * 0.077), (0.15, 0.2, 0.003))
        m.mat("Rubber")
        for k in range(3):  # flèches montantes
            y = 0.64 + 0.05 * k
            m.add([(-0.045, y, s * 0.0795), (0, y + 0.03, s * 0.0795), (0.045, y, s * 0.0795), (0, y + 0.045, s * 0.0795)], [[0, 3, 1], [1, 3, 2]] if s > 0 else [[0, 1, 3], [1, 2, 3]])
    for s in (-1, 1):
        m.part("button_" + ("f" if s > 0 else "b"), pivot=(0, 0.95, s * 0.13))
        with m.at((0, 0.95, s * 0.126), rx=90 * s):
            m.mat("LedAmber").lathe([(0.056, 0), (0.056, 0.02), (0.045, 0.03), (0, 0.033)], 20)
    m.part("")


@model("Lift_cabin")
def _(m):
    X, Z, H = 1.63, 1.38, 2.35
    m.mat("DarkSteel").box((0, -0.09, 0), (2 * X, 0.17, 2 * Z), 0.01)
    m.mat("Steel")
    for i in range(16):
        for j in range(13):
            with m.at((-1.5 + 0.2 * i, 0.001, -1.2 + 0.2 * j), ry=45 if (i + j) % 2 else -45):
                m.box((0, 0, 0), (0.1, 0.006, 0.02))
    m.mat("PaintYellow").box((0, 0.001, -Z + 0.05), (2 * X - 0.1, 0.006, 0.09))
    # Montants, main courante et treillis des trois côtés fermés.
    for x in (-X + 0.04, X - 0.04):
        for z in (-Z + 0.04, Z - 0.04):
            m.box((x, H / 2, z), (0.07, H, 0.07), 0.006)
    m.mat("DarkSteel")
    for x in (-X + 0.04, X - 0.04):
        for y in (0.5, 1.02, H - 0.03):
            m.box((x, y, 0), (0.04, 0.05, 2 * Z - 0.1), 0.004)
        for k in range(9):
            m.box((x, 0.52, -1.1 + 0.275 * k), (0.012, 1.0, 0.012))
    for y in (0.5, 1.02, H - 0.03):
        m.box((0, y, Z - 0.04), (2 * X - 0.1, 0.05, 0.04), 0.004)
    for k in range(11):
        m.box((-1.4 + 0.28 * k, 0.52, Z - 0.04), (0.012, 1.0, 0.012))
    # Traverse haute, poulie et câbles : ils se perdent dans la gaine.
    m.box((0, H + 0.02, 0), (2 * X, 0.12, 0.14), 0.01).box((0, H - 0.03, -Z + 0.04), (2 * X - 0.1, 0.07, 0.05), 0.004)
    m.mat("Rust").cylinder((-0.06, H + 0.2, 0), (0.06, H + 0.2, 0), 0.16, n=18)
    m.mat("Steel")
    for x in (-0.04, 0.0, 0.04):
        m.cylinder((x, H + 0.2, 0.15), (x, H + 3.4, 0.15), 0.008, n=5)
    m.mat("DarkSteel").box((0, H - 0.09, 0), (0.7, 0.05, 0.16), 0.01)
    m.mat("Tube").cylinder((-0.3, H - 0.13, 0), (0.3, H - 0.13, 0), 0.018, n=8)


@model("Lift_gate")
def _(m):
    # Grille articulée : montants verticaux et croisillons ; l'étirement la plie comme une vraie.
    m.mat("DarkSteel")
    for k in range(9):
        m.box((0.02 + 0.12 * k, 0.5, 0.0), (0.014, 0.985, 0.03))
    m.mat("Steel")
    for j in range(3):
        for k in range(8):
            for s in (-1, 1):
                m.cylinder((0.02 + 0.12 * k, 0.17 + 0.33 * j - 0.1 * s, 0.018 * s), (0.14 + 0.12 * k, 0.17 + 0.33 * j + 0.1 * s, 0.018 * s), 0.0045, n=5)
    m.mat("PaintYellow").box((0.98, 0.45, 0), (0.03, 0.14, 0.05), 0.004)


@model("Lift_panel")
def _(m):
    m.mat("PaintGrey").box((0, 0, -0.035), (0.2, 0.32, 0.07), 0.012)
    m.mat("DarkSteel").box((0, 0, -0.072), (0.15, 0.26, 0.006), 0.002).cylinder((0, 0.16, -0.035), (0, 0.4, -0.035), 0.016, n=8)
    m.mat("Steel").cylinder((0, -0.03, -0.072), (0, -0.03, -0.084), 0.045, n=18)
    m.mat("PaintRed").cylinder((0, -0.03, -0.08), (0, -0.03, -0.1), 0.032, n=18, bevel=0.006)
    m.mat("PaintWhite").box((0, -0.105, -0.0755), (0.09, 0.02, 0.002))


@model("Lock_reader")
def _(m):
    m.mat("Plastic").box((0, 0, -0.022), (0.12, 0.2, 0.044), 0.01)
    m.mat("DarkGlass").box((0, 0.045, -0.0455), (0.085, 0.05, 0.003))
    m.mat("PlasticLight")
    for i in range(3):
        for j in range(3):
            m.box((-0.026 + 0.026 * i, -0.07 + 0.026 * j, -0.046), (0.018, 0.018, 0.006), 0.002)


def main():
    names = [a for a in sys.argv[1:] if not a.startswith("-")] or list(M)
    models = [M[n]() for n in names]
    with Sandbox() as sandbox:
        sandbox.new_project("machines")
        sandbox.materials(PALETTE)
        if len(names) == len(M):
            publish(sandbox, models, "machines", "machines", 3, 4.5)
        else:
            for i, m in enumerate(models):
                m.place(sandbox, (i * 3.0, 0, 0))


if __name__ == "__main__":
    main()
