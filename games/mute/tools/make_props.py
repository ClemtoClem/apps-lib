#!/usr/bin/env python3
"""Mobilier et décor de MUTE, modélisés dans Sandbox par `pilot`.

Chaque modèle `Prop_<id>` respecte l'encombrement déclaré dans src/core/props.cpp : la collision,
les cachettes et la navigation en dépendent. Usage : make_props.py [id…] (tous par défaut, un
aperçu partiel n'exporte rien)."""
import math
import sys

from palette import PALETTE
from studio import Model, Sandbox, publish

M = {}


def prop(name, seed=1):
    def wrap(build):
        def make():
            m = Model(f"Prop_{name}", seed)
            build(m)
            return m
        M[name] = make
        return build
    return wrap


def legs(m, x, z, top, r=0.025, inset=0.05):
    for sx in (-1, 1):
        for sz in (-1, 1):
            m.cylinder((sx * (x - inset), 0, sz * (z - inset)), (sx * (x - inset), top, sz * (z - inset)), r, n=8)


# Un meuble s'ouvre compartiment par compartiment (`CompartmentsOf`, src/core/props.cpp, donne les
# mêmes cotes au jeu) : la partie `door_l_k` tourne sur son arête gauche, `door_r_k` sur sa droite,
# `drawer_k` avance. Tout ce qui est dessiné entre `part(...)` et `part("")` suit le mouvement.

def carcass(m, w, h, d, z=0.0, t=0.025, y=0.0):
    """Caisse ouverte vers l'avant : côtés, dessus, dessous et fond."""
    for x in (-(w - t) / 2, (w - t) / 2):
        m.box((x, y + h / 2, z), (t, h, d), 0.004)
    m.box((0, y + h - t / 2, z), (w - 2 * t, t, d)).box((0, y + t / 2, z), (w - 2 * t, t, d))
    m.box((0, y + h / 2, z - (d - 0.016) / 2), (w - 2 * t, h - 2 * t, 0.016))


def drawer(m, k, front, w, h, depth, face, inner, handle="Steel", papers=None):
    """Tiroir ouvert par le dessus : façade, côtés, fond et poignée."""
    x, y, z = front
    m.part(f"drawer_{k}", pivot=front)
    m.mat(face).box((x, y, z), (w, h, 0.022), 0.005)
    iw, ih, zc = w - 0.03, h - 0.05, z - 0.011 - depth / 2
    m.mat(inner).box((x, y - h / 2 + 0.018, zc), (iw, 0.01, depth))
    for sx in (-1, 1):
        m.box((x + sx * (iw - 0.01) / 2, y - 0.012, zc), (0.01, ih, depth))
    m.box((x, y - 0.012, z - 0.011 - depth + 0.005), (iw - 0.02, ih, 0.01))
    if papers:
        m.mat(papers).box((x, y - h / 2 + 0.027, zc), (iw - 0.05, 0.008, depth - 0.06))
    m.mat(handle).box((x, y + h * 0.18, z + 0.03), (min(0.16, w * 0.4), 0.014, 0.012), 0.003)
    for sx in (-1, 1):
        m.box((x + sx * min(0.07, w * 0.17), y + h * 0.18, z + 0.018), (0.012, 0.012, 0.02))
    m.part("")


# ── Bureaux et habitat ──────────────────────────────────────────────────────

@prop("desk")
def _(m):
    m.mat("Laminate").box((0, 0.76, 0), (1.5, 0.04, 0.75), 0.008)
    m.mat("DarkSteel")
    for x in (-0.7, 0.7):
        m.box((x, 0.37, 0), (0.05, 0.74, 0.62), 0.01)
        m.box((x, 0.02, 0), (0.07, 0.04, 0.72), 0.01)
    m.box((0, 0.5, -0.33), (1.36, 0.42, 0.02))
    # Caisson suspendu à un tiroir.
    m.mat("PaintGrey")
    for x in (0.234, 0.706):
        m.box((x, 0.595, 0.0), (0.012, 0.29, 0.6))
    m.box((0.47, 0.449, 0.0), (0.484, 0.01, 0.6)).box((0.47, 0.595, -0.3), (0.47, 0.29, 0.01))
    drawer(m, 0, (0.47, 0.595, 0.31), 0.455, 0.275, 0.57, "PaintGrey", "DarkSteel", papers="Paper")
    m.mat("Paper").box((-0.42, 0.787, 0.08), (0.21, 0.012, 0.29))
    m.box((-0.38, 0.798, 0.05), (0.2, 0.01, 0.28))


@prop("office_chair")
def _(m):
    m.mat("Plastic")
    for i in range(5):
        a = i * math.tau / 5
        x, z = 0.27 * math.cos(a), 0.27 * math.sin(a)
        m.tube([(0, 0.12, 0), (x * 0.6, 0.1, z * 0.6), (x, 0.075, z)], [0.03, 0.024, 0.02], 6)
        m.cylinder((x - 0.02, 0.035, z), (x + 0.02, 0.035, z), 0.035, n=8)
    m.mat("Steel").cylinder((0, 0.1, 0), (0, 0.45, 0), 0.028, n=10)
    m.mat("Fabric").box((0, 0.49, 0.02), (0.5, 0.09, 0.48), 0.035)
    with m.at((0, 0.8, -0.23), rx=-8):
        m.box((0, 0, 0), (0.46, 0.5, 0.08), 0.035)
    m.mat("Plastic").tube([(0, 0.45, -0.1), (0, 0.5, -0.27), (0, 0.72, -0.28)], 0.022, 6)
    for x in (-0.27, 0.27):
        m.tube([(x * 0.8, 0.47, 0), (x, 0.55, 0), (x, 0.68, -0.02)], 0.016, 6)
        m.box((x, 0.69, 0.03), (0.06, 0.03, 0.24), 0.01)


@prop("meeting_table")
def _(m):
    outline = [(1.3 * math.copysign(abs(math.cos(a)) ** 0.45, math.cos(a)), 0.6 * math.copysign(abs(math.sin(a)) ** 0.45, math.sin(a))) for a in (i * math.tau / 28 for i in range(28))]
    m.mat("DarkWood")
    with m.at((0, 0.755, 0), rx=-90):
        m.plate(outline, 0.045)
    m.mat("DarkSteel")
    for x in (-0.75, 0.75):
        m.cylinder((x, 0.02, 0), (x, 0.735, 0), 0.05, n=12)
        m.lathe([(0.3, 0), (0.29, 0.02), (0.06, 0.045)], 18, (x, 0, 0))
    m.mat("Plastic").cylinder((0, 0.778, 0), (0, 0.8, 0), 0.09, n=14)


@prop("dining_table")
def _(m):
    m.mat("Oak").box((0, 0.755, 0), (1.6, 0.045, 0.95), 0.012)
    m.box((0, 0.7, 0.4), (1.36, 0.06, 0.025)).box((0, 0.7, -0.4), (1.36, 0.06, 0.025))
    for x in (-0.72, 0.72):
        for z in (-0.4, 0.4):
            m.cylinder((x, 0, z), (x, 0.735, z), 0.026, 0.036, 8)
    m.mat("Porcelain").lathe([(0.05, 0), (0.12, 0.012), (0.115, 0.016), (0.05, 0.006)], 16, (0.45, 0.778, 0.2))


@prop("chair")
def _(m):
    m.mat("Oak").box((0, 0.455, 0.02), (0.44, 0.035, 0.42), 0.01)
    for x in (-0.19, 0.19):
        m.cylinder((x, 0, 0.2), (x, 0.44, 0.19), 0.017, 0.021, 8)
        m.tube([(x, 0.02, -0.21), (x, 0.45, -0.18), (x, 0.9, -0.225)], [0.017, 0.021, 0.017], 8)
        m.cylinder((x, 0.22, -0.19), (x, 0.22, 0.19), 0.01, n=6)
    for y in (0.62, 0.74, 0.86):
        m.box((0, y, -0.208), (0.37, 0.055, 0.016), 0.005)


@prop("bed")
def _(m):
    m.mat("DarkWood").box((0, 0.22, 0.02), (1.5, 0.16, 1.98), 0.01)
    m.box((0, 0.5, -0.99), (1.5, 0.9, 0.05), 0.015)
    for x in (-0.68, 0.68):
        for z in (-0.9, 0.95):
            m.box((x, 0.075, z), (0.07, 0.15, 0.07))
    m.mat("Linen").box((0, 0.4, 0.03), (1.44, 0.22, 1.94), 0.05)
    for x in (-0.36, 0.36):
        with m.at((x, 0.55, -0.72), rx=-14, ry=x * 12):
            m.box((0, 0, 0), (0.6, 0.12, 0.38), 0.055)
    # Couverture défaite, un pan au sol.
    m.mat("Fabric")
    rows = []
    for r in range(7):
        t = r / 6
        row = []
        for c in range(9):
            u = c / 8
            x = -0.77 + 1.56 * u
            y = 0.525 + 0.018 * math.sin(7 * u + 5 * t) + 0.012 * math.sin(13 * t + u)
            if c in (0, 8):
                y -= 0.22 + 0.05 * math.sin(4 * t)
            row.append((x, y, -0.25 + 1.24 * t + 0.03 * math.sin(6 * u)))
        rows.append(row[::-1])
    m.cloth(rows, 0.02)


@prop("sofa")
def _(m):
    m.mat("FabricRed").box((0, 0.2, 0), (1.96, 0.22, 0.86), 0.03)
    for x in (-0.44, 0.44):
        m.box((x, 0.37, 0.07), (0.84, 0.16, 0.7), 0.05)
        with m.at((x, 0.6, -0.27), rx=-10):
            m.box((0, 0, 0), (0.82, 0.42, 0.18), 0.06)
    m.box((0, 0.5, -0.38), (1.96, 0.62, 0.13), 0.04)
    for x in (-0.92, 0.92):
        m.box((x, 0.42, 0), (0.16, 0.42, 0.86), 0.05)
    m.mat("DarkWood")
    for x in (-0.88, 0.88):
        for z in (-0.36, 0.36):
            m.cylinder((x, 0, z), (x, 0.1, z), 0.022, 0.03, 8)


