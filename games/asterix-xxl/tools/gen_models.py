#!/usr/bin/env python3
"""Génère les modèles Wavefront .obj/.mtl d'Astérix & Obélix XXL (remake 3D).

Les modèles sont volontairement low-poly (style cartoon), avec des normales
plates et des matériaux colorés : ils sont conçus pour le rendu PBR de
`sdl3::Renderer3D` (ombres, lumières, bloom). Aucune texture n'est nécessaire.

    python3 games/asterix-xxl/tools/gen_models.py

Conventions : +Y vers le haut, les personnages regardent vers +X, les pieds
sont à y = 0, le centre du modèle est en x = z = 0. Les unités sont des mètres.
"""

from __future__ import annotations

import math
import os
import random
from dataclasses import dataclass

Vec3 = tuple[float, float, float]


# ---------------------------------------------------------------------------
# Matériaux (couleur sRGB, métal, rugosité, émission, opacité)
# ---------------------------------------------------------------------------

@dataclass(frozen=True)
class Material:
    color: int
    metal: float = 0.0
    rough: float = 0.55
    emissive: int = 0
    opacity: float = 1.0
    emissive_strength: float = 0.0


MATERIALS: dict[str, Material] = {
    "skin":        Material(0xE7B27C, 0.0, 0.62),
    "skin_dark":   Material(0xC98F5C, 0.0, 0.66),
    "blond":       Material(0xF0C64A, 0.0, 0.55),
    "red":         Material(0xB63226, 0.0, 0.58),
    "red_dark":    Material(0x8A241C, 0.0, 0.62),
    "blue":        Material(0x2F5E96, 0.0, 0.55),
    "blue_dark":   Material(0x21446D, 0.0, 0.58),
    "white":       Material(0xEDE8DA, 0.0, 0.60),
    "cream":       Material(0xE3D5B4, 0.0, 0.62),
    "tunic":       Material(0xD9D2BE, 0.0, 0.62),
    "brown":       Material(0x6E4A2C, 0.0, 0.65),
    "brown_dark":  Material(0x4B311D, 0.0, 0.68),
    "leather":     Material(0x8B5A2E, 0.0, 0.60),
    "silver":      Material(0xB9C1C8, 0.85, 0.28),
    "silver_dark": Material(0x8E979F, 0.80, 0.34),
    "gold":        Material(0xE0B44A, 0.90, 0.24),
    "green":       Material(0x4F8A3D, 0.0, 0.62),
    "green_dark":  Material(0x35642A, 0.0, 0.66),
    "green_light": Material(0x6FA84F, 0.0, 0.60),
    "stone":       Material(0x8C9196, 0.05, 0.72),
    "stone_dark":  Material(0x6A7075, 0.05, 0.75),
    "black":       Material(0x232323, 0.0, 0.55),
    "pink":        Material(0xD97A7A, 0.0, 0.55),
    "wood":        Material(0x7A5230, 0.0, 0.66),
    "wood_dark":   Material(0x573A20, 0.0, 0.68),
    "thatch":      Material(0xC9A44C, 0.0, 0.72),
    "canvas":      Material(0xD8C9A6, 0.0, 0.70),
    "orange":      Material(0xD97B26, 0.0, 0.55),
    "flame":       Material(0xFF9A2E, 0.0, 0.40, 0xFFB347, 1.0, 0.6),
    "potion":      Material(0x46C46A, 0.0, 0.30, 0x58FF88, 0.92, 1.0),
    "bone":        Material(0xE8E0CC, 0.0, 0.55),
    "water":       Material(0x3E7FA8, 0.1, 0.20, 0x1E5E86, 0.75, 0.4),
    "sandstone":   Material(0xC6A26A, 0.0, 0.70),
    "terracotta":  Material(0xB45A3C, 0.0, 0.65),
    "marble":      Material(0xE6DFD0, 0.0, 0.40),
    "toga":        Material(0xF2EBDD, 0.0, 0.62),
    "laurel":      Material(0xC9A43A, 0.7, 0.35),
    "snow":        Material(0xE9F1F7, 0.0, 0.55),
}


# ---------------------------------------------------------------------------
# Construction de maillage
# ---------------------------------------------------------------------------

def add(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def sub(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def mul(a: Vec3, k: float) -> Vec3:
    return (a[0] * k, a[1] * k, a[2] * k)


def dot(a: Vec3, b: Vec3) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a: Vec3, b: Vec3) -> Vec3:
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a: Vec3) -> Vec3:
    n = math.sqrt(dot(a, a))
    return (0.0, 1.0, 0.0) if n < 1e-9 else (a[0] / n, a[1] / n, a[2] / n)


def rotate(p: Vec3, rot: Vec3) -> Vec3:
    x, y, z = p
    rx, ry, rz = rot
    if rx:
        c, s = math.cos(rx), math.sin(rx)
        y, z = y * c - z * s, y * s + z * c
    if ry:
        c, s = math.cos(ry), math.sin(ry)
        x, z = x * c + z * s, -x * s + z * c
    if rz:
        c, s = math.cos(rz), math.sin(rz)
        x, y = x * c - y * s, x * s + y * c
    return (x, y, z)


@dataclass
class Face:
    points: list[Vec3]
    material: str
    group: str


