#!/usr/bin/env python3
"""Plugin « wilds » : sept biomes, leurs arbres et leurs ruines, du mod Luanti « Everness » (SaKeL, LGPL 2.1 / CC BY-SA 4.0).

Argument : le export.json produit par le mod `exporter` (tuiles, lumière et forme de chaque nœud).
"""
import json
import string
import sys

import mts
from luanti import LUANTI, Media, Plugin

nodes = json.loads(open(sys.argv[1], encoding="utf-8").read())["nodes"]
p = Plugin("wilds")
media = Media("mods/everness")
W, V = "wilds:", "vanilla:"
SCHEMATICS = LUANTI / "mods/everness/schematics"

# nœud : (textes, genre) ; genre : stone, soil, sand, wood, planks, leaves, plant, glow, ice.
BLOCKS = {
    "coral_dirt": (("Terre corallienne", "Coral dirt", "サンゴの土", "珊瑚土"), "soil"), "dirt_with_coral_grass": (("Herbe corallienne", "Coral grass block", "サンゴ草ブロック", "珊瑚草方块"), "soil"),
    "coral_desert_stone": (("Pierre corallienne", "Coral stone", "サンゴ石", "珊瑚石"), "stone"), "coral_sand": (("Sable corallien", "Coral sand", "サンゴ砂", "珊瑚沙"), "sand"),
    "coral_tree": (("Tronc de corail", "Coral log", "サンゴの原木", "珊瑚原木"), "wood"), "coral_wood": (("Planches de corail", "Coral planks", "サンゴの板材", "珊瑚木板"), "planks"),
    "coral_tree_bioluminescent": (("Tronc de corail luisant", "Glowing coral log", "光るサンゴの原木", "发光珊瑚原木"), "wood"), "coral_leaves": (("Feuillage de corail", "Coral leaves", "サンゴの葉", "珊瑚树叶"), "leaves"),
    "coral_bones": (("Os de corail", "Coral bones", "サンゴの骨", "珊瑚骨"), "stone"), "coral_bones_brick": (("Briques d'os de corail", "Coral bone bricks", "サンゴ骨レンガ", "珊瑚骨砖"), "stone"),
    "coral_grass_orange": (("Herbe de corail orange", "Orange coral grass", "橙サンゴ草", "橙色珊瑚草"), "plant"), "coral_grass_tall": (("Hautes herbes de corail", "Tall coral grass", "背の高いサンゴ草", "高珊瑚草"), "plant"),
    "globulagus": (("Globulagus", "Globulagus", "グロブラガス", "球藻草"), "plant"), "coral_bush": (("Buisson de corail", "Coral bush", "サンゴの茂み", "珊瑚灌木"), "plant"), "coral_shrub": (("Arbrisseau de corail", "Coral shrub", "サンゴの低木", "珊瑚矮树"), "plant"),
    "coral_plant_bioluminescent": (("Plante de corail luisante", "Glowing coral plant", "光るサンゴ植物", "发光珊瑚植物"), "plant"),
    "crystal_dirt": (("Terre de cristal", "Crystal dirt", "水晶の土", "水晶土"), "soil"), "dirt_with_crystal_grass": (("Herbe de cristal", "Crystal grass block", "水晶草ブロック", "水晶草方块"), "soil"),
    "crystal_stone": (("Pierre de cristal", "Crystal stone", "水晶石", "水晶石"), "stone"), "crystal_sand": (("Sable de cristal", "Crystal sand", "水晶砂", "水晶沙"), "sand"),
    "crystal_tree": (("Tronc de cristal", "Crystal log", "水晶の原木", "水晶原木"), "wood"), "crystal_wood": (("Planches de cristal", "Crystal planks", "水晶の板材", "水晶木板"), "planks"), "crystal_leaves": (("Feuillage de cristal", "Crystal leaves", "水晶の葉", "水晶树叶"), "leaves"),
    "crystal_grass_3": (("Herbe de cristal haute", "Tall crystal grass", "高い水晶草", "高水晶草"), "plant"), "crystal_grass_1": (("Herbe de cristal rase", "Short crystal grass", "短い水晶草", "矮水晶草"), "plant"),
    "twisted_crystal_grass": (("Herbe de cristal torsadée", "Twisted crystal grass", "ねじれ水晶草", "扭曲水晶草"), "plant"), "crystal_mushrooms": (("Champignons de cristal", "Crystal mushrooms", "水晶キノコ", "水晶蘑菇"), "plant"),
    "crystal_bush_leaves": (("Buisson de cristal", "Crystal bush", "水晶の茂み", "水晶灌木"), "leaves"), "crystal_cyan": (("Cristal cyan", "Cyan crystal", "シアン水晶", "青色水晶"), "plant"), "crystal_purple": (("Cristal pourpre", "Purple crystal", "紫水晶の芽", "紫色水晶"), "plant"),
    "crystal_block_purple": (("Bloc de cristal pourpre", "Purple crystal block", "紫水晶ブロック", "紫色水晶块"), "ice"), "crystal_block_cyan": (("Bloc de cristal cyan", "Cyan crystal block", "シアン水晶ブロック", "青色水晶块"), "ice"),
    "quartz_block": (("Quartz clair", "Clear quartz", "澄んだ石英", "净石英"), "stone"), "quartz_chiseled": (("Quartz clair ciselé", "Chiseled clear quartz", "模様入り澄んだ石英", "錾制净石英"), "stone"), "quartz_pillar": (("Pilier de quartz clair", "Clear quartz pillar", "澄んだ石英の柱", "净石英柱"), "stone"),
    "cursed_dirt": (("Terre maudite", "Cursed dirt", "呪われた土", "诅咒土"), "soil"), "dirt_with_cursed_grass": (("Herbe maudite", "Cursed grass block", "呪われた草ブロック", "诅咒草方块"), "soil"),
    "cursed_stone": (("Pierre maudite", "Cursed stone", "呪われた石", "诅咒石"), "stone"), "cursed_stone_carved": (("Pierre maudite gravée", "Carved cursed stone", "彫られた呪いの石", "雕纹诅咒石"), "stone"), "cursed_sand": (("Sable maudit", "Cursed sand", "呪われた砂", "诅咒沙"), "sand"),
    "cursed_brick": (("Briques maudites", "Cursed bricks", "呪われたレンガ", "诅咒砖"), "stone"), "cursed_brick_with_growth": (("Briques maudites envahies", "Overgrown cursed bricks", "苔むした呪いのレンガ", "覆苔诅咒砖"), "stone"),
    "cursed_brick_mixed": (("Briques maudites mêlées", "Mixed cursed bricks", "混じった呪いのレンガ", "混合诅咒砖"), "stone"), "cursed_brick_carved": (("Briques maudites gravées", "Carved cursed bricks", "彫られた呪いのレンガ", "雕纹诅咒砖"), "stone"),
    "cursed_sandstone_block": (("Grès maudit", "Cursed sandstone", "呪われた砂岩", "诅咒砂岩"), "stone"), "cursed_sandstone_brick": (("Briques de grès maudit", "Cursed sandstone bricks", "呪われた砂岩レンガ", "诅咒砂岩砖"), "stone"),
    "cursed_dream_stone": (("Pierre des songes", "Dream stone", "夢見の石", "梦石"), "glow"), "cursed_bush_leaves": (("Buisson maudit", "Cursed bush", "呪われた茂み", "诅咒灌木"), "leaves"),
    "dry_tree": (("Tronc sec", "Dry log", "枯れた原木", "枯原木"), "wood"), "dry_wood": (("Planches sèches", "Dry planks", "枯れた板材", "枯木板"), "planks"), "dry_branches": (("Branches sèches", "Dry branches", "枯れ枝", "枯枝"), "leaves"),
    "red_castor_4": (("Ricin rouge", "Red castor", "赤トウゴマ", "红蓖麻"), "plant"), "red_castor_2": (("Jeune ricin rouge", "Young red castor", "若い赤トウゴマ", "幼红蓖麻"), "plant"), "egg_plant": (("Plante à œuf", "Egg plant", "タマゴ草", "蛋形植物"), "plant"),
    "ngrass_1": (("Herbe néante", "Nether grass", "冥草", "冥草"), "plant"), "ivis_moss": (("Mousse d'Ivis", "Ivis moss", "イビスの苔", "伊维斯苔"), "plant"),
    "dry_dirt": (("Terre aride", "Dry earth", "乾いた大地の土", "旱土"), "soil"), "dry_dirt_with_dry_grass": (("Herbe aride", "Dry earth with grass", "乾いた草ブロック", "旱草方块"), "soil"), "dry_grass_4": (("Hautes herbes sèches", "Tall dry grass", "高い枯れ草", "高干草"), "plant"), "dry_grass_2": (("Herbes sèches", "Dry grass", "枯れ草", "干草"), "plant"),
    "baobab_tree": (("Tronc de baobab", "Baobab log", "バオバブの原木", "猴面包树原木"), "wood"), "baobab_wood": (("Planches de baobab", "Baobab planks", "バオバブの板材", "猴面包树木板"), "planks"), "baobab_leaves": (("Feuillage de baobab", "Baobab leaves", "バオバブの葉", "猴面包树树叶"), "leaves"),
    "forsaken_desert_sand": (("Sable délaissé", "Forsaken sand", "見捨てられた砂", "遗弃沙"), "sand"), "forsaken_desert_stone": (("Pierre délaissée", "Forsaken stone", "見捨てられた石", "遗弃石"), "stone"), "forsaken_desert_cobble": (("Pavés délaissés", "Forsaken cobble", "見捨てられた丸石", "遗弃圆石"), "stone"),
    "forsaken_desert_brick": (("Briques délaissées", "Forsaken bricks", "見捨てられたレンガ", "遗弃砖"), "stone"), "forsaken_desert_brick_red": (("Briques délaissées rouges", "Red forsaken bricks", "赤い見捨てられたレンガ", "红色遗弃砖"), "stone"),
    "forsaken_desert_chiseled_stone": (("Pierre délaissée ciselée", "Chiseled forsaken stone", "模様入り見捨てられた石", "錾制遗弃石"), "stone"), "forsaken_desert_engraved_stone": (("Pierre délaissée gravée", "Engraved forsaken stone", "刻まれた見捨てられた石", "刻纹遗弃石"), "stone"),
    "forsaken_desert_plant_1": (("Succulente", "Succulent", "多肉植物", "多肉植物"), "plant"), "forsaken_desert_plant_2": (("Fleur des dunes", "Dune flower", "砂丘の花", "沙丘花"), "plant"), "termite_block": (("Termitière", "Termite mound", "シロアリの巣", "白蚁丘"), "soil"),
    "hollow_tree": (("Tronc creux", "Hollow log", "空洞の原木", "空心原木"), "wood"), "agave_leaf_2": (("Agave", "Agave", "リュウゼツラン", "龙舌兰"), "plant"),
    "forsaken_tundra_dirt": (("Terre de toundra", "Tundra dirt", "ツンドラの土", "苔原土"), "soil"), "forsaken_tundra_dirt_with_grass": (("Herbe de toundra", "Tundra grass block", "ツンドラの草ブロック", "苔原草方块"), "soil"), "forsaken_tundra_stone": (("Pierre de toundra", "Tundra stone", "ツンドラの石", "苔原石"), "stone"),
    "forsaken_tundra_rocks": (("Rochers de toundra", "Tundra rocks", "ツンドラの岩", "苔原岩"), "stone"), "forsaken_tundra_brick": (("Briques de toundra", "Tundra bricks", "ツンドラレンガ", "苔原砖"), "stone"), "forsaken_tundra_cobble": (("Pavés de toundra", "Tundra cobble", "ツンドラの丸石", "苔原圆石"), "stone"),
    "bloodspore_plant": (("Sanguispore", "Bloodspore", "血胞子草", "血孢子草"), "plant"), "bloodspore_plant_small": (("Petite sanguispore", "Small bloodspore", "小さな血胞子草", "小血孢子草"), "plant"), "volcanic_sulfur": (("Soufre volcanique", "Volcanic sulphur", "火山の硫黄", "火山硫磺"), "stone"), "sulfur_stone": (("Pierre de soufre", "Sulphur stone", "硫黄石", "硫磺石"), "stone"),
    "volcanic_rock": (("Roche volcanique", "Volcanic rock", "火山岩", "火山岩"), "stone"), "volcanic_rock_with_magma": (("Roche au magma", "Magma rock", "マグマの岩", "岩浆岩"), "glow"),
    "frosted_snowblock": (("Neige givrée", "Frosted snow", "霜雪", "霜雪"), "sand"), "frosted_ice": (("Glace givrée", "Frosted ice", "霜氷", "霜冰"), "ice"), "frosted_cave_ice_illuminating": (("Glace luisante", "Glowing ice", "光る氷", "发光冰"), "ice"),
    "frosted_icicle_floor": (("Stalagmite de glace", "Ice stalagmite", "氷筍", "冰笋"), "plant"), "bone": (("Os géant", "Giant bone", "巨大な骨", "巨骨"), "stone"), "snowcobble": (("Pavés enneigés", "Snowy cobble", "雪の丸石", "覆雪圆石"), "stone"),
    "sequoia_tree": (("Tronc de séquoia", "Sequoia log", "セコイアの原木", "巨杉原木"), "wood"), "sequoia_wood": (("Planches de séquoia", "Sequoia planks", "セコイアの板材", "巨杉木板"), "planks"),
    "lava_tree": (("Tronc de lave", "Lava log", "溶岩の原木", "熔岩原木"), "wood"), "lava_tree_leaves": (("Feuillage de lave", "Lava leaves", "溶岩の葉", "熔岩树叶"), "leaves"),
    "coral_forest_deep_ocean_lantern": (("Lanterne des abysses", "Abyssal lantern", "深海のランタン", "深海灯"), "glow"), "pyrite_lantern": (("Lanterne de pyrite", "Pyrite lantern", "黄鉄鉱のランタン", "黄铁矿灯"), "glow"),
    "bamboo_mosaic_wood": (("Mosaïque de bambou", "Bamboo mosaic", "竹モザイク", "竹马赛克"), "planks"), "bamboo_wood": (("Planches de bambou", "Bamboo planks", "竹の板材", "竹板"), "planks"),
}
KINDS = {  # étiquettes, sons, dureté, outil
    "stone": (("stone",), "vanilla:stone", 2, "pickaxe"), "glow": (("stone", "light"), "vanilla:stone", 1.5, "pickaxe"), "ice": (("ice",), "vanilla:glass", 0.8, "pickaxe"), "soil": (("soil", "terrain"), "vanilla:dirt", 0.7, "shovel"), "sand": (("sand", "terrain"), "vanilla:sand", 0.6, "shovel"),
    "wood": (("wood", "logs"), "vanilla:wood", 2, "axe"), "planks": (("wood", "planks"), "vanilla:wood", 2, "axe"), "leaves": (("leaves",), "vanilla:leaves", 0.3, "shears"), "plant": (("plant",), "vanilla:plant", 0, "shears"),
}


