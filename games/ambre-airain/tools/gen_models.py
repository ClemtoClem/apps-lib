#!/usr/bin/env python3
"""Génère les modèles Wavefront .obj/.mtl d'Ambre & Airain.

Tous les personnages, ennemis et décors sont des créations originales :
Lio (éclaireuse à cape sarcelle), Borka (forgeron colosse), la Légion d'Airain
(automates soldats, gardiens, Colosse) et les décors de l'archipel des Salines.

Les modèles sont low-poly (style cartoon), à normales plates et matériaux
colorés, conçus pour le rendu PBR de `sdl3::Renderer3D` (ombres, bloom).

    python3 games/ambre-airain/tools/gen_models.py

Conventions : +Y vers le haut, les personnages regardent vers +X, les pieds
sont à y = 0, le centre du modèle est en x = z = 0. Unités : mètres.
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




# ---------------------------------------------------------------------------
# Construction de maillage
# ---------------------------------------------------------------------------


MATERIALS: dict[str, Material] = {
    # Peaux, cheveux, yeux
    "skin_lio":      Material(0xB9805A, 0.0, 0.60),
    "skin_borka":    Material(0xD9A27A, 0.0, 0.62),
    "hair":          Material(0x1E1A1C, 0.0, 0.50),
    "beard":         Material(0x5A3A24, 0.0, 0.70),
    "beard_dark":    Material(0x40281A, 0.0, 0.72),
    "tattoo":        Material(0x2F4F6B, 0.0, 0.60),
    "white":         Material(0xF1ECE2, 0.0, 0.45),
    "black":         Material(0x1A1A1A, 0.0, 0.50),
    "eye_green":     Material(0x2F6B4A, 0.0, 0.30),
    "eye_brown":     Material(0x4A2E1C, 0.0, 0.30),
    "lips":          Material(0x8E4A3E, 0.0, 0.55),
    # Vêtements
    "teal":          Material(0x2E8C89, 0.0, 0.62),
    "teal_dark":     Material(0x1E5F5D, 0.0, 0.65),
    "ochre":         Material(0xC9973E, 0.0, 0.64),
    "ochre_dark":    Material(0x9C7230, 0.0, 0.66),
    "headband":      Material(0xC4412F, 0.0, 0.58),
    "trousers":      Material(0x4E4436, 0.0, 0.70),
    "trousers_dark": Material(0x2E2A26, 0.0, 0.72),
    "shirt":         Material(0x8C8A84, 0.0, 0.72),
    "shirt_dark":    Material(0x6C6A64, 0.0, 0.74),
    "apron":         Material(0x6B4426, 0.0, 0.55),
    "apron_dark":    Material(0x4A2E18, 0.0, 0.60),
    "leather":       Material(0x8B5A2E, 0.0, 0.60),
    "leather_dark":  Material(0x4B311D, 0.0, 0.66),
    "rope":          Material(0xB89A64, 0.0, 0.80),
    "canvas_red":    Material(0xB5462E, 0.0, 0.75),
    "net":           Material(0x9E8A62, 0.0, 0.85, 0, 0.7),
    # Métaux
    "bronze":        Material(0xB07A3A, 0.85, 0.34),
    "bronze_dark":   Material(0x7A5228, 0.85, 0.42),
    "brass":         Material(0xD6A84A, 0.90, 0.28),
    "iron":          Material(0x7B8188, 0.80, 0.40),
    "iron_dark":     Material(0x45494F, 0.75, 0.48),
    # Lumières
    "eye_glow":      Material(0x7FF3FF, 0.0, 0.20, 0x6FE8FF, 1.0, 3.0),
    "furnace":       Material(0xFF7A26, 0.0, 0.40, 0xFF6A1A, 1.0, 2.4),
    "flame":         Material(0xFFB347, 0.0, 0.40, 0xFFB347, 1.0, 2.2),
    "ember":         Material(0xFF5A1E, 0.0, 0.40, 0xFF4A12, 1.0, 2.6),
    "amber":         Material(0xF2A13A, 0.10, 0.18, 0xFF9A2A, 0.85, 1.6),
    "amber_dim":     Material(0xE0902E, 0.10, 0.22, 0xFF8A20, 0.95, 0.8),
    "lantern_glass": Material(0xFFD58A, 0.0, 0.20, 0xFFC46E, 0.8, 1.8),
    # Matières naturelles
    "wood":          Material(0x8A5E36, 0.0, 0.66),
    "wood_dark":     Material(0x573A20, 0.0, 0.68),
    "bark":          Material(0x6E5C48, 0.0, 0.80),
    "bark_red":      Material(0x7A4A34, 0.0, 0.80),
    "olive":         Material(0x7C8F4E, 0.0, 0.70),
    "olive_dark":    Material(0x5A6B38, 0.0, 0.72),
    "olive_light":   Material(0x98AA66, 0.0, 0.68),
    "cedar":         Material(0x3F6B45, 0.0, 0.70),
    "cedar_dark":    Material(0x2C4F34, 0.0, 0.72),
    "moss":          Material(0x5E7F3A, 0.0, 0.85),
    "berry":         Material(0x9E2F4A, 0.0, 0.45),
    "mushroom_stem": Material(0xE8DCC2, 0.0, 0.70),
    "mushroom_cap":  Material(0xB8452E, 0.0, 0.55),
    "stone":         Material(0xA59E92, 0.05, 0.75),
    "stone_dark":    Material(0x7A746A, 0.05, 0.78),
    "rock":          Material(0x8E8A82, 0.05, 0.78),
    "rock_dark":     Material(0x6A665F, 0.05, 0.80),
    "clay":          Material(0xC0703E, 0.0, 0.70),
    "clay_dark":     Material(0x8E4F2A, 0.0, 0.72),
    "brick":         Material(0x8E4632, 0.0, 0.82),
    "whitewash":     Material(0xEDE6D6, 0.0, 0.78),
    "coal":          Material(0x2A2522, 0.0, 0.90),
    "bread":         Material(0xD29A4E, 0.0, 0.70),
    "bread_dark":    Material(0xA86E2E, 0.0, 0.72),
    "goat":          Material(0xE2D8C4, 0.0, 0.80),
    "goat_dark":     Material(0x6E5E4C, 0.0, 0.75),
    "horn":          Material(0x8E7E62, 0.0, 0.55),
}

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
# Héros
# ---------------------------------------------------------------------------

def side(z: float) -> float:
    return 1.0 if z > 0 else -1.0


def build_lio() -> Mesh:
    """Lio : éclaireuse agile, cape à capuche sarcelle, chignon noir, bâton de marche."""
    m = Mesh()
    # Bottes souples et jambières
    for z in (-0.10, 0.10):
        m.box((0.04, 0.06, z), (0.26, 0.12, 0.14), "leather_dark", "bottes")
        m.box((0.0, 0.20, z), (0.15, 0.18, 0.14), "leather", "bottes", taper=0.9)
        m.limb((0.0, 0.28, z), (0.0, 0.62, z), 0.068, "trousers", "jambes", 9)
    # Tunique ocre courte, ceinture tressée, sacoche
    m.box((0.0, 0.84, 0.0), (0.34, 0.50, 0.38), "ochre", "tunique", taper=0.86)
    m.box((0.0, 0.62, 0.0), (0.40, 0.16, 0.42), "ochre_dark", "tunique", taper=1.08)
    m.box((0.0, 0.70, 0.0), (0.38, 0.06, 0.40), "rope", "ceinture")
    m.box((-0.05, 0.64, 0.22), (0.16, 0.14, 0.06), "leather", "sacoche")
    # Cape sarcelle (dos) et col
    m.box((-0.17, 0.86, 0.0), (0.06, 0.62, 0.46), "teal", "cape", rot=(0.0, 0.0, -0.10), taper=1.25)
    m.box((-0.05, 1.10, 0.0), (0.30, 0.08, 0.42), "teal_dark", "cape")
    # Bras fins, brassards, mains
    for z in (-0.24, 0.24):
        m.limb((0.0, 1.06, z), (0.05, 0.86, z * 1.05), 0.055, "ochre", "bras", 8)
        m.limb((0.05, 0.86, z * 1.05), (0.12, 0.70, z * 1.05), 0.05, "skin_lio", "bras", 8)
        m.box((0.09, 0.78, z * 1.05), (0.09, 0.10, 0.09), "leather", "brassards")
        m.sphere((0.13, 0.67, z * 1.05), (0.055, 0.06, 0.055), "skin_lio", "mains", 8, 5)
    # Bâton de marche (main avant, côté +Z vers la caméra)
    m.limb((0.16, 0.08, 0.26), (0.10, 1.45, 0.26), 0.026, "wood", "baton", 8)
    m.sphere((0.10, 1.48, 0.26), (0.045, 0.05, 0.045), "amber_dim", "baton", 8, 5)
    m.box((0.12, 1.12, 0.26), (0.06, 0.12, 0.06), "teal_dark", "baton")
    # Cou, tête
    m.cylinder((0.0, 1.17, 0.0), 0.05, 0.055, 0.09, "skin_lio", "cou", 8)
    m.sphere((0.01, 1.33, 0.0), (0.135, 0.155, 0.13), "skin_lio", "tete", 14, 9)
    m.sphere((0.135, 1.31, 0.0), (0.028, 0.032, 0.026), "skin_lio", "tete", 6, 4)
    for z in (-0.052, 0.052):
        m.sphere((0.115, 1.355, z), (0.026, 0.032, 0.022), "white", "yeux", 8, 5)
        m.sphere((0.134, 1.355, z), (0.013, 0.017, 0.012), "eye_green", "yeux", 6, 4)
        m.box((0.115, 1.40, z), (0.03, 0.012, 0.05), "hair", "sourcils")
    m.box((0.128, 1.265, 0.0), (0.012, 0.012, 0.05), "lips", "bouche")
    # Cheveux noirs, frange, chignon haut, bandeau rouge
    m.sphere((-0.025, 1.37, 0.0), (0.135, 0.15, 0.14), "hair", "cheveux", 12, 7)
    m.box((0.08, 1.43, 0.0), (0.08, 0.05, 0.24), "hair", "cheveux", rot=(0.0, 0.0, -0.4), taper=0.8)
    m.sphere((-0.07, 1.53, 0.0), (0.075, 0.07, 0.075), "hair", "chignon", 10, 6)
    m.cylinder((-0.07, 1.48, 0.0), 0.05, 0.06, 0.05, "headband", "chignon", 8)
    m.cylinder((0.0, 1.41, 0.0), 0.142, 0.142, 0.035, "headband", "bandeau", 16, rot=(0.0, 0.0, 0.18))
    m.limb((-0.13, 1.40, 0.03), (-0.26, 1.24, 0.07), 0.016, "headband", "bandeau", 6)
    # Capuche rabattue sur la nuque
    m.sphere((-0.15, 1.18, 0.0), (0.10, 0.09, 0.17), "teal_dark", "capuche", 10, 6)
    return m


def build_borka() -> Mesh:
    """Borka : forgeron colosse, crâne rasé, barbe brune carrée, tablier de cuir, marteau."""
    m = Mesh()
    # Bottes de forge et pantalon sombre
    for z in (-0.20, 0.20):
        m.box((0.06, 0.09, z), (0.42, 0.18, 0.26), "leather_dark", "bottes")
        m.box((0.02, 0.24, z), (0.28, 0.14, 0.26), "leather_dark", "bottes", taper=0.92)
        m.limb((0.0, 0.30, z), (0.0, 0.80, z), 0.14, "trousers_dark", "jambes", 10)
    # Ceinture large à boucle de fer
    m.box((0.0, 0.88, 0.0), (0.62, 0.14, 0.66), "leather", "ceinture")
    m.box((0.32, 0.88, 0.0), (0.04, 0.12, 0.14), "iron", "ceinture")
    # Torse puissant (chemise grise) + tablier de cuir
    m.box((0.0, 1.22, 0.0), (0.58, 0.62, 0.72), "shirt", "torse", taper=1.12)
    m.sphere((0.06, 1.14, 0.0), (0.33, 0.30, 0.36), "shirt", "torse", 12, 8)
    m.box((0.31, 1.06, 0.0), (0.06, 0.82, 0.50), "apron", "tablier", taper=0.95)
    m.box((0.33, 0.70, 0.0), (0.05, 0.30, 0.46), "apron", "tablier")
    m.box((0.35, 1.02, 0.12), (0.03, 0.18, 0.14), "apron_dark", "tablier")  # poche
    for z in (-0.18, 0.18):
        m.limb((0.30, 1.46, z), (-0.20, 1.52, z * 1.2), 0.025, "apron_dark", "tablier", 6)
    # Épaules et bras énormes, manches retroussées, avant-bras nus
    for z in (-0.46, 0.46):
        m.sphere((0.0, 1.50, z * 0.92), (0.19, 0.17, 0.18), "shirt", "epaules", 10, 7)
        m.limb((0.0, 1.46, z), (0.06, 1.14, z * 1.06), 0.13, "shirt", "bras", 9)
        m.cylinder((0.06, 1.12, z * 1.06), 0.14, 0.14, 0.08, "shirt_dark", "bras", 10)
        m.limb((0.06, 1.10, z * 1.06), (0.16, 0.82, z * 1.06), 0.12, "skin_borka", "bras", 9)
        m.sphere((0.18, 0.76, z * 1.06), (0.12, 0.12, 0.12), "skin_borka", "mains", 10, 6)
        m.cylinder((0.12, 0.92, z * 1.06), 0.13, 0.13, 0.06, "leather_dark", "brassards", 10)
    # Marteau de forge (main avant +Z)
    m.limb((0.20, 0.50, 0.49), (0.20, 1.10, 0.49), 0.035, "wood_dark", "marteau", 8)
    m.box((0.20, 0.44, 0.49), (0.30, 0.16, 0.16), "iron", "marteau")
    m.box((0.20, 0.44, 0.49), (0.32, 0.06, 0.18), "iron_dark", "marteau")
    # Cou, tête ronde rasée, oreilles
    m.cylinder((0.0, 1.62, 0.0), 0.13, 0.14, 0.12, "skin_borka", "cou", 10)
    m.sphere((0.03, 1.84, 0.0), (0.20, 0.22, 0.19), "skin_borka", "tete", 16, 10)
    for z in (-0.19, 0.19):
        m.sphere((0.0, 1.84, z), (0.035, 0.06, 0.03), "skin_borka", "oreilles", 8, 5)
    # Tatouage de forge sur le crâne (trois traits)
    for i in range(3):
        m.box((-0.02 + i * 0.06, 2.04, 0.0), (0.03, 0.012, 0.12 - i * 0.02), "tattoo", "tatouage", rot=(0.0, 0.0, -0.25 + i * 0.12))
    # Visage : sourcils épais, yeux, nez large
    for z in (-0.07, 0.07):
        m.sphere((0.19, 1.89, z), (0.026, 0.03, 0.024), "white", "yeux", 8, 5)
        m.sphere((0.21, 1.89, z), (0.013, 0.016, 0.012), "eye_brown", "yeux", 6, 4)
        m.box((0.20, 1.94, z), (0.05, 0.03, 0.08), "beard", "sourcils", rot=(0.15 * side(z), 0.0, 0.0))
    m.sphere((0.22, 1.83, 0.0), (0.06, 0.06, 0.055), "skin_borka", "nez", 8, 5)
    # Barbe brune carrée, courte, et moustache fondue dans la barbe
    m.box((0.12, 1.68, 0.0), (0.22, 0.22, 0.30), "beard", "barbe", taper=0.82)
    m.sphere((0.14, 1.76, 0.0), (0.12, 0.08, 0.17), "beard", "barbe", 10, 6)
    m.box((0.17, 1.58, 0.0), (0.14, 0.08, 0.18), "beard_dark", "barbe", taper=0.7)
    return m


# ---------------------------------------------------------------------------
# Légion d'Airain
# ---------------------------------------------------------------------------

def build_automate() -> Mesh:
    """Automate soldat : corps-tonneau en bronze, œil unique lumineux, lance à piston."""
    m = Mesh()
    for z in (-0.12, 0.12):
        m.box((0.04, 0.05, z), (0.28, 0.10, 0.15), "bronze_dark", "pieds")
        m.limb((0.0, 0.08, z), (0.0, 0.40, z), 0.05, "iron", "jambes", 8)
        m.sphere((0.0, 0.42, z), (0.07, 0.07, 0.07), "bronze", "genoux", 8, 5)
        m.limb((0.0, 0.42, z), (0.0, 0.68, z), 0.06, "bronze_dark", "jambes", 8)
    # Corps-tonneau riveté
    m.cylinder((0.0, 0.98, 0.0), 0.27, 0.30, 0.62, "bronze", "corps", 14)
    for y in (0.72, 1.24):
        m.cylinder((0.0, y, 0.0), 0.31, 0.31, 0.05, "bronze_dark", "cercles", 14)
    for i in range(5):
        a = -0.8 + i * 0.4
        m.sphere((0.30 * math.cos(a), 0.98, 0.30 * math.sin(a)), (0.025, 0.025, 0.025), "iron", "rivets", 6, 4)
    # Grille de chaudière lumineuse
    m.box((0.29, 0.92, 0.0), (0.04, 0.16, 0.22), "furnace", "foyer")
    for z in (-0.06, 0.0, 0.06):
        m.box((0.31, 0.92, z), (0.02, 0.18, 0.015), "iron_dark", "foyer")
    # Engrenage dorsal
    m.cylinder((-0.30, 1.04, 0.0), 0.16, 0.16, 0.05, "brass", "engrenage", 12, rot=(0.0, 0.0, math.pi / 2))
    for i in range(8):
        a = 2.0 * math.pi * i / 8
        m.box((-0.30, 1.04 + 0.18 * math.cos(a), 0.18 * math.sin(a)), (0.05, 0.05, 0.05), "brass", "engrenage")
    # Bras articulés
    for z in (-0.34, 0.34):
        m.sphere((0.0, 1.20, z), (0.09, 0.09, 0.09), "bronze_dark", "epaules", 8, 5)
        m.limb((0.0, 1.20, z), (0.10, 0.94, z), 0.045, "iron", "bras", 8)
        m.box((0.12, 0.90, z), (0.12, 0.10, 0.10), "bronze", "pinces")
    # Lance à piston (côté −Z)
    m.limb((0.14, 0.30, -0.34), (0.14, 1.85, -0.34), 0.024, "iron_dark", "lance", 8)
    m.cone((0.14, 1.95, -0.34), 0.05, 0.20, "bronze", "lance", 8)
    # Tête en dôme, visière, œil unique
    m.cylinder((0.0, 1.33, 0.0), 0.07, 0.07, 0.08, "iron", "cou", 8)
    m.sphere((0.0, 1.46, 0.0), (0.18, 0.15, 0.18), "bronze", "tete", 14, 8)
    m.box((0.12, 1.47, 0.0), (0.10, 0.06, 0.24), "iron_dark", "visiere")
    m.sphere((0.17, 1.47, 0.0), (0.035, 0.03, 0.06), "eye_glow", "oeil", 8, 5)
    m.limb((0.0, 1.58, 0.0), (-0.04, 1.74, 0.0), 0.012, "iron", "antenne", 5)
    m.sphere((-0.04, 1.76, 0.0), (0.03, 0.03, 0.03), "eye_glow", "antenne", 6, 4)
    return m


def build_gardien() -> Mesh:
    """Gardien : automate trapu à grand pavois rectangulaire et double regard."""
    m = Mesh()
    for z in (-0.16, 0.16):
        m.box((0.05, 0.07, z), (0.34, 0.14, 0.20), "bronze_dark", "pieds")
        m.limb((0.0, 0.12, z), (0.0, 0.72, z), 0.085, "iron", "jambes", 8)
        m.sphere((0.0, 0.44, z), (0.10, 0.10, 0.10), "bronze", "genoux", 8, 5)
    m.box((0.0, 1.10, 0.0), (0.56, 0.72, 0.64), "bronze", "corps", taper=0.86)
    m.box((0.0, 0.76, 0.0), (0.60, 0.10, 0.68), "bronze_dark", "corps")
    m.box((0.29, 1.12, 0.0), (0.04, 0.22, 0.26), "furnace", "foyer")
    for z in (-0.38, 0.38):
        m.sphere((0.0, 1.38, z), (0.15, 0.12, 0.13), "bronze_dark", "epaules", 10, 6)
        m.limb((0.0, 1.34, z), (0.14, 1.00, z), 0.065, "iron", "bras", 8)
    # Pavois (côté +Z, face caméra) frappé d'un soleil d'ambre
    m.box((0.22, 0.98, 0.48), (0.60, 1.10, 0.07), "bronze", "pavois")
    m.box((0.22, 0.98, 0.52), (0.64, 1.14, 0.02), "bronze_dark", "pavois")
    m.cylinder((0.22, 1.04, 0.53), 0.13, 0.13, 0.03, "amber_dim", "pavois", 12, rot=(math.pi / 2, 0.0, 0.0))
    for i in range(8):
        a = 2.0 * math.pi * i / 8
        m.box((0.22 + 0.20 * math.cos(a), 1.04 + 0.20 * math.sin(a), 0.53), (0.05, 0.05, 0.02), "brass", "pavois")
    # Masse courte (côté −Z)
    m.limb((0.16, 0.95, -0.40), (0.16, 1.45, -0.40), 0.03, "iron_dark", "masse", 8)
    m.sphere((0.16, 1.50, -0.40), (0.11, 0.11, 0.11), "iron", "masse", 10, 6)
    # Tête plate, double regard
    m.box((0.0, 1.60, 0.0), (0.34, 0.24, 0.34), "bronze", "tete", taper=0.9)
    m.box((0.0, 1.74, 0.0), (0.40, 0.05, 0.40), "bronze_dark", "tete")
    for z in (-0.07, 0.07):
        m.sphere((0.17, 1.61, z), (0.03, 0.03, 0.03), "eye_glow", "yeux", 6, 4)
    return m


def build_colosse() -> Mesh:
    """Colosse d'Airain : géant de bronze à fournaise ventrale et poings-marteaux (≈ 3,6 m)."""
    m = Mesh()
    for z in (-0.48, 0.48):
        m.box((0.10, 0.16, z), (0.86, 0.32, 0.56), "bronze_dark", "pieds")
        m.limb((0.0, 0.30, z), (0.0, 1.00, z), 0.22, "iron", "jambes", 10)
        m.sphere((0.0, 1.02, z), (0.26, 0.26, 0.26), "bronze", "genoux", 10, 6)
        m.limb((0.0, 1.02, z), (0.0, 1.50, z * 0.9), 0.24, "bronze_dark", "jambes", 10)
    # Bassin et torse en cloche
    m.box((0.0, 1.60, 0.0), (1.10, 0.30, 1.30), "bronze_dark", "bassin")
    m.cylinder((0.0, 2.30, 0.0), 0.72, 0.92, 1.20, "bronze", "torse", 18)
    m.cylinder((0.0, 2.92, 0.0), 0.94, 0.94, 0.10, "bronze_dark", "torse", 18)
    for y in (1.84, 2.36):
        m.cylinder((0.0, y, 0.0), 0.88, 0.88, 0.06, "bronze_dark", "cercles", 18)
    # Fournaise ventrale (grille et cœur incandescent)
    m.sphere((0.66, 2.20, 0.0), (0.18, 0.34, 0.36), "furnace", "fournaise", 12, 7)
    for z in (-0.20, -0.07, 0.07, 0.20):
        m.box((0.80, 2.20, z), (0.05, 0.62, 0.04), "iron_dark", "grille")
    # Cheminées dorsales
    for z in (-0.32, 0.32):
        m.cylinder((-0.62, 3.20, z), 0.12, 0.10, 0.70, "iron", "cheminees", 10)
        m.cylinder((-0.62, 3.58, z), 0.14, 0.14, 0.08, "iron_dark", "cheminees", 10)
    # Bras massifs et poings-marteaux
    for z in (-1.04, 1.04):
        m.sphere((0.0, 2.80, z * 0.92), (0.36, 0.32, 0.34), "bronze_dark", "epaules", 12, 7)
        m.limb((0.0, 2.72, z), (0.30, 2.00, z * 1.05), 0.20, "iron", "bras", 10)
        m.sphere((0.30, 2.00, z * 1.05), (0.20, 0.20, 0.20), "bronze", "coudes", 10, 6)
        m.limb((0.30, 2.00, z * 1.05), (0.50, 1.30, z * 1.05), 0.22, "bronze", "bras", 10)
        m.box((0.54, 1.12, z * 1.05), (0.52, 0.46, 0.50), "iron_dark", "poings")
        m.box((0.54, 1.12, z * 1.05), (0.56, 0.12, 0.54), "brass", "poings")
    # Tête-casque, regard en fente
    m.cylinder((0.0, 3.06, 0.0), 0.22, 0.24, 0.16, "iron", "cou", 12)
    m.box((0.04, 3.32, 0.0), (0.56, 0.46, 0.56), "bronze", "tete", taper=0.82)
    m.box((0.04, 3.58, 0.0), (0.34, 0.10, 0.62), "bronze_dark", "tete")
    m.box((0.30, 3.34, 0.0), (0.04, 0.07, 0.40), "eye_glow", "regard")
    m.box((0.30, 3.22, 0.0), (0.05, 0.03, 0.30), "iron_dark", "tete")
    return m


