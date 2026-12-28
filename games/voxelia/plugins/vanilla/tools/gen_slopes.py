#!/usr/bin/env python3
"""Pentes douces : une par matériau, à 27° (deux blocs) et à 14° (quatre blocs), en boîtes triangulaires.

Écrit blocks/slopes.json, recipes/slopes.json et les noms dans les quatre langues. Elles montent vers le sud,
l'arrière du bloc : posées, elles montent dans le sens du joueur. Relancer après avoir ajouté un matériau."""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MATERIALS = {
    # bloc, étiquettes, son, outil, dureté, puis nom par langue
    "stone": (["stone"], "stone", "pickaxe", 3, {"fr": "Pierre", "en": "Stone", "ja": "石", "zh-CN": "石头"}),
    "cobble": (["stone"], "stone", "pickaxe", 3, {"fr": "Pierre taillée", "en": "Cobblestone", "ja": "丸石", "zh-CN": "圆石"}),
    "sandstone": (["stone"], "stone", "pickaxe", 3, {"fr": "Grès", "en": "Sandstone", "ja": "砂岩", "zh-CN": "砂岩"}),
    "oak": (["wood", "planks"], "wood", "axe", 2, {"fr": "Planches de chêne", "en": "Oak", "ja": "オーク", "zh-CN": "橡木"}),
    "white_concrete": (["concrete"], "stone", "pickaxe", 1.8, {"fr": "Béton blanc", "en": "White Concrete", "ja": "白色コンクリート", "zh-CN": "白色混凝土"}),
}
TEXTURE = {"oak": "oak_planks"}
NAMES = {
    "fr": ("Pente à {}° ({}/{}) — {}", "Pente douce : {} blocs de long pour un de haut. Posez les morceaux dans l'ordre."),
    "en": ("{3} {0}° Slope ({1}/{2})", "Gentle slope: {} blocks long for one high. Place the pieces in order."),
    "ja": ("{3}の{0}°スロープ ({1}/{2})", "ゆるやかなスロープ：長さ{}ブロックで高さ1ブロック。順番に置いてください。"),
    "zh-CN": ("{3}{0}°斜坡 ({1}/{2})", "缓坡：长{}格，高一格。请按顺序放置。"),
}
SHAPES = {"half": (2, 27), "quarter": (4, 14)}  # morceaux, inclinaison


def pieces(count):
    """Boîtes du morceau k : un socle plein, un coin par-dessus."""
    step = 1 / count
    for k in range(count):
        low = -0.5 + k * step
        boxes = [[-0.5, -0.5, -0.5, 0.5, low, 0.5]] if k else []
        yield boxes + [{"box": [-0.5, low, -0.5, 0.5, low + step, 0.5], "cut": "up north"}]


def main():
    blocks, recipes = [], []
    strings = {lang: {} for lang in NAMES}
    for material, (tags, sound, tool, hardness, names) in MATERIALS.items():
        for shape, (count, angle) in SHAPES.items():
            for k, boxes in enumerate(pieces(count), 1):
                ident = f"{material}_slope_{shape}_{k}"
                blocks.append({
                    "id": ident, "displayName": f"block.vanilla.{ident}.name", "description": f"block.vanilla.slope_{shape}.description",
                    "type": "nodebox", "tags": [*tags, "stairs"], "nodebox": boxes,
                    "graphics": {"texture": f"vanilla:{TEXTURE.get(material, material)}"}, "sounds": f"vanilla:{sound}",
                    "gameplay": {"hardness": hardness, "tool": tool},
                })
                # Une pente donne les deux moitiés, puis les quarts ; chaque morceau se change en suivant.
                source = f"{material}_slope_{shape}_{k - 1}" if k > 1 else f"{material}_slope" if shape == "half" else f"{material}_slope_half_2"
                recipes.append({"type": "recipe", "id": ident, "category": "building", "pattern": ["S"], "key": {"S": f"vanilla:{source}"},
                                "result": {"item": ident, "count": 2 if k == 1 else 1}})
                for lang, (name, _) in NAMES.items():
                    strings[lang][f"block.vanilla.{ident}.name"] = name.format(angle, k, count, names[lang])
    for lang, (_, text) in NAMES.items():
        for shape, (count, _) in SHAPES.items():
            strings[lang][f"block.vanilla.slope_{shape}.description"] = text.format(count)
    for folder, data in (("blocks", blocks), ("recipes", recipes)):
        head = "// Produit par tools/gen_slopes.py.\n"
        (ROOT / folder / "slopes.json").write_text(head + json.dumps(data, ensure_ascii=False, indent="\t") + "\n", encoding="utf-8")
    for lang, added in strings.items():
        path = ROOT / "i18n" / f"{lang}.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        missing = {k: v for k, v in added.items() if k not in data["strings"]}
        merged = {**data["strings"], **added}
        # Les nouvelles clés rejoignent les blocs ; le reste du fichier garde son ordre.
        keys = [k for k in data["strings"]]
        after = max(i for i, k in enumerate(keys) if k.startswith("block.vanilla."))
        keys[after + 1:after + 1] = missing
        data["strings"] = {k: merged[k] for k in keys}
        path.write_text(json.dumps(data, ensure_ascii=False, indent="\t") + "\n", encoding="utf-8")


main()