def image(tile):
    """Première image d'une tuile (animée : la première)."""
    name = tile if isinstance(tile, str) else tile["name"]
    picture = media.image(name)
    if picture.height > picture.width:
        picture = picture.crop((0, 0, picture.width, picture.width))
    return picture.resize((16, 16), 0) if picture.width not in (16, 32, 64) else picture


blocks = []
for name, (texts, kind) in BLOCKS.items():
    node = nodes["everness:" + name]
    tiles = node["tiles"]
    tags, sounds, hardness, tool = KINDS[kind]
    if len(tiles) == 1 or kind == "plant":
        picture = p.texture(f"blocks/{name}", image(tiles[0]))
    else:
        picture = {"top": p.texture(f"blocks/{name}_top", image(tiles[0])), "bottom": p.texture(f"blocks/{name}_bottom", image(tiles[1])), "side": p.texture(f"blocks/{name}", image(tiles[2]))}
    graphics = {}
    if kind in ("plant", "leaves"):
        graphics["material"] = "CUTOUT"
        if kind == "leaves":
            graphics["backfaceCulling"] = False
    light = node.get("light_source") or 0
    if light:
        graphics["light"] = light
    extra = {"shape": "cross", "physics": {"solid": False}} if kind == "plant" else {}
    block = p.block(name, texts, picture, tags=tags, sounds=sounds, hardness=hardness, tool=tool, graphics=graphics, **extra, **({"gameplay": {"solid": False}} if kind == "plant" else {}))
    if kind == "leaves":
        block["gameplay"]["drops"] = {"item": f"{W}{name}", "count": 1, "chance": 0.1}
    blocks.append(block)