# ---------------------------------------------------------------------------
# Collectibles et objectif
# ---------------------------------------------------------------------------

def build_ambre() -> Mesh:
    """Éclat d'ambre : grappe de cristaux translucides lumineux sur une gangue de pierre."""
    m = Mesh()
    m.sphere((0.0, 0.06, 0.0), (0.18, 0.07, 0.16), "stone_dark", "gangue", 10, 5)
    for x, z, h, r, tilt in ((0.0, 0.0, 0.62, 0.11, 0.0), (0.09, 0.05, 0.40, 0.08, 0.35), (-0.08, -0.04, 0.44, 0.08, -0.4),
                             (0.02, -0.09, 0.32, 0.06, -0.3)):
        m.cylinder((x, 0.08 + h * 0.36, z), r, r * 0.9, h * 0.72, "amber", "cristaux", 6, rot=(tilt * 0.6, 0.0, tilt))
        m.cone((x - math.sin(tilt) * h * 0.38, 0.08 + h * 0.72 + h * 0.12, z), r * 0.9, h * 0.26, "amber", "cristaux", 6,
               rot=(tilt * 0.6, 0.0, tilt))
    return m


def build_braise() -> Mesh:
    """Braise ardente : pot de terre cuite cerclé dont s'échappent des braises."""
    m = Mesh()
    m.cylinder((0.0, 0.18, 0.0), 0.15, 0.20, 0.30, "clay", "pot", 12)
    m.cylinder((0.0, 0.36, 0.0), 0.20, 0.17, 0.08, "clay_dark", "pot", 12)
    m.cylinder((0.0, 0.20, 0.0), 0.205, 0.205, 0.04, "iron", "cercle", 12)
    m.sphere((0.0, 0.42, 0.0), (0.15, 0.08, 0.15), "ember", "braises", 10, 6)
    m.sphere((0.03, 0.50, 0.02), (0.06, 0.09, 0.06), "flame", "flamme", 8, 5)
    for z in (-0.21, 0.21):
        m.limb((0.0, 0.30, z), (0.0, 0.46, z * 1.2), 0.018, "iron", "anses", 6)
    return m