@prop("wardrobe")
def _(m):
    # Penderie : une étagère à hauteur de main, des vêtements au-dessus, des boîtes en dessous.
    m.mat("Oak")
    for x in (-0.585, 0.585):
        m.box((x, 1.02, -0.02), (0.03, 1.96, 0.54), 0.006)
    m.box((0, 2.0, -0.02), (1.2, 0.06, 0.58), 0.008).box((0, 0.04, -0.02), (1.2, 0.08, 0.56), 0.006)
    m.box((0, 1.02, -0.295), (1.15, 1.9, 0.025), 0.004).box((0, 0.688, -0.02), (1.14, 0.024, 0.5))
    m.mat("Steel").cylinder((-0.565, 1.9, -0.02), (0.565, 1.9, -0.02), 0.012, n=8)
    for x, mat, h in ((-0.44, "Fabric", 0.62), (-0.36, "FabricRed", 0.7), (0.4, "Linen", 0.55), (0.48, "Shroud", 0.66)):
        with m.at((x, 1.88, -0.05), ry=84):
            m.mat(mat).plate([(-0.17, -h), (0.17, -h), (0.2, -0.1), (0.04, 0.0), (-0.04, 0.0), (-0.2, -0.1)], 0.03)
    m.mat("Cardboard").box((-0.3, 0.19, -0.06), (0.4, 0.22, 0.34), 0.006)
    m.mat("Leather").box((0.24, 0.13, 0.02), (0.1, 0.1, 0.28), 0.03).box((0.37, 0.13, -0.01), (0.1, 0.1, 0.28), 0.03)
    m.mat("Oak").box((0, 1.02, -0.02), (0.02, 1.88, 0.52), 0.003)  # cloison : chaque battant a son côté
    for k, side, s in ((0, "l", -1), (1, "r", 1)):
        m.part(f"door_{side}_{k}", pivot=(s * 0.58, 1.05, 0.27))
        m.mat("Oak").box((s * 0.292, 1.05, 0.27), (0.576, 1.86, 0.024), 0.006)
        m.mat("DarkWood")
        for y in (0.62, 1.48):
            m.box((s * 0.292, y, 0.283), (0.42, 0.72, 0.008), 0.003)
        m.mat("Brass").cylinder((s * 0.045, 0.98, 0.3), (s * 0.045, 1.12, 0.3), 0.009, n=6)
    m.part("")


@prop("fridge")
def _(m):
    m.mat("PaintWhite")
    for x in (-0.33, 0.33):
        m.box((x, 0.9, -0.03), (0.04, 1.76, 0.64), 0.01)
    m.box((0, 1.77, -0.03), (0.7, 0.05, 0.64), 0.01).box((0, 0.05, -0.03), (0.7, 0.08, 0.62), 0.01)
    m.box((0, 0.9, -0.335), (0.66, 1.72, 0.025)).box((0, 1.09, -0.03), (0.64, 0.05, 0.6))
    m.mat("PlasticLight").box((0, 0.9, -0.318), (0.62, 1.66, 0.008))
    m.mat("Glass").box((0, 0.302, -0.03), (0.6, 0.01, 0.52))
    m.mat("PlasticLight").box((0, 0.19, -0.05), (0.56, 0.19, 0.44), 0.02)
    m.mat("GreenLiquid").cylinder((0.22, 1.115, -0.2), (0.22, 1.3, -0.2), 0.035, n=10)
    m.mat("Rust").box((0.18, 0.05, 0.285), (0.18, 0.05, 0.01))
    for k, y, h, low in ((0, 0.56, 1.02, 0.8), (1, 1.42, 0.66, 1.18)):
        m.part(f"door_l_{k}", pivot=(-0.33, y, 0.31))
        m.mat("PaintWhite").box((0, y, 0.316), (0.66, h, 0.05), 0.014)
        m.mat("PlasticLight").box((0, y, 0.287), (0.6, h - 0.06, 0.012))
        for shelf in ((y - h * 0.25, y + h * 0.2) if h > 0.8 else (y - 0.1,)):
            m.box((0, shelf, 0.255), (0.54, 0.05, 0.07), 0.008)
        m.mat("Steel").cylinder((0.27, low, 0.36), (0.27, low + 0.22, 0.36), 0.011, n=8)
        for end in (low + 0.02, low + 0.2):
            m.cylinder((0.27, end, 0.335), (0.27, end, 0.36), 0.008, n=6)
    m.part("")


@prop("kitchen_counter")
def _(m):
    m.mat("PaintGreen")
    # Trois caissons creux.
    m.box((0, 0.48, -0.28), (1.78, 0.78, 0.025), 0.006)
    for x in (-0.885, -0.295, 0.295, 0.885):
        m.box((x, 0.48, -0.015), (0.024, 0.8, 0.53))
    m.box((0, 0.122, -0.015), (1.76, 0.024, 0.53))
    m.mat("Plastic").box((0, 0.045, -0.04), (1.74, 0.09, 0.46))
    m.mat("Laminate").box((0, 0.9, 0), (1.8, 0.04, 0.62), 0.01)
    for k, side in enumerate("llr"):
        x = -0.59 + 0.59 * k
        s = -1 if side == "l" else 1
        m.part(f"door_{side}_{k}", pivot=(x + s * 0.285, 0.48, 0.262))
        m.mat("PaintGreen").box((x, 0.48, 0.262), (0.57, 0.75, 0.02), 0.005).box((x, 0.48, 0.274), (0.42, 0.58, 0.008), 0.003)
        m.mat("Steel").cylinder((x - s * 0.24, 0.64, 0.292), (x - s * 0.24, 0.76, 0.292), 0.007, n=6)
    m.part("")
    m.mat("Porcelain").lathe([(0.07, 0), (0.12, 0.05), (0.115, 0.055), (0.0, 0.012)], 14, (-0.62, 0.92, -0.05))
    m.mat("Steel").box((0.45, 0.922, 0.0), (0.5, 0.008, 0.4), 0.003).tube([(0.45, 0.92, -0.22), (0.45, 1.12, -0.22), (0.45, 1.13, -0.08)], 0.013, 8)


@prop("bookshelf", 4)
def _(m):
    m.mat("DarkWood")
    for x in (-0.485, 0.485):
        m.box((x, 1.0, 0), (0.03, 2.0, 0.34))
    m.box((0, 1.0, -0.165), (0.96, 1.98, 0.015))
    for k in range(6):
        m.box((0, 0.05 + k * 0.386, 0), (0.95, 0.028, 0.33))
    for k in range(5):
        y, x = 0.064 + k * 0.386, -0.45
        while x < 0.4:
            w = m.dice.uniform(0.025, 0.06)
            h = m.dice.uniform(0.2, 0.31)
            if m.dice.random() < 0.16:
                x += m.dice.uniform(0.05, 0.2)
                continue
            m.mat(m.dice.choice(["Leather", "FabricRed", "Fabric", "Paper", "PaintBlue", "PaintGreen"]))
            with m.at((x + w / 2, y + h / 2, 0.0), rz=m.dice.uniform(-3, 3)):
                m.box((0, 0, 0), (w, h, m.dice.uniform(0.17, 0.24)))
            x += w + 0.004


@prop("filing_cabinet")
def _(m):
    m.mat("PaintGrey")
    for x in (-0.237, 0.237):
        m.box((x, 0.65, -0.02), (0.02, 1.28, 0.55), 0.004)
    m.box((0, 1.283, -0.02), (0.49, 0.03, 0.57), 0.006).box((0, 0.015, -0.02), (0.48, 0.03, 0.57), 0.004)
    m.box((0, 0.65, -0.285), (0.46, 1.24, 0.02))
    m.mat("DarkSteel")
    for y in (0.336, 0.646, 0.956):
        m.box((0, y, -0.02), (0.46, 0.012, 0.52))
    for k in range(4):
        y = 0.18 + k * 0.31
        drawer(m, k, (0, y, 0.27), 0.45, 0.296, 0.52, "PaintGrey", "DarkSteel", papers="Paper")
        m.part(f"drawer_{k}", pivot=(0, y, 0.27))
        m.mat("Paper").box((0, y + 0.095, 0.283), (0.1, 0.035, 0.004))
        m.part("")


@prop("locker")
def _(m):
    # Deux vestiaires : une tablette pour les objets, un crochet, une paire de bottes au fond.
    m.mat("PaintBlue")
    for x in (-0.465, 0.0, 0.465):
        m.box((x, 0.98, -0.02), (0.016 if x == 0 else 0.022, 1.84, 0.45), 0.003)
    m.box((0, 1.888, -0.02), (0.95, 0.024, 0.47), 0.004).box((0, 0.06, -0.02), (0.95, 0.03, 0.46), 0.004)
    m.box((0, 0.98, -0.24), (0.93, 1.82, 0.014))
    m.mat("DarkSteel").box((0, 0.03, -0.02), (0.92, 0.06, 0.42)).box((0, 0.748, -0.02), (0.92, 0.012, 0.43))
    for x in (-0.235, 0.235):
        m.tube([(x, 1.78, -0.23), (x, 1.75, -0.18), (x, 1.78, -0.15)], 0.007, 6)
    m.mat("Rubber").tube([(-0.32, 0.4, -0.06), (-0.32, 0.14, -0.06), (-0.32, 0.12, 0.1)], [0.055, 0.05, 0.045], 8)
    m.tube([(-0.17, 0.4, -0.08), (-0.17, 0.14, -0.08), (-0.17, 0.12, 0.08)], [0.055, 0.05, 0.045], 8)
    m.mat("Linen").box((0.235, 0.12, -0.03), (0.3, 0.09, 0.26), 0.03)
    for k, side, s in ((0, "l", -1), (1, "r", 1)):
        x = s * 0.235
        m.part(f"door_{side}_{k}", pivot=(s * 0.46, 0.98, 0.21))
        m.mat("PaintBlue").box((x, 0.98, 0.21), (0.45, 1.8, 0.016), 0.004)
        m.mat("DarkSteel")
        for j in range(5):
            m.box((x, 1.6 + 0.04 * j, 0.22), (0.24, 0.012, 0.01)).box((x, 0.2 + 0.04 * j, 0.22), (0.24, 0.012, 0.01))
        m.mat("Paper").box((x, 1.42, 0.22), (0.1, 0.045, 0.004))
        m.mat("Steel").box((x - s * 0.17, 1.02, 0.23), (0.025, 0.12, 0.022), 0.004)
    m.part("")