# Coffre des ruines : plein une seule fois (src/main.cpp), puis coffre ordinaire.
faces = {side: p.texture(f"blocks/chest_{side}", image(f"everness_chest_{side}.png")) for side in ("top", "front", "side")}
blocks.append(p.block("ruin_chest", ("Coffre des ruines", "Ruin chest", "遺跡のチェスト", "遗迹箱子"), {"top": faces["top"], "bottom": faces["top"], "side": faces["side"], "south": faces["front"], "north": faces["front"]}, about=("Clic droit : il rend son trésor, une seule fois.", "Right-click: it gives up its treasure, once.", "右クリック：一度だけ宝が出ます。", "右键：交出宝藏，仅一次。"), tags=("wood", "treasure"), sounds="vanilla:wood", hardness=3, tool="axe"))
p.write("blocks/blocks.json", blocks)

# ── Structures ──────────────────────────────────────────────────────────────
OTHERS = {
    "default:lava_source": "vanilla:lava", "default:lava_flowing": "vanilla:lava", "default:water_source": "vanilla:water", "default:bookshelf": "vanilla:bookshelf", "chest": "wilds:ruin_chest", "gravel": "vanilla:gravel", "mineral_torch": "vanilla:torch",
    "cobweb": "", "fence_dry_wood": "vanilla:fence", "fence_bamboo_wood": "vanilla:fence", "cursed_bush_stem": "dry_tree", "crystal_bush_stem": "crystal_tree", "baobab_fruit_renewable": "baobab_leaves", "forsaken_desert_plant_3": "forsaken_desert_plant_2",
    "ngrass_2": "ngrass_1", "default:water_flowing": "", "dirt_with_grass_1": "vanilla:grass", "pyriteblock_polished": "vanilla:gold_block", "pyrite_pillar_small": "vanilla:gold_block", "baobab_wood": "baobab_wood", "skull_with_candle": "vanilla:jack_o_lantern", "forsaken_fire": "vanilla:fire",
}
unknown = set()


