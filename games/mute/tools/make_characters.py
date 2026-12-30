#!/usr/bin/env python3
"""Robots et créatures de MUTE, modélisés dans Sandbox par `pilot`.

Chaque membre est une partie nommée avec son pivot : le jeu anime ces parties (marche, tête,
bras, ailes). `Robot` porte la matière `Accent`, teintée à la couleur du joueur. Les créatures
sont étranges plutôt que sanglantes : silhouettes trop longues, visages absents."""
import math

from palette import PALETTE
from studio import Model, Sandbox, publish

M = {}


def character(name, seed=1):
    def wrap(build):
        def make():
            m = Model(name, seed)
            build(m)
            return m
        M[name] = make
        return build
    return wrap


SIDES = ((-1, "r"), (1, "l"))  # l'avant regarde +z : la gauche du personnage est vers +x


@character("Robot")
def _(m):
    # Torse : coffre blindé, sac de récupération, bande de couleur.
    m.part("torso", (0, 0.92, 0)).mat("PaintGrey")
    m.box((0, 1.13, 0), (0.44, 0.42, 0.3), 0.06).box((0, 0.88, 0), (0.3, 0.14, 0.22), 0.04)
    m.mat("Accent").box((0, 1.25, 0.147), (0.3, 0.1, 0.02), 0.008).box((0, 1.36, 0), (0.34, 0.04, 0.24), 0.015)
    m.mat("DarkSteel").box((0, 1.1, 0.152), (0.22, 0.14, 0.02), 0.01)
    for k in range(4):
        m.box((0, 1.055 + 0.03 * k, 0.165), (0.17, 0.01, 0.008))
    m.mat("Fabric").box((0, 1.14, -0.21), (0.36, 0.42, 0.16), 0.05)
    m.mat("Leather").box((0.0, 1.3, -0.215), (0.38, 0.05, 0.17), 0.015)
    m.mat("Rubber").cylinder((0, 1.36, 0), (0, 1.45, 0), 0.06, n=12)
    m.mat("LedAmber").cylinder((0.13, 1.13, 0.15), (0.13, 1.13, 0.165), 0.012, n=8)
    # Tête : casque bas, grand œil, lampe sur le côté.
    m.part("head", (0, 1.45, 0)).mat("PaintGrey")
    m.box((0, 1.57, 0), (0.3, 0.24, 0.27), 0.07)
    m.mat("Accent").box((0, 1.685, 0), (0.12, 0.03, 0.22), 0.01)
    m.mat("DarkSteel")
    with m.at((-0.045, 1.575, 0.12), rx=90):
        m.lathe([(0.075, 0), (0.08, 0.03), (0.065, 0.045), (0.055, 0.03)], 20)
    m.box((0.09, 1.585, 0.135), (0.06, 0.08, 0.03), 0.01).cylinder((0.1, 1.68, -0.08), (0.12, 1.84, -0.1), 0.006, n=6)
    m.mat("DarkGlass").blob((-0.045, 1.575, 0.142), (0.058, 0.058, 0.03), 14, 8)
    m.mat("Lens").cylinder((0.09, 1.585, 0.15), (0.09, 1.585, 0.158), 0.024, n=12).blob((-0.045, 1.575, 0.17), (0.012, 0.012, 0.006), 8, 5)
    for s, k in SIDES:
        m.part(f"arm_{k}", (0.27 * s, 1.27, 0)).mat("Accent").blob((0.27 * s, 1.27, 0), (0.085, 0.09, 0.09), 12, 8)
        m.mat("Rubber").tube([(0.28 * s, 1.25, 0), (0.31 * s, 1.06, 0)], 0.04, 10)
        m.part(f"hand_{k}", (0.31 * s, 1.04, 0)).mat("DarkSteel").blob((0.31 * s, 1.04, 0), (0.05, 0.05, 0.05), 10, 7)
        m.mat("PaintGrey").tube([(0.31 * s, 1.03, 0), (0.31 * s, 0.84, 0.03)], [0.045, 0.055], 10)
        m.mat("Rubber").box((0.31 * s, 0.77, 0.035), (0.07, 0.09, 0.08), 0.02)
        for f in (-0.024, 0.024):
            m.tube([(0.31 * s + f, 0.74, 0.06), (0.31 * s + f, 0.69, 0.075), (0.31 * s + f, 0.66, 0.05)], 0.012, 6)
        m.tube([(0.31 * s - 0.03 * s, 0.76, 0.0), (0.31 * s - 0.05 * s, 0.7, 0.01)], 0.013, 6)
        m.part(f"leg_{k}", (0.11 * s, 0.86, 0)).mat("Rubber").blob((0.11 * s, 0.86, 0), (0.07, 0.07, 0.08), 10, 7)
        m.mat("PaintGrey").tube([(0.115 * s, 0.82, 0), (0.12 * s, 0.52, 0.015)], [0.065, 0.05], 10)
        m.part(f"shin_{k}", (0.12 * s, 0.48, 0.015)).mat("DarkSteel").cylinder((0.12 * s - 0.045, 0.48, 0.015), (0.12 * s + 0.045, 0.48, 0.015), 0.05, n=12)
        m.mat("Accent").box((0.12 * s, 0.4, 0.05), (0.09, 0.14, 0.03), 0.012)
        m.mat("PaintGrey").tube([(0.12 * s, 0.46, 0.01), (0.12 * s, 0.13, 0)], [0.045, 0.052], 10)
        m.mat("Rubber").box((0.12 * s, 0.05, 0.04), (0.13, 0.1, 0.27), 0.03)