def build_pain() -> Mesh:
    """Miche de pain dorée, grignes croisées."""
    m = Mesh()
    m.sphere((0.0, 0.14, 0.0), (0.24, 0.14, 0.18), "bread", "miche", 12, 7)
    for i in range(3):
        m.box((-0.10 + i * 0.10, 0.27, 0.0), (0.03, 0.02, 0.22), "bread_dark", "grignes", rot=(0.0, 0.5, 0.0))
    return m


def build_phare() -> Mesh:
    """Phare : socle de pierre, colonne, vasque de bronze (la flamme est dessinée par le jeu)."""
    m = Mesh()
    m.cylinder((0.0, 0.20, 0.0), 0.80, 0.90, 0.40, "stone_dark", "socle", 12)
    m.cylinder((0.0, 0.50, 0.0), 0.62, 0.70, 0.20, "stone", "socle", 12)
    m.cylinder((0.0, 1.70, 0.0), 0.34, 0.42, 2.20, "stone", "colonne", 12)
    for y in (0.95, 1.70, 2.45):
        m.cylinder((0.0, y, 0.0), 0.43, 0.43, 0.08, "bronze_dark", "colonne", 12)
    m.cylinder((0.0, 2.92, 0.0), 0.36, 0.70, 0.36, "bronze", "vasque", 14)
    m.cylinder((0.0, 3.11, 0.0), 0.74, 0.74, 0.05, "bronze_dark", "vasque", 14)
    m.sphere((0.0, 3.06, 0.0), (0.56, 0.10, 0.56), "coal", "charbon", 12, 5)
    for i in range(4):
        a = math.pi / 4 + i * math.pi / 2
        m.limb((0.68 * math.cos(a), 3.10, 0.68 * math.sin(a)), (0.82 * math.cos(a), 3.40, 0.82 * math.sin(a)), 0.03, "bronze", "griffes", 6)
    return m


