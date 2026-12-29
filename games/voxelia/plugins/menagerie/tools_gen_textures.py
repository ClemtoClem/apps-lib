#!/usr/bin/env python3
"""Génère les textures (skins des rigs + icônes d'objets) du cerf, du sanglier, de la chouette et du naturaliste."""
from pathlib import Path
from PIL import Image, ImageDraw
import random

ROOT = Path(__file__).resolve().parent / "textures"


def rects(uv, size):
    w, h, d = size
    u, v = uv
    return {
        "negx": (u, v + d, u + d, v + d + h),
        "posz": (u + d, v + d, u + d + w, v + d + h),
        "posx": (u + d + w, v + d, u + 2 * d + w, v + d + h),
        "negz": (u + 2 * d + w, v + d, u + 2 * d + 2 * w, v + d + h),
        "posy": (u + d, v, u + d + w, v + d),
        "negy": (u + d + w, v, u + d + 2 * w, v + d),
    }


def fill(img, box, color):
    u0, v0, u1, v1 = [int(round(x)) for x in box]
    ImageDraw.Draw(img).rectangle([u0, v0, max(u0, u1 - 1), max(v0, v1 - 1)], fill=color)


def speckle(img, box, color, n, seed):
    rnd = random.Random(seed)
    u0, v0, u1, v1 = [int(round(x)) for x in box]
    d = ImageDraw.Draw(img)
    for _ in range(n):
        x = rnd.randrange(u0, max(u0 + 1, u1))
        y = rnd.randrange(v0, max(v0 + 1, v1))
        d.point((x, y), fill=color)


def box(img, uv, size, base, *, top=None, bottom=None, front=None, back=None, side=None, mirror=False, seed=1):
    r = rects(uv, size)
    for k, c in r.items():
        fill(img, c, base)
    if top:
        fill(img, r["posy"], top)
    if bottom:
        fill(img, r["negy"], bottom)
    if front:
        fill(img, r["posz"], front)
    if back:
        fill(img, r["negz"], back)
    if side:
        fill(img, r["negx"], side)
        fill(img, r["posx"], side)
    speckle(img, r["posz"], tuple(max(0, x - 16) for x in base), 6, seed)
    return r


def deer(path):
    img = Image.new("RGBA", (64, 32), (0, 0, 0, 0))
    brown = (128, 86, 54, 255)
    dark = (100, 66, 42, 255)
    light = (186, 152, 112, 255)
    cream = (232, 220, 198, 255)
    # tête : face avant +Z avec yeux et nez
    r = box(img, (0, 0), (6, 6, 6), brown, top=dark, bottom=light, seed=1)
    f = r["posz"]
    fill(img, (f[0] + 1, f[1] + 2, f[0] + 2, f[1] + 3), (26, 22, 20, 255))
    fill(img, (f[2] - 2, f[1] + 2, f[2] - 1, f[1] + 3), (26, 22, 20, 255))
    fill(img, (f[0] + 2, f[1] + 4, f[0] + 4, f[1] + 5), light)
    # museau
    r = box(img, (24, 0), (4, 3, 3), (96, 66, 46, 255), bottom=light, seed=2)
    f = r["posz"]
    fill(img, (f[0] + 1, f[1], f[2] - 1, f[1] + 1), (34, 27, 24, 255))
    # oreilles (intérieur rose)
    r = box(img, (38, 0), (2, 4, 1), brown, seed=3)
    fill(img, (r["posz"][0], r["posz"][1] + 1, r["posz"][2], r["posz"][3] - 1), (176, 122, 116, 255))
    # bois clair
    box(img, (44, 0), (1, 5, 1), (214, 198, 162, 255), seed=4)
    # corps : taches claires sur le dos
    r = box(img, (24, 6), (6, 14, 8), brown, top=dark, bottom=light, seed=5)
    speckle(img, r["posz"], (156, 118, 78, 255), 14, 11)
    speckle(img, r["negz"], (156, 118, 78, 255), 10, 12)
    # cou
    box(img, (0, 12), (4, 8, 4), brown, bottom=light, seed=6)
    # queue : base brune, bout blanc
    r = box(img, (0, 24), (3, 5, 2), brown, bottom=cream, seed=7)
    for k in ("negx", "posz", "posx", "negz"):
        u0, v0, u1, v1 = r[k]
        fill(img, (u0, v1 - 2, u1, v1), cream)
    # pattes fines + sabots foncés
    r = box(img, (16, 12), (2, 7, 2), (112, 76, 50, 255), seed=8)
    for k in ("negx", "posz", "posx", "negz"):
        u0, v0, u1, v1 = r[k]
        fill(img, (u0, v1 - 1, u1, v1), (44, 36, 30, 255))
    img.save(path)


