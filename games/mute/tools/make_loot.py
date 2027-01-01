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
    m.mat("DarkSteel").box((0, 0.266, 0), (0.6, 0.012, 0.32), 0.004)
    for x in (-0.3, 0.3):
        for z in (-0.16, 0.16):
            m.box((x, 0.03, z), (0.06, 0.06, 0.06), 0.008)
    m.mat("PaintYellow").box((0, 0.13, 0.204), (0.26, 0.05, 0.004))
    # Couvercle animé : pivote sur la charnière arrière (partie `lid`).
    m.part("lid", pivot=(0, 0.28, -0.2))
    m.mat("PaintRed").box((0, 0.32, 0), (0.68, 0.08, 0.4), 0.018)
    m.mat("Steel")
    for x in (-0.2, 0.2):
        m.box((x, 0.27, 0.205), (0.07, 0.07, 0.018), 0.004)
    m.mat("DarkSteel").tube([(-0.1, 0.36, 0), (-0.09, 0.42, 0), (0.09, 0.42, 0), (0.1, 0.36, 0)], 0.014, 8)
    m.part("")


@loot("paper")
def _(m):
    m.mat("Paper").box((0, 0.004, 0), (0.22, 0.008, 0.3), 0.001)
    with m.at((0.04, 0.011, 0.03), rx=8, rz=-12):
        m.box((0, 0, 0), (0.22, 0.003, 0.3))


# ── Objets anciens et pièces de collection ──────────────────────────────────

@loot("antique_key", 4)
def _(m):
    # Grande clef ancienne en laiton : anneau ouvragé, tige et panneton.
    m.mat("BrassAged")
    ring = [(0.036 * math.cos(a), 0.017, 0.03 * math.sin(a)) for a in (i * math.tau / 24 for i in range(25))]
    m.tube(ring, 0.0075, 7)
    for a in (0.7, 2.4, 4.1, 5.6):
        x, z = 0.04 * math.cos(a), 0.034 * math.sin(a)
        m.blob((x, 0.017, z), (0.013, 0.009, 0.013), 9, 6)
    with m.at((0, 0.017, 0), rz=90):
        m.lathe([(0.0, -0.02), (0.008, -0.02), (0.0105, -0.014), (0.008, -0.008), (0.007, 0.0), (0.0105, 0.006), (0.008, 0.012), (0.0065, 0.09), (0.006, 0.145), (0.008, 0.15), (0.008, 0.158)], 12)
    for x, r in ((-0.058, 0.013), (-0.005, 0.015), (0.085, 0.011)):
        m.cylinder((x, 0.017, 0), (x + 0.009, 0.017, 0), r, n=12, bevel=0.003)
    # Panneton : deux dents en drapeau.
    m.mat("BrassAged").box((0.108, 0.017, -0.032), (0.03, 0.008, 0.064), 0.002)
    m.box((0.118, 0.017, -0.058), (0.016, 0.008, 0.03), 0.002)
    m.box((0.096, 0.017, -0.046), (0.012, 0.008, 0.02), 0.002)
    with m.at((0, 0.017, 0), rz=90):
        m.mat("BrassAged").lathe([(0.0, 0.146), (0.0105, 0.149), (0.0105, 0.156), (0.0, 0.16)], 12)


@loot("trophy", 7)
def _(m):
    # Trophée sportif : socle de noyer, plaque gravée, coupe dorée à deux anses.
    m.mat("Walnut").box((0, 0.028, 0), (0.21, 0.056, 0.18), 0.012)
    m.box((0, 0.075, 0), (0.16, 0.038, 0.14), 0.008)
    m.mat("BrassAged").box((0, 0.05, 0.092), (0.11, 0.022, 0.005), 0.002)
    m.mat("Gold").lathe([(0.045, 0.094), (0.052, 0.102), (0.03, 0.12), (0.018, 0.14), (0.016, 0.175), (0.03, 0.185), (0.021, 0.197), (0.02, 0.205)], 18)
    m.lathe([(0.021, 0.205), (0.058, 0.225), (0.088, 0.262), (0.096, 0.31), (0.091, 0.352), (0.098, 0.365), (0.1, 0.372), (0.092, 0.372), (0.088, 0.35), (0.082, 0.3), (0.058, 0.24), (0.0, 0.215)], 26)
    for sx in (-1, 1):
        # Anses en volute.
        pts = [(sx * 0.09, 0.335, 0), (sx * 0.135, 0.335, 0.01), (sx * 0.155, 0.29, 0.015), (sx * 0.14, 0.245, 0.01), (sx * 0.098, 0.235, 0)]
        m.tube(pts, [0.008, 0.008, 0.0075, 0.007, 0.007], 8)
    m.mat("BrassAged").lathe([(0.098, 0.363), (0.102, 0.367), (0.098, 0.374)], 24)