# ---------------------------------------------------------------------------
# Décor
# ---------------------------------------------------------------------------

def build_caisse(heavy: bool) -> Mesh:
    m = Mesh()
    wood = "wood_dark" if heavy else "wood"
    m.box((0.0, 0.5, 0.0), (0.96, 0.96, 1.16), wood, "planches")
    # Montants et traverse diagonale
    for x in (-0.46, 0.46):
        for z in (-0.56, 0.56):
            m.box((x, 0.5, z), (0.08, 1.0, 0.08), "wood_dark" if not heavy else "iron", "montants")
    m.box((0.0, 0.5, 0.585), (1.10, 0.10, 0.03), "wood_dark", "traverse", rot=(0.0, 0.0, 0.78))
    if heavy:
        for y in (0.12, 0.88):
            m.box((0.0, y, 0.0), (1.0, 0.08, 1.2), "iron", "cerclage")
        for x in (-0.3, 0.3):
            for y in (0.12, 0.88):
                m.sphere((x, y, 0.6), (0.035, 0.035, 0.02), "iron_dark", "rivets", 6, 4)
    return m


def build_maison() -> Mesh:
    """Maison de pêcheur sur pilotis : murs blanchis, toit plat en terrasse, auvent de toile."""
    m = Mesh()
    for x in (-1.3, 0.0, 1.3):
        for z in (-1.1, 1.1):
            m.limb((x, 0.0, z), (x, 0.9, z), 0.08, "wood_dark", "pilotis", 6)
    m.box((0.0, 0.95, 0.0), (3.0, 0.12, 2.6), "wood", "plancher")
    m.box((0.0, 2.0, -0.1), (2.6, 2.0, 2.2), "whitewash", "murs")
    m.box((0.0, 3.04, -0.1), (2.8, 0.10, 2.4), "clay", "toit")
    m.box((0.0, 3.18, -0.1), (2.8, 0.18, 0.10), "whitewash", "toit")
    m.box((0.4, 1.60, 1.01), (0.62, 1.20, 0.06), "teal_dark", "porte")
    m.box((-0.75, 2.20, 1.01), (0.5, 0.46, 0.05), "teal", "volets")
    m.box((-0.75, 2.20, 1.04), (0.06, 0.46, 0.03), "wood_dark", "volets")
    m.box((0.2, 2.75, 1.3), (2.2, 0.05, 0.8), "canvas_red", "auvent", rot=(0.35, 0.0, 0.0))
    for x in (-0.85, 1.25):
        m.limb((x, 1.0, 1.65), (x, 2.62, 1.65), 0.035, "wood", "auvent", 6)
    # Échelle d'accès
    for z in (1.30, 1.62):
        m.limb((1.6, 0.0, z), (1.45, 1.0, z), 0.025, "wood", "echelle", 5)
    for i in range(4):
        m.limb((1.58 - i * 0.04, 0.2 + i * 0.22, 1.30), (1.58 - i * 0.04, 0.2 + i * 0.22, 1.62), 0.02, "wood", "echelle", 5)
    # Jarres sur le toit-terrasse
    m.cylinder((0.9, 3.36, -0.6), 0.14, 0.11, 0.30, "clay", "toit", 10)
    return m


