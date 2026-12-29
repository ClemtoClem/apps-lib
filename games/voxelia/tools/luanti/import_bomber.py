#!/usr/bin/env python3
"""Plugin « bomber » : arènes, blocs, bombe, bonus et sons du jeu Luanti « Blockbomber » (MIT, médias CC0)."""
import re

from PIL import Image, ImageDraw

import mts
from luanti import LUANTI, Media, Plugin

GAME = "games/blockbomber"
MODS = LUANTI / GAME / "mods"
p = Plugin("bomber")
media = Media(GAME)

# ── Blocs ──────────────────────────────────────────────────────────────────────────────────────────
blocks = []


def block(name, texts, picture, *tags, sounds="stone", graphics=None, **sections):
    """Bloc d'arène : on ne le casse pas à la main, seulement avec une bombe (étiquette « bomber_breakable »)."""
    blocks.append(p.block(name, texts, picture, tags=("bomber", *tags), sounds=f"vanilla:{sounds}", hardness=-1, graphics=graphics or {}, **sections))


def picture(name, source):
    return p.texture(f"blocks/{name}", media.image(source))


# décor : (images, textes) ; chaque arène existe dans les deux.
THEMES = {
    "classic": ("", {"floor": "bb_nodes_floor", "arrow": "bb_nodes_floor_with_arrow", "mortar": "bb_nodes_floor_with_mortar", "wall": "bb_nodes_wall", "brick": "bb_nodes_brick", "crate": "bb_nodes_crate"}),
    "forest": ("forest_", {"floor": "bb_nodes_floor_forest", "arrow": "bb_nodes_floor_with_arrow_forest", "mortar": "bb_nodes_floor_with_mortar_forest"}),
}
for theme, (prefix, files) in THEMES.items():
    of = ("", "", "", "") if theme == "classic" else (" de forêt", "Forest ", "森の", "森林")
    floor = picture(f"{prefix}floor", files["floor"] + ".png")
    named = lambda fr, en, ja, zh: (fr + of[0], (of[1] + en).capitalize(), of[2] + ja, of[3] + zh)
    block(f"{prefix}floor", named("Sol d'arène", "Arena floor", "アリーナの床", "竞技场地板"), floor, "bomber_floor", graphics={"light": 4})
    block(f"{prefix}arrow", named("Flèche au sol", "Floor arrow", "床の矢印", "地板箭头"), {"top": picture(f"{prefix}arrow", files["arrow"] + ".png"), "side": floor, "bottom": floor}, "bomber_floor", "bomber_arrow",
          graphics={"light": 4}, orientation={"auto": True}, about=("Pousse les bombes dans sa direction.", "Pushes bombs the way it points.", "爆弾を矢印の方向へ押します。", "把炸弹推向箭头方向。"))
    block(f"{prefix}mortar", named("Mortier", "Mortar", "迫撃砲", "迫击炮"), {"top": picture(f"{prefix}mortar", files["mortar"] + ".png"), "side": floor, "bottom": floor}, "bomber_floor", "bomber_mortar",
          graphics={"light": 4}, about=("Relance les bombes au hasard dans l'arène.", "Throws bombs somewhere else in the arena.", "爆弾をアリーナのどこかへ打ち上げます。", "把炸弹随机抛到竞技场别处。"))
wall = lambda n: picture(n, THEMES["classic"][1][n] + ".png")
block("wall", ("Mur d'arène", "Arena wall", "アリーナの壁", "竞技场墙"), wall("wall"), graphics={"light": 4})
block("brick", ("Briques fragiles", "Fragile bricks", "もろいレンガ", "易碎砖块"), wall("brick"), "bomber_breakable", graphics={"light": 4})
block("crate", ("Caisse à bonus", "Bonus crate", "ボーナス箱", "奖励箱"), wall("crate"), "bomber_breakable", "bomber_crate", sounds="wood", graphics={"light": 4})
block("ice", ("Glace d'arène", "Arena ice", "アリーナの氷", "竞技场冰面"), p.texture("blocks/ice", media.image("bb_nodes_ice.png")), "bomber_floor", sounds="glass", graphics={"light": 5, "reflectivity": 0.35}, physics={"surface": {"slipperiness": 0.9}})
mud = picture("forest_ice", "mud_top.png")
block("forest_ice", ("Boue glissante", "Slippery mud", "すべる泥", "湿滑泥地"), {"top": mud, "bottom": mud, "side": picture("forest_ice_side", "mud_side.png")}, "bomber_floor", sounds="dirt", graphics={"light": 4}, physics={"surface": {"slipperiness": 0.9}})
for name, mesh, texts, tags in (("forest_wall", "rock", ("Rocher d'arène", "Arena rock", "アリーナの岩", "竞技场岩石"), ()), ("forest_brick", "bush", ("Buisson fragile", "Fragile bush", "もろい茂み", "易碎灌木"), ("bomber_breakable",))):
    p.file(MODS / f"bb_nodes/models/{mesh}.obj", f"models/{name}.obj")
    block(name, texts, picture(name, f"{mesh}.png"), *tags, sounds="stone" if mesh == "rock" else "leaves", graphics={"material": "CUTOUT", "light": 4}, type="obj", path=f"models/{name}.obj")