@prop("tool_locker")
def _(m):
    # Casier à outils : quatre portes grillagées de tôle rouge, une fiche plastifiée au milieu.
    m.mat("PaintRed")
    for x in (-0.465, 0.0, 0.465):
        m.box((x, 0.9, -0.02), (0.016 if x == 0 else 0.022, 1.7, 0.41), 0.003)
    for y in (0.045, 0.895, 1.752):
        m.box((0, y, -0.02), (0.95, 0.024, 0.42), 0.004)
    m.box((0, 0.9, -0.218), (0.93, 1.7, 0.012))
    m.mat("DarkSteel").box((0, 0.02, -0.02), (0.92, 0.04, 0.38)).box((0, 1.782, -0.02), (0.95, 0.036, 0.43), 0.006)
    m.mat("PaintYellow").box((0, 1.782, 0.196), (0.6, 0.022, 0.003))
    for x in (-0.235, 0.235):  # tapis de rangement
        for y in (0.06, 0.91):
            m.mat("Rubber").box((x, y, -0.02), (0.43, 0.006, 0.36))
    for k, (side, s, y) in enumerate((("l", -1, 1.32), ("r", 1, 1.32), ("l", -1, 0.47), ("r", 1, 0.47))):
        x = s * 0.235
        m.part(f"door_{side}_{k}", pivot=(s * 0.46, y, 0.2))
        m.mat("PaintRed").box((x, y, 0.2), (0.45, 0.835, 0.016), 0.004)
        m.mat("DarkSteel")
        for j in range(4):
            m.box((x, y + 0.24 + 0.035 * j, 0.21), (0.26, 0.012, 0.008))
        m.mat("Steel").box((x - s * 0.17, y, 0.215), (0.028, 0.1, 0.02), 0.004)
        m.mat("PaintYellow").box((x, y - 0.27, 0.2095), (0.16, 0.05, 0.003))
        # Pictogramme de clé, au pochoir.
        m.mat("PaintWhite")
        with m.at((x, y + 0.02, 0.2095), rz=45):
            m.box((0, 0, 0), (0.13, 0.022, 0.003)).box((0.075, 0.018, 0), (0.05, 0.016, 0.003)).box((0.075, -0.018, 0), (0.05, 0.016, 0.003))
    m.part("")


@prop("tool_cabinet", 8)
def _(m):
    # Armoire fixe à outils : quatre portes pleines, étagères intérieures, tôle grise et liseré rouge.
    m.mat("PaintGrey")
    for x in (-0.465, 0.0, 0.465):
        m.box((x, 0.9, -0.02), (0.016 if x == 0 else 0.022, 1.72, 0.41), 0.003)
    for y in (0.04, 0.895, 1.76):
        m.box((0, y, -0.02), (0.95, 0.024, 0.42), 0.004)
    m.box((0, 0.9, -0.218), (0.93, 1.72, 0.012))
    m.mat("PaintRed").box((0, 1.782, 0.196), (0.8, 0.026, 0.004))
    m.mat("DarkSteel")
    for x in (-0.235, 0.235):
        for y in (0.06, 0.91):
            m.box((x, y, -0.02), (0.43, 0.008, 0.36))
    for k, (side, s, y) in enumerate((("l", -1, 1.32), ("r", 1, 1.32), ("l", -1, 0.47), ("r", 1, 0.47))):
        x = s * 0.235
        m.part(f"door_{side}_{k}", pivot=(s * 0.46, y, 0.2))
        m.mat("PaintGrey").box((x, y, 0.2), (0.45, 0.835, 0.016), 0.004)
        m.mat("PaintRed").box((x, y + 0.34, 0.209), (0.39, 0.05, 0.003))
        m.mat("DarkSteel")
        for j in range(5):
            m.box((x, y + 0.08 + 0.045 * j, 0.21), (0.27, 0.012, 0.006))
        m.mat("Steel").box((x - s * 0.17, y, 0.216), (0.028, 0.11, 0.022), 0.004).box((x - s * 0.17, y - 0.06, 0.228), (0.012, 0.02, 0.01))
        m.mat("PaintYellow").box((x, y + 0.02, 0.2095), (0.16, 0.05, 0.003))
    m.part("")


@prop("tv_stand")
def _(m):
    # Meuble bas à trois tiroirs, plateau pour la télévision et goulotte de câble à l'arrière.
    m.mat("DarkWood")
    carcass(m, 1.5, 0.54, 0.42, z=-0.015, t=0.03, y=0.01)
    m.mat("Laminate").box((0, 0.535, -0.015), (1.5, 0.035, 0.44), 0.008)
    m.mat("DarkSteel")
    for x in (-0.48, 0.0, 0.48):
        drawer(m, int(round((x + 0.48) / 0.48)), (x, 0.275, 0.228), 0.45, 0.4, 0.19, "Laminate", "DarkSteel", papers="Paper")
    for x in (-0.7, 0.7):
        m.box((x, 0.02, -0.02), (0.06, 0.04, 0.38))
    m.mat("Plastic").box((0, 0.26, -0.228), (0.18, 0.12, 0.03), 0.006)


@prop("conference_table")
def _(m):
    # Grande table de réunion : plateau sombre, piétement central et trappe de câbles.
    m.mat("DarkWood").box((0, 0.755, 0), (2.6, 0.045, 1.2), 0.015)
    m.box((0, 0.705, 0), (2.2, 0.055, 0.5), 0.01)
    m.mat("DarkSteel")
    for x in (-0.75, 0.75):
        m.cylinder((x, 0.02, 0), (x, 0.73, 0), 0.055, n=12)
        m.box((x, 0.02, 0), (0.42, 0.04, 0.72), 0.01)
        m.cylinder((x, 0.73, 0), (x, 0.745, 0), 0.15, 0.12, 12)
    m.mat("Plastic").box((0, 0.782, 0.32), (0.18, 0.012, 0.14), 0.004)
    m.mat("DarkSteel").box((0, 0.79, 0.32), (0.14, 0.004, 0.1), 0.002)
    m.mat("Paper").box((-0.55, 0.781, 0.1), (0.22, 0.004, 0.16), 0.0).box((0.55, 0.781, -0.1), (0.22, 0.004, 0.16), 0.0)


@prop("wheelchair")
def _(m):
    # Fauteuil roulant manuel : assise à 0,48 m, deux grandes roues, roulettes et repose-pieds.
    m.mat("Steel")
    for x in (-0.3, 0.3):
        m.cylinder((x, 0.03, -0.05), (x, 0.6, -0.36), 0.018, n=8)
        m.tube([(x, 0.6, -0.36), (x, 0.9, -0.38), (x, 0.92, -0.44)], 0.016, 8)
        m.tube([(x * 0.95, 0.45, 0.28), (x * 0.95, 0.45, -0.2), (x * 0.95, 0.54, -0.3), (x * 0.95, 0.68, -0.3)], 0.016, 8)
    m.tube([(-0.28, 0.16, 0.34), (-0.2, 0.1, 0.42), (0.2, 0.1, 0.42), (0.28, 0.16, 0.34)], 0.015, 8)
    m.mat("FabricRed").box((0, 0.455, 0.0), (0.5, 0.05, 0.52), 0.02).box((0, 0.66, -0.33), (0.48, 0.48, 0.04), 0.02)
    m.mat("Rubber")
    for s in (-1, 1):
        m.cylinder((s * 0.3, 0.3, -0.05), (s * 0.32, 0.3, -0.05), 0.3, n=24, bevel=0.02)
        m.box((s * 0.31, 0.3, -0.05), (0.02, 0.58, 0.06), 0.01)
        m.box((s * 0.31, 0.3, 0.22), (0.02, 0.42, 0.06), 0.01)
        m.box((s * 0.31, 0.3, -0.32), (0.02, 0.42, 0.06), 0.01)
        m.cylinder((s * 0.29, 0.08, 0.36), (s * 0.31, 0.08, 0.36), 0.035, n=12)
        m.box((s * 0.2, 0.09, 0.43), (0.18, 0.02, 0.16), 0.008)
    m.mat("PaintGrey").box((0, 0.7, 0.24), (0.48, 0.035, 0.045), 0.01).box((0, 0.7, -0.24), (0.48, 0.035, 0.045), 0.01)
    for s in (-1, 1):
        m.cylinder((s * 0.29, 0.68, 0.24), (s * 0.29, 0.7, 0.24), 0.02, n=8)


@prop("nightstand")
def _(m):
    # Chevet à un tiroir, plateau dépassant légèrement.
    m.mat("DarkWood").box((0, 0.505, 0), (0.5, 0.03, 0.42), 0.008)
    for x in (-0.235, 0.235):
        m.box((x, 0.25, -0.005), (0.03, 0.49, 0.4), 0.005)
    m.box((0, 0.245, -0.2), (0.44, 0.48, 0.015))
    m.box((0, 0.03, -0.005), (0.44, 0.03, 0.38))
    m.mat("DarkSteel")
    for x in (-0.21, 0.21):
        for z in (-0.17, 0.15):
            m.box((x, 0.03, z), (0.035, 0.06, 0.035))
    drawer(m, 0, (0, 0.26, 0.213), 0.46, 0.32, 0.19, "DarkWood", "DarkWood", handle="Brass")