def build_olivier() -> Mesh:
    m = Mesh()
    m.limb((0.0, 0.0, 0.0), (0.18, 1.2, 0.05), 0.20, "bark", "tronc", 8)
    m.limb((0.18, 1.2, 0.05), (-0.1, 2.0, -0.05), 0.14, "bark", "tronc", 8)
    m.limb((0.18, 1.2, 0.05), (0.7, 1.9, 0.2), 0.11, "bark", "branches", 7)
    for (x, y, z, sx, sy, sz, mat) in ((0.0, 2.25, 0.0, 0.95, 0.50, 0.85, "olive"), (0.65, 2.05, 0.25, 0.65, 0.40, 0.60, "olive_dark"),
                                       (-0.55, 2.15, -0.2, 0.60, 0.38, 0.55, "olive_light"), (0.2, 2.62, -0.1, 0.55, 0.32, 0.50, "olive")):
        m.sphere((x, y, z), (sx, sy, sz), mat, "feuillage", 11, 6)
    return m


def build_cedre() -> Mesh:
    """Cèdre : étages de feuillage plats et larges sur un tronc rougeâtre."""
    m = Mesh()
    m.limb((0.0, 0.0, 0.0), (0.0, 3.6, 0.0), 0.26, "bark_red", "tronc", 9)
    for i, (y, r) in enumerate(((1.6, 1.55), (2.35, 1.25), (3.05, 0.95), (3.65, 0.6))):
        mat = "cedar_dark" if i % 2 == 0 else "cedar"
        m.cylinder((0.0, y, 0.0), r, r * 0.55, 0.32, mat, "etages", 12)
        m.sphere((0.0, y + 0.14, 0.0), (r * 0.55, 0.16, r * 0.55), mat, "etages", 10, 4)
    return m