class Mesh:
    def __init__(self) -> None:
        self.faces: list[Face] = []

    def convex_face(self, points: list[Vec3], inside: Vec3, material: str, group: str) -> None:
        n = norm(cross(sub(points[1], points[0]), sub(points[2], points[0])))
        center = mul((sum(p[0] for p in points), sum(p[1] for p in points), sum(p[2] for p in points)), 1.0 / len(points))
        if dot(n, sub(center, inside)) < 0.0:
            points = list(reversed(points))
        self.faces.append(Face(points, material, group))

    # ── Primitives ──────────────────────────────────────────────────────
    def box(self, center: Vec3, size: Vec3, material: str, group: str = "corps", rot: Vec3 = (0.0, 0.0, 0.0),
            taper: float = 1.0) -> None:
        hx, hy, hz = size[0] * 0.5, size[1] * 0.5, size[2] * 0.5
        tx, tz = hx * taper, hz * taper
        local = [
            (-hx, -hy, -hz), (hx, -hy, -hz), (hx, -hy, hz), (-hx, -hy, hz),
            (-tx, hy, -tz), (tx, hy, -tz), (tx, hy, tz), (-tx, hy, tz),
        ]
        pts = [add(center, rotate(p, rot)) for p in local]
        b, t = pts[:4], pts[4:]
        self.convex_face([b[0], b[1], b[2], b[3]], center, material, group)  # dessous
        self.convex_face([t[0], t[1], t[2], t[3]], center, material, group)  # dessus
        for i in range(4):
            j = (i + 1) % 4
            self.convex_face([b[i], b[j], t[j], t[i]], center, material, group)

    def sphere(self, center: Vec3, radius: Vec3, material: str, group: str = "corps", segments: int = 14,
               rings: int = 8, rot: Vec3 = (0.0, 0.0, 0.0)) -> None:
        def point(theta: float, phi: float) -> Vec3:
            p = (radius[0] * math.sin(theta) * math.cos(phi), radius[1] * math.cos(theta),
                 radius[2] * math.sin(theta) * math.sin(phi))
            return add(center, rotate(p, rot))

        for r in range(rings):
            t0 = math.pi * r / rings
            t1 = math.pi * (r + 1) / rings
            for s in range(segments):
                p0 = 2.0 * math.pi * s / segments
                p1 = 2.0 * math.pi * (s + 1) / segments
                if r == 0:
                    self.convex_face([point(t0, p0), point(t1, p0), point(t1, p1)], center, material, group)
                elif r == rings - 1:
                    self.convex_face([point(t0, p0), point(t0, p1), point(t1, p0)], center, material, group)
                else:
                    self.convex_face([point(t0, p0), point(t0, p1), point(t1, p1), point(t1, p0)], center, material, group)

    def cylinder(self, center: Vec3, radius_bottom: float, radius_top: float, height: float, material: str,
                 group: str = "corps", segments: int = 12, rot: Vec3 = (0.0, 0.0, 0.0)) -> None:
        hy = height * 0.5
        bottom, top = [], []
        for i in range(segments):
            a = 2.0 * math.pi * i / segments
            bottom.append(add(center, rotate((radius_bottom * math.cos(a), -hy, radius_bottom * math.sin(a)), rot)))
            top.append(add(center, rotate((radius_top * math.cos(a), hy, radius_top * math.sin(a)), rot)))
        for i in range(segments):
            j = (i + 1) % segments
            self.convex_face([bottom[i], bottom[j], top[j], top[i]], center, material, group)
        if radius_bottom > 1e-6:
            self.convex_face(bottom, center, material, group)
        if radius_top > 1e-6:
            self.convex_face(top, center, material, group)

    def cone(self, center: Vec3, radius: float, height: float, material: str, group: str = "corps",
             segments: int = 12, rot: Vec3 = (0.0, 0.0, 0.0)) -> None:
        self.cylinder(center, radius, 0.0, height, material, group, segments, rot)

    def prism(self, center: Vec3, width: float, height: float, depth: float, material: str, group: str = "corps") -> None:
        """Prisme triangulaire (fronton de temple) : triangle en X/Y, profondeur Z."""
        w, d = width * 0.5, depth * 0.5
        front = [(-w, 0.0, d), (w, 0.0, d), (0.0, height, d)]
        back = [(-w, 0.0, -d), (w, 0.0, -d), (0.0, height, -d)]
        inside = add(center, (0.0, height * 0.28, 0.0))
        self.convex_face([add(center, p) for p in front], inside, material, group)
        self.convex_face([add(center, p) for p in reversed(back)], inside, material, group)
        self.convex_face([add(center, p) for p in [(-w, 0.0, d), (w, 0.0, d), (w, 0.0, -d), (-w, 0.0, -d)]], inside, material, group)
        self.convex_face([add(center, p) for p in [(-w, 0.0, d), (0.0, height, d), (0.0, height, -d), (-w, 0.0, -d)]], inside, material, group)
        self.convex_face([add(center, p) for p in [(w, 0.0, d), (0.0, height, d), (0.0, height, -d), (w, 0.0, -d)]], inside, material, group)

    def limb(self, a: Vec3, b: Vec3, radius: float, material: str, group: str = "corps", segments: int = 10) -> None:
        """Cylindre entre deux points (membres, branches, perches)."""
        d = sub(b, a)
        length = math.sqrt(dot(d, d))
        if length < 1e-6:
            return
        mid = mul(add(a, b), 0.5)
        # Orientation : Y local vers d.
        y = norm(d)
        ref = (0.0, 0.0, 1.0) if abs(y[1]) < 0.95 else (1.0, 0.0, 0.0)
        x = norm(cross(y, ref))
        z = cross(x, y)
        bottom, top = [], []
        for i in range(segments):
            ang = 2.0 * math.pi * i / segments
            off = add(mul(x, radius * math.cos(ang)), mul(z, radius * math.sin(ang)))
            bottom.append(add(a, off))
            top.append(add(b, off))
        for i in range(segments):
            j = (i + 1) % segments
            self.convex_face([bottom[i], bottom[j], top[j], top[i]], mid, material, group)
        self.convex_face(bottom, mid, material, group)
        self.convex_face(top, mid, material, group)


# ---------------------------------------------------------------------------
# Personnages
# ---------------------------------------------------------------------------