@loot("lantern", 8)
def _(m):
    # Lanterne tempête : réservoir bombé, verre bombé, armature, anse et flamme.
    m.mat("IronWorn").lathe([(0.092, 0), (0.1, 0.012), (0.098, 0.03), (0.085, 0.06), (0.078, 0.075), (0.07, 0.082)], 22)
    m.mat("BrassAged").lathe([(0.078, 0.082), (0.086, 0.092), (0.084, 0.104), (0.074, 0.106)], 22)
    m.lathe([(0.018, 0.108), (0.026, 0.12), (0.022, 0.14), (0.03, 0.148)], 12)
    m.mat("Glass").lathe([(0.07, 0.108), (0.076, 0.15), (0.074, 0.21), (0.062, 0.252), (0.042, 0.275)], 22)
    m.mat("IronWorn")
    for i in range(4):
        a = i * math.tau / 4 + math.pi / 4
        dx, dz = math.cos(a), math.sin(a)
        pts = [(dx * 0.08, 0.1, dz * 0.08), (dx * 0.083, 0.18, dz * 0.083), (dx * 0.072, 0.24, dz * 0.072), (dx * 0.05, 0.275, dz * 0.05)]
        m.tube(pts, 0.0065, 6)
    m.mat("BrassAged").lathe([(0.046, 0.272), (0.076, 0.286), (0.08, 0.302), (0.05, 0.316), (0.036, 0.33), (0.032, 0.35), (0.025, 0.355)], 20)
    m.mat("IronWorn")
    for i in range(6):
        a = i * math.tau / 6
        m.cylinder((math.cos(a) * 0.06, 0.303, math.sin(a) * 0.06), (math.cos(a) * 0.06, 0.323, math.sin(a) * 0.06), 0.008, n=6)
    m.mat("BrassAged").lathe([(0.028, 0.352), (0.033, 0.36), (0.026, 0.368), (0.022, 0.375)], 14)
    # Anse relevée.
    m.mat("IronWorn").tube([(-0.055, 0.33, 0), (-0.075, 0.395, 0), (-0.045, 0.44, 0), (0, 0.452, 0), (0.045, 0.44, 0), (0.075, 0.395, 0), (0.055, 0.33, 0)], 0.0075, 8)
    # Molette et flamme.
    m.mat("BrassAged").cylinder((0.098, 0.085, 0), (0.12, 0.085, 0), 0.012, n=10)
    m.mat("Steel").cylinder((0.072, 0.11, 0), (0.072, 0.125, 0), 0.006, n=8)
    m.mat("CandleFlame").blob((0, 0.185, 0), (0.022, 0.055, 0.022), 10, 7)
    m.mat("CandleFlame").blob((0.004, 0.16, 0.002), (0.012, 0.03, 0.012), 8, 5)
    m.mat("Wax").cylinder((0, 0.14, 0), (0, 0.154, 0), 0.012, n=8)


@loot("wine_bottle", 9)
def _(m):
    # Bouteille de vin en verre vert : corps, épaule, goulot, étiquette et capsule.
    m.mat("BottleGreen")
    m.lathe([(0.044, 0), (0.046, 0.012), (0.0465, 0.17), (0.045, 0.195), (0.036, 0.225), (0.018, 0.255), (0.015, 0.285), (0.015, 0.315), (0.019, 0.322), (0.019, 0.332), (0.013, 0.337), (0.0, 0.337)], 26)
    m.mat("DarkGlass").lathe([(0.041, 0.012), (0.0415, 0.17), (0.039, 0.2), (0.027, 0.235), (0.014, 0.258), (0.0, 0.26)], 22)
    m.mat("PaperAged").lathe([(0.047, 0.063), (0.0474, 0.072), (0.0474, 0.142), (0.047, 0.151)], 26)
    m.mat("VelvetRed").lathe([(0.0476, 0.11), (0.0477, 0.113), (0.0477, 0.123), (0.0476, 0.126)], 26)
    m.mat("BrassAged").box((0, 0.128, 0.0478), (0.034, 0.026, 0.003), 0.001)
    m.mat("FabricRed").lathe([(0.0165, 0.296), (0.0198, 0.302), (0.02, 0.325), (0.0198, 0.333), (0.013, 0.338), (0, 0.34)], 20)
    m.mat("BrassAged").lathe([(0.0185, 0.323), (0.0205, 0.326), (0.0205, 0.33), (0.0185, 0.333)], 20)


@loot("fossil", 10)
def _(m):
    # Ammonite fossile dans sa gangue calcaire : dalle brute, spirale et côtes.
    m.mat("CastleStone").box((0, 0.03, 0), (0.3, 0.06, 0.26), 0.018)
    m.mat("Rust").blob((-0.115, 0.036, 0.09), (0.045, 0.02, 0.038), 8, 5, 0.3)
    m.blob((0.11, 0.042, -0.085), (0.04, 0.012, 0.035), 8, 5, 0.25)
    m.mat("Alabaster")
    # Spirale logarithmique en relief.
    pts = []
    for i in range(34):
        t = i / 33 * math.tau * 3.15
        r = 0.012 + 0.008 * t
        pts.append((0.01 + r * math.cos(t), 0.061 + 0.006 * (i / 33), -0.005 + r * 0.86 * math.sin(t)))
    m.tube(pts, [0.006 + 0.012 * (i / 33) for i in range(34)], 7)
    # Côtes radiales sur la chambre externe.
    for i in range(20):
        t = i / 20 * math.tau * 2.2
        r = 0.035 + 0.01 * t
        r0, r1 = r - 0.012, r + 0.018
        m.tube([(0.01 + r0 * math.cos(t), 0.063, -0.005 + r0 * 0.86 * math.sin(t)), (0.01 + r1 * math.cos(t), 0.067, -0.005 + r1 * 0.86 * math.sin(t))], [0.006, 0.003], 5)
    m.mat("PaperAged").box((0.04, 0.063, 0.102), (0.1, 0.003, 0.036), 0.001)


