#!/usr/bin/env python3
"""Plugin « labyrinth » : blocs, maillages et musiques du jeu Luanti « Labyrinth » (ExeVirus, MIT / CC BY-SA)."""
from luanti import LUANTI, Media, Plugin

GAME = "games/labyrinth/mods/labyrinth"
p = Plugin("labyrinth")
media = Media(GAME)

# bloc : (image, textes, lumière, sons, réglages)
SOLID = {
    "classic_ground": (("Sol classique", "Classic floor", "クラシックな床", "经典地板"), 11, "stone"), "classic_wall": (("Mur classique", "Classic wall", "クラシックな壁", "经典墙"), 11, "stone"),
    "grassy_grass": (("Pelouse du dédale", "Maze lawn", "迷路の芝生", "迷宫草坪"), 12, "dirt"), "grassy_dirt": (("Terre du dédale", "Maze dirt", "迷路の土", "迷宫泥土"), 12, "dirt"),
    "club_ground": (("Moquette du club", "Club carpet", "クラブの絨毯", "俱乐部地毯"), 0, "wool"), "club_walkway": (("Allée du club", "Club walkway", "クラブの通路", "俱乐部走道"), 7, "stone"),
    "club_ceiling": (("Plafond du club", "Club ceiling", "クラブの天井", "俱乐部天花板"), 0, "stone"), "club_light": (("Projecteur du club", "Club light", "クラブの照明", "俱乐部灯光"), 12, "glass"),
    "room_wood": (("Parquet", "Parquet", "寄木床", "镶木地板"), 0, "wood"), "room_ceiling": (("Plafond de la demeure", "Manor ceiling", "屋敷の天井", "宅邸天花板"), 0, "stone"),
}
blocks = []
for name, (texts, light, sound) in SOLID.items():
    blocks.append(p.block(name, texts, p.texture(f"blocks/{name}", media.image(f"{name}.png")), tags=("labyrinth",), sounds=f"vanilla:{sound}", hardness=1.5, graphics={"light": light} if light else {}))
hedge = p.texture("blocks/grassy_hedge", media.image("grassy_hedge.png"))
blocks.append(p.block("grassy_hedge", ("Haie du dédale", "Maze hedge", "迷路の生け垣", "迷宫树篱"), hedge, tags=("labyrinth", "leaves"), sounds="vanilla:leaves", hardness=1, tool="shears", graphics={"material": "CUTOUT", "light": 12}))
glass = p.texture("blocks/glass", media.image("glass_glass.png"))
blocks.append(p.block("glass", ("Verre du dédale", "Maze glass", "迷路のガラス", "迷宫玻璃"), glass, tags=("labyrinth", "glass"), sounds="vanilla:glass", hardness=0.5, graphics={"material": "CUTOUT", "light": 12}))
blocks.append(p.block("club_wall", ("Muret du club", "Club wall", "クラブの低い壁", "俱乐部矮墙"), p.texture("blocks/club_wall", media.image("club_wall.png")), tags=("labyrinth",), sounds="vanilla:stone", hardness=1.5, graphics={"light": 5}))
blocks.append(p.block("club_edge", ("Rideau du club", "Club curtain", "クラブのカーテン", "俱乐部幕帘"), p.texture("blocks/club_edge", media.image("club_edge.png")), tags=("labyrinth",), sounds="vanilla:wool", hardness=0.5, gameplay={"solid": False}, physics={"solid": False}))
lamp = p.texture("blocks/room_light", media.image("room_light.png"))
blocks.append(p.block("room_light", ("Lampe de la demeure", "Manor lamp", "屋敷の灯り", "宅邸灯"), lamp, tags=("labyrinth", "light"), sounds="vanilla:glass", hardness=0.5, graphics={"light": 13}))
blocks.append(p.block("room_light_off", ("Lampe grillée", "Burnt-out lamp", "切れた灯り", "烧坏的灯"), lamp + "^colorize(20,20,24,0.55)", tags=("labyrinth",), sounds="vanilla:glass", hardness=0.5))
for i in range(1, 8):
    blocks.append(p.block(f"room_wall_{i}", (f"Papier peint {i}", f"Wallpaper {i}", f"壁紙 {i}", f"壁纸 {i}"), p.texture(f"blocks/room_wall_{i}", media.image(f"room_wall_{i}.png")), tags=("labyrinth",), sounds="vanilla:wood", hardness=1.5))
top = p.texture("blocks/room_wall_down_top", media.image("room_wall_down_top.png"))
blocks.append(p.block("room_wall_down", ("Lambris", "Wainscot", "腰板", "护墙板"), {"top": top, "bottom": top, "side": p.texture("blocks/room_wall_down", media.image("room_wall_down.png"))}, tags=("labyrinth",), sounds="vanilla:wood", hardness=1.5))
# Grotte : le mod n'a qu'une couleur unie et des rochers en maillage ; les parois prennent la pierre de vanilla.
stone = p.texture("blocks/cave_stone", media.image("cave_stone.png").resize((16, 16)))
blocks.append(p.block("cave_stone", ("Paroi de grotte", "Cave rock", "洞窟の岩壁", "洞穴岩壁"), "vanilla:stone^colorize(70,62,56,0.45)", tags=("labyrinth", "stone"), graphics={"light": 2}))
for name, mesh, texts in (("cave_rock", "round", ("Rocher rond", "Round rock", "丸い岩", "圆岩")), ("cave_rubble", "glove", ("Éboulis", "Rubble", "がれき", "碎石"))):
    p.file(LUANTI / GAME / f"models/{mesh}.obj", f"models/{name}.obj")
    blocks.append(p.block(name, texts, stone, tags=("labyrinth", "stone"), type="obj", path=f"models/{name}.obj", physics={"collision": {"shape": "FIXED", "fixed": [[-0.45, -0.5, -0.45, 0.45, 0.5, 0.45]]}}))