def build_asterix() -> Mesh:
    m = Mesh()
    # Sandales et jambes
    for z in (-0.115, 0.115):
        m.box((0.035, 0.045, z), (0.30, 0.09, 0.17), "leather", "pieds")
        m.box((0.0, 0.38, z), (0.17, 0.62, 0.16), "blue", "jambes")
        m.box((0.0, 0.10, z), (0.18, 0.10, 0.17), "blue_dark", "jambes")
    # Tunique et ceinture
    m.box((0.0, 0.88, 0.0), (0.42, 0.52, 0.48), "tunic", "torse", taper=0.92)
    m.box((0.0, 0.68, 0.0), (0.46, 0.09, 0.52), "red", "ceinture")
    m.box((0.23, 0.68, 0.0), (0.05, 0.13, 0.09), "gold", "ceinture")  # boucle
    # Bras (manches, avant-bras, poings)
    for z in (-0.29, 0.29):
        m.box((0.0, 1.02, z), (0.19, 0.22, 0.17), "tunic", "bras")
        m.box((0.02, 0.84, z), (0.14, 0.26, 0.14), "skin", "bras")
        m.sphere((0.02, 0.69, z), (0.095, 0.10, 0.095), "skin", "mains")
    # Cou, tête
    m.cylinder((0.0, 1.16, 0.0), 0.075, 0.075, 0.10, "skin", "cou", 10)
    m.sphere((0.0, 1.34, 0.0), (0.17, 0.195, 0.17), "skin", "tete", 16, 10)
    m.sphere((0.165, 1.31, 0.0), (0.065, 0.055, 0.06), "skin", "tete", 10, 6)  # nez
    # Yeux
    for z in (-0.07, 0.07):
        m.sphere((0.145, 1.385, z), (0.040, 0.045, 0.034), "white", "tete", 8, 5)
        m.sphere((0.174, 1.385, z), (0.020, 0.022, 0.017), "black", "tete", 6, 4)
    # Moustache blonde
    for z in (-0.055, 0.055):
        m.sphere((0.175, 1.255, z), (0.060, 0.028, 0.075), "blond", "moustache", 10, 6, rot=(0.0, 0.0, 0.35 * (1 if z > 0 else -1)))
    # Cheveux et favoris
    m.sphere((-0.055, 1.335, 0.0), (0.155, 0.175, 0.175), "blond", "cheveux", 12, 7)
    for z in (-0.16, 0.16):
        m.sphere((0.0, 1.25, z), (0.045, 0.10, 0.035), "blond", "cheveux", 8, 5)
    # Casque et ailes
    m.sphere((0.0, 1.49, 0.0), (0.185, 0.135, 0.185), "silver", "casque", 16, 8)
    m.cylinder((0.0, 1.455, 0.0), 0.205, 0.205, 0.045, "silver_dark", "casque", 18)
    m.sphere((0.0, 1.60, 0.0), (0.045, 0.05, 0.045), "silver", "casque", 8, 5)
    for z in (-1.0, 1.0):
        m.box((0.0, 1.55, 0.22 * z), (0.13, 0.085, 0.20), "white", "ailes",
              rot=(0.55 * z, 0.0, 0.0), taper=0.55)
        m.box((-0.06, 1.58, 0.29 * z), (0.07, 0.055, 0.16), "white", "ailes",
              rot=(0.9 * z, 0.0, 0.0), taper=0.45)
    return m


def build_obelix() -> Mesh:
    m = Mesh()
    # Bottes
    for z in (-0.20, 0.20):
        m.box((0.05, 0.09, z), (0.40, 0.18, 0.24), "brown_dark", "pieds")
        m.box((0.02, 0.19, z), (0.24, 0.10, 0.22), "leather", "pieds")
    # Pantalon rayé bleu/blanc
    for i, mat in enumerate(("blue", "white", "blue", "white", "blue", "white", "blue")):
        y = 0.30 + i * 0.105
        z = -0.20 if i % 2 == 0 else 0.20
        m.box((0.0, y, z), (0.30, 0.105, 0.28), mat, "jambes")
    m.box((0.0, 0.92, 0.0), (0.72, 0.18, 0.46), "blue", "ceinture")
    # Ventre et torse nus
    m.sphere((0.0, 1.14, 0.0), (0.40, 0.38, 0.47), "skin", "torse", 16, 10)
    m.sphere((0.03, 1.44, 0.0), (0.38, 0.33, 0.45), "skin", "torse", 16, 10)
    m.box((0.0, 1.62, 0.0), (0.54, 0.24, 0.50), "skin", "torse", taper=0.86)
    # Bras énormes
    for z in (-0.50, 0.50):
        m.limb((0.0, 1.55, 0.38 * z), (0.02, 1.16, 0.50 * z), 0.135, "skin", "bras")
        m.limb((0.02, 1.16, 0.50 * z), (0.05, 0.84, 0.50 * z), 0.125, "skin", "bras")
        m.sphere((0.05, 0.76, 0.50 * z), (0.145, 0.15, 0.145), "skin", "mains", 12, 7)
    # Tête
    m.cylinder((0.0, 1.72, 0.0), 0.11, 0.11, 0.12, "skin", "cou", 10)
    m.sphere((0.02, 1.93, 0.0), (0.21, 0.23, 0.21), "skin", "tete", 16, 10)
    m.sphere((0.21, 1.90, 0.0), (0.09, 0.075, 0.08), "skin", "tete", 10, 6)
    for z in (-0.085, 0.085):
        m.sphere((0.17, 1.985, z), (0.038, 0.044, 0.032), "white", "tete", 8, 5)
        m.sphere((0.202, 1.985, z), (0.018, 0.020, 0.016), "black", "tete", 6, 4)
    # Moustache et cheveux roux
    for z in (-0.065, 0.065):
        m.sphere((0.225, 1.84, z), (0.075, 0.033, 0.09), "red", "moustache", 10, 6, rot=(0.0, 0.0, 0.35 * (1 if z > 0 else -1)))
    m.sphere((-0.075, 1.93, 0.0), (0.18, 0.20, 0.20), "red", "cheveux", 12, 7)
    m.box((-0.16, 1.98, 0.0), (0.16, 0.12, 0.34), "red_dark", "cheveux", taper=0.7)
    # Tresses
    for z in (-0.19, 0.19):
        m.limb((0.0, 1.82, z), (0.0, 1.42, z * 1.25), 0.055, "red", "cheveux")
        m.sphere((0.0, 1.36, z * 1.28), (0.075, 0.085, 0.075), "red", "cheveux", 10, 6)
        m.box((0.0, 1.46, z * 1.20), (0.12, 0.05, 0.12), "red_dark", "cheveux")
    # Petit casque rond (facultatif, iconique) et ailes
    m.sphere((-0.01, 2.08, 0.0), (0.17, 0.115, 0.17), "silver", "casque", 14, 7)
    m.cylinder((-0.01, 2.04, 0.0), 0.185, 0.185, 0.04, "silver_dark", "casque", 16)
    for z in (-1.0, 1.0):
        m.box((-0.04, 2.13, 0.20 * z), (0.12, 0.08, 0.19), "white", "ailes",
              rot=(0.55 * z, 0.0, 0.0), taper=0.55)
    return m


