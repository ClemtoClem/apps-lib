#!/usr/bin/env python3
"""Plugin « decor » : mobilier et décoration des mods Luanti « X-Decor-libre », « Greek » et « Simple Arcs ».

Argument : le export.json produit par le mod `exporter` (tuiles, formes et lumière de chaque nœud).
"""
import json
import sys

from luanti import LUANTI, Media, Plugin

nodes = json.loads(open(sys.argv[1], encoding="utf-8").read())["nodes"]
p = Plugin("decor")
media = Media("mods/xdecor", "mods/greek")
FACES = ("top", "bottom", "east", "west", "south", "north")  # ordre des tuiles de Luanti ; l'avant est le dernier

# genre : étiquettes, sons, dureté, outil
KINDS = {
    "stone": (("stone", "decor"), "vanilla:stone", 2, "pickaxe"), "wood": (("wood", "decor"), "vanilla:wood", 1.5, "axe"), "metal": (("metal", "decor"), "vanilla:metal", 2.5, "pickaxe"),
    "soft": (("wool", "decor"), "vanilla:wool", 0.5, "shears"), "glass": (("glass", "decor"), "vanilla:glass", 0.4, "pickaxe"), "plant": (("decor",), "vanilla:plant", 0.1, "shears"), "light": (("light", "decor"), "vanilla:wood", 0.4, "axe"),
}
blocks, recipes = [], []


def picture(expression, name: str) -> str:
    image = media.image(expression)
    side = min(image.size)
    return p.texture(f"blocks/{name}", image.crop((0, 0, side, side)))


def tiles_of(node, name: str):
    """Images d'un nœud : une seule, ou une par face."""
    tiles = [t if isinstance(t, str) else t["name"] for t in node["tiles"]]
    if len(set(tiles)) == 1:
        return picture(tiles[0], name)
    tiles += [tiles[-1]] * (6 - len(tiles))
    known = {}
    for face, tile in zip(FACES, tiles):
        known.setdefault(tile, (face, None))
    ids = {tile: picture(tile, f"{name}_{face}") for tile, (face, _) in known.items()}
    return {face: ids[tile] for face, tile in zip(FACES, tiles)}


def add(node_id: str, texts, kind: str, *, name="", picture_=None, **sections):
    """Bloc d'après un nœud : cube, boîtes ou plante."""
    node = nodes[node_id]
    name = name or node_id.split(":")[1]
    tags, sounds, hardness, tool = KINDS[kind]
    graphics = sections.pop("graphics", {})
    if node.get("light_source"):
        graphics["light"] = node["light_source"]
    drawtype = node.get("drawtype", "normal")
    if drawtype == "nodebox" and node["node_box"]["type"] == "fixed":
        boxes = node["node_box"]["fixed"]
        sections |= {"type": "nodebox", "nodebox": boxes if isinstance(boxes[0], list) else [boxes]}
    elif drawtype in ("plantlike", "torchlike", "signlike"):
        sections |= {"shape": "cross"}
        sections["gameplay"] = {"solid": False} | sections.get("gameplay", {})
        sections["physics"] = {"solid": False} | sections.get("physics", {})
        graphics["material"] = "CUTOUT"
    block = p.block(name, texts, picture_ or tiles_of(node, name), tags=tags, sounds=sounds, hardness=hardness, tool=tool, graphics=graphics, **sections)
    blocks.append(block)
    return block


def mesh(name: str, model: str, texts, kind: str, pictures, box, icon="", **sections):
    """Bloc en maillage `.obj`, une image par matière."""
    p.file(LUANTI / f"mods/greek/models/{model}.obj", f"models/{model}.obj")
    tags, sounds, hardness, tool = KINDS[kind]
    if icon:
        sections["icon"] = p.texture(f"items/{name}", media.image(icon))
    graphics = {"material": "CUTOUT", **sections.pop("graphics", {})}
    block = p.block(name, texts, pictures, tags=tags, sounds=sounds, hardness=hardness, tool=tool, graphics=graphics, type="obj", path=f"models/{model}.obj", physics={"collision": {"shape": "FIXED", "fixed": [box]}}, **sections)
    blocks.append(block)
    return block