block("forest_crate", ("Gland à bonus", "Bonus acorn", "ボーナスどんぐり", "奖励橡果"), {"top": picture("forest_crate_top", "acorn_top.png"), "bottom": picture("forest_crate_bottom", "acorn_bottom.png"), "side": picture("forest_crate", "acorn_side.png")},
      "bomber_breakable", "bomber_crate", sounds="wood", graphics={"light": 4}, type="nodebox",
      nodebox=[[-0.4375, -0.375, -0.4375, 0.4375, 0.375, 0.4375], [-0.3125, -0.5, -0.3125, 0.3125, -0.375, 0.3125], [-0.375, 0.375, -0.375, 0.375, 0.4375, 0.375]], physics={"collision": {"shape": "FULL_CUBE"}})
through = {"gameplay": {"solid": False, "selectable": False}, "physics": {"solid": False}}
block("blast", ("Souffle de bombe", "Bomb blast", "爆風", "炸弹冲击波"), p.texture("blocks/blast", media.image("bb_bomb_explosion.png")), "bomber_blast", sounds="wool", graphics={"material": "CUTOUT", "light": 15, "backfaceCulling": False}, item=False,
      type="nodebox", nodebox=[[-0.46, -0.46, -0.46, 0.46, 0.46, 0.46]], **through)
clear = p.texture("blocks/barrier", Image.new("RGBA", (16, 16)))
block("barrier", ("Barrière invisible", "Invisible barrier", "見えない壁", "隐形屏障"), clear, "bomber_barrier", sounds="wool", graphics={"material": "CUTOUT", "light": 4}, gameplay={"selectable": False}, item=False)