@loot("teapot", 11)
def _(m):
    # Théière en argent : corps pansu, bec recourbé, anse en oreille, couvercle et bouton.
    m.mat("Chrome")
    m.lathe([(0.072, 0), (0.086, 0.008), (0.108, 0.035), (0.128, 0.082), (0.132, 0.118), (0.122, 0.158), (0.098, 0.19), (0.066, 0.208), (0.054, 0.215)], 26)
    m.mat("BrassAged").lathe([(0.073, 0.002), (0.088, 0.009), (0.086, 0.016)], 26)
    m.lathe([(0.055, 0.215), (0.06, 0.222), (0.056, 0.229)], 24)
    m.mat("Chrome").lathe([(0.052, 0.229), (0.047, 0.242), (0.028, 0.252), (0.014, 0.258), (0.011, 0.27), (0.019, 0.278), (0.016, 0.288), (0.0, 0.295)], 22)
    # Bec verseur.
    m.mat("Chrome").tube([(0.112, 0.078, 0), (0.162, 0.095, 0), (0.188, 0.145, 0), (0.194, 0.205, 0), (0.185, 0.222, 0)], [0.032, 0.027, 0.021, 0.015, 0.012], 10)
    # Anse.
    m.tube([(-0.118, 0.172, 0), (-0.17, 0.188, 0), (-0.196, 0.14, 0), (-0.184, 0.088, 0), (-0.132, 0.076, 0)], [0.012, 0.013, 0.013, 0.013, 0.012], 9)
    m.mat("BrassAged").lathe([(0.054, 0.212), (0.062, 0.218), (0.058, 0.224)], 22)
    # Base ciselée de la théière.
    m.mat("BrassAged").lathe([(0.135, 0.0), (0.14, 0.006), (0.136, 0.012), (0.07, 0.012)], 26)



# ── Vingt nouvelles pièces de collection ─────────────────────────────────────

@loot("marble_bust", 12)
def _(m):
    # Buste de marbre sur socle de marbre noir.
    m.mat("BlackMarble").box((0, 0.04, 0), (0.3, 0.08, 0.28), 0.014)
    m.lathe([(0.1, 0.08), (0.08, 0.12), (0.055, 0.16), (0.07, 0.2)], 16)
    m.mat("Marble")
    m.blob((0, 0.31, 0), (0.17, 0.12, 0.1), 16, 9, 0.04)
    m.blob((0, 0.4, 0.01), (0.09, 0.06, 0.075), 12, 7)
    m.cylinder((0, 0.42, 0), (0, 0.48, 0.005), 0.045, n=14)
    m.blob((0, 0.55, 0.02), (0.078, 0.095, 0.08), 16, 10, 0.03)
    m.blob((0, 0.615, 0.0), (0.085, 0.06, 0.085), 12, 7, 0.05)
    m.blob((0, 0.545, 0.09), (0.018, 0.03, 0.022), 8, 5)
    for s in (-1, 1):
        m.blob((0.078 * s, 0.55, 0.02), (0.018, 0.03, 0.022), 7, 5)


@loot("vintage_camera", 13)
def _(m):
    # Appareil photo argentique : boîtier, objectif, viseur, flash et sangle.
    m.mat("Leather").box((0, 0.105, 0), (0.27, 0.16, 0.11), 0.02)
    m.mat("Chrome").box((0, 0.195, 0), (0.275, 0.035, 0.115), 0.012)
    m.mat("Chrome")
    with m.at((0.015, 0.11, 0.055), rx=90):
        m.lathe([(0.062, 0), (0.066, 0.03), (0.058, 0.052), (0.045, 0.056)], 22)
    m.mat("DarkGlass").cylinder((0.015, 0.11, 0.105), (0.015, 0.11, 0.114), 0.046, n=20)
    m.mat("DarkGlass")
    with m.at((0.015, 0.11, 0.108), rx=90):
        m.lathe([(0.028, 0), (0.032, 0.012), (0.028, 0.02)], 16)
    m.mat("DarkSteel").box((-0.09, 0.225, 0.0), (0.055, 0.035, 0.05), 0.008)
    m.mat("Chrome").cylinder((-0.115, 0.185, 0), (-0.115, 0.218, 0), 0.018, n=10)
    m.cylinder((-0.115, 0.24, 0), (-0.115, 0.25, 0), 0.03, n=12)
    m.mat("LedAmber").cylinder((-0.115, 0.25, 0), (-0.115, 0.256, 0), 0.02, n=10)
    m.mat("Leather").tube([(-0.13, 0.15, 0), (-0.17, 0.08, 0.03), (-0.11, 0.01, 0.02), (0.1, 0.01, 0.02), (0.17, 0.08, 0.03), (0.13, 0.15, 0)], 0.009, 6)
    m.mat("Chrome").box((0.07, 0.22, 0.03), (0.035, 0.022, 0.03), 0.004)