# ── Grèce antique ───────────────────────────────────────────────────────────
for node, texts in {
    "marble_polished": ("Marbre poli", "Polished marble", "磨かれた大理石", "磨制大理石"), "marble_polished_block": ("Dalle de marbre poli", "Polished marble block", "磨かれた大理石ブロック", "磨制大理石块"), "marble_cobble": ("Pavés de marbre", "Marble cobble", "大理石の丸石", "大理石圆石"),
    "marble_pillar": ("Colonne de marbre", "Marble pillar", "大理石の柱", "大理石柱"), "gilded_gold": ("Or repoussé", "Gilded gold", "金箔ブロック", "鎏金块"), "render": ("Enduit", "Render", "漆喰", "灰泥"), "red_clay_fired": ("Terre cuite rouge", "Fired red clay", "焼いた赤粘土", "红陶"),
    "triglyph": ("Triglyphe", "Triglyph", "トリグリフ", "三陇板"), "triglyph_blue": ("Triglyphe bleu", "Blue triglyph", "青いトリグリフ", "蓝色三陇板"),
}.items():
    add(f"greek:{node}", texts, "stone")
add("greek:blue_wood", ("Bois bleu", "Blue wood", "青い木材", "蓝色木材"), "wood")
for order, names in {"doric": ("dorique", "Doric", "ドリス式", "多立克"), "ionic": ("ionique", "Ionic", "イオニア式", "爱奥尼"), "corinthian": ("corinthien", "Corinthian", "コリント式", "科林斯")}.items():
    fr, en, ja, zh = names
    add(f"greek:marble_pillar_base_{order}", (f"Base {fr.replace('corinthien', 'corinthienne')}", f"{en} base", f"{ja}柱礎", f"{zh}柱础"), "stone")
    add(f"greek:marble_pillar_head_{order}", (f"Chapiteau {fr}", f"{en} capital", f"{ja}柱頭", f"{zh}柱头"), "stone")
for i in range(1, 7):
    add(f"greek:marble_tile_{i}", (f"Carrelage de marbre {i}", f"Marble tiles {i}", f"大理石タイル {i}", f"大理石砖 {i}"), "stone")