# ── Bonus : un bloc posé au sol, qui sert aussi d'icône dans la barre d'objets ──────────────────────
POWERS = {  # identifiant : (image, poids du tirage, bon ?, textes, explications)
    "bomb": ("bomb", 5, True, ("Bombe de plus", "Extra bomb", "爆弾追加", "额外炸弹"), ("Une bombe de plus à la fois.", "One more bomb at a time.", "同時に置ける爆弾が一つ増えます。", "可同时多放一枚炸弹。")),
    "fire": ("power", 5, True, ("Flammes longues", "Longer flames", "炎の延長", "更长火焰"), ("Le souffle va une case plus loin.", "The blast reaches one block further.", "爆風が1ブロック遠くまで届きます。", "冲击波多延伸一格。")),
    "speed": ("fast", 5, True, ("Vitesse", "Speed", "スピード", "速度"), ("On court plus vite.", "You run faster.", "足が速くなります。", "跑得更快。")),
    "life": ("extra_life", 3, True, ("Vie de plus", "Extra life", "ライフ追加", "额外生命"), ("Survit à une explosion.", "Survives one blast.", "爆発を一度だけ耐えます。", "可承受一次爆炸。")),
    "throw": ("throw", 5, True, ("Lancer", "Throw", "投げ", "投掷"), ("Saut, au-dessus d'une bombe : la lance devant soi.", "Jump while standing on a bomb: throws it ahead.", "爆弾の上でジャンプすると前へ投げます。", "站在炸弹上按跳跃：向前投掷。")),
    "kick": ("kick", 5, True, ("Coup de pied", "Kick", "キック", "踢"), ("Marcher contre une bombe la fait rouler.", "Walk into a bomb to send it rolling.", "爆弾にぶつかると転がします。", "走向炸弹即可将其踢走。")),
    "multi": ("multidir", 2, True, ("Huit directions", "Eight ways", "八方向", "八方向"), ("Trois bombes dont le souffle part aussi en diagonale.", "Three bombs that also blast diagonally.", "爆弾三つぶん、爆風が斜めにも広がります。", "三枚炸弹的冲击波也会斜向扩散。")),
    "revive": ("resurect", 1, True, ("Résurrection", "Resurrection", "復活", "复活"), ("Ramène tous les éliminés.", "Brings everyone back.", "脱落した全員が復活します。", "让所有淘汰者回归。")),
    "superfast": ("superfast", 3, False, ("Survitesse", "Overspeed", "暴走", "超速"), ("Bien trop rapide pendant dix secondes.", "Far too fast for ten seconds.", "10秒間、速すぎて止まれません。", "十秒内快得失控。")),
    "slow": ("slow", 3, False, ("Lenteur", "Slowness", "鈍足", "迟缓"), ("Au ralenti pendant dix secondes.", "Slowed down for ten seconds.", "10秒間、足が遅くなります。", "十秒内行动迟缓。")),
    "dizzy": ("weird_control", 2, False, ("Vertige", "Dizziness", "めまい", "眩晕"), ("Le regard tourne tout seul pendant dix secondes.", "Your view sways for ten seconds.", "10秒間、視界が勝手に揺れます。", "十秒内视线自行摇摆。")),
    "no_bomb": ("no_placebomb", 3, False, ("Poches vides", "Empty pockets", "爆弾封じ", "禁用炸弹"), ("Plus de bombes pendant dix secondes.", "No bombs for ten seconds.", "10秒間、爆弾を置けません。", "十秒内无法放置炸弹。")),
    "party": ("party", 3, False, ("Fête", "Party", "パーティー", "派对"), ("Les bombes tombent toutes seules pendant dix secondes.", "Bombs drop on their own for ten seconds.", "10秒間、爆弾が勝手に落ちます。", "十秒内炸弹自动掉落。")),
}
for name, (file, _, good, texts, about) in POWERS.items():
    icon = p.texture(f"items/{name}", media.image(f"bb_powerup_{file}.png"))
    face = media.image(f"bb_powerup_{file}.png")
    card = Image.new("RGBA", face.size, (44, 74, 58, 255) if good else (92, 34, 40, 255))
    ImageDraw.Draw(card).rectangle((0, 0, face.width - 1, face.height - 1), outline=(126, 214, 150, 255) if good else (236, 96, 88, 255))
    card.alpha_composite(face)
    block(f"power_{name}", texts, p.texture(f"blocks/power_{name}", card), "bomber_power", *(() if good else ("bomber_bad",)), sounds="glass", icon=icon, about=about, graphics={"light": 9}, type="nodebox",
          size={"x": 0.56, "y": 0.56, "z": 0.56}, nodebox=[[-0.28, -0.42, -0.28, 0.28, 0.14, 0.28]], **through)
p.write("blocks/blocks.json", blocks, "Écrit par tools/luanti/import_bomber.py")

p.write("items/items.json", [p.item("bomb", ("Bombe", "Bomb", "爆弾", "炸弹"), p.texture("items/bomb_placed", media.image("bb_powerup_bomb.png")), tags=("bomber",), maxStack=64, onUse="bomber:place",
                                    about=("Clic droit ou accroupi : la pose à ses pieds. Elle explose après trois secondes et demie.", "Right click or crouch: drops it at your feet. It blows up after three and a half seconds.",
                                           "右クリックかしゃがみで足元に置きます。3.5秒後に爆発します。", "右键或潜行：放在脚下。三秒半后爆炸。"))])

# ── Bombe et adversaires ───────────────────────────────────────────────────────────────────────────
p.file(MODS / "bb_bomb/models/bb_bomb.b3d", "models/bomb.b3d")
clip = lambda name, a, b, fps, loop: {"name": name, "from": a, "to": b, "fps": fps, "loop": loop}
p.write("models/bomb.json", {"type": "model", "id": "bomb", "format": "b3d", "path": "models/bomb.b3d", "unitsPerBlock": 1,
                             "clips": [clip("idle", 0, 40, 40, True), clip("walk", 120, 150, 40, True), clip("throw", 60, 100, 60, False), clip("fall", 220, 260, 15, False)]})