def target(node: str) -> str:
    """Bloc de Voxelia pour un nœud ; vide : rien."""
    name = node.removeprefix("everness:")
    if name in OTHERS:
        name = OTHERS[name]
        return name if not name or ":" in name else W + name
    if name in BLOCKS:
        return W + name
    if name.startswith("stairs:stair"):  # l'orientation n'a pas d'équivalent dans une structure : bloc plein
        return target("everness:" + name.split("_", 1)[1].removeprefix("inner_").removeprefix("outer_"))
    if name.endswith("_wall") or name.startswith("xpanes:"):
        return V + "iron_bars" if name.startswith("xpanes:") else target("everness:" + name.removesuffix("_wall"))
    if name not in ("air", "ignore", "marker") and not name.startswith(("stairs:slab", "door", "trapdoor", "flowers", "dense_vine", "ivis_vine", "vine", "butterflies:")):
        unknown.add(name)
    return ""


# schéma : décalage vertical de Luanti, et si le bâtiment remplace le terrain
TREES = {"baobab_tree": 0, "coral_tree": 0, "coral_tree_bioluminescent": 0, "coral_bones_tree": -1, "crystal_tree": 0, "crystal_tree_large": 0, "crystal_bush": 1, "cursed_bush": 1, "cursed_dream_tree": 0, "dry_tree": 0, "lava_tree": 0, "hollow_tree": 0, "hollow_tree_large": 0, "forsaken_tundra_rocks": 0,
         "frosted_lands_stalagmite": 1, "frosted_lands_volcanic_rock": 0, "frosted_lands_fossils": 1, "termite_nest": 0, "sulfur_volcano": 0, "coral_volcano": 0, "crystal_purple_cluster": -6}
