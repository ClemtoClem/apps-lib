#!/usr/bin/env python3
"""Objets de valeur de MUTE, modélisés dans Sandbox par `pilot` : `Loot_<id>`, posés sur leur
base, aux dimensions déclarées dans src/core/items.cpp."""
import math

from palette import PALETTE
from studio import Model, Sandbox, publish

M = {}


def loot(name, seed=1):
    def wrap(build):
        def make():
            m = Model(f"Loot_{name}", seed)
            build(m)
            return m
        M[name] = make
        return build
    return wrap


@loot("vase")
def _(m):
    m.mat("Ceramic").lathe([(0.09, 0), (0.1, 0.02), (0.085, 0.045), (0.14, 0.16), (0.19, 0.34), (0.185, 0.45), (0.12, 0.58), (0.07, 0.65), (0.07, 0.72), (0.11, 0.79), (0.1, 0.8), (0.055, 0.7), (0, 0.68)], 26)
    m.mat("Gold").lathe([(0.112, 0.785), (0.118, 0.795), (0.108, 0.805)], 26).lathe([(0.193, 0.335), (0.196, 0.35), (0.193, 0.365)], 26)


@loot("statue", 3)
def _(m):
    m.mat("DarkWood").box((0, 0.05, 0), (0.44, 0.1, 0.44), 0.012)
    m.mat("Gold").lathe([(0.16, 0.1), (0.15, 0.13), (0.09, 0.15)], 20)
    # Danseuse : une jambe pliée, bras levés tenant un disque.
    m.tube([(0.02, 0.15, 0), (0.03, 0.32, 0.02), (0.0, 0.5, 0)], [0.026, 0.036, 0.052], 9)
    m.tube([(-0.12, 0.28, 0.1), (-0.13, 0.42, 0.12), (-0.02, 0.5, 0.01)], [0.018, 0.032, 0.05], 9)
    m.lathe([(0.055, 0.46), (0.078, 0.52), (0.05, 0.6), (0.075, 0.69), (0.03, 0.75), (0.026, 0.78)], 14)
    m.blob((0, 0.825, 0.01), (0.043, 0.058, 0.05), 12, 8).blob((0, 0.855, -0.03), (0.03, 0.03, 0.03), 8, 6)
    for s in (-1, 1):
        m.tube([(0.065 * s, 0.69, 0), (0.15 * s, 0.76, 0.02), (0.08 * s, 0.9, 0.02)], [0.022, 0.018, 0.014], 8)
    with m.at((0, 0.93, 0.02), rx=90):
        m.lathe([(0.0, -0.01), (0.068, -0.01), (0.072, 0.0), (0.068, 0.01), (0, 0.01)], 20)


@loot("clock")
def _(m):
    m.mat("DarkWood").box((0, 0.05, 0), (0.52, 0.1, 0.32), 0.02).box((0, 0.36, -0.01), (0.42, 0.54, 0.24), 0.02).box((0, 0.65, 0), (0.48, 0.05, 0.3), 0.015)
    m.tube([(-0.2, 0.67, 0), (0, 0.735, 0), (0.2, 0.67, 0)], [0.02, 0.045, 0.02], 8)
    m.mat("Brass")
    with m.at((0, 0.42, 0.1), rx=90):
        m.lathe([(0.16, 0), (0.175, 0.015), (0.16, 0.025), (0.15, 0.02)], 28)
    m.cylinder((0, 0.17, 0.08), (0, 0.17, 0.1), 0.04, n=16).cylinder((0, 0.28, 0.105), (0, 0.18, 0.105), 0.004, n=6)
    m.mat("Porcelain").cylinder((0, 0.42, 0.108), (0, 0.42, 0.127), 0.148, n=28)
    m.mat("Plastic")
    for i in range(12):
        a = i * math.tau / 12
        with m.at((0.125 * math.sin(a), 0.42 + 0.125 * math.cos(a), 0.129), rz=-math.degrees(a)):
            m.box((0, 0, 0), (0.008, 0.024, 0.003))
    with m.at((0, 0.42, 0.13), rz=-52):
        m.box((0, 0.035, 0), (0.012, 0.08, 0.003))
    with m.at((0, 0.42, 0.133), rz=70):
        m.box((0, 0.05, 0), (0.008, 0.115, 0.003))