def build_idefix() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.26, 0.0), (0.25, 0.13, 0.14), "white", "corps", 12, 7)
    m.sphere((0.24, 0.32, 0.0), (0.12, 0.12, 0.12), "white", "tete", 12, 7)
    m.sphere((0.34, 0.29, 0.0), (0.06, 0.05, 0.055), "white", "tete", 8, 5)
    m.sphere((0.40, 0.30, 0.0), (0.028, 0.025, 0.03), "black", "tete", 6, 4)
    for z in (-0.065, 0.065):
        m.sphere((0.29, 0.36, z), (0.02, 0.025, 0.02), "black", "tete", 6, 4)
        m.box((0.20, 0.45, 0.09 * (1 if z > 0 else -1)), (0.07, 0.16, 0.05), "black", "oreilles",
              rot=(0.35 * (1 if z > 0 else -1), 0.0, 0.0), taper=0.3)
    for x in (-0.14, 0.14):
        for z in (-0.08, 0.08):
            m.limb((x, 0.16, z), (x + 0.02, 0.02, z), 0.028, "white", "pattes", 8)
    m.limb((-0.25, 0.30, 0.0), (-0.36, 0.45, 0.0), 0.025, "white", "queue", 8)
    return m


def build_romain(centurion: bool = False) -> Mesh:
    m = Mesh()
    # Jambes et sandales
    for z in (-0.12, 0.12):
        m.box((0.0, 0.04, z), (0.26, 0.08, 0.15), "brown_dark", "pieds")
        m.limb((0.0, 0.10, z), (0.0, 0.62, z), 0.075, "skin", "jambes", 8)
    # Tunique rouge
    m.box((0.0, 0.70, 0.0), (0.40, 0.34, 0.44), "red", "tunique", taper=0.85)
    for i in range(3):
        m.box((0.0, 0.56 + i * 0.09, 0.0), (0.42 - i * 0.02, 0.045, 0.46), "red_dark", "tunique")
    # Cuirasse, ceinture, épaules
    m.box((0.0, 1.08, 0.0), (0.44, 0.42, 0.46), "silver", "cuirasse", taper=0.9)
    m.box((0.0, 0.87, 0.0), (0.46, 0.07, 0.48), "gold", "ceinture")
    for z in (-0.27, 0.27):
        m.sphere((0.0, 1.30, z), (0.17, 0.10, 0.16), "silver_dark", "epaule", 10, 6)
    # Bras
    for z in (-0.31, 0.31):
        m.limb((0.0, 1.24, z), (0.03, 0.98, z), 0.075, "skin", "bras", 8)
        m.sphere((0.04, 0.93, z), (0.075, 0.08, 0.075), "skin", "mains", 8, 5)
    # Tête
    m.cylinder((0.0, 1.36, 0.0), 0.065, 0.065, 0.10, "skin", "cou", 8)
    m.sphere((0.02, 1.52, 0.0), (0.155, 0.17, 0.155), "skin", "tete", 14, 8)
    m.sphere((0.15, 1.50, 0.0), (0.06, 0.05, 0.05), "skin", "tete", 8, 5)
    for z in (-0.06, 0.06):
        m.sphere((0.13, 1.56, z), (0.028, 0.032, 0.026), "black", "tete", 6, 4)
    # Casque romain, protecteurs de joues, cimier
    crest = "gold" if centurion else "silver"
    m.sphere((0.02, 1.64, 0.0), (0.17, 0.13, 0.17), crest, "casque", 14, 7)
    m.cylinder((0.02, 1.61, 0.0), 0.185, 0.185, 0.04, "silver_dark", "casque", 16)
    for z in (-0.14, 0.14):
        m.box((0.04, 1.48, z), (0.06, 0.22, 0.035), "silver_dark", "casque", rot=(0.1 * (1 if z > 0 else -1), 0.0, 0.0))
    if centurion:
        m.box((0.0, 1.82, 0.0), (0.12, 0.14, 0.42), "red", "cimier", taper=0.45)
        m.box((-0.03, 1.90, 0.0), (0.16, 0.06, 0.34), "red_dark", "cimier", taper=0.4)
        m.box((-0.20, 1.15, 0.0), (0.06, 1.30, 0.56), "red_dark", "cape", taper=0.75)
    else:
        m.box((0.0, 1.80, 0.0), (0.38, 0.13, 0.06), "red", "cimier", taper=0.55)
        m.box((-0.02, 1.86, 0.0), (0.30, 0.06, 0.05), "red_dark", "cimier", taper=0.5)
    # Bouclier (côté +Z), face visible de la caméra)
    m.cylinder((0.02, 1.02, 0.40), 0.34, 0.34, 0.06, "red", "bouclier", 18, rot=(math.pi / 2, 0.0, 0.0))
    m.cylinder((0.02, 1.02, 0.44), 0.10, 0.10, 0.05, "gold", "bouclier", 12, rot=(math.pi / 2, 0.0, 0.0))
    m.cylinder((0.02, 1.02, 0.37), 0.35, 0.35, 0.02, "silver_dark", "bouclier", 18, rot=(math.pi / 2, 0.0, 0.0))
    # Lance (côté -Z)
    m.limb((0.05, 0.18, -0.38), (0.05, 2.05, -0.38), 0.028, "wood", "lance", 8)
    m.cone((0.05, 2.12, -0.38), 0.05, 0.20, "silver", "lance", 8)
    return m