def build_buisson() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.30, 0.0), (0.55, 0.36, 0.50), "olive_dark", "buisson", 11, 7)
    m.sphere((0.38, 0.28, 0.12), (0.36, 0.28, 0.34), "olive", "buisson", 9, 6)
    m.sphere((-0.34, 0.26, -0.10), (0.34, 0.25, 0.32), "olive_light", "buisson", 9, 6)
    for (x, z) in ((0.2, 0.42), (-0.25, 0.38), (0.45, 0.2)):
        m.sphere((x, 0.42, z), (0.05, 0.05, 0.05), "berry", "baies", 6, 4)
    return m


def build_rocher() -> Mesh:
    m = Mesh()
    rng = random.Random(11)
    for i, (x, y, z, sx, sy, sz) in enumerate(((0.0, 0.34, 0.0, 0.86, 0.42, 0.68), (-0.42, 0.26, 0.18, 0.48, 0.30, 0.44),
                                               (0.46, 0.30, -0.12, 0.52, 0.34, 0.42), (0.10, 0.62, 0.10, 0.46, 0.28, 0.40))):
        m.sphere((x, y, z), (sx, sy, sz), "rock" if i % 2 == 0 else "rock_dark", "rocher", 9, 6,
                 rot=(rng.uniform(-0.15, 0.15), rng.uniform(0, 3.14), rng.uniform(-0.15, 0.15)))
    return m


