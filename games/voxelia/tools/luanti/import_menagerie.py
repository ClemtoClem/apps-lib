#!/usr/bin/env python3
"""Plugin « menagerie » : animaux animés du mod Luanti « Animalia » (ElCeejo, MIT).

Usage : python3 tools/luanti/import_menagerie.py   (Pillow ; le mod doit être dans ~/.minetest/mods)
"""
from luanti import Media, Plugin, clips

# Cerf, sanglier, chouette, naturaliste et objets ne viennent pas d'Animalia : leurs fichiers et leurs textes restent.
p = Plugin("menagerie", keep=("item.menagerie.", *(f"entity.menagerie.{n}." for n in ("deer", "boar", "owl", "ranger"))))
media = Media("mods/animalia", "mods/creatura")

MEAT = ["vanilla:beef", "vanilla:mutton", "vanilla:porkchop", "vanilla:chicken"]
GRAIN = ["vanilla:wheat"]
SEEDS = ["vanilla:wheat_seeds", "vanilla:beetroot_seeds", "vanilla:melon_seeds", "vanilla:pumpkin_seeds"]
FOREST = ["forest", "birch_forest", "autumn_forest", "dark_forest"]
MEADOW = ["plains", "meadow", "flower_forest"]
COLD = ["taiga", "redwood_forest", "mountains"]
SWAMP = ["swamp", "mangrove_swamp"]
JUNGLE = ["jungle", "bamboo_jungle"]

DYES = {"white": "ffffff", "light_gray": "b9b9b9", "gray": "6e6e6e", "black": "303030", "brown": "7a5230", "red": "b43c3c", "orange": "e07d26",
        "yellow": "f0d23c", "lime": "8fc13c", "green": "4d7a34", "cyan": "3a9aa0", "light_blue": "79b6e0", "blue": "3f5bb4", "purple": "8048ac",
        "magenta": "c05cb8", "pink": "f0a5bc"}


VANILLA = ("chicken", "cat", "wolf", "pig", "cow", "fox", "sheep")  # l'animal d'ici apparaît à la place de celui de vanilla


def animal(name, *args, xp=2, **options):
    p.creature(media, name, *args, xp=xp, replaces=f"vanilla:{name}" if name in VANILLA else "", **options)


def voice(name, *files):
    return p.voice(media, name, *files)


tend = "menagerie:tend"
flee = {"id": "vanilla:flee", "speed": 3.4}


def hunt(prey, speed, damage, reach=12):
    return {"id": "menagerie:hunt", "targets": prey, "range": reach, "speed": speed, "damage": damage}


# ── Ferme ───────────────────────────────────────────────────────────────────
animal("cow", "animalia_cow.b3d", {f"coat_{i}": f"animalia_cow_{i}.png^animalia_cow_udder.png" for i in range(1, 6)}, (0.95, 1.35), 20, 1.6,
       ("Vache", "Cow", "ウシ", "奶牛"),
       ("Donne du lait à qui vient avec un seau. Deux vaches nourries de blé font un veau.", "Gives milk to anyone with a bucket. Two cows fed with wheat have a calf.",
        "バケツを持っていくと牛乳が搾れる。小麦を与えた二頭から子牛が生まれる。", "拿着桶就能挤奶。喂过小麦的两头牛会生下小牛。"),
       clips(idle=(1, 59, 10), walk=(71, 89, 15), sprint=(71, 89, 30)), behaviors=(tend, flee), biomes=MEADOW + ["savanna"], group=4,
       drops=(("vanilla:beef", 3), ("vanilla:leather", 2)), sounds=voice("cow", "animalia_cow.ogg", "animalia_cow_hurt.ogg", "animalia_cow_death.ogg"),
       husbandry={"food": GRAIN, "breed": True, "milk": True})
wool = {c: f"animalia_sheep.png^(animalia_sheep_wool.png^[multiply:#{h})" for c, h in DYES.items()}
for colour_name, expression in wool.items():
    p.texture(f"entities/sheep/{colour_name}", media.image(expression))