def boar(path):
    img = Image.new("RGBA", (64, 32), (0, 0, 0, 0))
    fur = (92, 72, 58, 255)
    dark = (62, 48, 40, 255)
    light = (138, 114, 92, 255)
    tusk = (238, 228, 200, 255)
    box(img, (0, 0), (7, 11, 7), fur, top=dark, bottom=light, seed=21)
    # tête large : yeux, groin
    r = box(img, (28, 0), (6, 6, 6), fur, top=dark, bottom=light, seed=22)
    f = r["posz"]
    fill(img, (f[0] + 1, f[1] + 2, f[0] + 2, f[1] + 3), (24, 20, 18, 255))
    fill(img, (f[2] - 2, f[1] + 2, f[2] - 1, f[1] + 3), (24, 20, 18, 255))
    fill(img, (f[0] + 2, f[1] + 4, f[0] + 4, f[1] + 5), (156, 118, 104, 255))
    # groin arrondi
    r = box(img, (52, 0), (4, 3, 2), (132, 96, 82, 255), seed=23)
    f = r["posz"]
    fill(img, (f[0] + 1, f[1] + 1, f[2] - 1, f[2] - 0), (56, 38, 34, 255))
    # défenses
    box(img, (52, 5), (1, 3, 1), tusk, seed=24)
    # oreilles
    box(img, (56, 5), (2, 3, 1), (84, 62, 50, 255), seed=25)
    # crête de soies sur le dos
    r = box(img, (0, 18), (2, 2, 8), (58, 44, 36, 255), top=(44, 34, 28, 255), seed=26)
    speckle(img, r["posz"], (108, 86, 68, 255), 12, 27)
    # pattes courtes + sabots
    r = box(img, (36, 12), (2, 4, 2), (78, 60, 48, 255), seed=28)
    for k in ("negx", "posz", "posx", "negz"):
        u0, v0, u1, v1 = r[k]
        fill(img, (u0, v1 - 1, u1, v1), (32, 26, 22, 255))
    # queue
    box(img, (44, 12), (1, 3, 1), dark, seed=29)
    img.save(path)


def owl(path):
    img = Image.new("RGBA", (64, 32), (0, 0, 0, 0))
    brown = (118, 88, 62, 255)
    dark = (82, 60, 44, 255)
    cream = (224, 206, 176, 255)
    amber = (244, 190, 54, 255)
    # corps : poitrine claire tachetée
    r = box(img, (0, 0), (6, 8, 5), brown, top=dark, seed=41)
    f = r["posz"]
    fill(img, (f[0] + 1, f[1] + 2, f[2] - 1, f[3]), cream)
    speckle(img, f, brown, 12, 42)
    # tête : disques faciaux clairs, grands yeux ambrés
    r = box(img, (22, 0), (6, 5, 5), brown, top=dark, seed=43)
    f = r["posz"]
    fill(img, (f[0] + 1, f[1] + 1, f[0] + 3, f[1] + 4), cream)
    fill(img, (f[2] - 3, f[1] + 1, f[2] - 1, f[1] + 4), cream)
    fill(img, (f[0] + 1, f[1] + 1, f[0] + 2, f[1] + 3), amber)
    fill(img, (f[2] - 2, f[1] + 1, f[2] - 1, f[1] + 3), amber)
    fill(img, (f[0] + 1, f[1] + 2, f[0] + 2, f[1] + 3), (22, 18, 16, 255))
    fill(img, (f[2] - 2, f[1] + 2, f[2] - 1, f[1] + 3), (22, 18, 16, 255))
    # ailes barrées
    r = box(img, (44, 0), (1, 6, 5), dark, seed=44)
    speckle(img, r["posz"], (142, 108, 76, 255), 10, 45)
    speckle(img, r["negx"], (142, 108, 76, 255), 8, 46)
    # queue barrée
    r = box(img, (0, 13), (4, 1, 4), dark, seed=47)
    for k in ("posz", "posy"):
        u0, v0, u1, v1 = r[k]
        for x in range(u0, u1, 2):
            fill(img, (x, v0, x + 1, v1), (150, 120, 88, 255))
    # toupets d'oreilles
    box(img, (16, 13), (2, 2, 1), dark, seed=48)
    # bec
    box(img, (22, 13), (1, 1, 2), (232, 176, 58, 255), seed=49)
    # serres
    box(img, (28, 13), (1, 2, 2), (226, 176, 64, 255), seed=50)
    img.save(path)



