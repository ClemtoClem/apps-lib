#!/usr/bin/env python3
"""Karts : squelette commun, une peau, une entité, un objet et une icône par couleur."""
import json
import math
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
COLOURS = {
    "red": ((206, 48, 44), "vanilla:red_dye"),
    "blue": ((46, 98, 206), "vanilla:blue_dye"),
    "yellow": ((236, 184, 40), "vanilla:yellow_dye"),
    "green": ((58, 158, 72), "vanilla:green_dye"),
}
SIZE = (128, 128)
DARK, SEAT, METAL, TYRE = (44, 47, 54), (62, 60, 66), (138, 144, 154), (30, 31, 35)

# Le pilote assis (peau du joueur, 16 unités par bloc) : hanches en HIP, 16 de large aux bras,
# cuisses à ±2 autour des hanches, pieds 10,5 devant, dos 2 derrière, tête à partir de 10 au-dessus.
# Le baquet est dessiné autour de lui ; `kSeat` (src/main.cpp) l'y place.
HIP = (8, -4)  # hauteur, profondeur

# nom, coin, taille, matière ; avant vers +z. Les pièces de même taille et matière partagent leur texture.
PARTS = [
    ("chassis", (-6, 2, -18), (12, 2, 32), "dark"),
    ("cushion", (-5, 4, HIP[1] - 3), (10, HIP[0] - 6, 7), "seat"),
    ("back", (-5, HIP[0] - 2, HIP[1] - 4.5), (10, 12, 2), "seat"),
    ("pod_left", (-11, 3, -7), (5, 5, 14), "paint"),
    ("pod_right", (6, 3, -7), (5, 5, 14), "paint"),
    ("cowl", (-6, 4, 8), (12, 7, 6), "paint"),
    ("nose", (-5, 3, 14), (10, 5, 5), "paint"),
    ("bumper", (-9, 2, 19), (18, 3, 2), "metal"),
    ("column", (-1, 11, HIP[1] + 11), (2, 4, 3), "metal"),
    ("wheel", (-6, HIP[0] + 4, HIP[1] + 10), (12, 6, 1), "wheel"),
    ("axle_front", (-10, 3, 11.5), (20, 1, 2), "metal"),
    ("engine", (-7, 4, -18), (14, 8, 8), "engine"),
    ("exhaust_left", (-5, 6, -21), (2, 2, 3), "metal"),
    ("exhaust_right", (3, 6, -21), (2, 2, 3), "metal"),
    ("post_left", (-8, 12, -17), (1, 8, 3), "metal"),
    ("post_right", (7, 12, -17), (1, 8, 3), "metal"),
    ("wing", (-12, 20, -20), (24, 1, 6), "paint"),
    ("plate_left", (-13, 18, -20), (1, 4, 6), "paint"),
    ("plate_right", (12, 18, -20), (1, 4, 6), "paint"),
    ("axle_rear", (-10, 3.5, -14), (20, 1, 2), "metal"),
    ("mirror_left", (-9, 13, 8), (2, 2, 1), "metal"),
    ("mirror_right", (7, 13, 8), (2, 2, 1), "metal"),
    ("splitter", (-10, 1.5, 15), (20, 1, 5), "dark"),
]
# Roues : nom, coin, largeur, diamètre. Trois boîtes croisées en font un octogone, qui tourne sans cogner.
WHEELS = [
    ("tyre_front_left", (-13, 0, 9), 4, 7),
    ("tyre_front_right", (9, 0, 9), 4, 7),
    ("tyre_rear_left", (-14, 0, -17), 5, 8),
    ("tyre_rear_right", (9, 0, -17), 5, 8),
]
# (retrait en largeur, hauteur, profondeur), en part du diamètre : largeurs différentes, flancs jamais confondus.
TREADS = [(0, 1.0, 0.42), (0.2, 0.42, 1.0), (0.1, 0.8, 0.8)]
HUB = 3


def rounded(corner, width, size):
    """Boîtes d'une roue : place réelle, taille du dépliage (texture commune aux trois)."""
    x, y, z = corner
    return [((x + inset / 2, y + size * (1 - h) / 2, z + size * (1 - d) / 2), (width - inset, size * h, size * d)) for inset, h, d in TREADS]