@loot("oil_lamp", 14)
def _(m):
    # Lampe à huile en laiton et verre soufflé.
    m.mat("BrassAged").lathe([(0.09, 0), (0.095, 0.012), (0.07, 0.035), (0.045, 0.055), (0.06, 0.08), (0.075, 0.1), (0.045, 0.12)], 20)
    m.lathe([(0.05, 0.12), (0.06, 0.14), (0.058, 0.155)], 18)
    m.mat("Glass").lathe([(0.05, 0.155), (0.072, 0.2), (0.068, 0.28), (0.038, 0.36), (0.03, 0.39), (0.034, 0.41)], 20)
    m.mat("CandleFlame").blob((0, 0.215, 0), (0.022, 0.05, 0.022), 10, 6)
    m.mat("BrassAged").tube([(-0.07, 0.12, 0), (-0.105, 0.17, 0), (-0.09, 0.25, 0), (-0.03, 0.27, 0)], 0.009, 6)
    m.cylinder((0.07, 0.105, 0), (0.1, 0.105, 0), 0.018, n=10)
    m.cylinder((0.1, 0.105, 0), (0.115, 0.105, 0), 0.024, n=12)


@loot("pocket_watch", 15)
def _(m):
    # Montre à gousset en laiton posée à plat, chaîne en festons.
    m.mat("BrassAged").cylinder((0, 0.015, 0), (0, 0.036, 0), 0.058, n=24, bevel=0.006)
    m.mat("Porcelain").cylinder((0, 0.036, 0), (0, 0.041, 0), 0.05, n=24)
    m.mat("DarkSteel")
    for i in range(12):
        a = i * math.tau / 12
        with m.at((0.041 * math.sin(a), 0.043, 0.041 * math.cos(a)), ry=-math.degrees(a)):
            m.box((0, 0, 0), (0.005, 0.002, 0.011))
    with m.at((0, 0.044, 0), ry=-40):
        m.box((0, 0.002, 0.015), (0.004, 0.003, 0.026))
    with m.at((0, 0.045, 0), ry=65):
        m.box((0, 0.002, 0.022), (0.0035, 0.003, 0.04))
    m.mat("BrassAged").cylinder((0, 0.015, 0.06), (0, 0.025, 0.078), 0.013, n=10)
    m.tube([(0, 0.022, 0.095), (0.055, 0.01, 0.11), (0.11, 0.012, 0.07), (0.135, 0.012, 0.02), (0.1, 0.008, -0.02)], 0.006, 6)
    m.tube([(0, 0.022, 0.095), (-0.06, 0.01, 0.11), (-0.105, 0.012, 0.06), (-0.12, 0.01, 0.01)], 0.005, 6)


@loot("silver_candelabra", 16)
def _(m):
    # Candélabre d'argent à trois branches, bougies et flammes.
    m.mat("Chrome").lathe([(0.13, 0), (0.14, 0.015), (0.1, 0.04), (0.055, 0.06), (0.035, 0.1), (0.03, 0.26), (0.05, 0.3), (0.035, 0.36), (0.028, 0.46), (0.04, 0.5), (0.025, 0.53)], 20)
    m.lathe([(0.035, 0.5), (0.07, 0.515), (0.065, 0.535), (0.025, 0.545)], 18)
    for sx, y, z in ((0, 0.56, 0), (-1, 0.48, 0), (1, 0.48, 0)):
        if sx != 0:
            m.mat("Chrome").tube([(0, 0.42, 0), (0.16 * sx, 0.4, 0), (0.25 * sx, 0.42, 0), (0.25 * sx, 0.47, 0)], [0.022, 0.018, 0.016, 0.02], 8)
            m.lathe([(0.025, 0.47), (0.06, 0.485), (0.055, 0.505), (0.022, 0.515)], 16, (0.25 * sx, 0, 0))
        m.mat("Wax").cylinder((0.25 * sx, y - 0.06, 0), (0.25 * sx, y + 0.08, 0), 0.019, n=9, bevel=0.004)
        m.mat("CandleFlame").blob((0.25 * sx, y + 0.115, 0), (0.018, 0.038, 0.018), 8, 5)