p.texture("entities/sheep/shorn", media.image("animalia_sheep.png"))
animal("sheep", "animalia_sheep.b3d", {c: wool[c] for c in ("white", "light_gray", "brown", "black")}, (0.8, 1.1), 15, 1.6,
       ("Brebis", "Ewe", "ヒツジ", "绵羊"),
       ("Se tond avec des cisailles et se teint avec un colorant ; sa laine repousse quand elle broute.", "Shear it with shears, colour it with a dye; its wool grows back as it grazes.",
        "ハサミで毛を刈り、染料で染められる。草を食べると毛がまた伸びる。", "可用剪刀剪毛、用染料染色；吃草后羊毛会重新长出。"),
       clips(idle=(1, 59, 10), walk=(70, 89, 20), eat=(130, 150, 20), sprint=(100, 119, 30)), behaviors=(tend, flee), biomes=MEADOW + ["mountains"], group=4,
       drops=(("vanilla:mutton", 3), ("vanilla:white_wool", 1)), sounds=voice("sheep", "animalia_sheep_idle.ogg", "animalia_sheep_hurt.ogg", "animalia_sheep_death.ogg"),
       husbandry={"food": GRAIN, "breed": True, "shear": {"bare": "menagerie:entities/sheep/shorn", "regrow": 240}})
animal("pig", "animalia_pig.b3d", {"pink": "animalia_pig_1.png", "spotted": "animalia_pig_2.png", "dark": "animalia_pig_3.png", "boar": "animalia_pig_1.png^animalia_pig_tusks.png"}, (0.75, 0.95), 20, 1.7,
       ("Cochon", "Pig", "ブタ", "猪"),
       ("Placide et gourmand : il suit les carottes et les pommes.", "Placid and greedy: it follows carrots and apples.", "おとなしい食いしん坊。ニンジンやリンゴについてくる。", "温顺又贪吃，会跟着胡萝卜和苹果走。"),
       clips(idle=(1, 60, 20), walk=(70, 89, 30), sprint=(100, 119, 40)), behaviors=(tend, flee), biomes=FOREST + ["plains"], group=3,
       drops=(("vanilla:porkchop", 3),), sounds=voice("pig", "animalia_pig.1.ogg", "animalia_pig_hurt.ogg", "animalia_pig_death.ogg"),
       husbandry={"food": ["vanilla:carrot", "vanilla:apple"], "breed": True})
animal("chicken", "animalia_chicken.b3d", {"hen_1": "animalia_chicken_1.png", "hen_2": "animalia_chicken_2.png", "hen_3": "animalia_chicken_3.png", "rooster_1": "animalia_rooster_1.png", "rooster_2": "animalia_rooster_2.png", "rooster_3": "animalia_rooster_3.png"}, (0.5, 0.65), 5, 1.6,
       ("Volaille", "Poultry", "ニワトリ", "家鸡"),
       ("Poules et coqs de trois plumages. Une poule pond de temps en temps.", "Hens and roosters in three plumages. A hen lays an egg now and then.", "三種の羽色のめんどりとおんどり。めんどりは時々卵を産む。", "三种羽色的母鸡和公鸡。母鸡不时会下蛋。"),
       clips(idle=(1, 39, 20), walk=(41, 59, 30), sprint=(41, 59, 45), eat=(61, 89, 45), fall=(91, 99, 70), fly=(91, 99, 70)), behaviors=(tend, flee), biomes=MEADOW + JUNGLE, group=5,
       drops=(("vanilla:chicken", 1), ("vanilla:feather", 2)), sounds=voice("chicken", "animalia_chicken.ogg", "animalia_chicken_hurt.ogg", "animalia_chicken_death.ogg"),
       husbandry={"food": SEEDS, "breed": True, "lays": {"item": "vanilla:egg", "every": 300, "only": "hen"}})
