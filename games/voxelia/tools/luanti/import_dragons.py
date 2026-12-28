#!/usr/bin/env python3
"""Plugin « dragons » : dragons de feu et de glace et vouivre du mod Luanti « Draconis » (ElCeejo, MIT)."""
from luanti import Media, Plugin, clips

p = Plugin("dragons")
media = Media("mods/draconis", "mods/animalia")
SHADE = "^draconis_baked_in_shading.png"
COLOURS = {
    "black": ("noir", "black", "黒", "黑色"), "bronze": ("de bronze", "bronze", "青銅", "青铜"), "green": ("vert", "green", "緑", "绿色"),
    "red": ("rouge", "red", "赤", "红色"), "gold": ("d'or", "gold", "金", "金色"),
    "light_blue": ("bleu ciel", "light blue", "水色", "淡蓝"), "sapphire": ("de saphir", "sapphire", "サファイア", "蓝宝石"),
    "slate": ("d'ardoise", "slate", "粘板岩", "板岩"), "white": ("blanc", "white", "白", "白色"), "silver": ("d'argent", "silver", "銀", "银色"),
}
FIRE, ICE = ["black", "bronze", "green", "red", "gold"], ["light_blue", "sapphire", "slate", "white", "silver"]
MEAT = ["vanilla:beef", "vanilla:mutton", "vanilla:porkchop", "vanilla:chicken"]
GREAT = clips(idle=(1, 59, 20), walk=(211, 249, 40), sprint=(211, 249, 60), sleep=(511, 569, 30), sit=(1, 59, 12), fly=(401, 439, 30), hover=(321, 359, 30),
              breathe=(61, 119, 20), fly_breathe=(441, 479, 30), hover_breathe=(361, 399, 30), slam=(121, 159, 30, False), roar=(161, 209, 30, False),
              takeoff=(291, 319, 30, False), land=(481, 509, 30, False), death=(571, 579, 6, False))

for name, element, colours, texts, about, breath in (
    ("fire_dragon", "fire", FIRE, ("Dragon de feu", "Fire dragon", "火竜", "火龙"),
     ("Dort sur son nid de roche brûlée, patrouille le jour et crache le feu. Élevé depuis l'œuf, il porte son maître.",
      "Sleeps on its nest of scorched rock, patrols by day and breathes fire. Raised from the egg, it carries its owner.",
      "焦げた岩の巣で眠り、昼は巡回し、炎を吐く。卵から育てれば飼い主を乗せて飛ぶ。", "睡在焦岩巢穴上，白天巡视并喷吐火焰。从蛋养大后会载着主人飞行。"), "vanilla:fire"),
    ("ice_dragon", "ice", ICE, ("Dragon de glace", "Ice dragon", "氷竜", "冰龙"),
     ("Son souffle fige l'eau, la terre et les imprudents. Il niche dans les forêts froides et en montagne.",
      "Its breath freezes water, earth and the careless. It nests in cold forests and mountains.",
      "その息は水も大地も、うかつな者も凍らせる。寒い森や山に巣を作る。", "它的吐息能冻结水、大地和冒失者。筑巢于寒冷森林与山地。"), "vanilla:packed_ice"),
):
    mesh = f"draconis_{name}.b3d"
    p.creature(media, name, mesh, {c: f"draconis_{name}_{c}.png{SHADE}" for c in colours}, (3.0, 4.6), 260, 3.2, texts, about, GREAT, scale=2.0,
               tags=("dragon", "monster", "boss"), behaviors=("dragons:ride", "dragons:bond", "dragons:reign"), native=("float",), jump=9, xp=120,
               biomes=["volcanic", "badlands", "savanna"] if element == "fire" else ["mountains", "taiga"], chance=0.0004, group=1,
               on=("vanilla:grass", "vanilla:stone", "vanilla:red_sand", "vanilla:podzol", "vanilla:snowy_grass", "vanilla:basalt"),
               drops=(("dragons:dragon_bone", 6), (f"dragons:{element}_scales", 5)),
               sounds={"idle": p.sound(f"{name}_idle", media.files["draconis_fire_dragon.1.ogg" if element == "fire" else "draconis_ice_dragon_random_1.ogg"])},
               extra={"dragon": {"element": element, "food": MEAT, "baby": 0.12, "breath": breath, "range": 22, "damage": 5, "slam": 14, "fly": 15,
                                 "seat": [0, 3.2, 0.9], "nest": [f"dragons:{element}_soil", f"dragons:{element}_stone", f"dragons:{element}_bones", f"dragons:egg_{element}_"], "colours": colours}})