@loot("ship_model", 17)
def _(m):
    # Maquette de navire : coque vernie, pont, trois mâts et voiles.
    m.mat("OldOak").box((0, 0.035, 0), (0.56, 0.07, 0.19), 0.015)
    m.mat("Walnut").box((0, 0.11, 0.06), (0.42, 0.07, 0.09), 0.04)
    m.box((0, 0.15, 0.02), (0.38, 0.03, 0.2), 0.025)
    m.mat("BrassAged").box((0, 0.08, 0.16), (0.5, 0.018, 0.025), 0.006)
    for z, h, r in ((-0.08, 0.4, 0.007), (0.0, 0.46, 0.008), (0.08, 0.36, 0.007)):
        m.mat("Pine").cylinder((0, 0.14, z), (0, 0.14 + h, z), r, n=8)
        for k, yy in enumerate((0.26, 0.37)):
            if yy > 0.14 + h - 0.05:
                continue
            m.mat("Linen")
            with m.at((0, yy + 0.03, z + 0.035), ry=90):
                m.box((0, 0, 0), (0.055, 0.11 - 0.02 * k, 0.135 - 0.02 * k), 0.008)
    m.mat("DarkSteel")
    for z in (-0.08, 0.0, 0.08):
        m.tube([(0, 0.58, z if z != 0 else 0.0), (0, 0.14, 0.11)], 0.0025, 4)
    m.tube([(0, 0.56, -0.08), (0, 0.58, 0.0), (0, 0.5, 0.08)], 0.003, 4)


@loot("vinyl_record", 18)
def _(m):
    # Pochette de disque et vinyle noir qui dépasse.
    m.mat("PaperAged").box((0.0, 0.012, 0.0), (0.3, 0.024, 0.3), 0.003)
    m.mat("TapestryBlue").box((0, 0.025, 0), (0.24, 0.003, 0.24), 0.001)
    m.mat("PaintRed").plate([(0, 0.08), (0.07, 0.0), (0, -0.08), (-0.07, 0.0)], 0.004)
    with m.at((0, 0.03, 0.03)):
        m.plate([(0, 0.08), (0.07, 0.0), (0, -0.08), (-0.07, 0.0)], 0.004)
    m.mat("DarkGlass").cylinder((0.06, 0.022, 0.04), (0.06, 0.032, 0.04), 0.155, n=30)
    m.mat("PaintRed").cylinder((0.06, 0.032, 0.04), (0.06, 0.034, 0.04), 0.05, n=20)
    m.mat("PaperAged").cylinder((0.06, 0.034, 0.04), (0.06, 0.035, 0.04), 0.02, n=12)


@loot("game_cartridge", 19)
def _(m):
    # Cartouche de jeu grise, étiquette et connecteur.
    m.mat("PlasticLight").box((0, 0.075, 0), (0.16, 0.14, 0.04), 0.008)
    m.box((0, 0.13, -0.015), (0.165, 0.025, 0.025), 0.004)
    m.mat("PaperAged").box((0, 0.085, 0.021), (0.11, 0.07, 0.004), 0.002)
    m.mat("PaintRed").box((0, 0.1, 0.024), (0.08, 0.02, 0.002))
    m.mat("PaintBlue").box((0, 0.07, 0.024), (0.05, 0.015, 0.002))
    m.mat("Gold")
    for k in range(8):
        m.box((-0.056 + 0.016 * k, 0.012, 0.012), (0.009, 0.024, 0.004), 0.001)


@loot("vhs_tape", 20)
def _(m):
    # Cassette VHS noire, vitre et étiquette.
    m.mat("Plastic").box((0, 0.11, 0), (0.2, 0.22, 0.05), 0.008)
    m.mat("PaperAged").box((0, 0.16, 0.026), (0.15, 0.07, 0.003), 0.001)
    m.mat("PaintRed").box((0, 0.188, 0.028), (0.11, 0.012, 0.002))
    m.mat("DarkGlass").box((0, 0.085, 0.027), (0.12, 0.06, 0.004), 0.002)
    m.mat("DarkSteel")
    for x in (-0.035, 0.035):
        m.cylinder((x, 0.085, 0.03), (x, 0.085, 0.034), 0.02, n=14)
        m.mat("PaperAged").cylinder((x, 0.085, 0.034), (x, 0.085, 0.035), 0.009, n=10).mat("DarkSteel")
    m.mat("PlasticLight").box((0, 0.03, 0.012), (0.15, 0.035, 0.025), 0.004)


@loot("typewriter", 21)
def _(m):
    # Machine à écrire : châssis, clavier rond, rouleau et feuille.
    m.mat("PaintGrey").box((0, 0.055, 0.02), (0.44, 0.11, 0.34), 0.03)
    with m.at((0, 0.13, 0.06), rx=-18):
        m.mat("DarkSteel").box((0, 0, 0), (0.42, 0.035, 0.26), 0.012)
        m.mat("Plastic")
        for row in range(4):
            for col in range(9 - row % 2):
                m.blob((-0.16 + 0.04 * col + 0.02 * (row % 2), 0.022, -0.085 + 0.045 * row), (0.017, 0.012, 0.017), 8, 4)
            m.mat("DarkSteel")
    m.mat("Rubber").cylinder((-0.21, 0.2, -0.12), (0.21, 0.2, -0.12), 0.038, n=16)
    m.mat("Chrome").cylinder((-0.22, 0.2, -0.12), (0.22, 0.2, -0.12), 0.015, n=12)
    m.mat("PaperAged")
    with m.at((0, 0.22, -0.135), rx=-12):
        m.box((0, 0.1, 0), (0.28, 0.2, 0.004), 0.001)
        m.mat("DarkSteel")
        for k in range(4):
            m.box((0, 0.05 + 0.035 * k, 0.003), (0.2 - 0.02 * k, 0.005, 0.001))