@prop("television")
def _(m):
    m.mat("Laminate")
    carcass(m, 1.2, 0.42, 0.34, z=0.0, t=0.022, y=0.03)
    m.box((0, 0.24, 0.0), (0.018, 0.37, 0.32))  # cloison
    m.mat("Plastic").box((0, 0.015, 0), (1.1, 0.03, 0.32))
    for k, side, s in ((0, "l", -1), (1, "r", 1)):
        m.part(f"door_{side}_{k}", pivot=(s * 0.58, 0.24, 0.18))
        m.mat("Laminate").box((s * 0.291, 0.24, 0.18), (0.576, 0.38, 0.018), 0.004)
        m.mat("Steel").box((s * 0.05, 0.3, 0.195), (0.012, 0.1, 0.012), 0.003)
    m.part("")
    m.mat("Plastic").box((0, 0.8, 0.0), (0.92, 0.6, 0.07), 0.02).box((0, 0.475, 0), (0.4, 0.05, 0.24), 0.01)
    m.mat("DarkGlass").box((0, 0.81, 0.037), (0.85, 0.5, 0.006))


@prop("toilet")
def _(m):
    m.mat("Porcelain").lathe([(0.13, 0), (0.12, 0.12), (0.15, 0.28), (0.2, 0.39), (0.205, 0.41), (0.16, 0.41), (0.12, 0.3), (0, 0.26)], 20, (0, 0, 0.12))
    m.box((0, 0.2, -0.1), (0.24, 0.4, 0.3), 0.05).box((0, 0.6, -0.25), (0.4, 0.38, 0.18), 0.03).box((0, 0.795, -0.25), (0.42, 0.03, 0.2), 0.01)
    with m.at((0, 0.42, -0.08), rx=-82):
        m.lathe([(0.2, 0), (0.2, 0.02), (0.0, 0.03)], 20, (0, 0, -0.2))
    m.mat("Steel").cylinder((0, 0.8, -0.25), (0, 0.82, -0.25), 0.03, n=10)


@prop("sink")
def _(m):
    m.mat("Porcelain").box((0, 0.8, -0.03), (0.64, 0.05, 0.44), 0.02)
    m.lathe([(0.05, 0.62), (0.2, 0.7), (0.25, 0.82), (0.23, 0.825), (0.18, 0.72), (0, 0.67)], 20, (0, 0, 0.02))
    m.lathe([(0.12, 0), (0.08, 0.1), (0.075, 0.62), (0.12, 0.7)], 14, (0, 0, -0.04))
    m.mat("Steel").tube([(0, 0.82, -0.2), (0, 0.93, -0.2), (0, 0.94, -0.08), (0, 0.9, -0.06)], 0.013, 8)
    for x in (-0.09, 0.09):
        m.cylinder((x, 0.82, -0.19), (x, 0.87, -0.19), 0.016, 0.02, 8)
    m.mat("Rust").box((0, 0.76, 0.24), (0.012, 0.1, 0.012))


# ── Commerces ───────────────────────────────────────────────────────────────

@prop("shop_shelf", 7)
def _(m):
    m.mat("PaintWhite").box((0, 0.76, -0.27), (1.96, 1.48, 0.03))
    # Le bas est vide : un robot accroupi s'y glisse, derrière deux flancs pleins.
    for x in (-0.985, 0.985):
        m.box((x, 0.75, -0.25), (0.03, 1.5, 0.08)).box((x, 0.37, 0), (0.03, 0.74, 0.56), 0.004)
    m.box((0, 0.025, -0.24), (1.94, 0.05, 0.06))
    for y, d in ((0.755, 0.56), (1.18, 0.38)):
        m.box((0, y, -0.25 + d / 2), (1.94, 0.03, d), 0.005)
        m.mat("PaintRed").box((0, y + 0.005, -0.25 + d + 0.004), (1.94, 0.045, 0.008)).mat("PaintWhite")
    for y, h in ((1.195, 0.26),):
        x = -0.9
        while x < 0.85:
            if m.dice.random() < 0.5:
                x += m.dice.uniform(0.1, 0.3)
                continue
            w = m.dice.uniform(0.07, 0.17)
            k = m.dice.uniform(0.5, 1.0) * h
            if m.dice.random() < 0.4:
                m.mat(m.dice.choice(["Steel", "PaintRed", "PaintGreen"])).cylinder((x, y, -0.09), (x, y + k, -0.09), 0.04, n=8)
                x += 0.1
            else:
                m.mat(m.dice.choice(["Cardboard", "PaintYellow", "PaintBlue", "Paper"]))
                with m.at((x + w / 2, y + k / 2, -0.1), ry=m.dice.uniform(-14, 14)):
                    m.box((0, 0, 0), (w, k, 0.09))
                x += w + 0.02


@prop("shop_counter")
def _(m):
    m.mat("Laminate").box((0, 0.98, 0), (2.0, 0.04, 0.75), 0.01)
    m.mat("PaintGrey").box((0, 0.48, 0.34), (1.96, 0.94, 0.03), 0.006)
    for x in (-0.97, 0.97):
        m.box((x, 0.48, 0), (0.035, 0.94, 0.7))
    m.mat("PaintRed").box((0, 0.78, 0.358), (1.96, 0.1, 0.008))
    m.mat("Plastic").box((0.55, 1.03, -0.05), (0.38, 0.07, 0.38), 0.015)
    with m.at((0.55, 1.15, -0.02), rx=-28):
        m.box((0, 0, 0), (0.3, 0.2, 0.03), 0.008)
        m.mat("DarkGlass").box((0, 0, 0.016), (0.26, 0.16, 0.004))


@prop("mannequin", 3)
def _(m):
    m.mat("Steel").lathe([(0.2, 0), (0.2, 0.015), (0.03, 0.03)], 18).cylinder((0, 0.02, 0), (0, 0.5, 0), 0.012, n=8)
    m.mat("Porcelain")
    m.tube([(0.085, 0.06, 0.02), (0.09, 0.48, 0.02), (0.085, 0.9, 0)], [0.036, 0.055, 0.082], 10)
    m.tube([(-0.085, 0.06, -0.03), (-0.1, 0.48, 0.03), (-0.085, 0.9, 0)], [0.036, 0.055, 0.082], 10)
    m.lathe([(0.1, 0.84), (0.155, 0.95), (0.115, 1.12), (0.15, 1.3), (0.165, 1.4), (0.09, 1.47), (0.05, 1.5), (0.048, 1.58)], 16)
    m.blob((0, 1.69, 0.01), (0.078, 0.115, 0.095), 14, 9)
    m.tube([(0.17, 1.4, 0), (0.23, 1.14, 0.0), (0.2, 0.9, 0.12)], [0.045, 0.036, 0.026], 8)
    m.tube([(-0.17, 1.4, 0), (-0.23, 1.15, -0.03), (-0.235, 0.88, 0.0)], [0.045, 0.036, 0.026], 8)


@prop("clothes_rack", 5)
def _(m):
    m.mat("Steel")
    for x in (-0.7, 0.7):
        m.cylinder((x, 0.04, 0), (x, 1.48, 0), 0.016, n=8).cylinder((x, 0.04, -0.25), (x, 0.04, 0.25), 0.016, n=8)
    m.cylinder((-0.72, 1.47, 0), (0.72, 1.47, 0), 0.016, n=8)
    x = -0.55
    while x < 0.58:
        m.mat(m.dice.choice(["Fabric", "FabricRed", "Linen", "Shroud"]))
        h = m.dice.uniform(0.6, 0.85)
        with m.at((x, 1.42, 0), ry=m.dice.uniform(-10, 10)):
            with m.at(ry=90):
                m.plate([(-0.18, -h), (0.18, -h), (0.23, -0.12), (0.05, 0.0), (-0.05, 0.0), (-0.23, -0.12)], 0.035)
        x += m.dice.uniform(0.06, 0.17)


@prop("bench")
def _(m):
    m.mat("Pine")
    for z in (-0.17, 0, 0.17):
        m.box((0, 0.435, z), (1.8, 0.045, 0.14), 0.008)
    m.mat("DarkSteel")
    for x in (-0.7, 0.7):
        m.box((x, 0.4, 0), (0.05, 0.03, 0.46)).box((x, 0.2, -0.19), (0.05, 0.4, 0.03)).box((x, 0.2, 0.19), (0.05, 0.4, 0.03))


@prop("planter", 11)
def _(m):
    m.mat("Concrete").box((0, 0.24, 0), (1.1, 0.48, 1.1), 0.03)
    m.mat("Soil").box((0, 0.485, 0), (0.94, 0.02, 0.94))
    m.mat("DarkWood").tube([(0, 0.45, 0), (0.06, 0.8, 0.03), (0.0, 1.15, -0.02)], [0.035, 0.026, 0.015], 7)
    m.mat("Leaf")
    for i in range(22):
        a, y = i * 2.4, 0.5 + 0.035 * i
        r = m.dice.uniform(0.3, 0.52)
        droop = m.dice.uniform(0.05, 0.35)
        base = (0.03 * math.cos(a), min(y, 1.18), 0.03 * math.sin(a))
        mid = (r * 0.55 * math.cos(a), base[1] + 0.2, r * 0.55 * math.sin(a))
        tip = (r * math.cos(a), base[1] + 0.2 - droop, r * math.sin(a))
        m.tube([base, mid, tip], [0.012, 0.05, 0.012], 4, flat_by=0.12)


@prop("vending_machine")
def _(m):
    m.mat("PaintRed")
    carcass(m, 0.95, 1.78, 0.68, z=-0.03, t=0.04, y=0.06)
    m.mat("Plastic").box((0, 0.03, -0.03), (0.9, 0.06, 0.66)).box((0, 0.98, -0.355), (0.86, 1.66, 0.01))
    m.mat("DarkSteel")
    for y in (0.15, 0.78, 1.1, 1.42):
        m.box((0, y, -0.04), (0.86, 0.016, 0.58))
    for r, y in enumerate((0.79, 1.11, 1.43)):
        for c in range(6):
            if (r * 3 + c * 5) % 4:
                m.mat(("PaintYellow", "PaintBlue", "Steel")[(r + c) % 3])
                m.cylinder((-0.34 + 0.135 * c, y, 0.12), (-0.34 + 0.135 * c, y + 0.13, 0.12), 0.033, n=10)
    m.part("door_l_0", pivot=(-0.465, 0.96, 0.345))
    m.mat("PaintRed").box((0, 0.3, 0.345), (0.93, 0.42, 0.05), 0.01).box((0, 1.79, 0.345), (0.93, 0.08, 0.05), 0.01)
    m.box((-0.44, 1.13, 0.345), (0.05, 1.24, 0.05), 0.008).box((0.35, 1.13, 0.345), (0.23, 1.24, 0.05), 0.008)
    m.mat("ClearGlass").box((-0.09, 1.13, 0.345), (0.66, 1.24, 0.012))
    m.mat("Plastic").box((-0.1, 0.3, 0.373), (0.5, 0.18, 0.008), 0.003).box((0.35, 1.28, 0.373), (0.16, 0.4, 0.01), 0.004)
    m.mat("Steel").box((0.35, 0.98, 0.375), (0.13, 0.1, 0.012), 0.004).box((0.35, 1.08, 0.382), (0.02, 0.05, 0.02), 0.004)
    m.mat("LedAmber").box((0.35, 1.4, 0.38), (0.1, 0.035, 0.004))
    m.part("")