def limb(m, part, pivot, points, radii, mat, n=10):
    m.part(part, pivot).mat(mat).tube(points, radii, n)


def fingers(m, at, count, length, r, spread=0.05, curl=0.05):
    for i in range(count):
        t = (i - (count - 1) / 2) * spread
        x, y, z = at
        m.tube([(x + t * 0.4, y, z), (x + t, y - length * 0.5, z + curl), (x + t * 1.2, y - length, z + curl * 0.3)], [r, r * 0.8, r * 0.4], 5)


@character("Monster_listener", 2)
def _(m):
    # Aveugle : un corps pâle et voûté, deux pavillons à la place du visage.
    m.part("torso", (0, 0.95, 0)).mat("PaleSkin")
    m.tube([(0, 0.9, 0), (0, 1.1, -0.05), (0, 1.35, -0.06), (0, 1.5, 0.02)], [0.13, 0.15, 0.19, 0.12], 14)
    m.mat("Bone")
    for k in range(6):
        m.blob((0, 0.98 + 0.08 * k, -0.2 - 0.035 * math.sin(k * 0.6)), (0.022, 0.026, 0.03), 7, 5)
    m.part("head", (0, 1.52, 0.03)).mat("PaleSkin")
    m.tube([(0, 1.48, 0.02), (0, 1.6, 0.08)], [0.07, 0.06], 10).blob((0, 1.68, 0.11), (0.09, 0.1, 0.1), 12, 8, 0.05)
    for s in (-1, 1):
        with m.at((0.05 * s, 1.7, 0.11), rz=-62 * s, ry=-24 * s):
            m.lathe([(0.03, 0), (0.045, 0.08), (0.085, 0.17), (0.17, 0.25), (0.185, 0.255), (0.15, 0.235), (0.07, 0.15), (0.0, 0.06)], 18)
    for s, k in SIDES:
        limb(m, f"arm_{k}", (0.17 * s, 1.42, -0.02), [(0.15 * s, 1.42, -0.02), (0.25 * s, 1.2, 0.0), (0.27 * s, 0.98, 0.03)], [0.06, 0.042, 0.038], "PaleSkin")
        limb(m, f"hand_{k}", (0.27 * s, 0.97, 0.03), [(0.27 * s, 0.97, 0.03), (0.28 * s, 0.75, 0.1), (0.27 * s, 0.55, 0.13)], [0.038, 0.032, 0.03], "PaleSkin")
        fingers(m, (0.27 * s, 0.53, 0.13), 4, 0.24, 0.012)
        limb(m, f"leg_{k}", (0.09 * s, 0.92, 0), [(0.09 * s, 0.92, 0), (0.12 * s, 0.72, 0.09), (0.11 * s, 0.52, 0.1)], [0.085, 0.06, 0.048], "PaleSkin")
        limb(m, f"shin_{k}", (0.11 * s, 0.5, 0.1), [(0.11 * s, 0.5, 0.1), (0.11 * s, 0.26, -0.02), (0.11 * s, 0.07, -0.02)], [0.048, 0.036, 0.034], "PaleSkin")
        m.tube([(0.11 * s, 0.05, -0.05), (0.11 * s, 0.045, 0.08), (0.12 * s, 0.025, 0.19)], [0.035, 0.04, 0.02], 8, flat_by=0.7)