@loot("sewing_machine", 22)
def _(m):
    # Machine à coudre ancienne sur socle de bois, volant et tissu.
    m.mat("Walnut").box((0, 0.035, 0), (0.5, 0.07, 0.26), 0.015)
    m.mat("DarkSteel").box((0.02, 0.09, 0.0), (0.44, 0.04, 0.2), 0.012)
    m.mat("Plastic").tube([(-0.13, 0.11, 0), (-0.17, 0.23, 0), (-0.02, 0.3, 0), (0.14, 0.29, 0), (0.17, 0.18, 0)], [0.035, 0.045, 0.05, 0.045, 0.03], 10)
    m.lathe([(0.025, 0.18), (0.04, 0.2), (0.03, 0.25)], 12, (0.17, 0, 0))
    m.mat("Chrome").cylinder((0.17, 0.18, 0), (0.17, 0.3, 0), 0.008, n=8)
    m.mat("Chrome")
    with m.at((-0.23, 0.25, 0), rx=90):
        m.lathe([(0.085, 0), (0.09, 0.012), (0.07, 0.015), (0.02, 0.016), (0.0, 0.02)], 20)
    m.mat("BrassAged").tube([(-0.23, 0.25, 0.01), (-0.22, 0.25, 0.06), (-0.2, 0.25, 0.07)], 0.012, 6)
    m.mat("Golden" if False else "Brass").cylinder((0.13, 0.25, 0.05), (0.13, 0.125, 0.05), 0.005, n=6)
    m.mat("Linen").box((0.06, 0.105, 0.08), (0.24, 0.012, 0.18), 0.006)
    m.mat("PaintRed").box((0.06, 0.112, 0.1), (0.14, 0.006, 0.05), 0.002)


@loot("porcelain_doll", 23)
def _(m):
    # Poupée de porcelaine en robe rouge, socle discret.
    m.mat("Walnut").cylinder((0, 0, 0), (0, 0.025, 0), 0.11, n=20)
    m.mat("VelvetRed").lathe([(0.095, 0.11), (0.12, 0.13), (0.115, 0.2), (0.075, 0.28), (0.05, 0.34), (0.055, 0.37)], 20)
    m.mat("Linen").lathe([(0.12, 0.13), (0.125, 0.14), (0.118, 0.155)], 20)
    m.box((0, 0.26, 0.07), (0.09, 0.12, 0.02), 0.008)
    m.mat("DollPorcelain").tube([(0, 0.37, 0), (0, 0.41, 0)], [0.026, 0.024], 10)
    m.blob((0, 0.445, 0.005), (0.062, 0.068, 0.058), 16, 10, 0.015)
    m.mat("Walnut").blob((0, 0.49, -0.01), (0.068, 0.045, 0.065), 14, 8, 0.03)
    for s in (-1, 1):
        m.mat("Walnut").blob((0.052 * s, 0.44, -0.02), (0.035, 0.065, 0.045), 10, 6)
        m.mat("DarkGlass").blob((0.025 * s, 0.45, 0.058), (0.012, 0.016, 0.009), 8, 5)
        m.mat("DollPorcelain").tube([(0.07 * s, 0.34, 0), (0.1 * s, 0.26, 0.03), (0.095 * s, 0.2, 0.04)], [0.022, 0.018, 0.016], 8)
        m.blob((0.095 * s, 0.19, 0.04), (0.02, 0.025, 0.018), 8, 5)
        m.mat("DollPorcelain").cylinder((0.04 * s, 0.12, 0.01), (0.04 * s, 0.03, 0.01), 0.018, n=8)
        m.mat("Walnut").box((0.04 * s, 0.022, 0.035), (0.055, 0.04, 0.09), 0.012)
    m.mat("PaintRed").blob((0, 0.42, 0.06), (0.011, 0.005, 0.004), 6, 4)


@loot("alchemist_flask", 24)
def _(m):
    # Fiole d'alchimiste sur support de fer, liquide vert et bulles.
    m.mat("IronWorn").lathe([(0.11, 0), (0.115, 0.015), (0.095, 0.03), (0.04, 0.035)], 18)
    for i in range(3):
        a = i * math.tau / 3 + 0.4
        m.tube([(0.085 * math.cos(a), 0.03, 0.085 * math.sin(a)), (0.1 * math.cos(a), 0.14, 0.1 * math.sin(a)), (0.06 * math.cos(a), 0.2, 0.06 * math.sin(a))], 0.009, 5)
    m.mat("Glass").lathe([(0.045, 0.12), (0.09, 0.15), (0.098, 0.21), (0.075, 0.27), (0.035, 0.31), (0.025, 0.34)], 20)
    m.mat("GreenLiquid").lathe([(0.041, 0.125), (0.082, 0.155), (0.086, 0.2), (0.06, 0.235)], 18)
    m.mat("Wax").cylinder((0, 0.34, 0), (0, 0.365, 0), 0.026, n=12)
    m.mat("Cyan")
    for x, y, z, r in ((0.03, 0.18, 0.03, 0.012), (-0.035, 0.22, 0.01, 0.009), (0.01, 0.25, -0.03, 0.008)):
        m.blob((x, y, z), (r, r, r), 7, 5)