def build_sanglier() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.52, 0.0), (0.50, 0.34, 0.32), "brown", "corps", 16, 9)
    m.sphere((0.42, 0.56, 0.0), (0.24, 0.24, 0.24), "brown", "tete", 14, 8)
    m.sphere((0.62, 0.50, 0.0), (0.16, 0.12, 0.13), "skin_dark", "museau", 10, 6)
    m.sphere((0.75, 0.51, 0.0), (0.055, 0.045, 0.05), "black", "museau", 8, 5)
    for z in (-0.09, 0.09):
        m.sphere((0.52, 0.66, z), (0.035, 0.03, 0.03), "black", "tete", 6, 4)
        m.cone((0.66, 0.42, 0.09 * (1 if z > 0 else -1)), 0.035, 0.16, "bone", "defenses", 7,
               rot=(0.0, 0.0, -1.0 * (1 if z > 0 else -1)))
        m.box((0.36, 0.80, 0.14 * (1 if z > 0 else -1)), (0.13, 0.12, 0.045), "brown_dark", "oreilles",
              rot=(0.4 * (1 if z > 0 else -1), 0.0, 0.0), taper=0.3)
    for x in (-0.28, 0.26):
        for z in (-0.19, 0.19):
            m.limb((x, 0.34, z), (x, 0.02, z), 0.055, "brown_dark", "pattes", 7)
    m.limb((-0.46, 0.55, 0.0), (-0.62, 0.62, 0.0), 0.035, "brown_dark", "queue", 7)
    # Soies sur le dos
    for i in range(5):
        m.cone((-0.20 + i * 0.12, 0.86, 0.0), 0.05, 0.13, "brown_dark", "soies", 6, rot=(0.0, 0.0, 0.2))
    return m


# ---------------------------------------------------------------------------
# Décor
# ---------------------------------------------------------------------------

def build_menhir() -> Mesh:
    m = Mesh()
    m.box((0.0, 1.10, 0.0), (0.62, 2.20, 0.40), "stone", "menhir", taper=0.58)
    m.box((0.0, 2.22, 0.0), (0.36, 0.12, 0.26), "stone_dark", "menhir", taper=0.75)
    m.box((0.0, 0.06, 0.0), (0.80, 0.12, 0.56), "stone_dark", "socle")
    # Stries gravées
    for i, (y, h) in enumerate(((1.40, 0.35), (0.95, 0.22), (1.85, 0.18))):
        m.box((0.0, y, 0.21), (0.22 - i * 0.04, h, 0.025), "stone_dark", "gravures", rot=(0.0, 0.0, 0.15))
    return m


def build_arbre() -> Mesh:
    m = Mesh()
    m.limb((0.0, 0.0, 0.0), (0.0, 2.55, 0.0), 0.26, "brown", "tronc", 9)
    m.limb((0.0, 1.5, 0.0), (0.55, 2.25, 0.15), 0.12, "brown", "branches", 7)
    m.limb((0.0, 1.8, 0.0), (-0.45, 2.5, -0.15), 0.10, "brown", "branches", 7)
    m.sphere((0.0, 2.85, 0.0), (1.05, 0.80, 1.00), "green", "feuillage", 13, 8)
    m.sphere((0.62, 2.60, 0.25), (0.72, 0.60, 0.70), "green_dark", "feuillage", 11, 7)
    m.sphere((-0.60, 2.72, -0.18), (0.68, 0.58, 0.66), "green_light", "feuillage", 11, 7)
    m.sphere((0.15, 3.30, -0.10), (0.62, 0.48, 0.58), "green_light", "feuillage", 10, 6)
    return m


def build_pin() -> Mesh:
    m = Mesh()
    m.limb((0.0, 0.0, 0.0), (0.0, 2.10, 0.0), 0.22, "brown_dark", "tronc", 8)
    for i, (y, r) in enumerate(((1.55, 1.05), (2.25, 0.82), (2.90, 0.58), (3.42, 0.34))):
        m.cone((0.0, y, 0.0), r, 1.15, "green_dark" if i % 2 == 0 else "green", "feuillage", 12)
    return m


def build_buisson() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.30, 0.0), (0.55, 0.36, 0.50), "green_dark", "buisson", 11, 7)
    m.sphere((0.38, 0.28, 0.12), (0.36, 0.28, 0.34), "green", "buisson", 9, 6)
    m.sphere((-0.34, 0.26, -0.10), (0.34, 0.25, 0.32), "green_light", "buisson", 9, 6)
    return m


def build_hutte() -> Mesh:
    m = Mesh()
    m.cylinder((0.0, 1.10, 0.0), 1.65, 1.62, 2.20, "cream", "murs", 16)
    for i in range(8):
        a = 2.0 * math.pi * i / 8.0
        m.limb((1.64 * math.cos(a), 0.02, 1.64 * math.sin(a)), (1.60 * math.cos(a), 2.22, 1.60 * math.sin(a)),
               0.065, "wood", "poutres", 6)
    m.cone((0.0, 3.15, 0.0), 2.15, 1.90, "thatch", "toit", 18)
    m.cylinder((0.0, 3.95, 0.0), 0.16, 0.10, 0.35, "thatch", "toit", 8)
    m.box((0.0, 0.95, 1.60), (0.82, 1.70, 0.14), "wood_dark", "porte")
    m.box((0.0, 1.32, 1.69), (0.80, 0.10, 0.04), "wood", "porte")
    m.box((0.0, 0.30, 1.69), (0.80, 0.10, 0.04), "wood", "porte")
    for x in (-1.05, 1.05):
        m.box((x, 1.52, 1.42), (0.48, 0.40, 0.10), "wood_dark", "fenetres")
        m.box((x, 1.52, 1.48), (0.44, 0.05, 0.04), "wood", "fenetres")
    return m