@character("Monster_moth", 4)
def _(m):
    # Papillon de nuit de la taille d'un homme : fourrure, antennes plumeuses, quatre ailes.
    m.part("torso", (0, 1.05, 0)).mat("Fur")
    m.blob((0, 1.2, 0), (0.18, 0.22, 0.16), 14, 9, 0.1)
    m.tube([(0, 1.05, -0.02), (0, 0.85, -0.05), (0, 0.6, 0.0), (0, 0.42, 0.08)], [0.14, 0.13, 0.09, 0.04], 12)
    m.part("head", (0, 1.4, 0.02)).mat("Fur").blob((0, 1.46, 0.05), (0.11, 0.1, 0.1), 12, 8, 0.06)
    m.mat("DarkGlass")
    for s in (-1, 1):
        m.blob((0.075 * s, 1.48, 0.1), (0.05, 0.055, 0.045), 10, 7)
    m.mat("DarkSkin")
    for s in (-1, 1):
        pts = [(0.03 * s, 1.54, 0.08), (0.1 * s, 1.68, 0.12), (0.22 * s, 1.76, 0.12)]
        m.tube(pts, [0.008, 0.006, 0.003], 5)
        for k in range(7):
            t = 0.25 + 0.1 * k
            x, y = 0.03 * s + 0.19 * s * t, 1.54 + 0.24 * t - 0.03 * t
            m.cylinder((x, y, 0.11), (x + 0.02 * s, y - 0.07 * (1.1 - t), 0.13), 0.003, n=4)
    for s, k in SIDES:
        for wing, pivot, outline in (
            (f"wing_{k}", (0.1 * s, 1.28, -0.08), [(0, 0.05), (0.35, 0.42), (0.75, 0.5), (0.86, 0.36), (0.78, 0.1), (0.62, -0.12), (0.3, -0.14), (0, -0.08)]),
            (f"tail_{k}", (0.1 * s, 1.12, -0.09), [(0, 0.05), (0.3, 0.04), (0.56, -0.1), (0.58, -0.32), (0.42, -0.62), (0.32, -0.5), (0.2, -0.42), (0, -0.12)])):
            m.part(wing, pivot).mat("Wing")
            ring = [(p[0] * s, p[1]) for p in outline]
            if s > 0:
                ring = ring[::-1]
            with m.at(pivot, ry=22 * s):
                m.plate(ring, 0.012)
                m.mat("DarkSkin")
                for p in outline[1:6]:
                    m.tube([(0, 0, 0.008), (p[0] * s * 0.55, p[1] * 0.6, 0.01), (p[0] * s * 0.97, p[1] * 0.97, 0.008)], [0.012, 0.007, 0.003], 4)
                eye = (0.52 * s, 0.24) if wing.startswith("wing") else (0.33 * s, -0.2)
                m.mat("Bone").cylinder((eye[0], eye[1], 0.0), (eye[0], eye[1], 0.013), 0.075, n=16)
                m.mat("DarkSkin").cylinder((eye[0], eye[1], 0.0), (eye[0], eye[1], 0.018), 0.045, n=14)
        limb(m, f"arm_{k}", (0.12 * s, 1.2, 0.08), [(0.12 * s, 1.2, 0.08), (0.24 * s, 1.08, 0.2), (0.14 * s, 0.92, 0.32)], [0.025, 0.018, 0.01], "DarkSkin", 7)
        limb(m, f"leg_{k}", (0.09 * s, 0.98, 0.05), [(0.09 * s, 0.98, 0.05), (0.2 * s, 0.78, 0.16), (0.11 * s, 0.52, 0.2)], [0.024, 0.017, 0.008], "DarkSkin", 7)