@loot("brass_compass", 25)
def _(m):
    # Boussole de laiton : cadran, aiguille aimantée, verre et anneau.
    m.mat("BrassAged").cylinder((0, 0.004, 0), (0, 0.03, 0), 0.058, n=24, bevel=0.006)
    m.mat("PaperAged").cylinder((0, 0.03, 0), (0, 0.032, 0), 0.049, n=24)
    m.mat("DarkSteel")
    for i in range(8):
        a = i * math.tau / 8
        with m.at((0.041 * math.sin(a), 0.034, 0.041 * math.cos(a)), ry=-math.degrees(a)):
            m.box((0, 0, 0), (0.005, 0.002, 0.012 if i % 2 == 0 else 0.007))
    m.mat("PaintRed")
    with m.at((0, 0.036, 0), ry=35):
        m.plate([(0, 0.038), (0.011, 0), (0, -0.01), (-0.011, 0)], 0.003)
    m.mat("PaintBlue")
    with m.at((0, 0.036, 0), ry=35):
        m.plate([(0, 0.01), (0.011, 0), (0, -0.036), (-0.011, 0)], 0.003)
    m.mat("BrassAged").cylinder((0, 0.034, 0), (0, 0.045, 0), 0.008, n=10)
    m.mat("ClearGlass").cylinder((0, 0.048, 0), (0, 0.059, 0), 0.052, n=24)
    m.cylinder((0, 0.035, -0.064), (0, 0.05, -0.085), 0.014, n=10)
    m.tube([(0, 0.05, -0.085), (0, 0.04, -0.105), (0.025, 0.02, -0.1), (0.04, 0.005, -0.075)], 0.007, 6)


@loot("war_medal", 26)
def _(m):
    # Médaille militaire : ruban rouge et or, étoile de bronze, barette.
    m.mat("BrassAged").box((0, 0.16, 0), (0.11, 0.02, 0.012), 0.003)
    m.mat("VelvetRed").box((-0.035, 0.105, 0), (0.042, 0.1, 0.008), 0.003)
    m.mat("TapestryGold").box((0.03, 0.105, 0), (0.042, 0.1, 0.008), 0.003)
    m.mat("BrassAged").cylinder((0, 0.045, 0), (0, 0.06, 0), 0.05, n=20)
    for i in range(5):
        a = i * math.tau / 5
        ca, sa = math.cos(a), math.sin(a)
        with m.at((0.045 * sa, 0.05, 0.0)):
            pass
    m.mat("BrassAged")
    with m.at((0, 0.05, 0.004)):
        m.plate([(0, 0.052), (0.016, 0.016), (0.05, 0.016), (0.021, -0.008), (0.032, -0.044), (0, -0.022), (-0.032, -0.044), (-0.021, -0.008), (-0.05, 0.016), (-0.016, 0.016)], 0.012)
    m.mat("BrassAged").cylinder((0, 0.05, 0.004), (0, 0.05, 0.018), 0.016, n=12)


@loot("ceramic_mask", 27)
def _(m):
    # Masque cérémoniel de céramique claire, yeux évidés et motifs peints.
    m.mat("Ceramic").blob((0, 0.185, 0.02), (0.095, 0.17, 0.055), 18, 11, 0.02)
    m.mat("DarkGlass")
    for s in (-1, 1):
        m.blob((0.045 * s, 0.22, 0.062), (0.025, 0.018, 0.012), 9, 6)
    m.blob((0, 0.14, 0.066), (0.018, 0.022, 0.016), 8, 5)
    m.mat("Ceramic").blob((0, 0.185, 0.075), (0.016, 0.032, 0.025), 9, 6, 0.02)
    m.mat("PaintRed")
    with m.at((0.045, 0.215, 0.072)):
        m.box((0, 0, 0), (0.06, 0.012, 0.008), 0.004)
    m.box((0, 0.105, 0.06), (0.045, 0.016, 0.01), 0.004)
    m.mat("TapestryGold")
    for s in (-1, 1):
        for k in range(3):
            m.tube([(0.085 * s, 0.31, 0.0), (0.11 * s + 0.02 * k * s, 0.355, 0.01), (0.13 * s, 0.36 - 0.02 * k, 0.0)], 0.008, 5)
    m.mat("PaintBlue").box((0, 0.29, 0.058), (0.09, 0.014, 0.008), 0.004)


@loot("film_reel", 28)
def _(m):
    # Bobine de film métallique debout, perforations et pellicule.
    m.mat("DarkSteel")
    for z in (-0.022, 0.022):
        for r, w in ((0.155, 0.008), (0.05, 0.01)):
            pts = [(r * math.cos(a), 0.16 + r * math.sin(a), z) for a in (i * math.tau / 28 for i in range(29))]
            m.tube(pts, w, 5)
        for k in range(4):
            a = k * math.tau / 4 + 0.4
            m.tube([(0.02 * math.cos(a), 0.16 + 0.02 * math.sin(a), z), (0.1 * math.cos(a), 0.16 + 0.1 * math.sin(a), z)], 0.012, 5)
    m.mat("Steel").cylinder((0, 0.16, -0.022), (0, 0.16, 0.022), 0.032, n=16)
    m.mat("Walnut").cylinder((0, 0.16, 0.022), (0, 0.16, 0.03), 0.018, n=12)
    m.mat("DarkGlass")
    with m.at((0, 0.16, 0)):
        m.lathe([(0.06, -0.018), (0.142, -0.018), (0.142, 0.018), (0.06, 0.018)], 28)
    m.mat("Leather").tube([(0.09, 0.16, -0.015), (0.17, 0.12, -0.08), (0.22, 0.02, -0.12), (0.16, 0.005, -0.19)], 0.008, 6, flat_by=0.45)