p.creature(media, "jungle_wyvern", "draconis_jungle_wyvern.b3d", {c: f"draconis_jungle_wyvern_{c}.png" for c in ("amber", "aquamarine", "jade", "ruby")}, (1.8, 2.2), 90, 3.4,
           ("Vouivre des jungles", "Jungle wyvern", "密林ワイバーン", "丛林双足飞龙"),
           ("Plus petite qu'un dragon, sans souffle, mais vive et venimeuse. Elle s'apprivoise avec de la viande crue.",
            "Smaller than a dragon and breathless, but quick and venomous. It can be tamed with raw meat.",
            "竜より小さく息も吐かないが、素早く毒を持つ。生肉で懐かせられる。", "比龙小，不会喷吐，但敏捷且有毒。可用生肉驯服。"),
           clips(idle=(1, 59, 20), sit=(1, 59, 12), walk=(91, 119, 30), sprint=(91, 119, 45), fly=(181, 209, 30), hover=(151, 179, 30), dive=(211, 239, 30), slam=(61, 89, 30, False),
                 strike=(241, 279, 30, False), takeoff=(121, 149, 30, False), land=(281, 299, 30, False)),
           tags=("dragon", "monster"), behaviors=("dragons:ride", "dragons:bond", "dragons:reign"), native=("float",), jump=9, xp=40,
           biomes=["jungle", "bamboo_jungle"], chance=0.001, group=1, on=("vanilla:grass", "vanilla:podzol"), drops=(("dragons:dragon_bone", 2),),
           sounds={"idle": p.sound("jungle_wyvern_idle", media.files["draconis_jungle_wyvern.1.ogg"])},
           extra={"dragon": {"food": MEAT, "tame": 0.2, "baby": 0.3, "damage": 5, "slam": 6, "effect": "poison", "fly": 18, "range": 16, "seat": [0, 1.5, 0.35], "diurnal": True}})
egg_skins = {f"{e}_{c}": f"draconis_{e}_dragon_egg_mesh_{c}.png" for e, cs in (("fire", FIRE), ("ice", ICE)) for c in cs}
p.creature(media, "hatching_egg", "draconis_egg.b3d", egg_skins, (0.5, 0.7), 10, 0.1, ("Œuf qui éclot", "Hatching egg", "孵化中の卵", "正在孵化的蛋"),
           ("Garde-le à la bonne température : la coquille bouge déjà.", "Keep it at the right temperature: the shell is already moving.", "温度を保とう。殻はもう動いている。", "保持合适的温度，蛋壳已经在动了。"),
           clips(idle=(0, 0, 1), hatch=(70, 130, 15)), tags=("dragon_egg",), behaviors=("dragons:hatch",), native=(), xp=0)

for sound, file in {"breath_fire": "draconis_fire_breath.ogg", "breath_ice": "draconis_ice_breath.ogg", "flap": "draconis_flap.ogg", "slam": "draconis_slam.ogg", "roar": "draconis_repel.ogg",
                    "bite": "draconis_jungle_wyvern_bite.ogg", "baby": "draconis_fire_dragon_child_1.ogg", "roar_fire": "draconis_fire_dragon.2.ogg", "roar_ice": "draconis_ice_dragon_random_2.ogg"}.items():
    p.sound(sound, media.files[file])