@character("Monster_watcher", 6)
def _(m):
    # Silhouette en long manteau, une seule grande optique au bout d'un cou trop long.
    m.part("torso", (0, 1.0, 0)).mat("Shroud")
    n = 18
    rows = [(0.32, 0.3, 0.26, 0.0), (0.7, 0.25, 0.21, 0.0), (1.05, 0.2, 0.16, -0.01), (1.35, 0.27, 0.17, -0.02), (1.52, 0.25, 0.15, 0.0), (1.6, 0.11, 0.1, 0.03)]
    v, f = [], []
    for r, (y, rx, rz, dz) in enumerate(rows):
        for i in range(n):
            a = math.tau * i / n
            k = 1 + (0.12 if r < 2 else 0.04) * math.sin(6 * a + r)
            v.append((rx * k * math.cos(a), y + (0.05 * math.sin(5 * a) if r == 0 else 0), rz * k * math.sin(a) + dz))
    for r in range(len(rows) - 1):
        for i in range(n):
            j = (i + 1) % n
            f.append([r * n + i, (r + 1) * n + i, (r + 1) * n + j, r * n + j])
    f.append(list(range(n)))
    f.append([(len(rows) - 1) * n + i for i in range(n)][::-1])
    m.add(v, f)
    m.part("head", (0, 1.58, 0.03)).mat("GreySkin").tube([(0, 1.56, 0.03), (0, 1.72, 0.09), (0, 1.86, 0.08)], [0.055, 0.042, 0.05], 10)
    m.blob((0, 1.95, 0.08), (0.12, 0.115, 0.13), 14, 9, 0.05)
    m.mat("DarkSteel")
    with m.at((0, 1.95, 0.16), rx=90):
        m.lathe([(0.1, 0), (0.105, 0.03), (0.09, 0.055), (0.08, 0.04)], 22)
    m.mat("DarkGlass").blob((0, 1.95, 0.19), (0.082, 0.082, 0.03), 16, 8)
    m.mat("Eye").blob((0, 1.95, 0.215), (0.022, 0.022, 0.008), 10, 6)
    for s, k in SIDES:
        limb(m, f"arm_{k}", (0.25 * s, 1.47, 0), [(0.23 * s, 1.47, 0), (0.32 * s, 1.22, 0.0), (0.32 * s, 0.98, 0.05)], [0.07, 0.055, 0.05], "Shroud")
        limb(m, f"hand_{k}", (0.32 * s, 0.98, 0.05), [(0.32 * s, 0.98, 0.05), (0.31 * s, 0.72, 0.12)], [0.055, 0.045], "Shroud")
        m.mat("GreySkin")
        m.blob((0.31 * s, 0.66, 0.13), (0.04, 0.06, 0.035), 8, 6)
        fingers(m, (0.31 * s, 0.62, 0.13), 4, 0.17, 0.011, 0.028)
        limb(m, f"leg_{k}", (0.1 * s, 0.85, 0), [(0.1 * s, 0.85, 0), (0.11 * s, 0.48, 0.02)], [0.08, 0.065], "Shroud")
        limb(m, f"shin_{k}", (0.11 * s, 0.46, 0.02), [(0.11 * s, 0.46, 0.02), (0.11 * s, 0.1, 0)], [0.062, 0.05], "Shroud")
        m.mat("Leather").box((0.11 * s, 0.055, 0.06), (0.13, 0.11, 0.32), 0.035)