@prop("trash_bin")
def _(m):
    m.mat("DarkSteel").lathe([(0.17, 0), (0.2, 0.02), (0.215, 0.68), (0.225, 0.7), (0.2, 0.7), (0.18, 0.1), (0, 0.1)], 18)
    m.mat("Steel").lathe([(0.225, 0.7), (0.21, 0.76), (0.12, 0.8), (0.11, 0.79), (0.19, 0.74), (0.21, 0.69)], 18)
    m.mat("Paper").blob((0.04, 0.62, 0.03), (0.1, 0.09, 0.1), 7, 5, 0.25)


@prop("kiosk")
def _(m):
    m.mat("PaintGreen")
    for x in (-1, 1):
        for z in (-1, 1):
            m.box((x, 1.1, z), (0.08, 2.2, 0.08), 0.01)
    for a in (0, 90, 180, 270):
        with m.at(ry=a):
            m.box((0, 0.5, 1.02), (1.94, 0.98, 0.04), 0.01)
            m.mat("Laminate").box((0, 1.0, 1.0), (2.1, 0.035, 0.2), 0.008).mat("PaintGreen")
    m.mat("PaintRed").box((0, 2.12, 0), (2.2, 0.2, 2.2), 0.02)
    m.mat("PaintWhite").box((0, 2.26, 0), (2.0, 0.07, 2.0), 0.02)


@prop("shopping_cart")
def _(m):
    m.mat("Steel")
    for x in (-0.27, 0.27):
        m.tube([(x, 0.16, -0.4), (x, 0.17, 0.42)], 0.012, 6).tube([(x, 0.17, -0.38), (x * 0.95, 0.95, -0.42)], 0.012, 6)
        for k in range(5):
            m.cylinder((x * 0.96, 0.52 + 0.075 * k, -0.4 + 0.01 * k), (x * 0.82, 0.56 + 0.055 * k, 0.45), 0.004, n=4)
    for k in range(9):
        z = -0.38 + 0.1 * k
        lo, hi = 0.52 + 0.004 * k, 0.82 - 0.004 * k
        w = 0.255 - 0.004 * k
        m.cylinder((-w, lo, z), (w, lo, z), 0.004, n=4)
        for x in (-w, w):
            m.cylinder((x, lo, z), (x, hi, z), 0.004, n=4)
    for k in range(5):
        m.cylinder((-0.2 + 0.1 * k, 0.53, -0.4), (-0.18 + 0.09 * k, 0.56, 0.45), 0.004, n=4)
        m.cylinder((-0.18 + 0.09 * k, 0.56, 0.45), (-0.18 + 0.09 * k, 0.78, 0.45), 0.004, n=4)
    m.mat("PaintRed").cylinder((-0.27, 0.96, -0.42), (0.27, 0.96, -0.42), 0.018, n=8)
    m.mat("Rubber")
    for x in (-0.25, 0.25):
        for z in (-0.36, 0.38):
            m.cylinder((x - 0.015, 0.06, z), (x + 0.015, 0.06, z), 0.06, n=10)


# ── Entrepôts et industrie ──────────────────────────────────────────────────

@prop("crate")
def _(m):
    m.mat("Pine").box((0, 0.475, 0), (0.92, 0.88, 0.92))
    for a in (0, 90, 180, 270):
        with m.at(ry=a):
            for y in (0.06, 0.89):
                m.box((0, y, 0.48), (1.0, 0.11, 0.04), 0.006)
            for x in (-0.43, 0.43):
                m.box((x, 0.475, 0.48), (0.11, 0.72, 0.04), 0.006)
            with m.at((0, 0.475, 0.475), rz=40):
                m.box((0, 0, 0), (0.94, 0.09, 0.025))
    m.box((0, 0.93, 0), (0.98, 0.035, 0.98), 0.008)


@prop("cardboard_box", 5)
def _(m):
    w, h, d, t = 0.55, 0.405, 0.43, 0.008
    m.mat("Cardboard").box((0, h / 2, 0), (w, h, d), 0.006)
    # Rabats qui bâillent un peu, ruban arraché d'un côté, étiquette.
    for s in (-1, 1):
        with m.at((0, h, s * d / 2), rx=s * 2.5):
            m.box((0, t / 2, -s * d / 4), (w - 0.006, t, d / 2 - 0.006), 0.002)
    m.mat("Paper").box((0.1, h * 0.62, d / 2 + 0.001), (0.15, 0.1, 0.002))
    m.mat("Oak").box((0, h * 0.8, d / 2 + 0.001), (0.055, 0.15, 0.002)).box((0, h * 0.8, -d / 2 - 0.001), (0.055, 0.15, 0.002))
    m.mat("DarkSteel")
    for x in (-0.19, -0.14):
        m.box((x, 0.12, d / 2 + 0.001), (0.014, 0.07, 0.002))
    m.box((-0.165, 0.078, d / 2 + 0.001), (0.08, 0.01, 0.002))
    for s in (-1, 1):  # poignées découpées
        m.box((s * w / 2, h * 0.68, 0), (0.004, 0.026, 0.09), 0.001)


@prop("pallet")
def _(m):
    m.mat("Pine")
    for z in (-0.43, -0.21, 0, 0.21, 0.43):
        m.box((0, 0.148, z), (1.2, 0.022, 0.13))
    for x in (-0.52, 0, 0.52):
        m.box((x, 0.08, 0), (0.1, 0.11, 0.98)).box((x, 0.012, 0), (0.1, 0.022, 0.98))


@prop("barrel")
def _(m):
    m.mat("PaintBlue").lathe([(0.27, 0), (0.29, 0.015), (0.285, 0.28), (0.3, 0.3), (0.285, 0.32), (0.285, 0.58), (0.3, 0.6), (0.285, 0.62), (0.29, 0.885), (0.28, 0.9), (0.265, 0.88), (0, 0.88)], 22)
    m.mat("DarkSteel").cylinder((0.14, 0.875, 0.05), (0.14, 0.905, 0.05), 0.035, n=10)
    m.mat("Rust").lathe([(0.293, 0.0), (0.294, 0.06), (0.29, 0.09)], 22)


@prop("turbine")
def _(m):
    m.mat("Concrete").box((0, 0.2, 0), (2.6, 0.4, 6.0), 0.03)
    m.mat("PaintGreen")
    with m.at((0, 1.25, -2.9), rx=90):
        m.lathe([(0.5, 0), (0.72, 0.15), (0.78, 1.5), (0.78, 1.55), (0.95, 1.75), (1.02, 2.4), (1.02, 3.6), (0.92, 4.1), (0.6, 4.3), (0.58, 5.2), (0.36, 5.4), (0.36, 5.8)], 28)
    m.mat("DarkSteel")
    for z in (-1.35, -0.45, 0.8, 1.35):
        with m.at((0, 1.25, z - 0.04), rx=90):
            r = 1.07 if -0.9 < z < 1.0 else 0.86
            m.lathe([(r, 0), (r, 0.08)], 28)
    for z in (-2.2, -0.2, 1.9):
        m.box((0, 0.62, z), (1.5, 0.55, 0.35), 0.03)
    m.mat("Steel")
    for i in range(12):
        a = i * math.tau / 12
        m.cylinder((0.8 * math.cos(a), 1.25 + 0.8 * math.sin(a), -1.32), (0.8 * math.cos(a), 1.25 + 0.8 * math.sin(a), -1.24), 0.03, n=6)
    m.mat("Rust").tube([(0.95, 0.4, 0.3), (1.12, 0.9, 0.3), (0.95, 1.6, 0.3), (0.6, 1.95, 0.3)], 0.09, 10)
    m.mat("PaintYellow").box((0, 0.42, 2.96), (2.6, 0.03, 0.05)).box((0, 0.42, -2.96), (2.6, 0.03, 0.05))


@prop("generator")
def _(m):
    m.mat("DarkSteel").box((0, 0.1, 0), (2.0, 0.2, 1.15), 0.02)
    m.mat("PaintYellow").box((-0.2, 0.8, 0), (1.5, 1.15, 1.05), 0.05)
    m.mat("Plastic")
    for k in range(7):
        m.box((-0.45, 0.45 + 0.11 * k, 0.53), (0.75, 0.05, 0.02))
    m.mat("DarkSteel").box((0.78, 0.7, 0), (0.42, 0.85, 0.8), 0.03)
    m.mat("PaintGrey").box((0.22, 0.98, 0.54), (0.36, 0.4, 0.03), 0.01)
    m.mat("DarkGlass").box((0.22, 1.06, 0.557), (0.22, 0.1, 0.005))
    m.mat("LedRed").cylinder((0.12, 0.9, 0.55), (0.12, 0.9, 0.565), 0.018, n=8)
    m.mat("Rust").tube([(-0.6, 1.35, -0.2), (-0.6, 1.56, -0.2), (-0.8, 1.58, -0.2)], 0.05, 8)