kind = "entity.bomber.bomb"
p.write("entities/bomb.json", {
    "type": "entity", "id": "bomb", "displayName": p.text(f"{kind}.name", "Bombe allumée", "Lit bomb", "点火した爆弾", "点燃的炸弹"),
    "description": p.text(f"{kind}.description", "Éloignez-vous.", "Step away.", "離れてください。", "快离开。"), "tags": ["bomber", "bomber_bomb"], "persistent": False,
    "shape": {"type": "rig", "template": "bomber:bomb", "scale": 0.45, "yaw": 0.0, "offset": [0, 0.45, 0]},
    "assets": {"skins": [p.texture("entities/bomb", media.image("bb_bomb_texture.png"))]},
    "collision": {"size": {"x": 0.8, "y": 0.8, "z": 0.8}, "collider": [0.8, 0.8, 0.8]},
    "physics": {"mass": 40, "maxSpeed": 6, "gravityScale": 0, "pushable": False}, "health": 1000, "behaviors": []})


def suit(main, dark, visor):
    """Combinaison d'artificier 64×32 : casque blanc à visière, tenue de couleur."""
    image = Image.new("RGBA", (64, 32), (0, 0, 0, 0))
    d = ImageDraw.Draw(image)
    white, grey, skin = (240, 240, 244), (198, 200, 210), (246, 204, 168)
    box = lambda x, y, w, h, c: d.rectangle((x, y, x + w - 1, y + h - 1), fill=(*c, 255))
    box(0, 0, 32, 16, white), box(0, 14, 32, 2, grey), box(10, 2, 4, 4, main)
    box(8, 10, 8, 4, visor), box(9, 11, 6, 3, skin), box(10, 11, 1, 2, (30, 26, 34)), box(13, 11, 1, 2, (30, 26, 34))
    box(16, 16, 24, 16, main), box(16, 26, 24, 2, dark), box(23, 26, 2, 2, (250, 214, 92))
    box(40, 16, 16, 16, white), box(40, 18, 16, 3, main), box(40, 28, 16, 4, main)
    box(0, 16, 16, 16, white), box(0, 27, 16, 5, main), box(0, 30, 16, 2, dark)
    return image


SUITS = {"red": ((214, 62, 56), (142, 34, 40)), "blue": ((62, 118, 214), (34, 66, 142)), "green": ((74, 172, 88), (36, 104, 56)), "yellow": ((236, 184, 54), (160, 112, 26)),
         "violet": ((148, 86, 206), (90, 46, 138)), "orange": ((238, 126, 46), (164, 76, 22)), "cyan": ((62, 190, 200), (28, 118, 128))}
kind = "entity.bomber.rival"
p.write("entities/rival.json", {
    "type": "creature", "id": "rival", "displayName": p.text(f"{kind}.name", "Artificier", "Bomber", "ボマー", "炸弹人"),
    "description": p.text(f"{kind}.description", "Un adversaire piloté par l'ordinateur.", "An opponent played by the computer.", "コンピューターが操る対戦相手。", "由电脑操控的对手。"), "tags": ["bomber", "bomber_rival"], "persistent": False,
    "shape": {"type": "rig", "template": "vanilla:biped", "scale": 0.94, "yaw": 0.0}, "animations": {"template": "vanilla:biped"},
    "assets": {"skins": [p.texture(f"entities/rival_{n}", suit(a, b, (58, 62, 78))) for n, (a, b) in SUITS.items()]},
    "collision": {"size": {"x": 0.55, "y": 1.75, "z": 0.55}, "collider": [0.55, 1.75, 0.55]},
    "physics": {"mass": 30, "maxSpeed": 4, "jumpSpeed": 7}, "health": 20, "behaviors": []})