animal("turkey", "animalia_turkey.b3d", {"hen": "animalia_turkey_hen.png", "tom": "animalia_turkey_tom.png"}, (0.6, 0.8), 8, 1.7,
       ("Dinde", "Turkey", "シチメンチョウ", "火鸡"),
       ("Volaille des bois clairs ; le dindon se reconnaît à sa roue.", "A bird of open woods; the tom is known by his fan.", "明るい林にすむ鳥。雄は広げた尾羽が目印。", "栖息于疏林的禽类，雄火鸡以开屏的尾羽为特征。"),
       clips(idle=(0, 0, 1), walk=(10, 30, 30), sprint=(40, 60, 45), fall=(70, 90, 30), fly=(70, 90, 30)), behaviors=(tend, flee), biomes=FOREST, group=4,
       drops=(("vanilla:chicken", 2), ("vanilla:feather", 3)), sounds=voice("turkey", "animalia_turkey.ogg", "animalia_turkey_hurt.ogg", "animalia_turkey_death.ogg"),
       husbandry={"food": SEEDS, "breed": True, "lays": {"item": "vanilla:egg", "every": 420, "only": "hen"}})
coats = {f"coat_{i}": f"animalia_horse_{i}.png" for i in range(1, 7)} | {f"painted_{i}": f"animalia_horse_{i}.png^animalia_horse_pattern_{i}.png" for i in range(1, 4)}
for label, expression in coats.items():
    p.texture(f"entities/horse/{label}_saddled", media.image(f"{expression}^animalia_horse_saddle.png"))
animal("horse", "animalia_horse.b3d", coats, (1.3, 1.95), 40, 2.2, ("Cheval", "Horse", "ウマ", "马"),
       ("S'apprivoise avec du blé ou des pommes. Une fois sellé, il se monte : avancer, tourner, sauter, sprinter.", "Tame it with wheat or apples. Once saddled it can be ridden: walk, turn, jump, gallop.",
        "小麦やリンゴで懐く。鞍を付ければ乗って歩き、曲がり、跳び、駆けられる。", "用小麦或苹果驯服。装上鞍后即可骑乘：前进、转弯、跳跃、疾驰。"),
       clips(idle=(1, 59, 10), walk=(70, 89, 20), sprint=(101, 119, 40), eat=(210, 240, 30), rear=(130, 160, 20, False), kick=(170, 205, 30, False)), behaviors=("menagerie:ride", tend, flee),
       biomes=MEADOW + ["savanna"], group=4, chance=0.004, drops=(("vanilla:leather", 2),), sounds=voice("horse", "animalia_horse_idle.1.ogg", "animalia_horse_hurt.ogg", "animalia_horse_death.ogg"),
       husbandry={"food": GRAIN + ["vanilla:apple", "vanilla:golden_apple"], "tame": 0.3, "breed": True, "ride": {"speed": 6, "gallop": 11, "jump": 10.5, "seat": [0, 0.75, 0.1]}})

# ── Compagnons ──────────────────────────────────────────────────────────────
animal("cat", "animalia_cat.b3d", {f"coat_{i}": f"animalia_cat_{i}.png" for i in range(1, 10)} | {"ash": "animalia_cat_ash.png", "birch": "animalia_cat_birch.png"}, (0.45, 0.5), 10, 1.8,
       ("Chat domestique", "House cat", "イエネコ", "家猫"),
       ("Onze robes. Apprivoisé avec du poulet cru, il suit son maître, s'assoit sur demande et chasse les rats.", "Eleven coats. Tamed with raw chicken, it follows its owner, sits when asked and hunts rats.",
        "毛色は十一種。生の鶏肉で懐き、飼い主について歩き、言えば座り、ネズミを捕る。", "十一种毛色。用生鸡肉驯服后会跟随主人、听令坐下并捕鼠。"),
       clips(idle=(1, 60, 20), walk=(70, 89, 30), sprint=(100, 119, 40), sit=(130, 139, 10), sleep=(130, 139, 10)),
       behaviors=(tend, hunt(["menagerie:rat", "menagerie:song_bird"], 3.6, 2), flee), biomes=["plains", "birch_forest"], group=2, chance=0.003,
       sounds=voice("cat", "animalia_cat_idle.ogg", "animalia_cat_hurt.ogg", "animalia_cat_hurt.ogg"), husbandry={"food": ["vanilla:chicken", "vanilla:salmon"], "tame": 0.35, "breed": True, "sit": True})