@prop("control_panel")
def _(m):
    m.mat("PaintGreen").box((0, 0.74, -0.14), (1.88, 0.05, 0.5), 0.01)
    with m.at((0, 0.92, -0.05), rx=-55):
        m.box((0, 0, 0), (1.88, 0.5, 0.06), 0.015)
        m.mat("DarkGlass")
        for x in (-0.62, 0.0):
            m.box((x, 0.06, 0.033), (0.42, 0.26, 0.006))
        m.mat("Steel")
        for i in range(6):
            for j in range(3):
                m.cylinder((0.42 + 0.09 * i, -0.12 + 0.1 * j, 0.03), (0.42 + 0.09 * i, -0.12 + 0.1 * j, 0.05), 0.02, n=8)
        m.mat("LedRed").cylinder((0.42, 0.18, 0.03), (0.42, 0.18, 0.045), 0.014, n=8)
        m.mat("LedAmber").cylinder((0.51, 0.18, 0.03), (0.51, 0.18, 0.045), 0.014, n=8)
        m.mat("PaintRed").cylinder((-0.3, -0.16, 0.03), (-0.3, -0.16, 0.07), 0.035, n=10)
    m.mat("PaintGreen")
    for x in (-0.91, 0.91):
        m.box((x, 0.4, -0.02), (0.05, 0.8, 0.72), 0.01)
    m.box((0, 0.72, -0.37), (1.84, 0.8, 0.03))


@prop("electric_cabinet")
def _(m):
    m.mat("PaintGrey")
    for x in (-0.49, 0.49):
        m.box((x, 1.02, -0.02), (0.022, 2.0, 0.44), 0.006)
    m.box((0, 2.01, -0.02), (1.0, 0.03, 0.46), 0.008).box((0, 0.03, -0.02), (1.0, 0.06, 0.44), 0.008)
    m.box((0, 1.02, -0.235), (0.96, 1.96, 0.02))
    # Tableau : rangées de disjoncteurs, barres de cuivre, faisceaux qui descendent.
    m.mat("DarkSteel").box((0, 0.578, -0.0), (0.95, 0.014, 0.4))
    for y in (1.45, 1.66, 1.87):
        m.mat("DarkSteel").box((0, y, -0.2), (0.86, 0.05, 0.02))
        for c in range(9):
            m.mat("Plastic").box((-0.36 + 0.09 * c, y, -0.17), (0.07, 0.13, 0.06), 0.004)
            m.mat("PaintRed" if (c * 7 + int(y * 10)) % 5 == 0 else "PaintWhite").box((-0.36 + 0.09 * c, y + 0.01, -0.135), (0.02, 0.035, 0.02))
    m.mat("Brass")
    for x in (-0.2, 0.0, 0.2):
        m.box((x, 0.32, -0.19), (0.04, 0.46, 0.01))
    for i, mat in enumerate(("Rubber", "PaintRed", "PaintBlue", "PaintYellow")):
        x = -0.4 + 0.03 * i
        m.mat(mat).tube([(x, 1.95, -0.19), (x + 0.01, 1.2, -0.2), (x - 0.01, 0.6, -0.19)], 0.009, 5)
    m.mat("LedAmber").cylinder((0.36, 1.75, -0.135), (0.36, 1.75, -0.125), 0.012, n=8)
    m.mat("PaintGrey").box((0, 1.29, 0.035), (0.016, 1.4, 0.31)).box((0, 0.315, 0.035), (0.016, 0.51, 0.31))  # cloison
    for k, side, s in ((0, "l", -1), (1, "r", 1)):
        m.part(f"door_{side}_{k}", pivot=(s * 0.485, 1.05, 0.21))
        m.mat("PaintGrey").box((s * 0.244, 1.05, 0.21), (0.48, 1.88, 0.018), 0.005)
        m.mat("DarkSteel")
        for j in range(6):
            m.box((s * 0.25, 0.3 + 0.05 * j, 0.221), (0.3, 0.018, 0.008))
        m.mat("Steel").box((s * 0.04, 1.05, 0.228), (0.024, 0.16, 0.022), 0.004)
    m.mat("PaintYellow")
    with m.at((0.245, 1.45, 0.222)):
        m.plate([(-0.1, -0.08), (0.1, -0.08), (0, 0.1)], 0.006)
    m.part("")


@prop("tank")
def _(m):
    m.mat("PaintWhite").lathe([(0.9, 0.3), (0.98, 0.36), (0.98, 1.2), (0.995, 1.22), (0.98, 1.24), (0.98, 2.2), (0.8, 2.45), (0.35, 2.6), (0.2, 2.62), (0.2, 2.7)], 28)
    m.mat("DarkSteel")
    for i in range(4):
        a = i * math.tau / 4 + 0.78
        m.box((0.75 * math.cos(a), 0.17, 0.75 * math.sin(a)), (0.16, 0.34, 0.16), 0.01)
    for x in (-0.18, 0.18):
        m.cylinder((x, 0.1, 0.985), (x, 2.3, 0.985), 0.014, n=6)
    for k in range(8):
        m.cylinder((-0.18, 0.3 + 0.27 * k, 0.985), (0.18, 0.3 + 0.27 * k, 0.985), 0.01, n=6)
    m.mat("Rust").tube([(0.7, 0.5, -0.6), (0.82, 0.12, -0.55), (0.95, 0.1, -0.2)], 0.05, 8)
    m.lathe([(0.984, 0.36), (0.986, 0.52), (0.981, 0.62)], 28)


@prop("pump")
def _(m):
    m.mat("DarkSteel").box((0, 0.06, 0), (1.2, 0.12, 0.85), 0.015)
    m.mat("PaintBlue")
    with m.at((-0.55, 0.5, 0), rz=-90):
        m.lathe([(0.2, 0), (0.27, 0.05), (0.27, 0.5), (0.2, 0.56), (0.1, 0.58), (0.1, 0.7)], 20)
    for k in range(8):
        a = k * math.tau / 8
        m.box((-0.27, 0.5 + 0.28 * math.sin(a), 0.28 * math.cos(a)), (0.42, 0.03, 0.03))
    with m.at((0.35, 0.5, -0.12), rx=90):
        m.lathe([(0.2, 0), (0.34, 0.03), (0.34, 0.2), (0.2, 0.24)], 22)
    m.box((-0.27, 0.18, 0), (0.4, 0.16, 0.4)).box((0.35, 0.16, 0), (0.2, 0.18, 0.34))
    m.mat("Rust").cylinder((0.35, 0.8, 0), (0.35, 1.08, 0), 0.1, n=14).cylinder((0.35, 1.02, 0), (0.35, 1.1, 0), 0.16, n=14)
    m.mat("Steel").cylinder((0.35, 0.5, 0.12), (0.35, 0.5, 0.42), 0.09, n=14)


@prop("workbench")
def _(m):
    m.mat("Pine").box((0, 0.845, 0), (2.0, 0.07, 0.8), 0.01)
    m.mat("DarkSteel")
    for x in (-0.92, 0.92):
        for z in (-0.33, 0.33):
            m.box((x, 0.405, z), (0.06, 0.81, 0.06), 0.006)
    m.box((0.36, 0.76, 0.33), (1.06, 0.07, 0.03)).box((0, 0.76, -0.33), (1.8, 0.07, 0.03))
    m.mat("PaintBlue")
    for x in (-0.826, -0.174):
        m.box((x, 0.665, 0.02), (0.012, 0.29, 0.64))
    m.box((-0.5, 0.519, 0.02), (0.664, 0.01, 0.64)).box((-0.5, 0.665, -0.3), (0.64, 0.29, 0.01))
    drawer(m, 0, (-0.5, 0.665, 0.35), 0.635, 0.275, 0.6, "PaintBlue", "DarkSteel")
    m.mat("PaintBlue").box((0.72, 0.94, 0.22), (0.18, 0.12, 0.2), 0.02).box((0.72, 1.0, 0.35), (0.2, 0.09, 0.05), 0.01)
    m.mat("Steel").cylinder((0.72, 0.93, 0.36), (0.72, 0.93, 0.42), 0.012, n=6).cylinder((0.64, 0.93, 0.41), (0.8, 0.93, 0.41), 0.008, n=6)


@prop("pipe_rack")
def _(m):
    m.mat("DarkSteel")
    for x in (-1.1, 0, 1.1):
        m.box((x, 0.95, -0.24), (0.07, 1.9, 0.07), 0.008)
        for y in (0.5, 1.05, 1.6):
            m.box((x, y, 0), (0.05, 0.05, 0.5), 0.006)
    for y, r, mat in ((0.62, 0.09, "Rust"), (1.15, 0.07, "Steel"), (1.68, 0.06, "PaintRed")):
        m.mat(mat)
        z = -0.14
        while z < 0.2:
            m.cylinder((-1.18, y - 0.09 + r, z), (1.18, y - 0.09 + r, z), r, n=12)
            z += 2 * r + 0.02


@prop("basin")
def _(m):
    m.mat("Concrete")
    for x in (-1.88, 1.88):
        m.box((x, 0.45, 0), (0.24, 0.9, 6.0), 0.02)
    for z in (-2.88, 2.88):
        m.box((0, 0.45, z), (3.52, 0.9, 0.24), 0.02)
    m.mat("DarkGlass").box((0, 0.62, 0), (3.52, 0.02, 5.52))
    m.mat("Rust").box((0, 0.88, 0), (0.16, 0.08, 5.9)).cylinder((0, 0.2, 0), (0, 1.05, 0), 0.07, n=10)
    m.mat("PaintYellow")
    for x in (-1.9, 1.9):
        m.box((x, 0.905, 0), (0.08, 0.012, 5.9))


@prop("column")
def _(m):
    m.mat("Plaster").box((0, 1.5, 0), (0.52, 3.0, 0.52), 0.03)
    m.box((0, 0.1, 0), (0.6, 0.2, 0.6), 0.015).box((0, 2.92, 0), (0.6, 0.16, 0.6), 0.015)
    m.mat("Concrete").box((0.2, 1.15, 0.255), (0.14, 0.5, 0.014)).box((-0.1, 2.2, 0.255), (0.2, 0.22, 0.014))