# ── Arènes : une grille de caractères par étage, de bas en haut ; le nord est en haut ───────────────
SYMBOLS = {"air": " ", "floor": ".", "wall": "#", "brick": "b", "crate": "c", "ice": "~", "floor_with_mortar": "m"}
FOREST = {"forest_floor": "floor", "bush": "brick", "acorn": "crate", "rock": "wall", "mud": "ice", "forest_floor_with_arrow": "floor_with_arrow", "forest_floor_with_mortar": "floor_with_mortar"}
TITLES = {
    "Four Leaf Clover": ("Trèfle à quatre feuilles", "四つ葉のクローバー", "四叶草"), "Aech": ("Grand H", "大きなH", "大写H"), "iheartBB": ("Cœur", "ハート", "爱心"), "BombasticSix": ("Six de fête", "爆発の六人", "爆炸六人"),
    "Classic": ("Classique", "クラシック", "经典"), "FourWays": ("Carrefour", "四つ辻", "十字路口"), "NineIsles": ("Neuf îles", "九つの島", "九岛"), "Asterisk": ("Astérisque", "アスタリスク", "星号"), "Diamond": ("Losange", "ダイヤ", "菱形"),
    "ToThePoint": ("Droit au but", "単刀直入", "直奔主题"), "Runabout": ("Tour de piste", "ぐるぐる", "绕圈"), "Three Ships": ("Trois navires", "三隻の船", "三艘船"), "Loopy": ("Grandes boucles", "ループ", "大回环"), "Dance Floor": ("Piste de danse", "ダンスフロア", "舞池"),
    "Bow": ("Nœud papillon", "弓", "弓"), "Pinch Point": ("Goulot", "難所", "狭口"), "Tiny Classic": ("Petit classique", "小さなクラシック", "小型经典"), "The Cold Road": ("Route gelée", "寒い道", "寒冷之路"), "Notch": ("Encoche", "切り込み", "缺口"),
    "GristMills": ("Moulins", "製粉所", "磨坊"), "Mese": ("Cristal", "メセ", "晶石"), "Cells": ("Cellules", "独房", "牢房"), "Aftermath": ("Lendemain", "爆発の後", "余波"),
}
arenas = []
for mod in ("bb_schems", "misteresarenas", "sn_expansion"):
    source = re.sub(r"--.*", "", (MODS / mod / "init.lua").read_text())
    for text in source.split("register_arena({")[1:]:
        name = re.search(r'name = "([^"]+)"', text)
        file = MODS / mod / "schems" / re.search(r'"?([\w]+\.mts)"', text)[1]
        if not name or not file.exists():
            continue
        title, author = name[1], re.search(r'author = "([^"(]+)', text)[1].strip()
        (sx, sy, sz), names, content, _, turns, _ = mts.read(file)

        def symbol(x, y, z):
            i = z * sy * sx + y * sx + x
            node = names[content[i]].replace("bb_nodes:", "")
            node = FOREST.get(node, node)
            return "^>v<"[turns[i] & 3] if node == "floor_with_arrow" else SYMBOLS[node]

        spots = [tuple(map(int, t)) for t in re.findall(r"vector\.new\((\d+), ?(\d+), ?(\d+)\)", text)]
        *spawns, _above = spots
        flip = lambda z: sz - 1 - z  # le nord de Luanti est +z, celui de Voxelia −z
        layers = [["".join(symbol(x, y, flip(row)) for x in range(sx)) for row in range(sz)] for y in range(sy)]
        while layers and not any(row.strip() for row in layers[-1]):
            layers.pop()
        used = [(x, z) for layer in layers for z, row in enumerate(layer) for x, c in enumerate(row) if c != " "]
        x0, x1, z0, z1 = min(x for x, _ in used), max(x for x, _ in used), min(z for _, z in used), max(z for _, z in used)
        layers = [[row[x0:x1 + 1] for row in layer[z0:z1 + 1]] for layer in layers]
        starts = [[x - x0, y, flip(z) - z0] for x, y, z in spawns]
        for x, y, z in starts:
            if not (0 <= z < len(layers[0]) and 0 <= x < len(layers[0][0])) or layers[y - 1][z][x] == " " or (y < len(layers) and layers[y][z][x] != " "):
                print(f"{title} : départ impossible {x, y, z}")
        ident = re.sub(r"[^a-z0-9]+", "_", re.sub(r"(?<=[a-z])(?=[A-Z])", "_", title).lower())
        fr, ja, zh = TITLES[title]
        arenas.append({"id": ident, "name": p.text(f"plugin.bomber.arena.{ident}", fr, re.sub(r"(?<=[a-z])(?=[A-Z][a-z])", " ", {"iheartBB": "Heart", "Aech": "Big H"}.get(title, title)), ja, zh), "author": author, "spawns": starts, "layers": layers})