def build_jarre() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.40, 0.0), (0.28, 0.36, 0.28), "clay", "panse", 12, 8)
    m.cylinder((0.0, 0.80, 0.0), 0.10, 0.13, 0.16, "clay", "col", 10)
    m.cylinder((0.0, 0.90, 0.0), 0.15, 0.15, 0.04, "clay_dark", "col", 10)
    m.cylinder((0.0, 0.42, 0.0), 0.285, 0.285, 0.05, "clay_dark", "frise", 12)
    for z in (-0.16, 0.16):
        m.limb((0.0, 0.76, z * 0.6), (0.0, 0.60, z * 1.3), 0.025, "clay", "anses", 6)
    return m


def build_lanterne() -> Mesh:
    m = Mesh()
    m.cylinder((0.0, 0.05, 0.0), 0.20, 0.24, 0.10, "stone_dark", "socle", 8)
    m.limb((0.0, 0.08, 0.0), (0.0, 1.55, 0.0), 0.045, "wood_dark", "poteau", 6)
    m.limb((0.0, 1.50, 0.0), (0.28, 1.50, 0.0), 0.025, "iron", "potence", 6)
    m.limb((0.28, 1.50, 0.0), (0.28, 1.40, 0.0), 0.01, "iron", "potence", 4)
    m.box((0.28, 1.25, 0.0), (0.18, 0.24, 0.18), "lantern_glass", "verre")
    m.box((0.28, 1.39, 0.0), (0.22, 0.04, 0.22), "iron_dark", "cadre", taper=0.6)
    m.box((0.28, 1.12, 0.0), (0.20, 0.03, 0.20), "iron_dark", "cadre")
    m.sphere((0.28, 1.24, 0.0), (0.04, 0.06, 0.04), "flame", "flamme", 6, 4)
    return m


def build_filet() -> Mesh:
    """Séchoir à filets : deux perches, filet tendu, flotteurs."""
    m = Mesh()
    for x in (-0.9, 0.9):
        m.limb((x, 0.0, 0.0), (x, 1.7, 0.0), 0.04, "wood", "perches", 6)
    m.limb((-0.9, 1.6, 0.0), (0.9, 1.6, 0.0), 0.02, "rope", "corde", 5)
    m.box((0.0, 1.05, 0.0), (1.7, 1.05, 0.02), "net", "filet", rot=(0.0, 0.0, 0.0))
    for i in range(5):
        m.sphere((-0.72 + i * 0.36, 0.55, 0.02), (0.05, 0.05, 0.05), "canvas_red", "flotteurs", 6, 4)
    return m


def build_barque() -> Mesh:
    m = Mesh()
    m.box((0.0, 0.30, 0.0), (2.6, 0.36, 0.95), "wood", "coque", taper=1.18)
    m.box((1.35, 0.42, 0.0), (0.4, 0.30, 0.70), "wood", "coque", rot=(0.0, 0.0, 0.45), taper=0.4)
    m.box((-1.30, 0.42, 0.0), (0.3, 0.30, 0.80), "wood", "coque", rot=(0.0, 0.0, -0.35), taper=0.6)
    m.box((0.0, 0.50, 0.0), (2.4, 0.05, 1.10), "teal", "liseret")
    m.box((0.0, 0.40, 0.0), (0.18, 0.05, 0.9), "wood_dark", "banc")
    m.limb((0.2, 0.45, 0.3), (-0.9, 0.62, 0.75), 0.025, "wood_dark", "rame", 5)
    return m


def build_chevre() -> Mesh:
    m = Mesh()
    m.sphere((0.0, 0.62, 0.0), (0.42, 0.24, 0.22), "goat", "corps", 12, 7)
    m.limb((0.30, 0.70, 0.0), (0.44, 0.92, 0.0), 0.09, "goat", "cou", 7)
    m.sphere((0.52, 0.96, 0.0), (0.13, 0.10, 0.09), "goat", "tete", 10, 6)
    m.sphere((0.64, 0.92, 0.0), (0.06, 0.05, 0.05), "goat_dark", "museau", 6, 4)
    m.limb((0.60, 0.86, 0.0), (0.60, 0.76, 0.0), 0.025, "goat_dark", "barbiche", 5)
    for z in (-0.05, 0.05):
        m.limb((0.48, 1.04, z), (0.36, 1.18, z * 2.2), 0.022, "horn", "cornes", 5)
        m.sphere((0.58, 1.0, z * 1.2), (0.018, 0.018, 0.018), "black", "yeux", 5, 3)
    for x in (-0.28, 0.26):
        for z in (-0.12, 0.12):
            m.limb((x, 0.46, z), (x, 0.0, z), 0.04, "goat_dark", "pattes", 6)
    m.limb((-0.40, 0.70, 0.0), (-0.50, 0.80, 0.0), 0.03, "goat", "queue", 5)
    return m


def build_ruine() -> Mesh:
    """Fragment d'arche moussue des anciens bâtisseurs de l'archipel."""
    m = Mesh()
    for x in (-1.0, 1.0):
        m.box((x, 1.1, 0.0), (0.55, 2.2, 0.55), "stone", "piliers", taper=0.92)
        m.box((x, 0.1, 0.0), (0.75, 0.2, 0.75), "stone_dark", "piliers")
    m.box((0.0, 2.35, 0.0), (2.8, 0.35, 0.6), "stone", "linteau")
    m.box((-0.6, 2.60, 0.0), (1.2, 0.18, 0.5), "moss", "mousse")
    m.sphere((1.0, 2.2, 0.28), (0.2, 0.35, 0.05), "moss", "mousse", 8, 5)
    m.box((1.6, 0.18, 0.4), (0.7, 0.36, 0.45), "stone_dark", "eboulis", rot=(0.0, 0.4, 0.2))
    return m