# Comportement routier : tout est lu par le moteur du jeu (« vehicle » de l'entité, plugins/README.md).
VEHICLE = {
    "wheels": [
        {"part": "tyre_front_left", "steered": True, "driven": False},
        {"part": "tyre_front_right", "steered": True, "driven": False},
        {"part": "tyre_rear_left", "steered": False, "driven": True},
        {"part": "tyre_rear_right", "steered": False, "driven": True},
    ],
    "engine": {"topSpeed": 15, "reverseSpeed": 5, "acceleration": 9, "braking": 22, "coasting": 5},
    "steering": {"angle": 30, "response": 7, "highSpeed": 0.6, "part": "wheel"},
    "tyres": {"grip": 1.5, "drift": 0.3},
    "suspension": {"frequency": 2.6, "damping": 0.45, "travel": 0.15},
    "chassis": {"centreOfMass": [0, 0.35, 0.1], "size": [1.7, 1, 2.5], "clearance": 0.12, "maxTilt": 60, "slopeEffect": 0.35, "stepHeight": 0.6},
}
COLLISION = (1.7, 1.0, 1.7)


def tyres():
    """Un dépliage par taille de pneu et de moyeu."""
    return [(n, corner, (width, size, size), "tyre") for n, corner, width, size in WHEELS] + [(n, corner, (width, HUB, HUB), "metal") for n, corner, width, size in WHEELS]


def wheel_boxes(corner, width, size):
    """Le pneu, puis le moyeu qui dépasse un peu de chaque côté."""
    x, y, z = corner
    boxes = [{"from": list(b), "size": list(s), "uv": list(UV[(width, size, size), "tyre"])} for b, s in rounded(corner, width, size)]
    hub = [x - 0.15, y + (size - HUB) / 2, z + (size - HUB) / 2]
    return boxes + [{"from": hub, "size": [width + 0.3, HUB, HUB], "uv": list(UV[(width, HUB, HUB), "metal"])}]


def unfold():
    """Place de chaque dépliage dans la texture : rangées, des plus hauts aux plus bas."""
    places, x, y, row = {}, 0, 0, 0
    for size, stuff in sorted({(p[2], p[3]) for p in PARTS + tyres()}, key=lambda k: (-(k[0][1] + k[0][2]), k)):
        w, h = math.ceil(2 * (size[0] + size[2])), math.ceil(size[1] + size[2])
        if x + w > SIZE[0]:
            x, y, row = 0, y + row, 0
        places[size, stuff] = (x, y)
        x, row = x + w, max(row, h)
    assert y + row <= SIZE[1], "texture trop petite"
    return places


UV = unfold()


def faces(uv, size):
    (u, v), (w, h, d) = uv, size
    return {
        "left": (u, v + d, d, h), "front": (u + d, v + d, w, h), "right": (u + d + w, v + d, d, h),
        "rear": (u + 2 * d + w, v + d, w, h), "top": (u + d, v, w, d), "bottom": (u + d + w, v, w, d),
    }


def shade(c, k):
    return tuple(max(0, min(255, round(x * k))) for x in c) + (255,)