@prop("wall_pipe")
def _(m):
    m.mat("Rust").cylinder((-1.0, 0.14, 0), (1.0, 0.14, 0), 0.07, n=12)
    m.mat("PaintGrey").cylinder((-1.0, 0.36, 0.0), (1.0, 0.36, 0.0), 0.045, n=10)
    m.mat("DarkSteel")
    for x in (-0.6, 0.6):
        m.box((x, 0.25, -0.1), (0.05, 0.46, 0.06)).cylinder((x - 0.03, 0.14, 0), (x + 0.03, 0.14, 0), 0.09, n=12)
    m.mat("PaintRed").cylinder((0.1, 0.36, 0.05), (0.1, 0.36, 0.1), 0.012, n=6)
    with m.at((0.1, 0.36, 0.1), rx=90):
        m.lathe([(0.06, 0), (0.075, 0.01), (0.06, 0.02)], 14)


@prop("cart")
def _(m):
    m.mat("DarkSteel").box((0, 0.26, 0), (1.05, 0.06, 1.55), 0.01)
    m.mat("Steel")
    for x in (-0.5, 0.5):
        for z in (-0.74, 0, 0.74):
            m.box((x, 0.55, z), (0.035, 0.56, 0.035))
        for y in (0.45, 0.65, 0.83):
            m.box((x, y, 0), (0.02, 0.045, 1.52), 0.004)
    for y in (0.45, 0.65, 0.83):
        m.box((0, y, 0.75), (1.0, 0.045, 0.02), 0.004)
    m.tube([(-0.4, 0.4, -0.78), (-0.4, 0.86, -0.83), (0.4, 0.86, -0.83), (0.4, 0.4, -0.78)], 0.018, 8)
    m.mat("Rubber")
    for x in (-0.44, 0.44):
        for z in (-0.6, 0.6):
            m.cylinder((x - 0.03, 0.11, z), (x + 0.03, 0.11, z), 0.11, n=14)
    m.mat("PaintYellow").box((0, 0.265, 0.785), (1.05, 0.08, 0.012))


@prop("truck")
def _(m):
    # Fourgon de récupération, arrière ouvert vers +z.
    m.mat("PaintWhite")
    m.box((-1.1, 1.5, 0.35), (0.07, 1.9, 3.9), 0.02).box((1.1, 1.5, 0.35), (0.07, 1.9, 3.9), 0.02).box((0, 2.5, 0.35), (2.27, 0.08, 3.9), 0.02).box((0, 1.5, -1.58), (2.2, 1.9, 0.06))
    m.mat("DarkSteel").box((0, 0.56, 0.35), (2.24, 0.12, 3.9), 0.01).box((0, 0.36, 0.1), (0.9, 0.24, 4.3))
    m.mat("PaintYellow").box((-1.137, 1.1, 0.35), (0.006, 0.16, 3.8)).box((1.137, 1.1, 0.35), (0.006, 0.16, 3.8))
    m.mat("PaintWhite").box((0, 1.05, -1.95), (2.1, 1.0, 0.7), 0.08)
    with m.at((0, 1.75, -1.86), rx=14):
        m.box((0, 0, 0), (2.0, 0.55, 0.5), 0.08)
        m.mat("DarkGlass").box((0, 0.02, -0.25), (1.75, 0.42, 0.03), 0.01)
    m.mat("Rubber")
    for x in (-0.98, 0.98):
        for z in (-1.75, 1.2):
            m.cylinder((x - 0.13, 0.4, z), (x + 0.13, 0.4, z), 0.4, n=20, bevel=0.04)
    m.mat("Steel")
    for x in (-0.98, 0.98):
        for z in (-1.75, 1.2):
            s = math.copysign(0.135, x)
            m.cylinder((x, 0.4, z), (x + s, 0.4, z), 0.2, n=14)
    m.mat("LedRed").box((-0.95, 0.75, 2.31), (0.16, 0.1, 0.02), 0.004).box((0.95, 0.75, 2.31), (0.16, 0.1, 0.02), 0.004)
    m.mat("Tube").box((0, 2.44, 0.9), (0.9, 0.03, 0.12)).box((0, 2.44, -0.6), (0.9, 0.03, 0.12))
    m.mat("Lens").box((-0.8, 0.95, -2.3), (0.26, 0.16, 0.02), 0.006).box((0.8, 0.95, -2.3), (0.26, 0.16, 0.02), 0.006)


# ── Recherche et musée ──────────────────────────────────────────────────────

@prop("lab_bench")
def _(m):
    m.mat("DarkGlass").box((0, 0.9, 0), (2.0, 0.04, 0.8), 0.008)
    m.mat("PaintWhite")
    for x in (-0.97, 0.97):
        m.box((x, 0.44, 0), (0.05, 0.88, 0.76), 0.008)
    m.box((0, 0.8, -0.34), (1.9, 0.16, 0.04))
    for x in (0.424, 0.936):
        m.box((x, 0.735, 0.02), (0.012, 0.29, 0.64))
    m.box((0.68, 0.589, 0.02), (0.524, 0.01, 0.64)).box((0.68, 0.735, -0.3), (0.5, 0.29, 0.01))
    drawer(m, 0, (0.68, 0.735, 0.35), 0.495, 0.275, 0.6, "PaintWhite", "PlasticLight")
    m.mat("Glass")
    m.lathe([(0.06, 0), (0.065, 0.02), (0.02, 0.1), (0.018, 0.15), (0.024, 0.155)], 14, (-0.62, 0.92, -0.18))
    m.cylinder((-0.42, 0.92, -0.24), (-0.42, 1.05, -0.24), 0.035, n=12)
    m.mat("GreenLiquid").lathe([(0.055, 0.004), (0.058, 0.02), (0.035, 0.065)], 14, (-0.62, 0.92, -0.18))
    m.mat("Steel").cylinder((-0.2, 0.92, -0.28), (-0.2, 1.25, -0.28), 0.008, n=6).box((-0.2, 0.93, -0.24), (0.14, 0.015, 0.2))


@prop("server_rack")
def _(m):
    m.mat("DarkSteel")
    carcass(m, 0.6, 1.98, 0.92, z=-0.02, t=0.024, y=0.01)
    m.box((0, 0.105, -0.02), (0.55, 0.012, 0.88))
    m.mat("Plastic")
    for k in range(8):
        m.box((0, 0.79 + 0.14 * k, -0.02), (0.52, 0.118, 0.8), 0.004)
    m.mat("Steel")
    for x in (-0.262, 0.262):
        m.box((x, 1.0, 0.4), (0.02, 1.86, 0.02))
    for k in range(8):
        m.mat(("ExitGreen", "LedAmber", "Screen")[k * 7 % 3])
        if k % 4 != 1:
            m.box((0.2, 0.79 + 0.14 * k, 0.383), (0.012, 0.012, 0.006)).box((0.17, 0.79 + 0.14 * k, 0.383), (0.012, 0.012, 0.006))
    m.mat("Rubber").tube([(-0.2, 0.72, -0.35), (-0.22, 0.4, -0.38), (-0.18, 0.12, -0.36)], 0.012, 5)
    m.part("door_l_0", pivot=(-0.28, 1.0, 0.47))
    m.mat("DarkSteel")
    for x in (-0.262, 0.262):
        m.box((x, 1.0, 0.47), (0.036, 1.9, 0.02), 0.004)
    for y in (0.07, 0.72, 1.93):
        m.box((0, y, 0.47), (0.49, 0.04, 0.02), 0.004)
    m.mat("ClearGlass").box((0, 1.32, 0.47), (0.49, 1.16, 0.006))
    m.mat("DarkSteel")
    for j in range(13):
        m.box((0, 0.125 + 0.046 * j, 0.47), (0.49, 0.014, 0.01))
    m.mat("Steel").box((0.262, 1.0, 0.486), (0.018, 0.16, 0.016), 0.003)
    m.part("")


@prop("cryo_pod")
def _(m):
    m.mat("PaintWhite").lathe([(0.5, 0), (0.5, 0.18), (0.42, 0.28)], 24)
    m.lathe([(0.42, 1.9), (0.5, 2.0), (0.48, 2.15), (0.2, 2.2)], 24)
    with m.at(ry=180):
        m.box((0, 1.1, 0.4), (0.5, 1.75, 0.14), 0.04)
    m.mat("Glass").lathe([(0.405, 0.28), (0.41, 1.1), (0.405, 1.9)], 24)
    m.mat("GreenLiquid").lathe([(0.36, 0.3), (0.36, 1.25)], 20)
    m.mat("Steel")
    for a in (0.6, 2.54):
        m.cylinder((0.43 * math.cos(a), 0.2, 0.43 * math.sin(a)), (0.43 * math.cos(a), 1.98, 0.43 * math.sin(a)), 0.02, n=8)
    m.mat("Screen").box((0, 0.13, 0.5), (0.2, 0.09, 0.012))


@prop("pedestal")
def _(m):
    m.mat("Marble").box((0, 0.05, 0), (0.6, 0.1, 0.6), 0.012).box((0, 0.5, 0), (0.46, 0.8, 0.46), 0.012).box((0, 0.95, 0), (0.6, 0.1, 0.6), 0.02)
    m.mat("Brass").box((0, 0.68, 0.234), (0.2, 0.09, 0.008))


@prop("showcase")
def _(m):
    m.mat("DarkWood").box((0, 0.28, 0), (1.26, 0.56, 0.71), 0.012).box((0, 0.565, 0), (1.3, 0.03, 0.75), 0.008)
    m.mat("FabricRed").box((0, 0.584, 0), (1.18, 0.012, 0.64), 0.004)
    m.mat("Brass").box((0, 0.42, 0.36), (0.26, 0.1, 0.01))
    for x in (-0.632, 0.632):
        for z in (-0.352, 0.352):
            m.box((x, 0.755, z), (0.016, 0.35, 0.016))
    m.box((0, 0.932, 0.357), (1.28, 0.016, 0.016)).box((0, 0.932, -0.357), (1.28, 0.016, 0.016))
    m.mat("ClearGlass")
    for x in (-0.632, 0.632):
        m.box((x, 0.755, 0), (0.008, 0.34, 0.69))
    m.box((0, 0.755, -0.352), (1.25, 0.34, 0.008)).box((0, 0.942, 0), (1.29, 0.012, 0.74))
    m.box((0, 0.755, 0), (0.008, 0.33, 0.69))  # cloison
    for k, side, s in ((0, "l", -1), (1, "r", 1)):
        m.part(f"door_{side}_{k}", pivot=(s * 0.62, 0.755, 0.355))
        m.mat("ClearGlass").box((s * 0.312, 0.755, 0.355), (0.612, 0.33, 0.01))
        m.mat("Brass").box((s * 0.04, 0.76, 0.368), (0.016, 0.08, 0.014), 0.003)
    m.part("")