@loot("radio")
def _(m):
    m.mat("DarkWood").box((0, 0.17, 0), (0.58, 0.32, 0.24), 0.045)
    m.mat("Linen").box((-0.12, 0.18, 0.121), (0.28, 0.23, 0.008), 0.004)
    m.mat("DarkWood")
    for k in range(5):
        m.box((-0.22 + 0.05 * k, 0.18, 0.128), (0.01, 0.23, 0.008))
    m.mat("LedAmber").box((0.16, 0.235, 0.121), (0.17, 0.055, 0.004))
    m.mat("Brass").box((0.16, 0.235, 0.12), (0.19, 0.075, 0.004))
    for x in (0.1, 0.22):
        m.cylinder((x, 0.11, 0.12), (x, 0.11, 0.15), 0.027, n=14, bevel=0.004)
    m.mat("Rubber")
    for x in (-0.23, 0.23):
        m.cylinder((x, 0, 0), (x, 0.012, 0), 0.02, n=8)
    m.mat("Steel").cylinder((0.25, 0.32, -0.08), (0.1, 0.395, -0.08), 0.004, n=6)


@loot("monitor")
def _(m):
    m.mat("PlasticLight").box((0, 0.33, 0.08), (0.58, 0.44, 0.14), 0.03)
    m.box((0, 0.33, -0.06), (0.44, 0.34, 0.18), 0.05).box((0, 0.05, 0), (0.34, 0.03, 0.28), 0.012).cylinder((0, 0.05, 0), (0, 0.14, 0), 0.07, n=14)
    m.mat("DarkGlass").box((0, 0.35, 0.149), (0.46, 0.33, 0.012), 0.005)
    m.mat("Screen")
    for k, w in enumerate((0.3, 0.22, 0.36, 0.14, 0.27)):
        m.box((-0.19 + w / 2, 0.46 - 0.045 * k, 0.157), (w, 0.012, 0.002))
    m.mat("ExitGreen").box((0.23, 0.15, 0.152), (0.02, 0.012, 0.004))


@loot("safe")
def _(m):
    m.mat("DarkSteel").box((0, 0.47, -0.01), (0.8, 0.84, 0.72), 0.025)
    for x in (-0.32, 0.32):
        for z in (-0.28, 0.26):
            m.cylinder((x, 0, z), (x, 0.06, z), 0.04, n=10)
    m.mat("PaintGreen").box((0, 0.47, 0.355), (0.68, 0.72, 0.03), 0.012)
    m.mat("Steel")
    with m.at((0.1, 0.52, 0.368), rx=90):
        m.lathe([(0.085, 0), (0.085, 0.015), (0.05, 0.02), (0.045, 0.05), (0, 0.052)], 24)
    for i in range(3):
        a = i * math.tau / 3
        m.cylinder((-0.17, 0.5, 0.39), (-0.17 + 0.1 * math.cos(a), 0.5 + 0.1 * math.sin(a), 0.4), 0.011, n=8)
    m.cylinder((-0.17, 0.5, 0.37), (-0.17, 0.5, 0.405), 0.03, n=12)
    for y in (0.24, 0.7):
        m.cylinder((0.36, y - 0.05, 0.36), (0.36, y + 0.05, 0.36), 0.02, n=10)
    m.mat("Brass").box((0, 0.75, 0.372), (0.2, 0.05, 0.006))