def build_champignon() -> Mesh:
    m = Mesh()
    for (x, z, h, r) in ((0.0, 0.0, 0.42, 0.22), (0.22, 0.1, 0.26, 0.13), (-0.16, -0.12, 0.20, 0.10)):
        m.cylinder((x, h * 0.5, z), r * 0.32, r * 0.28, h, "mushroom_stem", "pieds", 8)
        m.sphere((x, h, z), (r, r * 0.55, r), "mushroom_cap", "chapeaux", 10, 5)
        m.sphere((x + r * 0.4, h + r * 0.35, z), (r * 0.15, r * 0.08, r * 0.15), "whitewash", "points", 6, 3)
    return m


def build_cheminee() -> Mesh:
    """Cheminée de fonderie en briques, cerclée de fer, gueule rougeoyante."""
    m = Mesh()
    m.box((0.0, 0.8, 0.0), (2.2, 1.6, 2.2), "brick", "base")
    m.box((0.0, 0.65, 1.11), (0.9, 0.8, 0.05), "furnace", "gueule")
    m.cylinder((0.0, 4.2, 0.0), 0.75, 0.55, 5.2, "brick", "fut", 12)
    for y in (2.6, 4.2, 5.8):
        m.cylinder((0.0, y, 0.0), 0.78 - (y - 2.6) * 0.06, 0.78 - (y - 2.6) * 0.06, 0.12, "iron", "cercles", 12)
    m.cylinder((0.0, 6.85, 0.0), 0.62, 0.62, 0.15, "iron_dark", "couronne", 12)
    m.sphere((0.0, 6.95, 0.0), (0.42, 0.06, 0.42), "furnace", "lueur", 10, 3)
    return m


def build_enclume() -> Mesh:
    m = Mesh()
    m.cylinder((0.0, 0.25, 0.0), 0.30, 0.24, 0.50, "wood_dark", "billot", 10)
    m.box((0.0, 0.56, 0.0), (0.30, 0.14, 0.22), "iron_dark", "enclume", taper=0.8)
    m.box((0.0, 0.70, 0.0), (0.62, 0.14, 0.24), "iron", "enclume")
    m.cone((0.40, 0.70, 0.0), 0.08, 0.30, "iron", "bigorne", 8, rot=(0.0, 0.0, -math.pi / 2))
    return m


def build_engrenage() -> Mesh:
    """Grande roue dentée dressée, à demi enfoncée dans le sol."""
    m = Mesh()
    m.cylinder((0.0, 1.0, 0.0), 1.0, 1.0, 0.22, "bronze_dark", "roue", 20, rot=(math.pi / 2, 0.0, 0.0))
    m.cylinder((0.0, 1.0, 0.0), 0.30, 0.30, 0.30, "brass", "moyeu", 12, rot=(math.pi / 2, 0.0, 0.0))
    for i in range(14):
        a = 2.0 * math.pi * i / 14
        m.box((1.08 * math.cos(a), 1.0 + 1.08 * math.sin(a), 0.0), (0.22, 0.22, 0.22), "bronze_dark", "dents", rot=(0.0, 0.0, a))
    for i in range(4):
        a = math.pi / 4 + i * math.pi / 2
        m.limb((0.0, 1.0, 0.0), (0.85 * math.cos(a), 1.0 + 0.85 * math.sin(a), 0.0), 0.06, "bronze", "rayons", 6)
    return m


BUILDERS = {
    "lio": build_lio,
    "borka": build_borka,
    "automate": build_automate,
    "gardien": build_gardien,
    "colosse": build_colosse,
    "ambre": build_ambre,
    "braise": build_braise,
    "pain": build_pain,
    "phare": build_phare,
    "caisse": lambda: build_caisse(False),
    "caisse_fer": lambda: build_caisse(True),
    "maison": build_maison,
    "olivier": build_olivier,
    "cedre": build_cedre,
    "buisson": build_buisson,
    "rocher": build_rocher,
    "jarre": build_jarre,
    "lanterne": build_lanterne,
    "filet": build_filet,
    "barque": build_barque,
    "chevre": build_chevre,
    "ruine": build_ruine,
    "champignon": build_champignon,
    "cheminee": build_cheminee,
    "enclume": build_enclume,
    "engrenage": build_engrenage,
}


# ---------------------------------------------------------------------------
# Export OBJ / MTL
# ---------------------------------------------------------------------------

def write_mtl(path: str) -> None:
    with open(path, "w", encoding="utf-8") as f:
        f.write("# Matériaux générés par gen_models.py — Ambre & Airain\n")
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
                s = mat.emissive_strength
                f.write(f"Ke {er * s:.5f} {eg * s:.5f} {eb * s:.5f}\n")


def write_obj(path: str, mesh: Mesh, mtl_name: str) -> None:
    with open(path, "w", encoding="utf-8") as f:
        f.write("# Modèle généré par gen_models.py — Ambre & Airain\n")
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
    used = set()
    meshes = {}
    for name, builder in BUILDERS.items():
        meshes[name] = builder()
        used.update(face.material for face in meshes[name].faces)
    missing = sorted(used - MATERIALS.keys())
    if missing:
        raise SystemExit(f"matériaux non définis : {', '.join(missing)}")
    write_mtl(os.path.join(out, "ambre.mtl"))
    total_faces = 0
    for name, mesh in meshes.items():
        write_obj(os.path.join(out, f"{name}.obj"), mesh, "ambre.mtl")
        total_faces += len(mesh.faces)
        print(f"  {name:11s} {len(mesh.faces):5d} faces")
    print(f"→ {len(meshes)} modèles, {total_faces} faces dans {out}")


if __name__ == "__main__":
    main()