BUILDINGS = {"crystal_forest_ruins_1": 0, "crystal_forest_ruins_2": 0, "cemetery": 0, "cursed_cabin": 0, "haunted_house": 0, "forsaken_desert_temple": 0, "forsaken_desert_temple_2": 0, "forsaken_desert_temple_3": 0, "frosted_icesheet_igloo": 0, "jungle_temple": 0, "quartz_temple": 0}
SYMBOLS = string.ascii_uppercase + string.ascii_lowercase + string.digits + "#@%&*+=?"
structures = []
for name, offset in {**TREES, **BUILDINGS}.items():
    (sx, sy, sz), names, content, prob, _, _ = mts.read(SCHEMATICS / f"everness_{name}.mts")
    wanted = [target(n) for n in names]
    palette, symbol = {}, {}
    layers = []
    for y in reversed(range(sy)):
        rows = []
        for z in range(sz):
            row = ""
            for x in range(sx):
                i = z * sy * sx + y * sx + x
                block = wanted[content[i]] if prob[i] else ""
                if block and block not in symbol:
                    symbol[block] = SYMBOLS[len(symbol)]
                    palette[symbol[block]] = block
                row += symbol.get(block, " ")
            rows.append(row.rstrip())
        while rows and not rows[-1]:
            rows.pop()
        layers.append(rows)
    while layers and not layers[0]:
        layers.pop(0)
    structures.append({"type": "structure", "id": name, "anchor": [sx // 2, 1 - offset, sz // 2], **({"replaceSolid": True} if name in BUILDINGS or offset < 0 else {}), "palette": palette, "layers": layers})
if unknown:
    print("nœuds sans équivalent :", ", ".join(sorted(unknown)), file=sys.stderr)
path = p.root / "world/structures"
path.mkdir(parents=True, exist_ok=True)
path.joinpath("structures.json").write_text("[\n" + ",\n".join("\t" + json.dumps(s, ensure_ascii=False) for s in structures) + "\n]\n", encoding="utf-8")


# ── Biomes ──────────────────────────────────────────────────────────────────
def biome(name, texts, climate, terrain, ground, plants, builds, sky, fog, grass):
    surface, subsurface, filler, underwater = ground
    on = [W + surface]
    return {
        "type": "biome", "id": name, "displayName": p.text(f"biome.wilds.{name}.name", *texts), "climate": dict(zip(("temperature", "humidity"), climate)), "terrain": dict(zip(("height", "variation", "roughness"), terrain)),
        "blocks": {"surface": W + surface, "subsurface": W + subsurface, "filler": filler, "underwater": W + underwater, "subsurfaceDepth": 3},
        "decorations": [{"structure": W + s, "chance": c, "on": on} for s, c in builds.items()] + [{"block": W + b, "chance": c, "on": on} for b, c in plants.items()],
        "sky": sky, "fog": fog, "colors": {"grass": grass, "foliage": grass},
    }


biomes = [
    biome("coral_forest", ("Forêt de corail", "Coral forest", "サンゴの森", "珊瑚森林"), (0.6, 0.5), (66, 6, 0.45), ("dirt_with_coral_grass", "coral_dirt", W + "coral_desert_stone", "coral_sand"),
          {"coral_grass_orange": 0.09, "globulagus": 0.05, "coral_grass_tall": 0.05, "coral_bush": 0.03, "coral_shrub": 0.03, "coral_plant_bioluminescent": 0.01}, {"coral_tree": 0.0011, "coral_tree_bioluminescent": 0.0015, "coral_bones_tree": 0.0005, "coral_volcano": 0.00008}, [150, 180, 235], [225, 190, 190], [230, 120, 90]),
    biome("crystal_forest", ("Forêt de cristal", "Crystal forest", "水晶の森", "水晶森林"), (0.35, 0.5), (68, 8, 0.5), ("dirt_with_crystal_grass", "crystal_dirt", W + "crystal_stone", "crystal_sand"),
          {"crystal_grass_3": 0.1, "crystal_grass_1": 0.1, "twisted_crystal_grass": 0.02, "crystal_mushrooms": 0.008, "crystal_cyan": 0.003, "crystal_purple": 0.003},
          {"crystal_tree": 0.002, "crystal_tree_large": 0.001, "crystal_bush": 0.006, "crystal_forest_ruins_1": 0.00012, "crystal_forest_ruins_2": 0.00012, "quartz_temple": 0.00004}, [150, 170, 245], [190, 200, 250], [120, 150, 230]),
    biome("cursed_lands", ("Terres maudites", "Cursed lands", "呪われた地", "诅咒之地"), (0.45, 0.85), (65, 5, 0.4), ("dirt_with_cursed_grass", "cursed_dirt", W + "cursed_stone", "cursed_sand"),
          {"red_castor_4": 0.05, "red_castor_2": 0.05, "ngrass_1": 0.03, "egg_plant": 0.01}, {"dry_tree": 0.0025, "cursed_dream_tree": 0.0006, "cursed_bush": 0.006, "cemetery": 0.00009, "cursed_cabin": 0.00007, "haunted_house": 0.00005}, [90, 90, 120], [110, 105, 130], [95, 85, 110]),
    biome("baobab_savanna", ("Savane aux baobabs", "Baobab savanna", "バオバブのサバンナ", "猴面包树草原"), (0.8, 0.3), (66, 4, 0.35), ("dry_dirt_with_dry_grass", "dry_dirt", V + "stone", "dry_dirt"),
          {"dry_grass_4": 0.12, "dry_grass_2": 0.1, "agave_leaf_2": 0.004}, {"baobab_tree": 0.0005, "termite_nest": 0.0008}, [150, 195, 240], [235, 220, 180], [200, 170, 90]),
    biome("forsaken_desert", ("Désert délaissé", "Forsaken desert", "見捨てられた砂漠", "遗弃沙漠"), (1.0, 0.3), (66, 6, 0.35), ("forsaken_desert_sand", "forsaken_desert_sand", W + "forsaken_desert_stone", "forsaken_desert_sand"),
          {"forsaken_desert_plant_1": 0.008, "forsaken_desert_plant_2": 0.006}, {"hollow_tree": 0.0004, "hollow_tree_large": 0.0002, "termite_nest": 0.0006, "forsaken_desert_temple": 0.00006, "forsaken_desert_temple_2": 0.00004, "forsaken_desert_temple_3": 0.00004}, [170, 200, 235], [240, 215, 170], [210, 180, 110]),
    biome("forsaken_tundra", ("Toundra délaissée", "Forsaken tundra", "見捨てられたツンドラ", "遗弃苔原"), (0.1, 0.1), (67, 6, 0.5), ("forsaken_tundra_dirt_with_grass", "forsaken_tundra_dirt", W + "forsaken_tundra_stone", "forsaken_tundra_dirt"),
          {"bloodspore_plant": 0.05, "bloodspore_plant_small": 0.06}, {"forsaken_tundra_rocks": 0.004, "sulfur_volcano": 0.0004, "lava_tree": 0.0006, "jungle_temple": 0.00005}, [150, 160, 190], [180, 180, 200], [140, 110, 100]),
    biome("frosted_icesheet", ("Banquise givrée", "Frosted icesheet", "霜の氷床", "霜冻冰原"), (0.0, 0.9), (68, 9, 0.5), ("frosted_snowblock", "frosted_snowblock", W + "frosted_ice", "frosted_ice"),
          {"frosted_icicle_floor": 0.01}, {"frosted_lands_stalagmite": 0.0012, "frosted_lands_volcanic_rock": 0.0002, "frosted_lands_fossils": 0.0003, "crystal_purple_cluster": 0.00005, "frosted_icesheet_igloo": 0.00005}, [175, 205, 245], [220, 232, 250], [200, 220, 235]),
]
p.write("world/biomes/biomes.json", biomes)
# Une tranche de climat par biome : le reste du monde garde les siens.
rule = lambda on, name, t, h, **more: {"type": "biome_rule", "id": f"{on}_{name}", "on": on, "biome": W + name, "temperature": t, "humidity": h, **more}
p.write("world/biome_rules/rules.json", [
    rule("plains", "crystal_forest", [-0.05, 0.15], [None, -0.1]), rule("forest", "coral_forest", [0.05, 0.22], [None, 0.35]), rule("plains", "cursed_lands", [-0.35, -0.12], [-0.3, None]),
    rule("plains", "baobab_savanna", [0.2, 0.36], [None, None]), rule("desert", "forsaken_desert", [0.45, None], [-0.4, None]), rule("taiga", "frosted_icesheet", [None, None], [0.05, None]), rule("plains", "forsaken_tundra", [None, -0.35], [None, None]),
], "Lues avant celles de vanilla : ce plugin est chargé après.")

recipes = []
for log, planks in (("coral_tree", "coral_wood"), ("crystal_tree", "crystal_wood"), ("dry_tree", "dry_wood"), ("baobab_tree", "baobab_wood"), ("sequoia_tree", "sequoia_wood")):
    recipes.append({"type": "recipe", "id": planks, "category": "building", "ingredients": [W + log], "result": {"item": planks, "count": 4}})
for source, result in (("cursed_stone", "cursed_brick"), ("cursed_brick", "cursed_brick_carved"), ("forsaken_desert_stone", "forsaken_desert_brick"), ("forsaken_desert_cobble", "forsaken_desert_chiseled_stone"), ("forsaken_desert_brick", "forsaken_desert_engraved_stone"),
                       ("forsaken_tundra_stone", "forsaken_tundra_brick"), ("coral_bones", "coral_bones_brick"), ("quartz_block", "quartz_chiseled"), ("cursed_sandstone_block", "cursed_sandstone_brick"), ("cursed_sand", "cursed_sandstone_block")):
    recipes.append({"type": "recipe", "id": result, "category": "building", "pattern": ["SS", "SS"], "key": {"S": W + source}, "result": {"item": result, "count": 4}})
recipes += [
    {"type": "recipe", "id": "quartz_block", "category": "building", "pattern": ["CC", "CC"], "key": {"C": W + "crystal_sand"}, "result": {"item": "quartz_block", "count": 1}},
    {"type": "recipe", "id": "quartz_pillar", "category": "building", "pattern": ["Q", "Q"], "key": {"Q": W + "quartz_block"}, "result": {"item": "quartz_pillar", "count": 2}},
    {"type": "recipe", "id": "pyrite_lantern", "category": "building", "pattern": ["GGG", "GTG", "GGG"], "key": {"G": V + "glass", "T": V + "torch"}, "result": {"item": "pyrite_lantern", "count": 1}},
]
p.write("recipes/recipes.json", recipes)
for key, texts in {
    "setting.magma_damage.label": ("Dégâts de la roche au magma", "Magma rock damage", "マグマの岩のダメージ", "岩浆岩伤害"),
    "command.wild.usage": ("/wild <biome>", "/wild <biome>", "/wild <バイオーム>", "/wild <生物群系>"),
    "command.wild.description": ("Emmène dans un biome des Terres sauvages", "Takes you to a biome of the Wilds", "未踏の地のバイオームへ移動します", "前往荒野的某个生物群系"),
    "msg.which": ("Biomes : {0}", "Biomes: {0}", "バイオーム：{0}", "生物群系：{0}"), "msg.none": ("Aucun biome « {0} » à moins de {1} blocs.", "No “{0}” biome within {1} blocks.", "{1} ブロック以内に「{0}」はありません。", "{1} 格内没有“{0}”。"),
    "msg.arrived": ("{0}, en {1}, {2}.", "{0}, at {1}, {2}.", "{0}（{1}, {2}）", "{0}，位于 {1}, {2}。"), "msg.treasure": ("Le coffre des ruines s'ouvre !", "The ruin chest opens!", "遺跡のチェストが開いた！", "遗迹箱子打开了！"),
    "name": ("Terres sauvages", "Wilds", "未踏の地", "荒野"), "category": ("nature", "nature", "自然", "自然"),
    "description": ("Sept biomes d'après le mod Luanti « Everness » de SaKeL : corail, cristal, terres maudites, baobabs, désert et toundra délaissés, banquise. Leurs arbres, leurs temples et leurs ruines.",
                    "Seven biomes after SaKeL's Luanti mod “Everness”: coral, crystal, cursed lands, baobabs, forsaken desert and tundra, icesheet. With their trees, temples and ruins.",
                    "SaKeL の Luanti MOD「Everness」に基づく七つのバイオーム。サンゴ、水晶、呪われた地、バオバブ、見捨てられた砂漠とツンドラ、氷床。木々、神殿、遺跡も。",
                    "源自 SaKeL 的 Luanti 模组“Everness”的七个生物群系：珊瑚、水晶、诅咒之地、猴面包树、遗弃沙漠与苔原、冰原，以及其中的树木、神殿与遗迹。"),
}.items():
    p.text("plugin.wilds." + key, *texts)
p.licence("mods/everness", "Everness. Never Ending Discovery", "SaKeL", "code LGPL 2.1, media and schematics as stated in its licence file", "LICENSE.txt")
p.finish()
print(len(blocks), "blocs,", len(structures), "structures", file=sys.stderr)