@loot("small_safe")
def _(m):
    m.mat("DarkSteel").box((0, 0.22, -0.01), (0.52, 0.44, 0.45), 0.02)
    m.mat("PaintGrey").box((0, 0.22, 0.222), (0.45, 0.37, 0.02), 0.008)
    m.mat("Plastic").box((0.1, 0.27, 0.234), (0.14, 0.18, 0.012), 0.004)
    m.mat("Steel")
    for i in range(3):
        for j in range(3):
            m.box((0.06 + 0.04 * i, 0.22 + 0.035 * j, 0.241), (0.028, 0.022, 0.006), 0.003)
    m.cylinder((-0.11, 0.22, 0.23), (-0.11, 0.22, 0.25), 0.045, n=16, bevel=0.004)
    m.mat("LedRed").box((0.1, 0.335, 0.242), (0.05, 0.012, 0.004))


@loot("crystal", 5)
def _(m):
    m.mat("DarkSteel").lathe([(0.19, 0), (0.19, 0.05), (0.15, 0.08), (0.14, 0.09)], 24)
    m.mat("Brass").lathe([(0.145, 0.085), (0.15, 0.1), (0.12, 0.11)], 24)
    m.mat("Cyan")
    for x, z, h, r, tilt in ((0, 0, 0.6, 0.075, 0), (0.07, 0.03, 0.4, 0.045, -16), (-0.07, 0.02, 0.44, 0.05, 14), (0.01, -0.07, 0.32, 0.04, 6)):
        with m.at((x, 0.09, z), rz=tilt, rx=6 * z * 20):
            m.lathe([(r * 0.8, 0), (r, h * 0.25), (r * 0.94, h * 0.76), (0, h)], 6)


@loot("painting")
def _(m):
    m.mat("Gold")
    for y in (0.035, 0.665):
        m.box((0, y, 0), (0.9, 0.07, 0.08), 0.018)
    for x in (-0.415, 0.415):
        m.box((x, 0.35, 0), (0.07, 0.6, 0.08), 0.018)
    m.mat("DarkWood").box((0, 0.35, -0.02), (0.78, 0.58, 0.02))
    # Portrait sombre : fond, buste, visage sans traits.
    m.mat("Leather").box((0, 0.35, -0.004), (0.76, 0.56, 0.012))
    m.mat("FabricRed")
    with m.at((0, 0, 0.006)):
        m.plate([(-0.26, 0.08), (0.26, 0.08), (0.2, 0.26), (0.06, 0.33), (-0.06, 0.33), (-0.2, 0.26)], 0.006)
    m.mat("Linen").blob((0, 0.41, 0.004), (0.068, 0.095, 0.01), 16, 7)
    m.mat("DarkWood").blob((0, 0.49, 0.003), (0.085, 0.05, 0.012), 12, 6)


@loot("server_drive")
def _(m):
    m.mat("DarkSteel").box((0, 0.14, -0.01), (0.46, 0.26, 0.56), 0.01)
    m.mat("Plastic")
    for k in range(4):
        m.box((-0.165 + 0.11 * k, 0.14, 0.275), (0.1, 0.22, 0.02), 0.004)
        m.mat("ExitGreen" if k != 2 else "LedRed").box((-0.165 + 0.11 * k, 0.225, 0.287), (0.02, 0.01, 0.004)).mat("Plastic")
    m.mat("Steel")
    for k in range(4):
        m.box((-0.165 + 0.11 * k, 0.08, 0.29), (0.07, 0.012, 0.016), 0.003)
    m.mat("PaintBlue").box((0, 0.275, -0.05), (0.3, 0.008, 0.3))


@loot("archive_tape")
def _(m):
    m.mat("Steel")
    for z in (-0.055, 0.055):
        with m.at((0, 0.18, z - 0.006), rx=90):
            m.lathe([(0.04, 0), (0.175, 0), (0.18, 0.006), (0.175, 0.012), (0.04, 0.012)], 26)
    m.mat("Leather")
    with m.at((0, 0.18, -0.05), rx=90):
        m.lathe([(0.145, 0), (0.145, 0.1)], 26)
    m.mat("PaintWhite")
    with m.at((0, 0.18, 0.062), rx=90):
        m.lathe([(0.05, 0), (0.05, 0.006), (0, 0.006)], 18)