def build_tonneau() -> Mesh:
    m = Mesh()
    m.cylinder((0.0, 0.42, 0.0), 0.34, 0.30, 0.80, "wood", "tonneau", 14)
    m.cylinder((0.0, 0.42, 0.0), 0.35, 0.35, 0.08, "wood_dark", "cercles", 14)
    for y in (0.16, 0.68):
        m.cylinder((0.0, y, 0.0), 0.37, 0.37, 0.07, "silver_dark", "cercles", 14)
    m.cylinder((0.0, 0.84, 0.0), 0.29, 0.29, 0.03, "wood_dark", "couvercle", 14)
    return m


def build_potion() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.24, 0.0), (0.20, 0.22, 0.20), "potion", "fiole", 14, 8)
    m.cylinder((0.0, 0.47, 0.0), 0.07, 0.075, 0.16, "potion", "fiole", 10)
    m.cylinder((0.0, 0.57, 0.0), 0.075, 0.075, 0.06, "wood", "bouchon", 10)
    m.cylinder((0.0, 0.62, 0.0), 0.085, 0.085, 0.04, "wood_dark", "bouchon", 10)
    for z in (-0.16, 0.16):
        m.limb((-0.06, 0.30, 0.12 * z), (-0.18, 0.20, 0.20 * z), 0.025, "wood", "anse", 6)
    m.box((0.0, 0.20, 0.0), (0.41, 0.08, 0.41), "gold", "sangle")
    return m


def build_os() -> Mesh:
    m = Mesh()
    m.limb((-0.30, 0.10, 0.0), (0.30, 0.16, 0.0), 0.055, "bone", "os", 8)
    for x in (-0.33, 0.33):
        for y, z in ((0.04, -0.05), (0.04, 0.05), (0.20, -0.05), (0.20, 0.05)):
            m.sphere((x, y, z), (0.075, 0.075, 0.075), "bone", "os", 8, 5)
    return m


def build_jambon() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.20, 0.0), (0.28, 0.18, 0.20), "pink", "jambon", 13, 8)
    m.sphere((-0.04, 0.24, 0.0), (0.22, 0.15, 0.18), "pink", "jambon", 11, 7)
    m.limb((0.16, 0.30, 0.0), (0.34, 0.48, 0.0), 0.045, "bone", "os", 8)
    m.sphere((0.35, 0.49, 0.0), (0.07, 0.07, 0.07), "bone", "os", 8, 5)
    return m


def build_etendard() -> Mesh:
    m = Mesh()
    m.cylinder((0.0, 0.18, 0.0), 0.58, 0.52, 0.36, "stone", "socle", 14)
    m.cylinder((0.0, 1.90, 0.0), 0.075, 0.075, 3.20, "wood_dark", "mat", 10)
    m.sphere((0.0, 3.53, 0.0), (0.11, 0.11, 0.11), "gold", "aigle", 10, 6)
    m.box((0.0, 3.72, 0.0), (0.44, 0.14, 0.10), "gold", "aigle", taper=0.35)
    m.box((0.48, 2.95, 0.0), (0.92, 0.95, 0.045), "red", "banniere")
    m.box((0.48, 3.43, 0.01), (0.96, 0.08, 0.05), "gold", "banniere")
    m.box((0.48, 2.47, 0.01), (0.96, 0.08, 0.05), "gold", "banniere")
    m.sphere((0.48, 2.95, 0.04), (0.20, 0.20, 0.03), "gold", "banniere", 14, 8)
    for x in (0.10, 0.86):
        m.box((x, 2.95, 0.02), (0.08, 0.95, 0.05), "gold", "banniere")
    return m


def build_tente() -> Mesh:
    m = Mesh()
    # Tente romaine : deux pans inclinés, piquets, ouverture sombre.
    m.box((0.0, 0.62, 0.0), (2.80, 0.10, 3.20), "canvas", "sol")
    m.box((-0.82, 1.10, 0.0), (0.14, 1.95, 3.10), "canvas", "toile", rot=(0.0, 0.0, -0.55))
    m.box((0.82, 1.10, 0.0), (0.14, 1.95, 3.10), "canvas", "toile", rot=(0.0, 0.0, 0.55))
    m.box((0.0, 1.98, 0.0), (0.26, 0.18, 3.30), "red", "faite")
    m.box((0.0, 0.62, -1.58), (2.70, 1.20, 0.10), "canvas", "fond")
    m.box((0.0, 0.54, 1.56), (0.70, 1.10, 0.08), "brown_dark", "entree")
    for x in (-1.38, 1.38):
        for z in (-1.55, 1.55):
            m.limb((x, 0.0, z), (x, 1.28, z), 0.045, "wood_dark", "piquets", 6)
    for i in range(4):
        m.box((0.0, 0.62 + i * 0.0, -0.9 + i * 0.6), (2.82, 0.055, 0.10), "red", "rayures")
    return m


def build_torche() -> Mesh:
    m = Mesh()
    m.cylinder((0.0, 0.06, 0.0), 0.22, 0.18, 0.12, "stone_dark", "socle", 10)
    m.limb((0.0, 0.10, 0.0), (0.0, 1.30, 0.0), 0.055, "wood", "manche", 8)
    m.cylinder((0.0, 1.34, 0.0), 0.16, 0.10, 0.12, "wood_dark", "coupelle", 10)
    m.sphere((0.0, 1.52, 0.0), (0.14, 0.22, 0.14), "flame", "flamme", 10, 6)
    m.sphere((0.0, 1.66, 0.0), (0.07, 0.15, 0.07), "orange", "flamme", 8, 5)
    return m


def build_rocher() -> Mesh:
    m = Mesh()
    rng = random.Random(7)
    # Empilement de blocs arrondis : silhouette de rocher, sans face plane géante.
    for i, (x, y, z, sx, sy, sz, r) in enumerate((
        (0.0, 0.34, 0.0, 0.86, 0.42, 0.68, 0.10),
        (-0.42, 0.26, 0.18, 0.48, 0.30, 0.44, 0.42),
        (0.46, 0.30, -0.12, 0.52, 0.34, 0.42, 0.84),
        (0.10, 0.62, 0.10, 0.46, 0.28, 0.40, 0.4),
    )):
        m.sphere((x, y, z), (sx, sy, sz), "stone" if i % 2 == 0 else "stone_dark", "rocher", 10, 6,
                 rot=(rng.uniform(-0.15, 0.15), rng.uniform(0, 3.14), rng.uniform(-0.15, 0.15)))
    return m


