#!/usr/bin/env python3
"""Afficheur d'étage : images, textures composées et blocs.

Images (128 × 128, communes à tous les styles) :
  elevator_display_off.png          fond : cadre, deux chiffres et un « moins » éteints
  elevator_digit_0..9.png           chiffres BLANCS, dessinés à la place des unités
  elevator_digit_{minus,e,unknown}  « moins » (à gauche des chiffres), « E », « ? »
Le jeu superpose : fond ^ (chiffre décalé, teinté) ^ (chiffre teinté). La couleur vient du style.

Écrit aussi textures/assets.json (textures « display_<style>_<état> »), les blocs d'afficheur de
blocks/blocks.json et les « addedBlocks » de plugin.json. À relancer après gen_content.py et split_states.py.
"""
import json
import re
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

MOD = Path(__file__).resolve().parent.parent
TEX = MOD / "textures"
N, S = 128, 8                              # taille finale, suréchantillonnage
LOW, HIGH = -19, 39                        # nombres affichables
COLORS = {"modern": (90, 200, 255), "industrial": (255, 70, 40), "backrooms": (255, 176, 60), "glass": (90, 255, 225)}
OFF, SCREEN, RIM, BODY = (34, 34, 38), (7, 7, 9), (72, 72, 78), (16, 16, 18)

# Géométrie (pixels finaux) : chiffre des unités ; les dizaines sont TENS pixels à gauche.
X, Y, W, H, T, TENS = 78, 36, 30, 56, 7, 42
MINUS = (9, 60, 28, 68)                    # le « moins », à gauche des dizaines
SEGMENTS = {0: "abcdef", 1: "bc", 2: "abged", 3: "abgcd", 4: "fgbc", 5: "afgcd", 6: "afgedc", 7: "abc", 8: "abcdefg", 9: "abcdfg",
            "e": "afged", "unknown": "abge", "dash": "g"}


def bar(x0, y0, x1, y1):
    """Segment à bouts pointus, horizontal ou vertical."""
    if x1 - x0 > y1 - y0:
        m, e = (y0 + y1) / 2, (y1 - y0) / 2
        return [(x0, m), (x0 + e, y0), (x1 - e, y0), (x1, m), (x1 - e, y1), (x0 + e, y1)]
    m, e = (x0 + x1) / 2, (x1 - x0) / 2
    return [(m, y0), (x1, y0 + e), (x1, y1 - e), (m, y1), (x0, y1 - e), (x0, y0 + e)]


def segments(names, dx=0):
    g, h = 1.2, T / 2                      # jour entre deux segments, demi-épaisseur
    l, r, t, b, m = X + h, X + W - h, Y + h, Y + H - h, Y + H / 2
    cells = {"a": (l + g, t - h, r - g, t + h), "g": (l + g, m - h, r - g, m + h), "d": (l + g, b - h, r - g, b + h),
             "f": (l - h, t + g, l + h, m - g), "b": (r - h, t + g, r + h, m - g),
             "e": (l - h, m + g, l + h, b - g), "c": (r - h, m + g, r + h, b - g)}
    return [[(x + dx, y) for x, y in bar(*cells[n])] for n in names]


def draw(polys, color, base=None):
    img = base or Image.new("RGBA", (N * S, N * S), color + (0,))
    d = ImageDraw.Draw(img)
    for p in polys:
        d.polygon([(x * S, y * S) for x, y in p], fill=color + (255,))
    return img


def lit(polys):
    """Segments blancs avec un léger halo."""
    sharp = draw(polys, (255, 255, 255)).resize((N, N), Image.LANCZOS)
    alpha = sharp.getchannel("A")
    halo = alpha.filter(ImageFilter.GaussianBlur(4)).point(lambda a: a * 0.45)
    mask = Image.composite(alpha, halo, alpha.point(lambda a: 255 if a > 127 else 0))
    return Image.merge("RGBA", (*[Image.new("L", (N, N), 255)] * 3, Image.blend(mask, Image.eval(mask, lambda a: a), 0)))