animal("wolf", "animalia_wolf.b3d", {f"coat_{i}": f"animalia_wolf_{i}.png" for i in range(1, 5)}, (0.7, 0.85), 20, 2.0, ("Loup gris", "Grey wolf", "ハイイロオオカミ", "灰狼"),
       ("Chasse moutons et volailles. Apprivoisé avec de la viande crue, il défend son maître.", "Hunts sheep and poultry. Tamed with raw meat, it defends its owner.",
        "ヒツジや鶏を狩る。生肉で懐けば飼い主を守る。", "捕猎羊和家禽。用生肉驯服后会保护主人。"),
       clips(idle=(1, 60, 20), walk=(70, 89, 30), sprint=(100, 119, 40), sit=(130, 139, 10), sleep=(130, 139, 10)),
       behaviors=(tend, hunt(["menagerie:sheep", "menagerie:chicken", "menagerie:turkey", "vanilla:sheep", "vanilla:chicken"], 4.4, 4, 16)), biomes=COLD, group=4, chance=0.004,
       husbandry={"food": MEAT, "tame": 0.25, "breed": True, "sit": True, "guard": True})

# ── Bois et montagnes ───────────────────────────────────────────────────────
animal("fox", "animalia_fox.b3d", {"red": "animalia_fox_1.png"}, (0.6, 0.6), 10, 2.0, ("Renard roux", "Red fox", "アカギツネ", "赤狐"),
       ("Rôde près des volailles et file dès qu'on l'approche.", "Prowls around poultry and bolts when approached.", "鶏の周りをうろつき、近づくとすぐ逃げる。", "在家禽附近徘徊，一靠近就逃走。"),
       clips(idle=(1, 39, 10), walk=(41, 59, 30), sprint=(41, 59, 45)), behaviors=({"id": "vanilla:flee", "range": 6, "speed": 4.6}, hunt(["menagerie:chicken", "menagerie:rat", "vanilla:chicken"], 4, 2)), biomes=COLD + FOREST, group=2)
animal("grizzly", "animalia_bear.b3d", {"brown": "animalia_bear_grizzly.png"}, (1.2, 1.5), 30, 1.5, ("Grizzli", "Grizzly bear", "グリズリー", "灰熊"),
       ("Le maître des sapinières. Il laisse passer, mais rend les coups.", "Lord of the conifers. It lets you pass, but hits back.", "針葉樹林の主。通してはくれるが、殴れば殴り返す。", "针叶林之主。它不会拦路，但会还手。"),
       clips(idle=(1, 59, 10), walk=(61, 79, 10), sprint=(81, 99, 20), attack=(101, 120, 30, False)),
       behaviors=({"id": "vanilla:chase", "range": 14, "speed": 4, "damage": 6, "onlyProvoked": True},), biomes=COLD, group=1, chance=0.002, drops=(("vanilla:leather", 3),), xp=6)
animal("reindeer", "animalia_reindeer.b3d", {"brown": "animalia_reindeer.png"}, (0.9, 1.4), 15, 1.9, ("Renne", "Reindeer", "トナカイ", "驯鹿"),
       ("Troupeaux des forêts froides ; le blé les attire.", "Herds of the cold forests; wheat draws them.", "寒い森の群れ。小麦に寄ってくる。", "寒冷森林中的鹿群，会被小麦吸引。"),
       clips(idle=(1, 59, 10), walk=(70, 89, 30), eat=(130, 150, 20), sprint=(100, 119, 40)), behaviors=(tend, flee), biomes=COLD, group=5,
       drops=(("vanilla:leather", 2), ("vanilla:beef", 1)), sounds=voice("reindeer", "animalia_reindeer.1.ogg", "animalia_reindeer_hurt.ogg", "animalia_reindeer_death.ogg"), husbandry={"food": GRAIN, "breed": True})
animal("opossum", "animalia_opossum.b3d", {"grey": "animalia_opossum.png"}, (0.45, 0.45), 5, 1.6, ("Opossum", "Opossum", "オポッサム", "负鼠"),
       ("Menacé, il fait le mort : il ne se relève qu'une fois seul.", "Threatened, it plays dead: it gets up only once alone.", "脅かされると死んだふりをし、誰もいなくなると起き上がる。", "受到威胁就装死，等四下无人才起身。"),
       clips(idle=(1, 59, 10), walk=(70, 89, 30), sprint=(100, 119, 45), eat=(171, 200, 15), feint=(130, 130, 45)), behaviors=({"id": "menagerie:play_dead", "range": 4},), biomes=FOREST + SWAMP, group=2)