@loot("silver_cutlery", 29)
def _(m):
    # Ménagère d'argent dans un écrin de velours.
    m.mat("Walnut").box((0, 0.035, 0), (0.4, 0.07, 0.26), 0.015)
    m.mat("VelvetRed").box((0, 0.074, 0), (0.34, 0.018, 0.2), 0.008)
    m.mat("VelvetGreen").box((0, 0.088, 0.07), (0.32, 0.008, 0.06), 0.004).box((0, 0.088, -0.01), (0.32, 0.008, 0.06), 0.004).box((0, 0.088, -0.085), (0.32, 0.008, 0.06), 0.004)
    m.mat("Chrome")
    for z in (-0.065, 0.015, 0.095):
        m.box((-0.03, 0.094, z), (0.18, 0.012, 0.018), 0.004)
        if z > 0:
            m.blob((0.095, 0.096, z), (0.038, 0.01, 0.024), 10, 5)
        elif z == -0.065:
            m.box((0.09, 0.094, z), (0.08, 0.01, 0.024), 0.003)
        else:
            for dz in (-0.012, 0.0, 0.012):
                m.box((0.13, 0.094, z + dz), (0.07, 0.01, 0.008), 0.002)
    m.mat("BrassAged").box((0, 0.077, 0.125), (0.05, 0.02, 0.012), 0.004)


@loot("chess_set", 30)
def _(m):
    # Échiquier et pièces de bois sculptées.
    m.mat("OldOak").box((0, 0.035, 0), (0.43, 0.07, 0.43), 0.015)
    m.mat("Walnut").box((0, 0.076, 0), (0.4, 0.012, 0.4), 0.004)
    for ix in range(8):
        for iz in range(8):
            if (ix + iz) % 2 == 0:
                m.mat("OldOak").box((-0.175 + 0.05 * ix, 0.084, -0.175 + 0.05 * iz), (0.049, 0.004, 0.049))
            else:
                m.mat("Walnut").box((-0.175 + 0.05 * ix, 0.084, -0.175 + 0.05 * iz), (0.049, 0.004, 0.049))
    for ix in range(8):
        for iz in (0, 1, 6, 7):
            x, z = -0.175 + 0.05 * ix, -0.175 + 0.05 * iz
            piece = "OldOak" if iz < 2 else "Walnut"
            h = 0.07 if iz in (0, 7) else 0.05
            if ix in (0, 7):
                h += 0.025
            if ix in (2, 5) and iz in (0, 7):
                h -= 0.01
            m.mat(piece).cylinder((x, 0.086, z), (x, 0.086 + h * 0.45, z), 0.016, n=10)
            m.lathe([(0.016, 0.086 + h * 0.45), (0.008, 0.086 + h * 0.68), (0.019, 0.086 + h * 0.86), (0.014, 0.086 + h), (0.0, 0.086 + h + 0.006)], 10, (x, 0, z))


@loot("spyglass", 31)
def _(m):
    # Longue-vue de laiton et cuir, posée sur deux supports.
    m.mat("Walnut").box((-0.12, 0.018, 0), (0.06, 0.036, 0.1), 0.008).box((0.12, 0.018, 0), (0.06, 0.036, 0.1), 0.008)
    m.mat("BrassAged")
    with m.at((-0.18, 0.09, 0), rz=-90):
        m.lathe([(0.04, 0), (0.042, 0.1), (0.041, 0.102)], 18)
        m.mat("Leather").lathe([(0.043, 0.1), (0.044, 0.26), (0.043, 0.27)], 18)
        m.mat("BrassAged").lathe([(0.043, 0.27), (0.036, 0.3), (0.035, 0.42)], 18)
        m.lathe([(0.028, 0.42), (0.026, 0.46), (0.028, 0.47)], 16)
    m.mat("DarkGlass").cylinder((0.265, 0.09, 0), (0.27, 0.09, 0), 0.027, n=16)
    m.mat("ClearGlass").cylinder((-0.19, 0.09, 0), (-0.195, 0.09, 0), 0.036, n=16)
    m.mat("BrassAged").tube([(-0.02, 0.04, 0.04), (0.06, 0.07, 0.06), (0.14, 0.09, 0.04)], 0.006, 5)



def main():
    with Sandbox() as sandbox:
        sandbox.new_project("loot")
        sandbox.materials(PALETTE)
        publish(sandbox, [make() for make in M.values()], "loot", "loot", 8, 1.6)


if __name__ == "__main__":
    main()