@character("Monster_crawler", 8)
def _(m):
    # Bas sur pattes, six membres articulés, dos segmenté.
    m.part("torso", (0, 0.3, 0)).mat("DarkSkin")
    for z, r in ((-0.36, 0.1), (-0.2, 0.15), (0.0, 0.18), (0.2, 0.15)):
        m.blob((0, 0.34, z), (r * 1.15, r * 0.7, 0.14), 14, 8, 0.05)
    m.mat("Bone")
    for z, r in ((-0.36, 0.08), (-0.2, 0.12), (0.0, 0.145), (0.2, 0.12)):
        m.blob((0, 0.4, z), (r, 0.055, 0.1), 12, 6, 0.04)
    m.part("head", (0, 0.32, 0.3)).mat("DarkSkin").blob((0, 0.33, 0.4), (0.1, 0.08, 0.12), 12, 8, 0.05)
    m.mat("Bone")
    for s in (-1, 1):
        m.tube([(0.05 * s, 0.29, 0.48), (0.085 * s, 0.26, 0.56), (0.02 * s, 0.24, 0.62)], [0.016, 0.012, 0.004], 6)
    m.mat("EyePale")
    for s in (-1, 1):
        for i in range(3):
            m.blob(((0.03 + 0.022 * i) * s, 0.375 - 0.012 * i, 0.485 - 0.024 * i), (0.009, 0.009, 0.007), 6, 5)
    for s, k in SIDES:
        for i, (z, reach) in enumerate(((0.18, 0.22), (0.0, 0.0), (-0.2, -0.24))):
            hip = (0.13 * s, 0.33, z)
            m.part(f"leg{i}_{k}", hip).mat("DarkSkin")
            m.tube([hip, (0.32 * s, 0.52, z + reach * 0.5), (0.46 * s, 0.24, z + reach * 0.9), (0.5 * s, 0.02, z + reach)], [0.034, 0.026, 0.018, 0.006], 7)
            m.mat("Bone").blob((0.32 * s, 0.525, z + reach * 0.5), (0.03, 0.03, 0.03), 7, 5)


@character("Monster_howler", 10)
def _(m):
    # Très grand, décharné, une mâchoire qui descend jusqu'au sternum.
    m.part("torso", (0, 1.05, 0)).mat("GreySkin")
    m.tube([(0, 1.0, 0), (0, 1.2, -0.03), (0, 1.5, -0.06), (0, 1.72, -0.02), (0, 1.8, 0.03)], [0.11, 0.09, 0.15, 0.17, 0.08], 14)
    m.mat("Bone")
    for i in range(5):
        y = 1.36 + 0.07 * i
        for s in (-1, 1):
            m.tube([(0.02 * s, y - 0.02, 0.1), (0.12 * s, y, 0.07), (0.165 * s, y + 0.03, -0.05)], [0.01, 0.012, 0.008], 5)
    m.part("head", (0, 1.8, 0.03)).mat("GreySkin")
    m.tube([(0, 1.78, 0.02), (0, 1.9, 0.07)], [0.055, 0.05], 10).blob((0, 2.0, 0.09), (0.095, 0.11, 0.12), 14, 9, 0.04)
    m.mat("EyePale")
    for s in (-1, 1):
        m.blob((0.045 * s, 2.02, 0.19), (0.012, 0.009, 0.007), 8, 5)
    m.part("jaw", (0, 1.96, 0.04)).mat("GreySkin")
    m.tube([(0.07, 1.96, 0.05), (0.075, 1.83, 0.14), (0.0, 1.77, 0.18), (-0.075, 1.83, 0.14), (-0.07, 1.96, 0.05)], [0.022, 0.024, 0.026, 0.024, 0.022], 7)
    m.mat("Shroud").blob((0, 1.87, 0.1), (0.055, 0.085, 0.05), 10, 7)
    m.mat("Bone")
    for i in range(5):
        x = -0.04 + 0.02 * i
        m.cylinder((x, 1.795, 0.175 - abs(x) * 0.6), (x, 1.825, 0.17 - abs(x) * 0.6), 0.005, 0.001, 4)
    for s, k in SIDES:
        limb(m, f"arm_{k}", (0.17 * s, 1.68, -0.02), [(0.15 * s, 1.68, -0.02), (0.26 * s, 1.42, 0.0), (0.27 * s, 1.16, 0.03)], [0.055, 0.036, 0.034], "GreySkin")
        limb(m, f"hand_{k}", (0.27 * s, 1.15, 0.03), [(0.27 * s, 1.15, 0.03), (0.28 * s, 0.9, 0.08), (0.27 * s, 0.68, 0.12)], [0.034, 0.028, 0.026], "GreySkin")
        fingers(m, (0.27 * s, 0.66, 0.12), 4, 0.28, 0.011, 0.032)
        limb(m, f"leg_{k}", (0.08 * s, 1.02, 0), [(0.08 * s, 1.02, 0), (0.11 * s, 0.8, 0.05), (0.11 * s, 0.56, 0.06)], [0.075, 0.05, 0.04], "GreySkin")
        limb(m, f"shin_{k}", (0.11 * s, 0.55, 0.06), [(0.11 * s, 0.55, 0.06), (0.11 * s, 0.3, -0.01), (0.11 * s, 0.07, -0.01)], [0.04, 0.032, 0.03], "GreySkin")
        m.tube([(0.11 * s, 0.045, -0.05), (0.11 * s, 0.04, 0.08), (0.12 * s, 0.022, 0.2)], [0.03, 0.034, 0.016], 8, flat_by=0.7)