blocks, items, recipes = [], [], []
tex = lambda name, file: p.texture(f"blocks/{name}", media.image(file))
for element, word, (fr, en, ja, zh) in (("fire", "scorched", ("brûlé", "Scorched", "焦げた", "焦化")), ("ice", "frozen", ("gelé", "Frozen", "凍った", "冰冻"))):
    fem = fr + "e"
    side, top = tex(f"{element}_log", f"draconis_log_{word}.png"), tex(f"{element}_log_top", f"draconis_log_{word}_top.png")
    metal = {"fire": ("de feu", "Fire", "火の", "火焰"), "ice": ("de glace", "Ice", "氷の", "寒冰")}[element]
    blocks += [
        p.block(f"{element}_stone", (f"Pierre {fem}", f"{en} stone", f"{ja}石", f"{zh}石"), tex(f"{element}_stone", f"draconis_stone_{word}.png")),
        p.block(f"{element}_bricks", (f"Briques {fem}s", f"{en} stone bricks", f"{ja}石レンガ", f"{zh}石砖"), tex(f"{element}_bricks", f"draconis_stone_brick_{word}.png"), hardness=2.5),
        p.block(f"{element}_soil", (f"Terre {fem}", f"{en} soil", f"{ja}土", f"{zh}土"), tex(f"{element}_soil", f"draconis_soil_{word}.png"), tags=("soil",), sounds="vanilla:dirt", hardness=0.8, tool="shovel"),
        p.block(f"{element}_log", (f"Bûche {fem}", f"{en} log", f"{ja}原木", f"{zh}原木"), {"top": top, "bottom": top, "side": side}, tags=("wood", "logs"), sounds="vanilla:wood", tool="axe"),
        p.block(f"{element}_planks", (f"Planches {fem}s", f"{en} planks", f"{ja}板材", f"{zh}木板"), tex(f"{element}_planks", f"draconis_wood_planks_{word}.png"), tags=("wood", "planks"), sounds="vanilla:wood", tool="axe"),
        p.block(f"{element}_bones", ("Tas d'os " + fr, f"{en} bone pile", f"{ja}骨の山", f"{zh}骨堆"), tex(f"{element}_bones", f"draconis_bone_pile_{word}.png"), sounds="vanilla:gravel", hardness=1,
                gameplay={"drops": {"item": "dragons:dragon_bone", "count": 2}}),
        p.block(f"{element}_dragonstone", (f"Pierre-dragon {metal[0]}", f"{metal[1]} dragonstone", f"{metal[2]}竜石", f"{metal[3]}龙石"), tex(f"{element}_dragonstone", f"draconis_dragonstone_block_{element}.png"), hardness=4),
        p.block(f"{element}_dragonstone_bricks", (f"Briques de pierre-dragon {metal[0]}", f"{metal[1]} dragonstone bricks", f"{metal[2]}竜石レンガ", f"{metal[3]}龙石砖"),
                tex(f"{element}_dragonstone_bricks", f"draconis_dragonstone_bricks_{element}.png"), hardness=4),
    ]
    items += [
        p.item(f"{element}_scales", (f"Écailles de dragon {metal[0]}", f"{metal[1]} dragon scales", f"{metal[2]}竜の鱗", f"{metal[3]}龙鳞"),
               p.texture(f"items/{element}_scales", media.image("draconis_dragon_scales.png^[multiply:" + ("#d8482a" if element == "fire" else "#7cc4ea")))),
        p.item(f"{element}_steel_ingot", (f"Acier draconique {metal[0]}", f"{metal[1]} draconic steel", f"{metal[2]}竜鋼", f"{metal[3]}龙钢"),
               p.texture(f"items/{element}_steel_ingot", media.image(f"draconis_draconic_steel_ingot_{element}.png")), tags=("material", "ingots")),
    ]
    ingot = f"dragons:{element}_steel_ingot"
    for kind, file, (tfr, ten, tja, tzh), pattern, damage, speed in (
        ("sword", "sword", ("Épée", "sword", "剣", "剑"), ["I", "I", "B"], 11, 1.5), ("pickaxe", "pick", ("Pioche", "pickaxe", "ツルハシ", "镐"), ["III", " B ", " B "], 7, 10),
        ("axe", "axe", ("Hache", "axe", "斧", "斧"), ["II", "IB", " B"], 10, 10), ("shovel", "shovel", ("Pelle", "shovel", "シャベル", "锹"), ["I", "B", "B"], 6, 10)):
        items.append(p.item(f"{element}_{kind}", (f"{tfr} en acier draconique {metal[0]}", f"{metal[1]} draconic steel {ten}", f"{metal[2]}竜鋼の{tja}", f"{metal[3]}龙钢{tzh}"),
                            p.texture(f"items/{element}_{kind}", media.image(f"draconis_{element}_draconic_steel_{file}.png")), tags=("tools",) if kind != "sword" else ("weapons", "swords"),
                            tool={"kind": kind, "speed": speed, "durability": 3200, "damage": damage, "level": 4}))
        recipes.append({"type": "recipe", "id": f"{element}_{kind}", "category": "tools", "pattern": pattern, "key": {"I": ingot, "B": "dragons:dragon_bone"}, "result": {"item": f"{element}_{kind}", "count": 1}})
    recipes += [
        {"type": "recipe", "id": f"{element}_steel_ingot", "category": "materials", "ingredients": ["vanilla:iron_ingot", "vanilla:iron_ingot", f"dragons:{element}_scales", "dragons:dragon_bone"], "result": {"item": f"{element}_steel_ingot", "count": 1}},
        {"type": "recipe", "id": f"{element}_dragonstone", "category": "building", "pattern": ["SSS", "SES", "SSS"], "key": {"S": "vanilla:stone_bricks", "E": f"dragons:{element}_scales"}, "result": {"item": f"{element}_dragonstone", "count": 8}},
        {"type": "recipe", "id": f"{element}_dragonstone_bricks", "category": "building", "pattern": ["DD", "DD"], "key": {"D": f"dragons:{element}_dragonstone"}, "result": {"item": f"{element}_dragonstone_bricks", "count": 4}},
        {"type": "recipe", "id": f"{element}_bricks", "category": "building", "pattern": ["DD", "DD"], "key": {"D": f"dragons:{element}_stone"}, "result": {"item": f"{element}_bricks", "count": 4}},
        {"type": "recipe", "id": f"{element}_planks", "category": "building", "ingredients": [f"dragons:{element}_log"], "result": {"item": f"{element}_planks", "count": 4}},
    ]
    egg = p.file(media.files["draconis_egg.obj"], "models/egg.obj")
    for c in (FIRE if element == "fire" else ICE):
        n = COLOURS[c]
        blocks.append(p.block(f"egg_{element}_{c}", (f"Œuf de dragon {n[0]}", f"{n[1].capitalize()} dragon egg", f"{n[2]}の竜の卵", f"{n[3]}龙蛋"),
                              p.texture(f"blocks/egg_{element}_{c}", media.image(egg_skins[f"{element}_{c}"])),
                              about=(("Éclot au contact du feu ou de la lave : pose-le, puis touche-le.", "Hatches next to fire or lava: place it, then touch it.", "火か溶岩に触れると孵る。置いてから触れよう。", "挨着火或熔岩即可孵化：放下后触碰它。") if element == "fire" else
                                     ("Éclot au contact de la glace : pose-le, puis touche-le.", "Hatches next to ice: place it, then touch it.", "氷に触れると孵る。置いてから触れよう。", "挨着冰即可孵化：放下后触碰它。")),
                              tags=("dragon_egg",), hardness=2, type="obj", path=egg, icon=p.texture(f"items/egg_{element}_{c}", media.image(f"draconis_{element}_dragon_egg_{c}.png")),
                              physics={"collision": {"shape": "FIXED", "fixed": [[-0.25, -0.5, -0.25, 0.25, 0.1, 0.25]]}}))