# ── Éléments propres aux régions (Grèce, Égypte, Rome) ─────────────────────

def build_casque() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.32, 0.0), (0.17, 0.16, 0.17), "silver", "casque", 14, 7)
    m.cylinder((0.0, 0.25, 0.0), 0.20, 0.20, 0.035, "silver_dark", "casque", 16)
    for z in (-0.12, 0.12):
        m.box((0.02, 0.15, z), (0.06, 0.18, 0.045), "silver_dark", "casque", rot=(0.15 * (1 if z > 0 else -1), 0.0, 0.0))
    m.box((-0.12, 0.20, 0.0), (0.10, 0.10, 0.24), "silver_dark", "casque")
    m.box((0.0, 0.49, 0.0), (0.07, 0.11, 0.25), "red", "cimier", taper=0.65)
    m.box((0.0, 0.55, 0.0), (0.05, 0.045, 0.22), "red_dark", "cimier")
    m.box((0.0, 0.305, 0.0), (0.29, 0.035, 0.04), "gold", "casque")
    m.sphere((0.0, 0.12, 0.0), (0.11, 0.035, 0.11), "gold", "casque", 10, 4)
    return m


def build_colonne() -> Mesh:
    m = Mesh()
    m.box((0.0, 0.12, 0.0), (1.30, 0.24, 1.30), "marble", "socle")
    m.cylinder((0.0, 1.80, 0.0), 0.34, 0.37, 3.15, "marble", "fut", 16)
    m.box((0.0, 3.42, 0.0), (0.95, 0.22, 0.95), "marble", "chapiteau")
    m.box((0.0, 3.58, 0.0), (1.18, 0.12, 1.18), "marble", "chapiteau")
    m.box((0.0, 3.72, 0.0), (0.80, 0.16, 0.80), "marble", "chapiteau")
    return m


def build_obelisque() -> Mesh:
    m = Mesh()
    m.box((0.0, 0.20, 0.0), (1.40, 0.40, 1.40), "sandstone", "socle")
    m.box((0.0, 2.45, 0.0), (0.88, 4.10, 0.68), "sandstone", "fut", taper=0.45)
    m.box((0.0, 4.66, 0.0), (0.42, 0.42, 0.32), "gold", "pyramidion", taper=0.08)
    for i, y in enumerate((1.30, 2.10, 2.90, 3.70)):
        m.box((0.0, y, 0.345), (0.30 - i * 0.03, 0.22, 0.025), "stone_dark", "hieroglyphes")
    return m


def build_pyramide() -> Mesh:
    m = Mesh()
    for i, (size, h) in enumerate(((7.0, 1.4), (5.7, 1.4), (4.4, 1.4), (3.2, 1.4), (2.0, 1.4), (0.9, 1.2))):
        m.box((0.0, 0.6 + i * 1.4, 0.0), (size, h, size), "sandstone" if i % 2 == 0 else "stone", "pyramide", taper=0.94)
    return m


def build_statue() -> Mesh:
    m = Mesh()
    m.box((0.0, 0.22, 0.0), (1.20, 0.44, 1.20), "marble", "socle")
    m.box((0.0, 1.15, 0.0), (0.68, 1.45, 0.48), "toga", "corps", taper=0.78)
    m.sphere((0.0, 2.05, 0.0), (0.21, 0.23, 0.21), "marble", "tete", 12, 7)
    m.sphere((-0.06, 2.10, 0.0), (0.17, 0.17, 0.17), "marble", "cheveux", 10, 6)
    m.box((0.0, 2.20, 0.0), (0.38, 0.055, 0.38), "laurel", "couronne")
    m.box((0.0, 1.48, 0.0), (0.82, 0.12, 0.52), "gold", "ceinture")
    for z in (-0.30, 0.30):
        m.limb((0.0, 1.62, z), (-0.05, 1.10, z), 0.08, "marble", "bras", 8)
    m.box((0.0, 0.95, -0.36), (0.55, 1.0, 0.05), "marble", "draperie", rot=(0.0, 0.0, 0.08))
    return m


def build_cesar() -> Mesh:
    m = Mesh()
    m.box((0.0, 0.08, 0.0), (0.40, 0.16, 0.30), "brown", "pieds")
    m.box((0.0, 1.00, 0.0), (0.62, 1.65, 0.46), "toga", "toge", taper=0.78)
    m.box((0.0, 0.92, 0.0), (0.66, 0.10, 0.48), "gold", "ceinture")
    m.box((0.0, 1.25, 0.235), (0.10, 1.25, 0.03), "red", "bordure")
    m.box((0.0, 0.70, 0.235), (0.16, 0.55, 0.03), "gold", "bordure")
    m.limb((0.0, 1.60, 0.0), (0.0, 1.83, 0.0), 0.09, "skin", "cou", 8)
    m.sphere((0.0, 2.04, 0.0), (0.19, 0.21, 0.19), "skin", "tete", 14, 8)
    m.sphere((-0.06, 2.10, 0.0), (0.19, 0.16, 0.19), "white", "cheveux", 12, 7)
    m.sphere((0.17, 2.01, 0.0), (0.06, 0.05, 0.05), "skin", "nez", 8, 5)
    for i in range(10):
        a = 2.0 * math.pi * i / 10.0
        m.sphere((0.16 * math.cos(a), 2.20 + 0.05 * math.sin(a), 0.16 * math.sin(a)),
                 (0.035, 0.035, 0.035), "laurel", "couronne", 6, 4)
    for z in (-0.28, 0.28):
        m.limb((0.0, 1.52, z), (0.02, 1.05, z), 0.075, "toga", "bras", 8)
        m.sphere((0.02, 0.98, z), (0.075, 0.08, 0.075), "skin", "mains", 8, 5)
    return m