def skin(colour):
    img = Image.new("RGBA", SIZE, (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    light = {"top": 1.08, "front": 1.0, "rear": 0.85, "left": 0.92, "right": 0.92, "bottom": 0.55}
    for name, _, size, stuff in PARTS + tyres():
        uv = UV[size, stuff]
        base = {"paint": colour, "dark": DARK, "seat": SEAT, "metal": METAL, "engine": METAL, "wheel": DARK, "tyre": TYRE}[stuff]
        for face, (x, y, w, h) in faces(uv, size).items():
            draw.rectangle([x, y, x + w - 1, y + h - 1], fill=shade(base, light[face]))
            if stuff == "wheel" and face in ("front", "rear"):  # couronne ajourée, moyeu et branches
                draw.rectangle([x + 1, y + 1, x + w - 2, y + h - 2], fill=(0, 0, 0, 0))
                draw.rectangle([x + 1, y + 2, x + w - 2, y + 3], fill=shade(METAL, 0.8))
                draw.rectangle([x + w // 2 - 1, y + 2, x + w // 2, y + h - 1], fill=shade(colour, 1))
            if stuff == "seat" and w > 4 and h > 4:  # coutures
                for k in (x + 2, x + w - 3):
                    draw.line([k, y, k, y + h - 1], fill=shade(colour, 0.85))
            if w > 2 and h > 2 and stuff not in ("dark", "seat", "wheel"):
                draw.line([x, y + h - 1, x + w - 1, y + h - 1], fill=shade(base, light[face] * 0.8))
            if stuff == "engine" and face in ("rear", "top"):
                for k in range(1, h, 2):
                    draw.line([x + 1, y + k, x + w - 2, y + k], fill=shade(DARK, 1))
            if name == "nose" and face == "front":  # phares
                for k in (x + 1, x + w - 3):
                    draw.rectangle([k, y + 1, k + 1, y + 1], fill=(255, 240, 180, 255))
            if name in ("cowl", "nose") and face == "top":  # bande blanche
                draw.rectangle([x + w // 2 - 1, y, x + w // 2, y + h - 1], fill=(238, 238, 234, 255))
    return img


def icon(colour):
    img = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    draw.rectangle([1, 8, 14, 10], fill=shade(colour, 1))
    draw.rectangle([9, 6, 13, 8], fill=shade(colour, 1.12))
    draw.rectangle([1, 4, 4, 4], fill=shade(colour, 0.85))
    draw.rectangle([3, 5, 3, 7], fill=shade(METAL, 1))
    draw.rectangle([5, 5, 6, 8], fill=shade(DARK, 1.2))
    draw.line([8, 5, 9, 7], fill=shade(DARK, 1.6))
    for x in (2, 10):
        draw.rectangle([x, 10, x + 3, 13], fill=shade(TYRE, 1))
        draw.rectangle([x + 1, 11, x + 2, 12], fill=shade(METAL, 1))
    return img


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, ensure_ascii=False, indent="\t") + "\n", encoding="utf-8")


def main():
    write(ROOT / "templates/rigs/kart.json", {
        "type": "rig_template", "id": "kart", "format": "rig", "textureSize": list(SIZE),
        "parts": [{"name": n, "pivot": [0, 0, 0], "boxes": [{"from": list(a), "size": list(s), "uv": list(UV[s, m])}]} for n, a, s, m in PARTS]
        + [{"name": n, "pivot": [a[0] + w / 2, a[1] + d / 2, a[2] + d / 2],
            "boxes": wheel_boxes(a, w, d)} for n, a, w, d in WHEELS],
    })
    items, recipes = [], []
    for colour, (rgb, dye) in COLOURS.items():
        ident = f"kart_{colour}"
        (ROOT / "textures/entities/kart").mkdir(parents=True, exist_ok=True)
        (ROOT / "textures/items").mkdir(parents=True, exist_ok=True)
        skin(rgb).save(ROOT / f"textures/entities/kart/{colour}.png")
        icon(rgb).save(ROOT / f"textures/items/{ident}.png")
        write(ROOT / f"entities/{ident}.json", {
            "type": "interactive", "id": ident, "displayName": f"entity.karts.{ident}.name",
            "description": f"entity.karts.{ident}.description",
            "tags": ["vehicle"],
            "shape": {"type": "rig", "template": "karts:kart", "scale": 1.0, "yaw": 0.0},
            "assets": {"skins": [f"karts:entities/kart/{colour}"]},
            "collision": {"size": dict(zip("xyz", COLLISION)), "collider": list(COLLISION)},
            "physics": {"mass": 180, "maxSpeed": 30},
            "vehicle": VEHICLE,
            "controls": [{"id": "wheel", "part": "wheel", "label": "plugin.karts.control.wheel"}],
            "behaviors": [{"id": "karts:drive", "boost": 1.6}],
        })
        items.append({"type": "item", "id": ident, "displayName": f"item.karts.{ident}.name", "description": f"item.karts.{ident}.description",
                      "icon": f"karts:items/{ident}", "tags": ["tools"], "maxStack": 1, "onUse": "karts:place"})
        recipes.append({"type": "recipe", "id": ident, "category": "tools", "result": {"item": ident, "count": 1},
                        "pattern": ["D S", "III", "C C"],
                        "key": {"D": dye, "S": "vanilla:leather", "I": "vanilla:iron_ingot", "C": "vanilla:coal_block"}})
    write(ROOT / "items/karts.json", items)
    write(ROOT / "recipes/karts.json", recipes)


main()