animal("rat", "animalia_rat.b3d", {f"coat_{i}": f"animalia_rat_{i}.png" for i in range(1, 4)}, (0.35, 0.3), 5, 1.8, ("Rat", "Rat", "ネズミ", "老鼠"),
       ("Grignote les récoltes mûres. Les chats en font leur affaire.", "Nibbles ripe crops. Cats take care of them.", "実った作物をかじる。ネコに任せよう。", "啃食成熟的庄稼，交给猫来对付吧。"),
       clips(idle=(1, 39, 20), walk=(51, 69, 20), sprint=(81, 99, 45), eat=(111, 119, 20)), behaviors=({"id": "vanilla:flee", "range": 5, "speed": 3.6}, "menagerie:nibble"), biomes=FOREST + ["plains"], group=3, xp=1)

# ── Airs et eaux ────────────────────────────────────────────────────────────
air = {"flies": True, "gravityScale": 0}
animal("horned_owl", "animalia_owl.b3d", {"brown": "animalia_owl.png"}, (0.5, 0.6), 10, 2.4, ("Grand-duc", "Horned owl", "ワシミミズク", "雕鸮"),
       ("Chasse les rats à la nuit tombée.", "Hunts rats after nightfall.", "日が暮れるとネズミを狩る。", "入夜后捕猎老鼠。"),
       clips(idle=(1, 60, 20), fly=(71, 89, 30), glide=(101, 119, 20), attack=(131, 149, 20, False), eat=(161, 179, 20)), tags=("animal", "bird"), physics=air,
       behaviors=("menagerie:flutter", hunt(["menagerie:rat"], 4.5, 5, 18)), biomes=FOREST + COLD, group=1, night=True, drops=(("vanilla:feather", 1),))
animal("song_bird", "animalia_bird.b3d", {"cardinal": "animalia_cardinal.png", "bluebird": "animalia_bluebird.png", "goldfinch": "animalia_goldfinch.png"}, (0.3, 0.35), 2, 2.6,
       ("Passereau", "Songbird", "小鳥", "鸣禽"),
       ("Cardinal, merlebleu ou chardonneret : ils volent en petites bandes et chantent le jour.", "Cardinal, bluebird or goldfinch: they fly in small flocks and sing by day.",
        "ショウジョウコウカンチョウ、ルリツグミ、ゴシキヒワ。小さな群れで飛び、昼に歌う。", "北美红雀、蓝鸲或金翅雀：成小群飞行，白天鸣唱。"),
       clips(idle=(1, 100, 30), walk=(110, 130, 40), fly=(140, 160, 40)), tags=("animal", "bird"), physics=air, behaviors=({"id": "menagerie:flutter", "flock": True},), biomes=FOREST + MEADOW, group=5,
       drops=(("vanilla:feather", 1),), sounds=voice("song_bird", "animalia_cardinal.1.ogg"), xp=1)
animal("bat", "animalia_bat.b3d", {f"coat_{i}": f"animalia_bat_{i}.png" for i in range(1, 4)}, (0.3, 0.35), 2, 3.0, ("Chauve-souris", "Bat", "コウモリ", "蝙蝠"),
       ("Sort la nuit et tournoie au-dessus des marais.", "Comes out at night and circles over swamps.", "夜に現れ、沼の上を飛び回る。", "夜间出没，在沼泽上空盘旋。"),
       clips(idle=(1, 40, 10), walk=(51, 69, 30), fly=(81, 99, 80), hang=(110, 110, 1)), tags=("animal", "bird"), physics=air, behaviors=({"id": "menagerie:flutter", "flock": True, "night": True},),
       biomes=SWAMP + ["dark_forest"], group=4, night=True, sounds=voice("bat", "animalia_bat_1.ogg"), xp=1)