p.write("config.json", {"type": "config", "values": {"bomber": {
    "names": ["Bip", "Zig", "Nox", "Pim", "Rex", "Lum", "Tao", "Kiwi", "Yuki", "Moka", "Suri"],
    "powers": {name: v[1] for name, v in POWERS.items()}, "arenas": arenas}}},
    "Bomber : noms des adversaires, poids de chaque bonus, arènes. « . » sol, « # » mur, « b » briques, « c » caisse, « ~ » glace, « m » mortier, « ^>v< » flèches.")
print(len(arenas), "arènes", max(len(a["layers"][0][0]) for a in arenas), max(len(a["layers"][0]) for a in arenas), max(len(a["layers"]) for a in arenas))

# ── Sons ───────────────────────────────────────────────────────────────────────────────────────────
for name, file in {"explode": "bb_bomb/sounds/sfx_exp_medium6", "place": "bb_player/sounds/sfx_sounds_impact4", "death": "bb_player/sounds/death", "fall": "bb_player/sounds/GameOver", "revive": "bb_player/sounds/respawn2",
                   "good": "bb_player/sounds/yippee", "bad": "bb_player/sounds/eew", "win": "bb_loop/sounds/win", "alarm": "bb_loop/sounds/alarm", "theme": "bb_player/sounds/theme"}.items():
    p.sound(name, MODS / f"{file}.ogg")