@character("Monster_shade", 12)
def _(m):
    # Un drap dressé, sans pieds : on ne voit que deux reflets.
    m.part("torso", (0, 0.9, 0)).mat("Shroud")
    n = 22
    rows = [(0.03, 0.44, 0.4), (0.3, 0.36, 0.32), (0.7, 0.26, 0.23), (1.1, 0.23, 0.19), (1.4, 0.25, 0.17), (1.52, 0.2, 0.15), (1.6, 0.1, 0.1)]
    v, f = [], []
    for r, (y, rx, rz) in enumerate(rows):
        for i in range(n):
            a = math.tau * i / n
            k = 1 + max(0, 0.2 - 0.045 * r) * math.sin(7 * a + 0.6 * r) + max(0, 0.06 - 0.02 * r) * math.sin(3 * a)
            v.append((rx * k * math.cos(a), y + (0.05 * math.sin(7 * a + 1) if r == 0 else 0), rz * k * math.sin(a) - 0.05 * max(0, 2 - r)))
    for r in range(len(rows) - 1):
        for i in range(n):
            j = (i + 1) % n
            f.append([r * n + i, (r + 1) * n + i, (r + 1) * n + j, r * n + j])
    f.append(list(range(n)))
    f.append([(len(rows) - 1) * n + i for i in range(n)][::-1])
    m.add(v, f)
    m.part("head", (0, 1.58, 0.0)).mat("Shroud").blob((0, 1.74, 0.02), (0.13, 0.17, 0.15), 14, 9, 0.05)
    m.tube([(0, 1.56, 0), (0, 1.68, 0.01)], [0.1, 0.1], 10)
    m.mat("DarkSkin").blob((0, 1.72, 0.1), (0.085, 0.11, 0.07), 12, 8)
    m.mat("EyePale")
    for s in (-1, 1):
        m.blob((0.034 * s, 1.75, 0.166), (0.01, 0.007, 0.005), 8, 5)
    for s, k in SIDES:
        limb(m, f"arm_{k}", (0.22 * s, 1.42, 0), [(0.2 * s, 1.42, 0), (0.31 * s, 1.18, 0.03), (0.3 * s, 0.95, 0.1)], [0.07, 0.065, 0.075], "Shroud")
        m.mat("DarkSkin")
        fingers(m, (0.3 * s, 0.9, 0.11), 4, 0.3, 0.01, 0.035, 0.07)


def main():
    with Sandbox() as sandbox:
        sandbox.new_project("characters")
        sandbox.materials(PALETTE)
        publish(sandbox, [make() for make in M.values()], "characters", "characters", 4, 3.0)


if __name__ == "__main__":
    main()