@prop("dresser")
def _(m):
    m.mat("Oak")
    for x in (-0.525, 0.525):
        m.box((x, 0.49, 0), (0.04, 0.82, 0.52), 0.006)
    m.box((0, 0.915, 0), (1.1, 0.05, 0.55), 0.01).box((0, 0.045, 0), (1.08, 0.05, 0.52), 0.006)
    m.box((0, 0.48, -0.255), (1.03, 0.82, 0.02))
    m.mat("DarkWood")
    for y in (0.35, 0.62):
        m.box((0, y, -0.005), (1.01, 0.01, 0.48))
    for x in (-0.48, 0.48):
        for z in (-0.2, 0.2):
            m.box((x, 0.012, z), (0.06, 0.024, 0.06))
    for k in range(3):
        drawer(m, k, (0, 0.215 + 0.27 * k, 0.262), 0.985, 0.258, 0.48, "Oak", "Pine", "Brass", papers="Linen" if k != 1 else None)


@prop("stone_statue", 9)
def _(m):
    m.mat("Marble").box((0, 0.25, 0), (1.0, 0.5, 1.0), 0.03).box((0, 0.55, 0), (0.8, 0.1, 0.8), 0.02)
    # Figure drapée, bras le long du corps, tête inclinée.
    n = 20
    rows = [(0.6, 0.34, 0.3), (0.85, 0.3, 0.26), (1.15, 0.26, 0.22), (1.4, 0.2, 0.17), (1.6, 0.25, 0.18), (1.85, 0.29, 0.19), (1.98, 0.22, 0.15), (2.06, 0.09, 0.08), (2.12, 0.075, 0.075)]
    v, f = [], []
    for k, (y, rx, rz) in enumerate(rows):
        for i in range(n):
            a = math.tau * i / n
            fold = 1 + (0.09 if k < 4 else 0.03) * math.sin(7 * a + k * 0.5)
            v.append((rx * fold * math.cos(a), y, rz * fold * math.sin(a)))
    for k in range(len(rows) - 1):
        for i in range(n):
            j = (i + 1) % n
            f.append([k * n + i, (k + 1) * n + i, (k + 1) * n + j, k * n + j])
    f.append(list(range(n)))
    f.append([(len(rows) - 1) * n + i for i in range(n)][::-1])
    m.add(v, f)
    m.blob((0, 2.27, 0.05), (0.11, 0.155, 0.13), 14, 9, 0.02)
    m.tube([(0.27, 1.9, 0), (0.34, 1.55, 0.06), (0.14, 1.32, 0.2)], [0.075, 0.06, 0.04], 9)
    m.tube([(-0.27, 1.9, 0), (-0.35, 1.55, 0.04), (-0.12, 1.36, 0.22)], [0.075, 0.06, 0.04], 9)


@prop("wall_painting", 2)
def _(m):
    m.mat("Brass")
    for y in (0.035, 0.965):
        m.box((0, y, 0), (1.4, 0.07, 0.07), 0.015)
    for x in (-0.665, 0.665):
        m.box((x, 0.5, 0), (0.07, 0.88, 0.07), 0.015)
    # Paysage : ciel, collines et eau, en aplats légèrement décalés.
    m.mat("Linen").box((0, 0.5, -0.01), (1.28, 0.88, 0.02))
    m.mat("PaintBlue").box((0, 0.74, 0.003), (1.26, 0.38, 0.006))
    m.mat("PaintGreen")
    with m.at((0, 0, 0.012)):
        m.plate([(-0.63, 0.3), (0.63, 0.3), (0.63, 0.5), (0.3, 0.62), (0.05, 0.52), (-0.25, 0.68), (-0.63, 0.5)], 0.006)
    m.mat("DarkWood")
    with m.at((0, 0, 0.018)):
        m.plate([(-0.63, 0.07), (0.63, 0.07), (0.63, 0.24), (0.1, 0.33), (-0.63, 0.28)], 0.006)


# ── Dégradations et accessoires ─────────────────────────────────────────────

@prop("debris", 21)
def _(m):
    for i in range(20):
        a, r = m.dice.uniform(0, 6.28), 0.5 * m.dice.random() ** 0.7
        s = m.dice.uniform(0.05, 0.2) * (1.25 - r)
        m.mat(m.dice.choice(["Concrete", "Concrete", "BrickRed", "Plaster"]))
        with m.at((r * math.cos(a) * 1.1, s * 0.4 + 0.12 * (0.5 - r), r * math.sin(a) * 0.9), m.dice.uniform(-40, 40), m.dice.uniform(0, 360), m.dice.uniform(-40, 40)):
            m.blob((0, 0, 0), (s, s * 0.6, s * 0.8), 6, 4, 0.12)
    m.mat("Rust").tube([(-0.5, 0.04, 0.2), (0.0, 0.14, 0.0), (0.45, 0.3, -0.22)], 0.012, 5)
    m.mat("Pine")
    with m.at((0.15, 0.1, 0.25), rx=8, ry=35, rz=6):
        m.box((0, 0, 0), (0.95, 0.025, 0.09))


@prop("ceiling_lamp")
def _(m):
    m.mat("PaintWhite").box((0, 0.065, 0), (1.25, 0.05, 0.28), 0.012)
    m.mat("Steel")
    for x in (-0.6, 0.6):
        m.box((x, 0.025, 0), (0.03, 0.05, 0.24))
    m.mat("Tube")
    for z in (-0.06, 0.06):
        m.cylinder((-0.58, 0.02, z), (0.58, 0.02, z), 0.015, n=8)


@prop("exit_sign")
def _(m):
    m.mat("Plastic").box((0, 0.11, 0), (0.5, 0.22, 0.05), 0.01)
    m.mat("ExitGreen").box((0, 0.11, 0.027), (0.44, 0.16, 0.006))
    m.mat("PaintWhite")
    with m.at((0.08, 0.11, 0.032)):  # flèche et silhouette
        m.plate([(0.0, -0.02), (0.07, -0.02), (0.07, -0.05), (0.12, 0.0), (0.07, 0.05), (0.07, 0.02), (0.0, 0.02)], 0.004)
    m.box((-0.1, 0.1, 0.032), (0.03, 0.08, 0.004)).box((-0.1, 0.155, 0.032), (0.025, 0.02, 0.004))


@prop("hanging_cables", 5)
def _(m):
    for i in range(6):
        x = -0.4 + 0.16 * i + m.dice.uniform(-0.05, 0.05)
        length = m.dice.uniform(0.45, 1.0)
        sway = m.dice.uniform(-0.12, 0.12)
        m.mat(m.dice.choice(["Rubber", "Rubber", "PaintRed", "PaintYellow"]))
        m.tube([(x, 1.0, 0), (x + sway * 0.4, 1.0 - length * 0.4, 0.05), (x + sway, 1.0 - length * 0.8, 0.02), (x + sway * 1.7, 1.0 - length, 0.06)], 0.011, 5)
    m.mat("DarkSteel").box((0, 0.985, 0), (1.0, 0.03, 0.14))


@prop("vines", 8)
def _(m):
    for i in range(7):
        x = -0.68 + 0.225 * i
        length = m.dice.uniform(1.3, 2.35)
        points = []
        for k in range(7):
            t = k / 6
            points.append((x + 0.12 * math.sin(3 * t + i * 1.7), 2.4 - length * t, 0.03 + 0.035 * math.sin(5 * t + i)))
        m.mat("DarkWood").tube(points, [0.014 - 0.001 * k for k in range(7)], 4)
        m.mat("Leaf")
        for k in range(int(length * 8)):
            t = (k + 0.5) / int(length * 8)
            p = points[min(6, int(t * 6))]
            q = points[min(6, int(t * 6) + 1)]
            u = t * 6 - int(t * 6)
            c = [p[j] + (q[j] - p[j]) * u for j in range(3)]
            a = m.dice.uniform(0, 6.28)
            s = m.dice.uniform(0.045, 0.085)
            with m.at((c[0], c[1], c[2] + 0.02), rx=m.dice.uniform(-60, 0), ry=m.dice.uniform(-50, 50), rz=math.degrees(a)):
                m.plate([(0, -s), (s * 0.75, -s * 0.2), (s * 0.45, s * 0.6), (0, s), (-s * 0.45, s * 0.6), (-s * 0.75, -s * 0.2)], 0.004)


@prop("boarded_window", 6)
def _(m):
    m.mat("PaintGrey")
    for x in (-0.77, 0.77):
        m.box((x, 0.65, -0.02), (0.06, 1.3, 0.07))
    for y in (0.03, 1.27):
        m.box((0, y, -0.02), (1.6, 0.06, 0.07))
    m.mat("DarkGlass").box((0, 0.65, -0.045), (1.5, 1.2, 0.01))
    m.mat("Pine")
    for i, y in enumerate((0.2, 0.42, 0.68, 0.92, 1.12)):
        with m.at((0, y, 0.025), rz=m.dice.uniform(-5, 5)):
            m.box((0, 0, 0), (1.58, 0.15, 0.022), 0.004)


def main():
    names = sys.argv[1:] or list(M)
    models = [M[n]() for n in names]
    with Sandbox() as sandbox:
        sandbox.new_project("props")
        sandbox.materials(PALETTE)
        if len(names) == len(M):
            publish(sandbox, models, "props", "props", 8, 7.0)
        else:
            for i, m in enumerate(models):
                m.place(sandbox, (i * 3.0, 0, 0))


if __name__ == "__main__":
    main()