# ── Textes ─────────────────────────────────────────────────────────────────────────────────────────
for key, texts in {
    "name": ("Bomber", "Bomber", "ボマー", "炸弹人"), "category": ("jeu", "game", "ゲーム", "游戏"),
    "description": ("Le jeu Luanti « Blockbomber » : posez vos bombes, ramassez les bonus et restez le dernier debout. Seul contre l'ordinateur ou à plusieurs.",
                    "The Luanti game “Blockbomber”: drop bombs, grab power-ups and be the last one standing. Alone against the computer or with friends.",
                    "Luanti ゲーム「Blockbomber」。爆弾を置き、アイテムを集め、最後の一人になりましょう。コンピューター相手でも、みんなでも遊べます。",
                    "Luanti 游戏“Blockbomber”：放置炸弹、收集道具，成为最后的幸存者。可单人对战电脑，也可多人游玩。"),
    "setting.rivals.label": ("Adversaires de l'ordinateur", "Computer opponents", "コンピューターの対戦相手", "电脑对手"), "setting.rivals.description": ("Ils complètent l'arène, dans la limite de ses places.", "They fill the arena, up to its number of places.", "アリーナの定員まで参加します。", "补足竞技场的空位。"),
    "setting.skill.label": ("Adresse des adversaires", "Opponents' skill", "対戦相手の腕前", "对手水平"), "setting.skill.description": ("1 : distraits, 2 : corrects, 3 : redoutables.", "1: absent-minded, 2: decent, 3: fearsome.", "1：うっかり、2：普通、3：強敵。", "1：迷糊，2：普通，3：可怕。"),
    "setting.sudden.label": ("Pluie de bombes après", "Bomb rain after", "爆弾の雨まで", "炸弹雨开始于"), "setting.sudden.unit": ("s", "s", "秒", "秒"),
    "setting.forest.label": ("Décor de forêt une fois sur deux", "Forest setting every other round", "二回に一度は森の舞台", "隔局使用森林场景"),
    "form.title": ("Nouvelle partie", "New round", "新しいラウンド", "新一局"), "form.help": ("Clic droit ou accroupi : poser une bombe. Restez le dernier debout.", "Right click or crouch: drop a bomb. Be the last one standing.", "右クリックかしゃがみで爆弾を置きます。最後まで生き残りましょう。", "右键或潜行：放置炸弹。坚持到最后。"),
    "form.arena": ("Arène", "Arena", "アリーナ", "竞技场"), "form.theme": ("Décor", "Setting", "舞台", "场景"), "form.rivals": ("Adversaires", "Opponents", "対戦相手", "对手"), "form.skill": ("Adresse", "Skill", "腕前", "水平"), "form.play": ("Jouer", "Play", "遊ぶ", "开始"),
    "form.random": ("Au hasard", "Random", "おまかせ", "随机"), "theme.classic": ("Classique", "Classic", "クラシック", "经典"), "theme.forest": ("Forêt", "Forest", "森", "森林"),
    "skill.1": ("Distraits", "Absent-minded", "うっかり", "迷糊"), "skill.2": ("Corrects", "Decent", "普通", "普通"), "skill.3": ("Redoutables", "Fearsome", "強敵", "可怕"),
    "command.usage": ("/bomber [arène|next|list]", "/bomber [arena|next|list]", "/bomber [アリーナ|next|list]", "/bomber [竞技场|next|list]"), "command.description": ("Choisit l'arène de la prochaine partie", "Chooses the arena of the next round", "次のアリーナを選びます", "选择下一局的竞技场"),
    "msg.other_world": ("Ce monde n'a pas d'arène : choisissez le terrain « Arènes de Bomber » en le créant.", "This world has no arena: pick the “Bomber arenas” terrain when creating it.", "このワールドにアリーナはありません。作成時に「ボマーのアリーナ」を選んでください。", "此世界没有竞技场：创建时请选择“炸弹人竞技场”地形。"),
    "msg.unknown": ("Arènes : {0}", "Arenas: {0}", "アリーナ：{0}", "竞技场：{0}"), "msg.by": ("Arène de {0}", "Arena by {0}", "作：{0}", "竞技场作者：{0}"), "msg.wait": ("La partie est en cours : vous jouerez la prochaine.", "A round is under way: you will play the next one.", "ラウンド中です。次から参加できます。", "本局进行中：你将加入下一局。"),
    "msg.sudden": ("Pluie de bombes !", "Bomb rain!", "爆弾の雨！", "炸弹雨！"), "msg.sudden.detail": ("Plus le temps passe, plus il en tombe.", "The longer it lasts, the more fall.", "時間がたつほど増えます。", "时间越久，落得越多。"),
    "msg.out": ("{0} est éliminé.", "{0} is out.", "{0} が脱落しました。", "{0} 被淘汰。"), "msg.killed": ("{0} a fait sauter {1}.", "{0} blew up {1}.", "{0} が {1} を吹き飛ばしました。", "{0} 炸飞了 {1}。"), "msg.self": ("{0} a oublié sa propre bombe.", "{0} forgot their own bomb.", "{0} は自分の爆弾を忘れていました。", "{0} 忘了自己的炸弹。"),
    "msg.fell": ("{0} est tombé dans le vide.", "{0} fell into the void.", "{0} が虚空に落ちました。", "{0} 坠入虚空。"), "msg.eliminated": ("Éliminé !", "You're out!", "脱落！", "你被淘汰了！"), "msg.saved": ("Une vie de moins", "One life down", "ライフを一つ失った", "失去一条生命"),
    "msg.revived": ("Tout le monde revient !", "Everyone is back!", "全員復活！", "所有人回归！"), "msg.won": ("Victoire !", "You win!", "勝利！", "胜利！"), "msg.winner": ("{0} l'emporte", "{0} wins", "{0} の勝ち", "{0} 获胜"), "msg.draw": ("Personne ne reste debout", "Nobody is left standing", "誰も残りませんでした", "无人幸存"),
    "board.alive": ("Debout", "Standing", "生存", "存活"), "board.time": ("Temps", "Time", "タイム", "用时"), "board.wins": ("Victoires", "Wins", "勝利数", "胜场"),
}.items():
    p.text(f"plugin.bomber.{key}", *texts)
p.text("generator.bomber.arenas.name", "Arènes de Bomber", "Bomber arenas", "ボマーのアリーナ", "炸弹人竞技场")
p.text("generator.bomber.arenas.description", "Un ciel vide où les arènes se bâtissent l'une après l'autre.", "An empty sky where arenas are built one after another.", "アリーナが次々と組み上がる、何もない空。", "空旷的天空，竞技场在此逐一搭建。")
p.licence(GAME, "Blockbomber", "MisterE, threehymns, PolySaken, StarNinjas, SubspaceAudio, FunWithSound, yd, phoenix1291 (SwissArcadeGameEntertainment), den_yes", "code MIT; arenas, pictures, models and sounds CC0 or 0BSD", "license.txt")
p.finish()