def ranger(path):
    img = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
    skin = (222, 178, 140, 255)
    tunic = (62, 104, 68, 255)
    cloak = (42, 78, 54, 255)
    pants = (94, 72, 52, 255)
    boot = (48, 36, 28, 255)
    hat = (70, 62, 42, 255)
    band = (148, 104, 54, 255)
    pack = (132, 94, 58, 255)
    # tête + visage
    r = box(img, (0, 0), (8, 8, 8), skin, top=(84, 58, 40, 255), seed=61)
    f = r["posz"]
    fill(img, (f[0] + 1, f[1] + 3, f[0] + 3, f[1] + 4), (48, 42, 36, 255))
    fill(img, (f[2] - 3, f[1] + 3, f[2] - 1, f[1] + 4), (48, 42, 36, 255))
    fill(img, (f[0] + 3, f[1] + 4, f[0] + 5, f[1] + 6), (190, 144, 108, 255))
    fill(img, (f[0] + 1, f[1] + 5, f[2] - 1, f[3]), (108, 78, 54, 255))  # barbe
    fill(img, (f[0] + 2, f[1] + 5, f[0] + 6, f[1] + 6), (150, 112, 78, 255))
    # chapeau : bord et calotte
    r = box(img, (0, 16), (10, 1, 10), hat, seed=62)
    r = box(img, (40, 16), (6, 2, 6), hat, seed=63)
    for k in ("negx", "posz", "posx", "negz"):
        u0, v0, u1, v1 = r[k]
        fill(img, (u0, v0 + 1, u1, v1 - 1), band)
    # tunique + ceinture
    r = box(img, (0, 32), (8, 12, 4), tunic, top=(50, 86, 56, 255), seed=64)
    for k in ("negx", "posz", "posx", "negz"):
        u0, v0, u1, v1 = r[k]
        fill(img, (u0, v1 - 4, u1, v1 - 3), (104, 72, 40, 255))
        fill(img, ((u0 + u1) // 2 - 1, v1 - 4, (u0 + u1) // 2 + 1, v1 - 2), (204, 174, 86, 255))
    # manches et mains
    r = box(img, (24, 32), (4, 12, 4), tunic, seed=65)
    for k in ("negx", "posz", "posx", "negz"):
        u0, v0, u1, v1 = r[k]
        fill(img, (u0, v1 - 3, u1, v1), skin)
    # jambes et bottes
    r = box(img, (40, 32), (4, 12, 4), pants, seed=66)
    for k in ("negx", "posz", "posx", "negz"):
        u0, v0, u1, v1 = r[k]
        fill(img, (u0, v1 - 4, u1, v1), boot)
    # cape et sac à dos
    r = box(img, (20, 48), (9, 12, 1), cloak, seed=67)
    speckle(img, r["posz"], (54, 92, 62, 255), 16, 68)
    r = box(img, (0, 48), (6, 8, 3), pack, top=(160, 118, 76, 255), seed=69)
    for k in ("negx", "posz", "posx", "negz"):
        u0, v0, u1, v1 = r[k]
        fill(img, (u0 + 1, v0 + 1, u1 - 1, v0 + 2), (86, 60, 38, 255))
    img.save(path)

def icon(path, fn, size=16):
    img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    fn(ImageDraw.Draw(img))
    img.save(path)


def item_icons(root):
    def venison(d):
        d.ellipse([3, 2, 13, 13], fill=(150, 48, 52, 255))
        d.ellipse([4, 3, 12, 11], fill=(190, 72, 74, 255))
        d.ellipse([6, 4, 10, 8], fill=(226, 128, 122, 255))
        d.line([4, 7, 12, 4], fill=(246, 228, 214, 255), width=1)
        d.ellipse([9, 9, 13, 13], fill=(246, 228, 214, 255))

    def cooked(d):
        d.ellipse([2, 3, 14, 13], fill=(92, 46, 26, 255))
        d.ellipse([3, 4, 13, 12], fill=(142, 78, 40, 255))
        d.ellipse([5, 5, 11, 10], fill=(176, 104, 56, 255))
        for x in (5, 8, 11):
            d.line([x, 5, x - 1, 10], fill=(86, 42, 24, 255))
        d.ellipse([11, 9, 14, 12], fill=(242, 224, 206, 255))

    def boar_meat(d):
        d.ellipse([3, 3, 13, 12], fill=(132, 56, 48, 255))
        d.ellipse([4, 4, 12, 11], fill=(172, 86, 70, 255))
        d.ellipse([6, 5, 10, 8], fill=(214, 136, 118, 255))
        d.line([4, 9, 12, 6], fill=(246, 228, 214, 255), width=1)

    def boar_cooked(d):
        d.ellipse([2, 4, 14, 12], fill=(70, 38, 26, 255))
        d.ellipse([3, 5, 13, 11], fill=(126, 68, 40, 255))
        d.ellipse([5, 6, 11, 10], fill=(164, 94, 52, 255))
        for x in (6, 9, 12):
            d.line([x, 5, x - 1, 11], fill=(64, 34, 22, 255))
        d.ellipse([11, 9, 14, 12], fill=(242, 224, 206, 255))

    def hide(base, edge):
        img = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        pts = [(4, 2), (11, 3), (13, 7), (11, 12), (8, 14), (4, 12), (2, 7)]
        d.polygon(pts, fill=edge)
        d.polygon([(5, 4), (10, 4), (11, 7), (9, 11), (6, 10), (4, 7)], fill=base)
        d.line([6, 6, 9, 8], fill=tuple(max(0, c - 30) for c in base[:3]) + (255,), width=1)
        img.save(current)

    def tusk(d):
        d.polygon([(4, 12), (5, 5), (8, 2), (10, 3), (8, 6), (8, 12)], fill=(238, 230, 206, 255))
        d.line([7, 4, 7, 11], fill=(206, 192, 160, 255))

    def feather(d):
        d.line([8, 14, 9, 2], fill=(238, 228, 208, 255), width=2)
        d.polygon([(9, 2), (13, 5), (11, 10), (8, 8)], fill=(248, 244, 234, 255))
        d.line([10, 4, 11, 8], fill=(154, 126, 92, 255))
        d.polygon([(7, 2), (5, 4), (6, 7), (8, 6)], fill=(228, 216, 194, 255))

    icons = {
        "venison": venison,
        "cooked_venison": cooked,
        "boar_meat": boar_meat,
        "cooked_boar_meat": boar_cooked,
        "boar_tusk": tusk,
        "owl_feather": feather,
    }
    for name, fn in icons.items():
        icon(root / "items" / f"{name}.png", fn)
    global current
    for name, base, edge in [
        ("deer_pelt", (158, 112, 72), (112, 78, 50)),
        ("boar_pelt", (96, 76, 62), (62, 48, 40)),
    ]:
        current = root / "items" / f"{name}.png"
        hide(base, edge)


if __name__ == "__main__":
    (ROOT / "entities" / "deer").mkdir(parents=True, exist_ok=True)
    (ROOT / "entities" / "boar").mkdir(parents=True, exist_ok=True)
    (ROOT / "entities" / "owl").mkdir(parents=True, exist_ok=True)
    (ROOT / "items").mkdir(parents=True, exist_ok=True)
    (ROOT / "entities" / "ranger").mkdir(parents=True, exist_ok=True)
    deer(ROOT / "entities" / "deer" / "deer.png")
    boar(ROOT / "entities" / "boar" / "boar.png")
    owl(ROOT / "entities" / "owl" / "owl.png")
    ranger(ROOT / "entities" / "ranger" / "ranger.png")
    item_icons(ROOT)
    print("textures faune générées")