@loot("jewels")
def _(m):
    m.mat("DarkWood").box((0, 0.055, 0), (0.32, 0.11, 0.24), 0.012)
    with m.at((0, 0.112, -0.115), rx=-68):
        m.box((0, 0.006, 0.115), (0.32, 0.025, 0.235), 0.01)
    m.mat("FabricRed").box((0, 0.11, 0), (0.27, 0.012, 0.19), 0.004)
    m.mat("Gold")
    ring = [(0.075 * math.cos(a), 0.125, 0.02 + 0.055 * math.sin(a)) for a in (i * math.tau / 16 for i in range(16))]
    for p in ring:
        m.blob(p, (0.009, 0.009, 0.009), 6, 4)
    with m.at((0.1, 0.13, -0.045), rx=70):
        m.lathe([(0.018, 0), (0.023, 0.005), (0.018, 0.01), (0.014, 0.005)], 14)
    m.mat("Cyan").lathe([(0, 0), (0.017, 0.013), (0.011, 0.022)], 8, (0, 0.122, 0.078)).lathe([(0, 0), (0.012, 0.01), (0.008, 0.016)], 8, (0.1, 0.145, -0.042))
    m.mat("Brass").box((0, 0.08, 0.122), (0.04, 0.03, 0.008), 0.003)


@loot("microscope")
def _(m):
    m.mat("DarkSteel").box((0, 0.02, 0.02), (0.2, 0.04, 0.34), 0.014)
    m.mat("PaintWhite").tube([(0, 0.04, -0.12), (0, 0.2, -0.15), (0, 0.33, -0.1), (0, 0.38, -0.02)], [0.034, 0.03, 0.028, 0.03], 10)
    m.mat("DarkSteel").box((0, 0.155, 0.04), (0.17, 0.014, 0.15), 0.004)
    m.mat("Steel")
    with m.at((0, 0.35, 0.0), rx=24):
        m.lathe([(0.012, -0.14), (0.018, -0.08), (0.03, -0.06), (0.03, 0.03), (0.022, 0.05), (0.022, 0.13), (0.028, 0.14), (0.0, 0.142)], 14)
    for x in (-0.05, 0.05):
        m.cylinder((x * 0.7, 0.12, -0.14), (x * 1.5, 0.12, -0.14), 0.026, n=14, bevel=0.004)
    m.mat("Glass").box((0, 0.165, 0.04), (0.075, 0.003, 0.028))
    m.mat("Lens").cylinder((0, 0.045, 0.04), (0, 0.06, 0.04), 0.024, n=12)