def build_palmier() -> Mesh:
    m = Mesh()
    m.limb((0.0, 0.0, 0.0), (0.22, 2.75, 0.0), 0.17, "brown", "tronc", 9)
    m.limb((0.22, 2.75, 0.0), (0.10, 4.20, 0.0), 0.13, "brown", "tronc", 8)
    for i in range(7):
        a = 2.0 * math.pi * i / 7.0
        tip = (0.10 + 1.55 * math.cos(a), 4.05 + 0.18 * math.sin(a * 2.0), 1.55 * math.sin(a))
        m.limb((0.10, 4.20, 0.0), tip, 0.055, "green", "feuilles", 6)
        m.box(((0.10 + tip[0]) / 2, (4.20 + tip[1]) / 2, tip[2] / 2),
              (1.35, 0.045, 0.22), "green_dark" if i % 2 else "green", "feuilles",
              rot=(0.0, -a, 0.28))
    for z in (-0.14, 0.14):
        m.sphere((0.10, 4.05, z), (0.13, 0.13, 0.13), "brown", "noix", 8, 5)
    return m


def build_temple() -> Mesh:
    m = Mesh()
    m.box((0.0, 0.25, 0.0), (7.0, 0.50, 3.2), "marble", "socle")
    for x in (-2.6, -0.9, 0.9, 2.6):
        m.cylinder((x, 2.05, 0.0), 0.28, 0.32, 3.25, "stone", "colonnes", 14)
        m.box((x, 3.72, 0.0), (0.72, 0.14, 0.72), "stone", "chapiteaux")
    m.box((0.0, 3.92, 0.0), (7.1, 0.34, 3.2), "marble", "entablement")
    m.prism((0.0, 3.98, 0.0), 7.0, 1.25, 3.3, "terracotta", "fronton")
    m.box((0.0, 5.22, 0.0), (0.16, 0.08, 3.35), "gold", "faite")
    return m


BUILDERS = {
    "asterix": build_asterix,
    "obelix": build_obelix,
    "idefix": build_idefix,
    "romain": build_romain,
    "sanglier": build_sanglier,
    "menhir": build_menhir,
    "arbre": build_arbre,
    "pin": build_pin,
    "buisson": build_buisson,
    "hutte": build_hutte,
    "tonneau": build_tonneau,
    "potion": build_potion,
    "os": build_os,
    "jambon": build_jambon,
    "etendard": build_etendard,
    "tente": build_tente,
    "torche": build_torche,
    "rocher": build_rocher,
    "casque": build_casque,
    "colonne": build_colonne,
    "obelisque": build_obelisque,
    "pyramide": build_pyramide,
    "statue": build_statue,
    "centurion": lambda: build_romain(True),
    "cesar": build_cesar,
    "palmier": build_palmier,
    "temple": build_temple,
}


# ---------------------------------------------------------------------------
# Export OBJ / MTL
# ---------------------------------------------------------------------------

def write_mtl(path: str) -> None:
    with open(path, "w", encoding="utf-8") as f:
        f.write("# Matériaux générés par gen_models.py — Astérix & Obélix XXL\n")
        for name, mat in MATERIALS.items():
            r, g, b = ((mat.color >> 16) & 0xFF) / 255.0, ((mat.color >> 8) & 0xFF) / 255.0, (mat.color & 0xFF) / 255.0
            f.write(f"\nnewmtl {name}\n")
            f.write(f"Kd {r:.5f} {g:.5f} {b:.5f}\n")
            f.write(f"Ks {mat.metal:.4f} {mat.metal:.4f} {mat.metal:.4f}\n")
            f.write(f"Ns {mat.rough * 1000.0:.2f}\n")
            f.write(f"d {mat.opacity:.4f}\n")
            f.write("illum 2\n")
            if mat.emissive_strength > 0.0 and mat.emissive:
                er, eg, eb = ((mat.emissive >> 16) & 0xFF) / 255.0, ((mat.emissive >> 8) & 0xFF) / 255.0, (mat.emissive & 0xFF) / 255.0
                f.write(f"Ke {er * mat.emissive_strength:.5f} {eg * mat.emissive_strength:.5f} {eb * mat.emissive_strength:.5f}\n")


def write_obj(path: str, mesh: Mesh, mtl_name: str) -> None:
    with open(path, "w", encoding="utf-8") as f:
        f.write("# Modèle généré par gen_models.py — Astérix & Obélix XXL (remake 3D)\n")
        f.write("# Unités : mètres. +Y haut, personnages tournés vers +X, pieds à y = 0.\n")
        f.write(f"mtllib {mtl_name}\n")
        index = 0
        group = ""
        material = ""
        for face in mesh.faces:
            if face.group != group:
                group = face.group
                f.write(f"o {group}\n")
            if face.material != material:
                material = face.material
                f.write(f"usemtl {material}\n")
            pts = face.points
            normal = norm(cross(sub(pts[1], pts[0]), sub(pts[2], pts[0])))
            for p in pts:
                index += 1
                f.write(f"v {p[0]:.5f} {p[1]:.5f} {p[2]:.5f}\n")
            for _ in pts:
                f.write(f"vn {normal[0]:.5f} {normal[1]:.5f} {normal[2]:.5f}\n")
            f.write("f " + " ".join(f"{i}//{i}" for i in range(index - len(pts) + 1, index + 1)) + "\n")


def main() -> None:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = os.path.join(root, "assets", "models")
    os.makedirs(out, exist_ok=True)
    write_mtl(os.path.join(out, "asterix.mtl"))
    total_faces = 0
    for name, builder in BUILDERS.items():
        mesh = builder()
        write_obj(os.path.join(out, f"{name}.obj"), mesh, "asterix.mtl")
        total_faces += len(mesh.faces)
        print(f"  {name:9s} {len(mesh.faces):5d} faces")
    print(f"→ {len(BUILDERS)} modèles, {total_faces} faces dans {out}")


if __name__ == "__main__":
    main()