for name, mesh, skins, names, about, clip, size, extra in (
    ("tree_frog", "animalia_frog.b3d", {"green": "animalia_tree_frog.png"}, ("Rainette", "Tree frog", "アマガエル", "树蛙"),
     ("Avance par bonds et chante au bord de l'eau.", "Hops along and sings by the water.", "跳ねて進み、水辺で鳴く。", "蹦跳前行，在水边鸣叫。"),
     clips(idle=(1, 40, 10), walk=(50, 80, 50), sprint=(50, 80, 60), swim=(90, 110, 50)), (0.4, 0.4), {}),
    ("bull_frog", "animalia_bull_frog.b3d", {"olive": "animalia_bull_frog.png"}, ("Grenouille taureau", "Bullfrog", "ウシガエル", "牛蛙"),
     ("Une masse verte qui avale tout ce qui passe à portée de langue, rats compris.", "A green lump that swallows whatever its tongue can reach, rats included.", "舌の届くものは何でも飲み込む緑の塊。ネズミも例外ではない。", "一大团绿色，舌头够得着的都吞，老鼠也不例外。"),
     clips(idle=(1, 40, 10), walk=(50, 79, 20), sprint=(50, 79, 30), swim=(220, 239, 20), attack=(140, 160, 30, False)), (0.7, 0.5), {"hunts": True}),
    ("dart_frog", "animalia_dart_frog.b3d", {"blue": "animalia_dart_frog_1.png", "yellow": "animalia_dart_frog_2.png", "red": "animalia_dart_frog_3.png"}, ("Dendrobate", "Poison dart frog", "ヤドクガエル", "箭毒蛙"),
     ("Ses couleurs sont un avertissement : qui la frappe s'empoisonne.", "Its colours are a warning: whoever hits it is poisoned.", "派手な色は警告。殴ると毒を受ける。", "鲜艳的颜色是警告：打它的人会中毒。"),
     clips(idle=(1, 40, 10), walk=(50, 69, 30), sprint=(50, 69, 40), swim=(130, 149, 20)), (0.3, 0.3), {"poison": True}),
):
    behaviors = [{"id": "vanilla:hop"}]
    if extra.get("hunts"):
        behaviors = [hunt(["menagerie:rat"], 2.5, 5, 8)]
    animal(name, mesh, skins, size, 5, 1.6, names, about, clip, tags=("animal", "amphibian", *(("poisonous",) if extra.get("poison") else ())), behaviors=behaviors,
           biomes=JUNGLE if extra.get("poison") else SWAMP, on=("vanilla:grass", "vanilla:mud", "vanilla:clay"), group=3,
           sounds=voice(name, {"tree_frog": "animalia_frog_1.ogg", "bull_frog": "animalia_frog_2.ogg", "dart_frog": "animalia_frog_3.ogg"}[name]), xp=1)
for name, mesh, skins, names, about in (
    ("reef_fish", "animalia_clownfish.b3d", {"clownfish": "animalia_clownfish.png", "blue_tang": "animalia_blue_tang.png"}, ("Poisson de récif", "Reef fish", "サンゴ礁の魚", "珊瑚礁鱼"),
     ("Poissons-clowns et chirurgiens bleus, en bancs près des côtes.", "Clownfish and blue tangs, in shoals near the coast.", "クマノミやナンヨウハギ。海岸近くで群れる。", "小丑鱼和蓝倒吊，在近岸成群游动。")),
    ("angelfish", "animalia_angelfish.b3d", {"striped": "animalia_angelfish.png"}, ("Poisson-ange", "Angelfish", "エンゼルフィッシュ", "神仙鱼"),
     ("Un disque rayé qui se laisse porter par le courant.", "A striped disc that drifts with the current.", "流れに身を任せる縞模様の円盤。", "随水流漂动的条纹圆盘。")),
):
    animal(name, mesh, skins, (0.35, 0.35), 4, 1.8, names, about, clips(swim=(1, 20, 20), idle=(1, 20, 12), flop=(30, 40, 20)), tags=("animal", "aquatic"),
           physics={"swims": True}, behaviors=("menagerie:shoal",), biomes=["ocean", "beach", "mangrove_swamp"], on=("vanilla:sand", "vanilla:gravel", "vanilla:clay"), group=6, chance=0.01, water=True,
           drops=(("vanilla:tropical_fish", 1),), xp=1)

p.licence("mods/animalia", "Animalia", "ElCeejo", "MIT", "LICENSE")
p.licence("mods/creatura", "Creatura", "ElCeejo", "MIT (behaviour ideas only)", "LICENSE")
p.finish()