@loot("gold_bar")
def _(m):
    m.mat("Gold")
    for x, y, z, ry in ((-0.0, 0.0, -0.05, 0), (0.0, 0.0, 0.05, 0), (0.0, 0.085, 0.0, 4)):
        with m.at((x, y, z), ry=ry):
            lo, hi = (0.19, 0.045), (0.165, 0.03)
            v = [(sx * lo[0], 0, sz * lo[1]) for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))] + [(sx * hi[0], 0.083, sz * hi[1]) for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
            m.add(v, [[0, 1, 2, 3], [7, 6, 5, 4], [0, 4, 5, 1], [1, 5, 6, 2], [2, 6, 7, 3], [3, 7, 4, 0]])


@loot("specimen", 6)
def _(m):
    m.mat("DarkSteel").lathe([(0.15, 0), (0.155, 0.02), (0.155, 0.07), (0.13, 0.085)], 24).lathe([(0.13, 0.52), (0.155, 0.53), (0.155, 0.57), (0.05, 0.585), (0.04, 0.6)], 24)
    m.mat("Glass").lathe([(0.135, 0.08), (0.138, 0.3), (0.135, 0.525)], 24)
    m.mat("GreenLiquid").lathe([(0.125, 0.085), (0.125, 0.46)], 20)
    # Une forme végétale en suspension.
    m.mat("Bone").blob((0, 0.3, 0), (0.05, 0.075, 0.045), 12, 8, 0.12)
    for i in range(7):
        a = i * 0.9
        m.tube([(0.02 * math.cos(a), 0.26, 0.02 * math.sin(a)), (0.06 * math.cos(a + 0.4), 0.18, 0.06 * math.sin(a + 0.4)), (0.045 * math.cos(a + 1.1), 0.11, 0.045 * math.sin(a + 1.1))], [0.011, 0.007, 0.003], 5)
    m.mat("LedRed").box((0, 0.045, 0.156), (0.03, 0.012, 0.004))


@loot("rubber_duck")
def _(m):
    m.mat("PaintYellow")
    m.blob((0, 0.105, 0), (0.14, 0.105, 0.17), 16, 10, 0.02)
    m.blob((0, 0.22, 0.105), (0.085, 0.09, 0.085), 14, 9)
    with m.at((0, 0.19, -0.155), rx=-20):
        m.blob((0, 0, 0), (0.055, 0.06, 0.07), 10, 6)
    m.mat("PaintRed")
    m.blob((0, 0.208, 0.19), (0.055, 0.028, 0.045), 12, 6)
    m.mat("DarkGlass")
    for x in (-0.045, 0.045):
        m.blob((x, 0.27, 0.155), (0.016, 0.018, 0.012), 8, 5)
    m.mat("PaintYellow")
    for x in (-0.075, 0.075):
        m.box((x, 0.04, 0.02), (0.055, 0.025, 0.12), 0.006)


@loot("toolbox")
def _(m):
    m.mat("PaintRed").box((0, 0.11, 0), (0.58, 0.2, 0.26), 0.012)
    m.box((0, 0.235, 0), (0.58, 0.055, 0.28), 0.02)
    m.mat("Steel")
    for x in (-0.18, 0.18):
        m.box((x, 0.2, 0.142), (0.05, 0.07, 0.012), 0.004)
    m.mat("DarkSteel").tube([(-0.11, 0.26, 0), (-0.1, 0.305, 0), (0.1, 0.305, 0), (0.11, 0.26, 0)], 0.013, 8)
    m.mat("PaintYellow").box((0, 0.12, 0.131), (0.22, 0.04, 0.004))


@loot("wrench")
def _(m):
    # Clé à molette, couchée : manche, mâchoire fixe, mâchoire mobile.
    m.mat("Steel").box((-0.035, 0.022, 0), (0.22, 0.016, 0.03), 0.006)
    m.box((0.098, 0.023, 0.0), (0.06, 0.03, 0.06), 0.012)
    with m.at((0.128, 0.023, 0.026), ry=-18):
        m.box((0.008, 0, 0), (0.062, 0.028, 0.022), 0.006)
    m.mat("DarkSteel")
    with m.at((0.128, 0.023, -0.022), ry=-10):
        m.box((0.006, 0, 0), (0.05, 0.024, 0.02), 0.005)
    m.cylinder((0.098, 0.023, -0.008), (0.098, 0.023, 0.014), 0.0165, n=12)
    m.mat("PaintRed").box((-0.09, 0.022, 0), (0.12, 0.021, 0.035), 0.007)
    m.mat("DarkSteel").cylinder((-0.158, 0.014, 0), (-0.158, 0.03, 0), 0.013, n=12)


@loot("screwdriver")
def _(m):
    m.mat("PaintRed")
    with m.at((-0.138, 0.025, 0), rz=-90):
        m.lathe([(0.012, 0), (0.021, 0.008), (0.022, 0.05), (0.017, 0.075), (0.021, 0.098), (0.012, 0.108)], 12)
    m.mat("PaintYellow")
    with m.at((-0.14, 0.025, 0), rz=-90):
        m.lathe([(0.0125, -0.0005), (0.0128, 0.003), (0, 0.003)], 12)
    m.mat("Steel").cylinder((-0.032, 0.025, 0), (0.115, 0.025, 0), 0.0045, n=8).box((0.126, 0.025, 0), (0.026, 0.003, 0.011), 0.001)


@loot("fuse")
def _(m):
    # Fusible à couteaux : corps de porcelaine, deux capuchons, deux lames.
    m.mat("Porcelain").cylinder((-0.034, 0.03, 0), (0.034, 0.03, 0), 0.026, n=18)
    m.mat("Brass")
    for s in (-1, 1):
        m.cylinder((s * 0.03, 0.03, 0), (s * 0.05, 0.03, 0), 0.029, n=18, bevel=0.003).box((s * 0.06, 0.03, 0), (0.022, 0.034, 0.005), 0.001)
    m.mat("PaintBlue").cylinder((-0.012, 0.03, 0), (0.012, 0.03, 0), 0.0265, n=18)


@loot("wire")
def _(m):
    # Rouleau de fil : quelques spires décalées, liées par un collier, un bout dénudé.
    m.mat("PaintRed")
    for k in range(6):
        r, y = 0.085 + 0.008 * (k % 3), 0.012 + 0.0095 * k
        loop = [(r * math.cos(a * math.tau / 20 + k), y, r * math.sin(a * math.tau / 20 + k)) for a in range(21)]
        m.tube(loop, 0.0062, 6)
    m.mat("PaintBlue")
    for k in range(2):
        r, y = 0.078, 0.02 + 0.026 * k
        m.tube([(r * math.cos(a * math.tau / 20), y, r * math.sin(a * math.tau / 20)) for a in range(21)], 0.0062, 6)
    m.mat("Plastic").box((0.089, 0.036, 0), (0.038, 0.066, 0.014), 0.004).box((-0.089, 0.036, 0), (0.038, 0.066, 0.014), 0.004)
    m.mat("Brass").tube([(0.03, 0.066, 0.086), (0.0, 0.066, 0.07), (-0.02, 0.064, 0.05)], 0.0035, 5)


@loot("valve_key")
def _(m):
    # Clé de vanne : une barre, un carré femelle, une poignée en T.
    m.mat("PaintRed").cylinder((-0.16, 0.03, 0), (0.14, 0.03, 0), 0.013, n=10)
    m.cylinder((-0.17, 0.03, -0.095), (-0.17, 0.03, 0.095), 0.0125, n=10)
    m.mat("Rubber")
    for s in (-1, 1):
        m.cylinder((-0.17, 0.03, s * 0.045), (-0.17, 0.03, s * 0.098), 0.017, n=10, bevel=0.004)
    m.mat("DarkSteel").box((0.16, 0.03, 0), (0.055, 0.052, 0.052), 0.008)
    m.mat("Rubber").box((0.1885, 0.03, 0), (0.002, 0.026, 0.026))


@loot("multimeter")
def _(m):
    m.mat("PaintYellow").box((0, 0.024, 0), (0.115, 0.044, 0.19), 0.014)
    m.mat("Plastic").box((0, 0.045, 0.0), (0.094, 0.008, 0.17), 0.003)
    m.mat("Screen").box((0, 0.0498, -0.048), (0.076, 0.002, 0.044))
    m.mat("DarkSteel").cylinder((0, 0.048, 0.022), (0, 0.056, 0.022), 0.026, n=18)
    m.mat("PaintWhite").box((0, 0.0568, 0.01), (0.005, 0.002, 0.022))
    for x, mat in ((-0.025, "PaintRed"), (0.025, "Rubber")):
        m.mat(mat).cylinder((x, 0.047, 0.07), (x, 0.055, 0.07), 0.008, n=10)
        m.tube([(x, 0.056, 0.07), (x * 1.6, 0.058, 0.088), (x * 2.35, 0.03, 0.08), (x * 2.38, 0.012, 0.0), (x * 2.3, 0.012, -0.07)], 0.0035, 5)


@loot("plunger")
def _(m):
    m.mat("Pine").cylinder((-0.19, 0.045, 0), (0.09, 0.062, 0), 0.0125, n=10, bevel=0.004)
    m.mat("PaintRed")
    with m.at((0.08, 0.063, 0), rz=-90):
        m.lathe([(0.018, 0), (0.024, 0.012), (0.034, 0.03), (0.058, 0.06), (0.064, 0.09), (0.062, 0.118), (0.055, 0.116), (0.05, 0.085), (0, 0.05)], 22)


# ── Objets du quotidien, multimédia et livres ───────────────────────────────

@loot("cassette", 2)
def _(m):
    m.mat("Plastic").box((0, 0.018, 0), (0.2, 0.036, 0.13), 0.008)
    m.mat("Paper").box((0, 0.037, 0.012), (0.13, 0.002, 0.055))
    m.mat("DarkSteel")
    for x in (-0.045, 0.045):
        m.cylinder((x, 0.03, 0.004), (x, 0.042, 0.004), 0.022, n=14)
        m.cylinder((x, 0.04, 0.004), (x, 0.044, 0.004), 0.009, n=10)
    m.mat("PaintRed").box((0, 0.04, -0.048), (0.1, 0.002, 0.014))


@loot("dvd_bundle", 2)
def _(m):
    covers = ("PaintBlue", "PaintRed", "PaintGreen")
    for k, mat in enumerate(covers):
        with m.at((0.005 * (k - 1), 0.007 + 0.014 * k, 0.004 * (k - 1)), ry=(-4 + 4 * k)):
            m.mat("Plastic").box((0, 0, 0), (0.28, 0.012, 0.2), 0.002)
            m.mat(mat).box((0, 0.007, 0.002), (0.26, 0.002, 0.18))
            m.mat("Paper").box((-0.08, 0.0085, 0.002), (0.07, 0.001, 0.13))


@loot("storage_disk")
def _(m):
    m.mat("DarkSteel").box((0, 0.045, 0), (0.22, 0.09, 0.32), 0.01)
    m.mat("Plastic").box((0, 0.09, -0.02), (0.2, 0.006, 0.26), 0.003)
    m.mat("PaintGrey").box((0, 0.045, 0.162), (0.2, 0.06, 0.004))
    m.mat("DarkGlass").box((0, 0.055, 0.165), (0.11, 0.02, 0.003))
    m.mat("ExitGreen").box((0.075, 0.03, 0.165), (0.014, 0.008, 0.003))


@loot("tv_box")
def _(m):
    m.mat("Plastic").box((0, 0.055, 0), (0.32, 0.11, 0.24), 0.018)
    m.mat("DarkSteel").box((0, 0.005, 0), (0.3, 0.01, 0.22), 0.006)
    m.mat("PaintGrey")
    for k in range(5):
        m.box((-0.1 + 0.05 * k, 0.111, -0.03), (0.018, 0.002, 0.12), 0.001)
    m.mat("LedRed").box((0.12, 0.06, 0.122), (0.016, 0.01, 0.003))
    m.mat("Steel").box((-0.11, 0.06, 0.122), (0.035, 0.018, 0.004), 0.002)


@loot("dvd_player")
def _(m):
    m.mat("Plastic").box((0, 0.055, 0), (0.52, 0.11, 0.44), 0.015)
    m.mat("PaintGrey").box((0, 0.055, 0.222), (0.5, 0.095, 0.01), 0.004)
    m.mat("DarkGlass").box((0.02, 0.09, 0.229), (0.26, 0.02, 0.003))
    m.mat("Steel").box((0.2, 0.09, 0.229), (0.04, 0.022, 0.004), 0.002).box((0.2, 0.045, 0.229), (0.04, 0.012, 0.004), 0.002)
    m.mat("LedAmber").box((-0.2, 0.045, 0.229), (0.02, 0.01, 0.004))
    m.mat("Rubber")
    for x in (-0.2, 0.2):
        for z in (-0.16, 0.16):
            m.cylinder((x, 0, z), (x, 0.012, z), 0.022, n=10)


def book_model(m, damaged):
    cover = "Leather" if not damaged else "DarkWood"
    m.mat(cover).box((0, 0.006, 0), (0.26, 0.012, 0.36), 0.004)
    m.mat("Paper").box((0, 0.029, 0.006), (0.24, 0.04, 0.33), 0.002)
    m.mat(cover).box((0, 0.052, 0), (0.26, 0.012, 0.36), 0.004)
    m.mat("Gold" if not damaged else "Brass").box((0, 0.059, -0.13), (0.17, 0.002, 0.035), 0.0005)
    m.mat("Paper")
    for k in range(4):
        z = -0.1 + 0.065 * k
        m.box((0, 0.03, z), (0.242, 0.036, 0.002))
    if damaged:
        m.mat("Paper").box((0.07, 0.045, 0.13), (0.08, 0.008, 0.1), 0.002).box((0.11, 0.02, 0.16), (0.07, 0.004, 0.09), 0.001)
        m.mat("Rust").box((-0.1, 0.03, 0.14), (0.03, 0.02, 0.05), 0.004)


@loot("book_pristine")
def _(m):
    book_model(m, False)


@loot("book_damaged")
def _(m):
    book_model(m, True)


@loot("corded_phone")
def _(m):
    m.mat("Plastic").box((0, 0.025, 0), (0.24, 0.05, 0.22), 0.02)
    m.mat("DarkSteel").box((0, 0.055, 0.04), (0.17, 0.01, 0.07), 0.003)
    m.mat("Plastic")
    for i in range(12):
        x = -0.065 + 0.012 * i
        m.box((x, 0.054, -0.06), (0.008, 0.006, 0.05), 0.002)
    m.mat("DarkSteel")
    m.tube([(-0.08, 0.065, -0.05), (-0.1, 0.09, -0.03), (0.0, 0.105, 0.07), (0.1, 0.09, -0.03), (0.08, 0.065, -0.05)], 0.018, 8)
    m.mat("Plastic").box((0, 0.075, -0.07), (0.2, 0.03, 0.045), 0.012)
    m.mat("Rubber").tube([(-0.11, 0.02, -0.09), (-0.16, 0.015, -0.12), (-0.12, 0.012, -0.16), (-0.07, 0.018, -0.12), (-0.1, 0.03, -0.08)], 0.006, 6)


@loot("television")
def _(m):
    m.mat("Plastic").box((0, 0.02, 0), (0.46, 0.04, 0.2), 0.012)
    m.mat("DarkSteel").box((0, 0.09, -0.02), (0.16, 0.14, 0.07), 0.01)
    m.mat("Plastic").box((0, 0.42, 0.0), (1.1, 0.62, 0.07), 0.02)
    m.mat("DarkGlass").box((0, 0.43, 0.04), (0.99, 0.54, 0.006), 0.002)
    m.mat("PaintGrey").box((0, 0.115, 0.038), (0.22, 0.014, 0.004))
    m.mat("LedRed").box((0.49, 0.12, 0.038), (0.012, 0.008, 0.003))


@loot("tool_chest")
def _(m):
    m.mat("PaintRed").box((0, 0.13, 0), (0.68, 0.26, 0.4), 0.015)
    m.box((0, 0.32, 0), (0.68, 0.08, 0.4), 0.018)
    m.mat("DarkSteel")
    for x in (-0.3, 0.3):
        for z in (-0.16, 0.16):
            m.box((x, 0.03, z), (0.06, 0.06, 0.06), 0.008)
    m.mat("Steel")
    for x in (-0.2, 0.2):
        m.box((x, 0.27, 0.205), (0.07, 0.07, 0.018), 0.004)
    m.mat("DarkSteel").tube([(-0.1, 0.36, 0), (-0.09, 0.42, 0), (0.09, 0.42, 0), (0.1, 0.36, 0)], 0.014, 8)
    m.mat("PaintYellow").box((0, 0.13, 0.204), (0.26, 0.05, 0.004))


@loot("paper")
def _(m):
    m.mat("Paper").box((0, 0.004, 0), (0.22, 0.008, 0.3), 0.001)
    with m.at((0.04, 0.011, 0.03), rx=8, rz=-12):
        m.box((0, 0, 0), (0.22, 0.003, 0.3))


def main():
    with Sandbox() as sandbox:
        sandbox.new_project("loot")
        sandbox.materials(PALETTE)
        publish(sandbox, [make() for make in M.values()], "loot", "loot", 8, 1.6)


if __name__ == "__main__":
    main()