# Marbre peint : le mod teinte un motif blanc ; ici, le bleu de la palette d'origine, fondu dans le marbre.
marble = media.image("greek_marble_polished.png")
for part, names in {"center": ("Marbre peint, motif", "Painted marble, motif", "彩色大理石・文様", "彩绘大理石·纹样"), "edge": ("Marbre peint, frise", "Painted marble, frieze", "彩色大理石・縁", "彩绘大理石·饰带"), "corner": ("Marbre peint, angle", "Painted marble, corner", "彩色大理石・角", "彩绘大理石·转角")}.items():
    for i in range(1, 13):
        pattern = media.image(f"greek_marble_painted_{part}_{i}.png")
        base = marble.resize(pattern.size, 0).convert("RGBA")
        blue = pattern.copy()
        blue.putdata([(0, g * 88 // 255, b * 175 // 255, a) for r, g, b, a in pattern.getdata()])
        base.alpha_composite(blue)
        name = f"marble_painted_{part}_{i}"
        blocks.append(p.block(name, [f"{n} {i}" for n in names], p.texture(f"blocks/{name}", base), tags=KINDS["stone"][0], hardness=2))
for scene, texts in {
    "horse": ("un cheval", "a horse", "馬", "马"), "horses": ("les chevaux", "horses", "馬たち", "群马"), "rider": ("le cavalier", "a rider", "騎手", "骑手"), "chariot": ("le char", "a chariot", "戦車", "战车"), "centaur_and_man": ("le centaure", "a centaur", "ケンタウロス", "半人马"),
    "gaurd": ("le garde", "a guard", "衛兵", "卫兵"), "crowd": ("la foule", "a crowd", "群衆", "人群"), "man_standing": ("l'homme debout", "a standing man", "立つ男", "站立者"), "man_kneeling": ("l'homme à genoux", "a kneeling man", "跪く男", "跪者"), "man_laying": ("l'homme couché", "a lying man", "横たわる男", "卧者"),
    "two_men": ("deux hommes", "two men", "二人の男", "二人"), "three_men": ("trois hommes", "three men", "三人の男", "三人"),
}.items():
    add(f"greek:metope_{scene}", (f"Métope : {texts[0]}", f"Metope: {texts[1]}", f"メトープ：{texts[2]}", f"陇间壁：{texts[3]}"), "stone", name=f"metope_{scene.replace('gaurd', 'guard')}")



def clay(name: str) -> str:
    """Image d'un maillage, entière (elle n'est pas toujours carrée)."""
    return p.texture(f"blocks/{name.removeprefix('greek_')}", media.image(f"{name}.png"))


def animated(name: str, source: str, frames: int, fps: int) -> str:
    """Bande d'images animée."""
    picture_id = p.texture(f"blocks/{name}", media.image(source))
    p.write(f"textures/blocks/{name}.png.anim.json", {"fps": fps, "frames": frames})
    return picture_id


# Un maillage prend une liste : une image par matière du fichier ; `none` cache la matière.
none = p.texture("blocks/none", media.image("greek_fire.png").crop((0, 0, 16, 16)).point(lambda _: 0))
fire = animated("bowl_fire_animated", "greek_fire.png", 8, 8)
VASES = {"amphora": ("Amphore", "Amphora", "アンフォラ", "双耳瓶"), "stamnos": ("Stamnos", "Stamnos", "スタムノス", "双耳罐")}
for shape, names in VASES.items():
    for i in range(1, 5):
        mesh(f"vase_{shape}_{i}", f"greek_vase_{shape}", [f"{n} {i}" for n in names], "stone", clay(f"greek_vase_{shape}_{i}"), [-0.3125, -0.5, -0.3125, 0.3125, 0.5, 0.3125])
for i, names in enumerate((("Volets à croisillons", "Lattice shutters", "格子の鎧戸", "格子百叶窗"), ("Volets à planches", "Plank shutters", "板の鎧戸", "木板百叶窗"), ("Volets à lames", "Louvred shutters", "羽板の鎧戸", "条板百叶窗")), 1):
    panel, name, box = clay(f"greek_shutters_{i}"), f"shutters_{i}", [-0.5, -0.5, 0.375, 0.5, 0.5, 0.5]
    mesh(name, "greek_shutters", names, "wood", [panel, none], box, interact={"toggle": f"{name}_open", "sound": "vanilla:door_wood_open"})
    mesh(f"{name}_open", "greek_shutters", tuple(f"{t}{s}" for t, s in zip(names, (" ouverts", " (open)", "（開）", "（打开）"))), "wood", [none, panel], box, item=False, interact={"toggle": name, "sound": "vanilla:door_wood_close"})
metal, chain = clay("greek_fire_bowl"), clay("greek_chain")
for name, texts, more in (("fire_bowl", ("Vasque à feu", "Fire bowl", "火鉢", "火盆"), []), ("fire_bowl_hanging", ("Vasque suspendue", "Hanging fire bowl", "吊り火鉢", "悬挂火盆"), [chain])):
    box = [-0.5, -0.5, -0.5, 0.5, -0.25, 0.5]
    mesh(name, f"greek_{name}", texts, "metal", [metal, none, *more], box, "greek_fire_bowl_inv.png", interact={"toggle": f"{name}_lit", "sound": "vanilla:fuse"})
    mesh(f"{name}_lit", f"greek_{name}", tuple(f"{t}{s}" for t, s in zip(texts, (" allumée", " (lit)", "（点火）", "（点燃）"))), "metal", [metal, fire, *more], box, "greek_fire_bowl_lit_inv.png", graphics={"light": 12}, interact={"toggle": name, "sound": "vanilla:extinguish"})
mesh("oil_lamp", "greek_lamp", ("Lampe à huile", "Oil lamp", "オイルランプ", "油灯"), "light", [clay("greek_lamp"), animated("lamp_flame_animated", "greek_lamp.png", 4, 4)], [-0.375, -0.5, -0.375, 0.375, -0.25, 0.375], "greek_lamp_inv.png", graphics={"light": 8})
mesh("gilded_chain", "greek_chain", ("Chaîne dorée", "Gilded chain", "金の鎖", "金链"), "metal", chain, [-0.1, -0.5, -0.1, 0.1, 0.5, 0.1], "greek_chain_inv.png")
mesh("acroterion", "greek_acroterion", ("Acrotère", "Acroterion", "アクロテリオン", "山花像座"), "stone", [clay("greek_acroterion"), none], [-0.5, -0.5, 0.3, 0.5, 0.5, 0.5])

# Sans ce que « vanilla » possède déjà : chaise, table, ruche, étagères, établi, terre cuite.
# ── X-Decor ─────────────────────────────────────────────────────────────────
for node, kind, texts in (
    ("wood_tile_x", "wood", ("Parquet en bois", "Wooden tile", "木のタイル", "木质拼砖")), ("stone_tile_x", "stone", ("Dalle de pierre", "Stone tile", "石のタイル", "石砖面")), ("coalstone_tile", "stone", ("Damier de charbon", "Coal stone tile", "石炭の市松タイル", "煤石棋盘砖")),
    ("desertstone_tile", "stone", ("Dalle du désert", "Desert stone tile", "砂漠石のタイル", "沙漠石砖")), ("moonbrick", "stone", ("Briques de lune", "Moon bricks", "月のレンガ", "月砖")), ("stone_rune", "stone", ("Pierre runique", "Runestone", "ルーン石", "符文石")),
    ("cactusbrick", "stone", ("Briques de cactus", "Cactus bricks", "サボテンレンガ", "仙人掌砖")), ("cushion_block", "soft", ("Bloc de coussin", "Cushion block", "クッションブロック", "坐垫块")),
    ("radio", "wood", ("Poste de radio", "Radio", "ラジオ", "收音机")), ("speaker", "wood", ("Enceinte", "Speaker", "スピーカー", "音箱")), ("tv", "metal", ("Téléviseur", "Television", "テレビ", "电视")),
    ("mailbox", "metal", ("Boîte aux lettres", "Mailbox", "郵便受け", "邮箱")),
    ("wooden_lightbox", "light", ("Lanterne-caisson en bois", "Wooden light box", "木の照明箱", "木灯箱")), ("wooden2_lightbox", "light", ("Caisson étoilé", "Star light box", "星の照明箱", "星形灯箱")), ("iron_lightbox", "light", ("Caisson en fer", "Iron light box", "鉄の照明箱", "铁灯箱")),
    ("tatami", "soft", ("Tatami", "Tatami", "畳", "榻榻米")), ("cushion", "soft", ("Coussin de sol", "Floor cushion", "座布団", "蒲团")), ("stonepath", "stone", ("Pas japonais", "Stepping stones", "飛び石", "踏脚石")),
    ("baricade", "wood", ("Barricade", "Barricade", "バリケード", "路障")), ("cobweb", "soft", ("Toile d'araignée", "Cobweb", "クモの巣", "蜘蛛网")), ("lantern", "light", ("Lanterne à flamme", "Flame lantern", "炎のランタン", "火焰提灯")), ("candle", "light", ("Bougie", "Candle", "ろうそく", "蜡烛")), ("ivy", "plant", ("Lierre", "Ivy", "ツタ", "常春藤")), ("rope", "plant", ("Corde", "Rope", "ロープ", "绳子")),
):
    extra = {}
    if node == "cobweb":
        extra = {"physics": {"sinking": 0.8}}
    elif node in ("rope", "ivy"):
        extra = {"physics": {"climbable": True}}
    elif node == "stonepath":  # le mod reprend la pierre du jeu
        extra = {"picture_": "vanilla:stone"}
    add(f"xdecor:{node}", texts, kind, name=node.removesuffix("_x").replace("baricade", "barricade"), **extra)
add("xdecor:trampoline", ("Trampoline", "Trampoline", "トランポリン", "蹦床"), "soft", physics={"bounciness": 0.9})
glass = add("xdecor:woodframed_glass", ("Vitre à cadre de bois", "Wood-framed glass", "木枠ガラス", "木框玻璃"), "glass", picture_=picture("xdecor_woodframed_glass.png", "woodframed_glass"), graphics={"material": "CUTOUT", "connected": True})
for flower, names in {"rose": ("Rose", "Rose", "バラ", "玫瑰"), "tulip": ("Tulipe", "Tulip", "チューリップ", "郁金香"), "tulip_black": ("Tulipe noire", "Black tulip", "黒いチューリップ", "黑郁金香"), "geranium": ("Géranium", "Geranium", "ゼラニウム", "天竺葵"), "viola": ("Violette", "Viola", "スミレ", "三色堇"),
                      "dandelion_white": ("Pissenlit blanc", "White dandelion", "白いタンポポ", "白蒲公英"), "dandelion_yellow": ("Pissenlit jaune", "Yellow dandelion", "黄色いタンポポ", "黄蒲公英"), "chrysanthemum_green": ("Chrysanthème vert", "Green chrysanthemum", "緑の菊", "绿菊")}.items():
    add(f"xdecor:potted_{flower}", (f"{names[0]} en jardinière", f"{names[1]} in a planter", f"{names[2]}の植木箱", f"{names[3]}花盆"), "plant")
for i in range(1, 5):
    # Accroché au mur : le tableau est contre le bloc de derrière.
    name = f"painting_{i}"
    blocks.append(p.block(name, (f"Tableau {i}", f"Painting {i}", f"絵画 {i}", f"画 {i}"), picture(f"xdecor_painting_{i}.png", name), tags=KINDS["wood"][0], sounds="vanilla:wood", hardness=0.5, tool="axe", graphics={"material": "CUTOUT"}, type="nodebox", nodebox=[[-0.5, -0.5, 0.4375, 0.5, 0.5, 0.5]], physics={"solid": False}, gameplay={"solid": False}))

# ── Arches (Simple Arcs) ────────────────────────────────────────────────────
MATERIALS = {"cobble": ("cobblestone", ("de pavés", "Cobblestone", "丸石", "圆石")), "stone_bricks": ("stone_bricks", ("de briques de pierre", "Stone brick", "石レンガ", "石砖")), "bricks": ("bricks", ("de briques", "Brick", "レンガ", "红砖")), "marble": ("marble", ("de marbre", "Marble", "大理石", "大理石")),
             "oak_planks": ("oak_planks", ("de chêne", "Oak", "オーク", "橡木")), "quartzite": ("quartzite", ("de quartzite", "Quartzite", "珪岩", "石英岩"))}
SHAPES = {"arc": ("Arche", "arch", "のアーチ", "拱"), "outer_arc": ("Arche d'angle", "corner arch", "の角アーチ", "转角拱"), "inner_arc": ("Arche d'angle rentrant", "inner corner arch", "の入隅アーチ", "内角拱")}
for material, (texture, (fr, en, ja, zh)) in MATERIALS.items():
    for shape, (sfr, sen, sja, szh) in SHAPES.items():
        name = f"{material}_{shape}"
        kind = "wood" if material == "oak_planks" else "stone"
        blocks.append(p.block(name, (f"{sfr} {fr}", f"{en} {sen}", f"{ja}{sja}", f"{zh}{szh}"), f"vanilla:{texture}", tags=KINDS[kind][0], sounds=KINDS[kind][1], hardness=2, tool=KINDS[kind][3], type="nodebox", nodebox=nodes[f"pkarcs:cobble_{shape}"]["node_box"]["fixed"]))
    recipes += [{"type": "recipe", "id": f"{material}_arc", "category": "building", "pattern": ["MMM", "M  ", "M  "], "key": {"M": f"vanilla:{material}"}, "result": {"item": f"{material}_arc", "count": 5}},
                {"type": "recipe", "id": f"{material}_outer_arc", "category": "building", "ingredients": [f"decor:{material}_arc"], "result": {"item": f"{material}_outer_arc", "count": 1}},
                {"type": "recipe", "id": f"{material}_inner_arc", "category": "building", "ingredients": [f"decor:{material}_outer_arc"], "result": {"item": f"{material}_inner_arc", "count": 1}}]
p.write("blocks/blocks.json", blocks)


# ── Recettes ────────────────────────────────────────────────────────────────
def craft(result: str, count: int, pattern: list[str], **key):
    recipes.append({"type": "recipe", "id": result, "category": "decoration", "pattern": pattern, "key": {k: v if ":" in v else f"vanilla:{v}" for k, v in key.items()}, "result": {"item": result, "count": count}})


D = "decor:"
craft("marble_polished", 4, ["MM", "MM"], M="marble")
craft("marble_polished_block", 4, ["MM", "MM"], M=D + "marble_polished")
craft("marble_pillar", 3, ["M", "M", "M"], M=D + "marble_polished")
craft("marble_cobble", 1, ["M"], M="marble")
craft("render", 4, ["SC", "CS"], S="sand", C="clay")
craft("red_clay_fired", 4, ["CR", "RC"], C="clay", R="red_dye")
craft("blue_wood", 4, ["WW", "WW", "D "], W="oak_planks", D="blue_dye")
craft("gilded_gold", 2, ["G", "G"], G="gold_ingot")
craft("triglyph", 3, ["MMM"], M=D + "marble_polished")
craft("triglyph_blue", 3, ["TTT", " D "], T=D + "triglyph", D="blue_dye")
for i, order in enumerate(("doric", "ionic", "corinthian"), 1):
    craft(f"marble_pillar_base_{order}", i, ["P" * i, "M" * i], P=D + "marble_pillar", M=D + "marble_polished")
    craft(f"marble_pillar_head_{order}", i, ["M" * i, "P" * i], P=D + "marble_pillar", M=D + "marble_polished")
craft("marble_tile_1", 8, ["MMM", "M M", "MMM"], M=D + "marble_polished")
craft("marble_painted_center_1", 4, ["MM", "MM", "D "], M=D + "marble_polished", D="blue_dye")
craft("metope_horse", 2, ["MM", "RR"], M=D + "marble_polished", R="red_dye")
craft("vase_amphora_1", 1, ["C C", "C C", " C "], C="clay")
craft("vase_stamnos_1", 1, ["C C", "CCC"], C="clay")
craft("shutters_1", 2, ["WDW", "W W", "W W"], W="oak_planks", D="blue_dye")
craft("fire_bowl", 1, ["C C", " G "], C="coal", G="gold_ingot")
craft("fire_bowl_hanging", 1, [" A ", " B "], A=D + "gilded_chain", B=D + "fire_bowl")
craft("oil_lamp", 2, ["CTC"], C="clay", T="torch")
craft("gilded_chain", 6, ["G", "G"], G="gold_ingot")
craft("acroterion", 2, [" M ", "MMM"], M=D + "marble_polished")
# Séries : chaque pièce se retaille en la suivante, et la dernière redonne la première.
for series, last in (("marble_tile", 6), ("marble_painted_center", 12), ("marble_painted_edge", 12), ("marble_painted_corner", 12), ("vase_amphora", 4), ("vase_stamnos", 4), ("shutters", 3), ("painting", 4)):
    for i in range(1, last + 1):
        source = f"{series}_{i}"
        result = f"{series}_{i % last + 1}"
        recipes.append({"type": "recipe", "id": f"{result}_from_{source}", "category": "decoration", "ingredients": [D + source], "result": {"item": result, "count": 1}})
recipes.append({"type": "recipe", "id": "marble_painted_edge", "category": "decoration", "ingredients": [D + "marble_painted_center_1"] * 2, "result": {"item": "marble_painted_edge_1", "count": 2}})
recipes.append({"type": "recipe", "id": "marble_painted_corner", "category": "decoration", "ingredients": [D + "marble_painted_edge_1"] * 2, "result": {"item": "marble_painted_corner_1", "count": 2}})
scenes = [b["id"] for b in blocks if b["id"].startswith("metope_")]
for a, b in zip(scenes, scenes[1:] + scenes[:1]):
    recipes.append({"type": "recipe", "id": f"{b}_from_{a}", "category": "decoration", "ingredients": [D + a], "result": {"item": b, "count": 1}})
craft("wood_tile", 4, ["PP", "PP"], P="oak_slab")
craft("stone_tile", 4, ["SS", "SS"], S="stone_bricks")
craft("coalstone_tile", 4, ["CS", "SC"], C="coal", S="stone")
craft("desertstone_tile", 4, ["SS", "SS"], S="sandstone")
craft("moonbrick", 4, ["SB", "BS"], S="stone", B="bricks")
craft("stone_rune", 4, ["SSS", "S S", "SSS"], S="stone_bricks")
craft("cactusbrick", 4, ["CB", "BC"], C="cactus", B="bricks")
craft("cushion", 3, ["WWW"], W="red_wool")
craft("cushion_block", 1, ["C", "C"], C=D + "cushion")
craft("tatami", 4, ["WWW"], W="wheat")
craft("stonepath", 16, ["S S", " S "], S="stone")
craft("barricade", 4, ["S S", " S ", "S S"], S="stick")
craft("cobweb", 2, ["S S", " S ", "S S"], S="string")
craft("lantern", 2, ["I", "T", "I"], I="iron_ingot", T="torch")
craft("candle", 4, ["S", "C"], S="string", C="coal")
craft("rope", 3, ["S", "S", "S"], S="string")
craft("trampoline", 1, ["WWW", "S S"], W="red_wool", S="stick")
craft("woodframed_glass", 4, ["SGS", "GGG", "SGS"], S="stick", G="glass")
craft("painting_1", 1, ["SSS", "SPS", "SSS"], S="stick", P="paper")
craft("mailbox", 1, ["III", "IPI", "III"], I="iron_ingot", P="paper")
craft("radio", 1, ["PIP", "PGP", "PPP"], P="oak_planks", I="iron_ingot", G="gold_ingot")
craft("speaker", 1, ["PPP", "PIP", "PWP"], P="oak_planks", I="iron_ingot", W="white_wool")
craft("tv", 1, ["III", "IGI", "IRI"], I="iron_ingot", G="glass", R="gold_ingot")
craft("wooden_lightbox", 1, ["STS", "TGT", "STS"], S="stick", T="torch", G="glass")
craft("wooden2_lightbox", 1, ["L"], L=D + "wooden_lightbox")
craft("iron_lightbox", 1, ["ITI", "TGT", "ITI"], I="iron_ingot", T="torch", G="glass")
FLOWERS = ("rose", "tulip", "tulip_black", "geranium", "viola", "dandelion_white", "dandelion_yellow", "chrysanthemum_green")
craft("potted_rose", 1, ["F", "B"], F="poppy", B="bricks")
for a, b in zip(FLOWERS, FLOWERS[1:] + FLOWERS[:1]):
    recipes.append({"type": "recipe", "id": f"potted_{b}_from_{a}", "category": "decoration", "ingredients": [f"{D}potted_{a}"], "result": {"item": f"potted_{b}", "count": 1}})
craft("ivy", 4, ["LL"], L="oak_leaves")
p.write("recipes/recipes.json", recipes)

p.text("plugin.decor.name", "Décoration", "Decoration", "装飾", "装饰")
p.text("plugin.decor.category", "décoration", "decoration", "装飾", "装饰")
p.text("plugin.decor.description", "Mobilier, colonnes, marbres peints, vases, vasques à feu et arches, d'après les mods Luanti « X-Decor-libre », « Greek » et « Simple Arcs ».", "Furniture, columns, painted marble, vases, fire bowls and arches, after the Luanti mods “X-Decor-libre”, “Greek” and “Simple Arcs”.",
       "家具、柱、彩色大理石、壺、火鉢、アーチ。Luanti MOD「X-Decor-libre」「Greek」「Simple Arcs」に基づく。", "家具、立柱、彩绘大理石、陶瓶、火盆与拱门，源自 Luanti 模组“X-Decor-libre”“Greek”“Simple Arcs”。")
p.licence("mods/xdecor", "X-Decor-libre", "kilbith, Wuzzy and contributors", "code BSD, media CC0 and CC BY as stated in its licence file", "LICENSE.txt")
p.licence("mods/greek", "Greek", "GreenXenith", "MIT", "LICENSE.txt")
p.licence("mods/pkarcs", "Simple Arcs", "PEAK", "LGPL 2.1 (shapes only)", "LICENSE")
p.finish()
known = {b["id"] for b in blocks}
print(len(blocks), "blocs,", len(recipes), "recettes ; doublons :", len(blocks) - len(known), file=sys.stderr)