items += [
    p.item("dragon_bone", ("Os de dragon", "Dragon bone", "竜の骨", "龙骨"), p.texture("items/dragon_bone", media.image("draconis_dragon_bone.png"))),
    p.item("dragonbinder", ("Lie-dragon", "Dragonbinder", "竜縛りの宝珠", "缚龙珠"), p.texture("items/dragonbinder", media.image("draconis_dragonbinder.png")), tags=("tools",), onUse="dragons:call",
           about=("Rappelle auprès de toi ton dragon le plus proche.", "Calls your nearest dragon back to you.", "一番近くにいる自分の竜を呼び戻す。", "把离你最近的龙召回身边。")),
]
recipes.append({"type": "recipe", "id": "dragonbinder", "category": "tools", "pattern": [" B ", "BEB", " B "], "key": {"B": "dragons:dragon_bone", "E": "vanilla:ender_pearl"}, "result": {"item": "dragonbinder", "count": 1}})
p.write("blocks/blocks.json", blocks)
p.write("items/items.json", items)
p.write("recipes/recipes.json", recipes)

P = "plugin.dragons."
for key, texts in {
    "name": ("Dragons", "Dragons", "ドラゴン", "巨龙"), "category": ("créatures", "creatures", "クリーチャー", "生物"),
    "description": ("Dragons de feu et de glace, vouivre, nids, œufs à couver, élevage et vol à dos de dragon, d'après le mod Luanti « Draconis ». Acier draconique et pierre-dragon.",
                    "Fire and ice dragons, a wyvern, nests, eggs to hatch, raising and flying your dragon, after the Luanti mod “Draconis”. Draconic steel and dragonstone.",
                    "火竜と氷竜、ワイバーン、巣、孵化、育成、竜に乗っての飛行。Luanti のMOD「Draconis」より。竜鋼と竜石も。", "火龙与冰龙、双足飞龙、巢穴、孵蛋、养育与乘龙飞行，源自 Luanti 模组“Draconis”。另有龙钢与龙石。"),
    "setting.growth_time.label": ("Croissance d'un dragon (secondes)", "Time for a dragon to grow up (seconds)", "竜が育つまでの時間（秒）", "龙成长所需时间（秒）"),
    "setting.scars.label": ("Le souffle marque le terrain", "Breath scars the land", "息が地形に跡を残す", "吐息会改变地形"),
    "setting.nests.label": ("Les dragons sauvages ont un nid", "Wild dragons have a nest", "野生の竜は巣を持つ", "野生巨龙拥有巢穴"),
    "command.dragon.usage": ("/dragon <fire_dragon|ice_dragon|jungle_wyvern> [mine|baby]", "/dragon <fire_dragon|ice_dragon|jungle_wyvern> [mine|baby]", "/dragon <fire_dragon|ice_dragon|jungle_wyvern> [mine|baby]", "/dragon <fire_dragon|ice_dragon|jungle_wyvern> [mine|baby]"),
    "command.dragon.description": ("Fait apparaître un dragon, sauvage ou à toi.", "Spawns a dragon, wild or your own.", "野生または自分の竜を出現させる。", "生成一条野生或属于你的龙。"),
    "msg.spawned": ("{} : le voici.", "{}: here it is.", "{}、参上。", "{}来了。"),
    "msg.cold": ("L'œuf a besoin de chaleur : pose-le contre du feu ou de la lave.", "The egg needs heat: place it against fire or lava.", "卵には熱が必要。火か溶岩のそばに置こう。", "蛋需要热量：把它放在火或熔岩旁。"),
    "msg.warm": ("L'œuf a besoin de froid : pose-le contre de la glace.", "The egg needs cold: place it against ice.", "卵には冷気が必要。氷のそばに置こう。", "蛋需要寒冷：把它放在冰旁。"),
    "msg.hatching": ("La coquille se fendille…", "The shell is cracking…", "殻にひびが入り始めた……", "蛋壳正在开裂……"),
    "msg.born": ("Il t'a choisi. Nourris-le de viande crue pour qu'il grandisse.", "It chose you. Feed it raw meat so it grows.", "あなたを選んだ。生肉をやって育てよう。", "它选择了你。喂它生肉让它长大。"),
    "msg.tamed": ("La vouivre t'accepte.", "The wyvern accepts you.", "ワイバーンに認められた。", "双足飞龙接纳了你。"),
    "msg.too_young": ("Encore trop jeune pour te porter ({} %).", "Still too young to carry you ({} %).", "まだ若すぎて乗れない（{} %）。", "还太小，载不动你（{} %）。"),
    "msg.riding": ("Avancer : voler vers le regard. Sauter : monter. Sprinter : souffler. S'accroupir : descendre.", "Forward: fly where you look. Jump: rise. Sprint: breathe. Sneak: get off.",
                   "前進：視線の方向へ飛ぶ。ジャンプ：上昇。ダッシュ：息を吐く。しゃがむ：降りる。", "前进：朝视线飞行。跳跃：上升。疾跑：喷吐。潜行：下龙。"),
    "msg.stay": ("Il reste ici.", "It stays here.", "ここで待つ。", "它留在这里。"), "msg.follow": ("Il te suit.", "It follows you.", "ついてくる。", "它跟着你。"),
    "msg.none": ("Aucun dragon à toi dans les environs.", "No dragon of yours nearby.", "近くに自分の竜はいない。", "附近没有属于你的龙。"),
}.items():
    p.text(P + key, *texts)
p.licence("mods/draconis", "Draconis", "ElCeejo", "MIT", "LICENSE")
p.finish()