def images():
    d = Image.new("RGBA", (N * S, N * S), BODY + (255,))
    p = ImageDraw.Draw(d)
    p.rounded_rectangle([3 * S, 26 * S, 125 * S, 102 * S], 5 * S, fill=SCREEN + (255,), outline=RIM + (255,), width=2 * S)
    draw(segments("abcdefg") + segments("abcdefg", -TENS) + [bar(*MINUS)], OFF, d)
    d.resize((N, N), Image.LANCZOS).convert("RGB").save(TEX / "elevator_display_off.png")
    for k, names in SEGMENTS.items():
        if k != "dash":
            lit(segments(names)).save(TEX / f"elevator_digit_{k}.png")
    lit([bar(*MINUS)]).save(TEX / "elevator_digit_minus.png")
    lit(segments("g")).save(TEX / "elevator_digit_dash.png")


def layers(state):
    """Images à superposer pour un état : [(image, décalage)]."""
    if state == "dash":
        return [("dash", -TENS), ("dash", 0)]
    if state == "unknown":
        return [("unknown", -TENS), ("unknown", 0)]
    if state == "error":
        return [("e", -TENS), ("e", 0)]
    n = abs(state)
    out = [("minus", 0)] if state < 0 else []
    if n >= 10:
        out.append((n // 10, -TENS))
    return out + [(n % 10, 0)]


def name(state):
    return f"m{-state}" if isinstance(state, int) and state < 0 else str(state)


def compose(state, color):
    c = ", ".join(map(str, color))
    expr = "textures/elevator_display_off.png"
    for img, dx in layers(state):
        expr += f"^(textures/elevator_digit_{img}.png" + (f"^shift({dx}, 0)" if dx else "") + f"^tint({c}))"
    return expr


def load(path):
    raw = path.read_text()
    return [l for l in raw.split("\n") if l.startswith("//")], json.loads(re.sub(r",(\s*[\]}])", r"\1", re.sub(r"^\s*//.*$", "", raw, flags=re.M)))


def save_list(path, head, items):
    path.write_text("".join(h + "\n" for h in head) + "[\n" + ",\n".join("\t" + json.dumps(x, ensure_ascii=False) for x in items) + "\n]\n")


def main():
    images()
    states = list(range(0, HIGH + 1)) + list(range(-1, LOW - 1, -1)) + ["dash", "unknown", "error"]
    head, assets = load(TEX / "assets.json")
    assets = [a for a in assets if not a["id"].startswith("display_")]
    for style, color in COLORS.items():
        assets += [{"type": "texture", "id": f"display_{style}_{name(s)}", "compose": compose(s, color)} for s in states]
        # Vu de l'est ou du nord, un bloc montre ses images en miroir : elles sont retournées d'avance.
        assets += [{"type": "texture", "id": f"display_{style}_{name(s)}_flip", "compose": compose(s, color) + "^flip(1, 0)"} for s in states]
    save_list(TEX / "assets.json", head, assets)

    head, blocks = load(MOD / "blocks" / "blocks.json")
    out = []
    for b in blocks:
        m = re.fullmatch(r"(\w+)_display(_\w+)?", b["id"])
        if not m:
            out.append(b)
            continue
        if m[2]:
            continue                       # ancien état : refait ci-dessous
        for s in states:
            v = json.loads(json.dumps(b))
            v["graphics"]["textures"]["side"] = f"elevators:display_{m[1]}_{name(s)}"
            for side in ("east", "north"):
                v["graphics"]["textures"][side] = f"elevators:display_{m[1]}_{name(s)}_flip"
            v["orientation"] = {"auto": False}     # jamais tourné : chaque côté garde son image
            if s != 0:
                v["id"] += f"_{name(s)}"
                v["item"] = False
            out.append(v)
    save_list(MOD / "blocks" / "blocks.json", head, out)

    raw = json.loads((MOD / "plugin.json").read_text())
    kept = [i for i in raw.get("addedBlocks", []) if "_display_" not in i]
    raw["addedBlocks"] = kept + [b["id"] for b in out if "_display_" in b["id"]]
    (MOD / "plugin.json").write_text(json.dumps(raw, ensure_ascii=False, indent="\t") + "\n")
    for old in TEX.glob("elevator_*_display_*.png"):
        old.unlink()
    print(len(states) * len(COLORS), "afficheurs,", len(out), "blocs")


main()