p.write("blocks/blocks.json", blocks)

for name in ("classic", "grassy", "glass", "cave", "club", "room", "main", "win"):
    p.sound(name, media.files[f"{name}.ogg"])
p.sound("lamp_breaks", media.files["sound_explose_glass.ogg"])

for key, texts in {
    "plugin.labyrinth.name": ("Labyrinthe", "Labyrinth", "ラビリンス", "迷宫"), "plugin.labyrinth.category": ("jeu", "game", "ゲーム", "游戏"),
    "plugin.labyrinth.description": ("Le jeu Luanti « Labyrinth » d'ExeVirus : six décors, trois tailles, un dédale neuf à chaque partie. Partez du centre et sautez dans le vide, au bord.",
                                     "ExeVirus's Luanti game “Labyrinth”: six settings, three sizes, a new maze every time. Start in the middle and leap off the edge.",
                                     "ExeVirus の Luanti ゲーム「Labyrinth」。六つの舞台、三つの大きさ、毎回新しい迷路。中央から出発し、端から飛び降りましょう。",
                                     "ExeVirus 的 Luanti 游戏“Labyrinth”：六种场景、三种大小，每局都是新迷宫。从中央出发，从边缘跃入虚空。"),
    "generator.labyrinth.maze.name": ("Labyrinthes", "Mazes", "迷路", "迷宫"), "generator.labyrinth.maze.description": ("Des dédales suspendus dans le vide.", "Mazes hanging in the void.", "虚空に浮かぶ迷路。", "悬浮在虚空中的迷宫。"),
    "plugin.labyrinth.style.classic": ("Classique", "Classic", "クラシック", "经典"), "plugin.labyrinth.style.grassy": ("Jardin", "Garden", "庭園", "花园"), "plugin.labyrinth.style.glass": ("Verre", "Glass", "ガラス", "玻璃"),
    "plugin.labyrinth.style.cave": ("Grotte", "Cave", "洞窟", "洞穴"), "plugin.labyrinth.style.club": ("Club", "Club", "クラブ", "俱乐部"), "plugin.labyrinth.style.room": ("Demeure", "Manor", "屋敷", "宅邸"),
    "plugin.labyrinth.size.easy": ("Facile", "Easy", "やさしい", "简单"), "plugin.labyrinth.size.medium": ("Moyen", "Medium", "ふつう", "中等"), "plugin.labyrinth.size.hard": ("Difficile", "Hard", "むずかしい", "困难"),
    "plugin.labyrinth.form.title": ("Choisir un labyrinthe", "Choose a maze", "迷路を選ぶ", "选择迷宫"), "plugin.labyrinth.form.help": ("Trouvez le bord et sautez dans le vide. Le chrono part dès l'arrivée.", "Find the edge and leap into the void. The clock starts on arrival.", "端を見つけて虚空へ飛び降りましょう。到着と同時に計時開始。", "找到边缘并跃入虚空。到达即开始计时。"),
    "plugin.labyrinth.form.style": ("Décor", "Setting", "舞台", "场景"), "plugin.labyrinth.form.size": ("Taille", "Size", "大きさ", "大小"), "plugin.labyrinth.form.play": ("Entrer", "Enter", "入る", "进入"),
    "plugin.labyrinth.command.maze.usage": ("/maze [décor] [easy|medium|hard]", "/maze [setting] [easy|medium|hard]", "/maze [舞台] [easy|medium|hard]", "/maze [场景] [easy|medium|hard]"),
    "plugin.labyrinth.command.maze.description": ("Choisit un labyrinthe, ou en commence un", "Chooses a maze, or starts one", "迷路を選ぶ、または始める", "选择或开始一座迷宫"),
    "plugin.labyrinth.msg.unknown": ("Décors : {0}. Tailles : easy, medium, hard.", "Settings: {0}. Sizes: easy, medium, hard.", "舞台：{0}。大きさ：easy、medium、hard。", "场景：{0}。大小：easy、medium、hard。"),
    "plugin.labyrinth.msg.other_world": ("Ce monde n'a pas de labyrinthe : choisissez le terrain « Labyrinthes » en le créant.", "This world has no maze: pick the “Mazes” terrain when creating it.", "このワールドに迷路はありません。作成時に「迷路」の地形を選んでください。", "此世界没有迷宫：创建时请选择“迷宫”地形。"),
    "plugin.labyrinth.msg.start": ("Trouvez le bord, puis sautez !", "Find the edge, then jump!", "端を見つけて飛び降りよう！", "找到边缘，然后跳下！"),
    "plugin.labyrinth.msg.won": ("Sorti !", "You made it out!", "脱出成功！", "成功走出！"), "plugin.labyrinth.msg.time": ("Temps : {0}", "Time: {0}", "タイム：{0}", "用时：{0}"), "plugin.labyrinth.msg.record": ("Nouveau record : {0}", "New record: {0}", "新記録：{0}", "新纪录：{0}"),
    "plugin.labyrinth.board.size": ("Taille", "Size", "大きさ", "大小"), "plugin.labyrinth.board.time": ("Temps", "Time", "タイム", "用时"), "plugin.labyrinth.board.best": ("Record", "Best", "最高記録", "最佳"),
}.items():
    p.text(key, *texts)
p.licence("games/labyrinth", "Labyrinth", "ExeVirus", "code MIT; media CC BY-SA 4.0, CC BY-SA 3.0 and CC0 as stated in its licence file", "LICENSE" if (LUANTI / "games/labyrinth/LICENSE").exists() else next(f.name for f in (LUANTI / "games/labyrinth").iterdir() if f.name.lower().startswith("licen")))
p.finish()
