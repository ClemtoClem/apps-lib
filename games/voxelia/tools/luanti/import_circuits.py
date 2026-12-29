#!/usr/bin/env python3
"""Plugin « circuits » : fils, leviers, portes logiques, pistons, d'après le pack Luanti « Mesecons » (Jeija et contributeurs).

Code réécrit (rien n'est repris) ; pictogrammes des portes et sons : CC BY-SA 3.0. Le reste des images vient de vanilla ou d'ici."""
import math

from PIL import Image, ImageDraw

from luanti import LUANTI, PLUGINS, Media, Plugin

PACK = "mods/mesecons"
p = Plugin("circuits")
media = Media(PACK)
V = lambda name: f"vanilla:{name}"
OFF, ON = (96, 14, 14), (255, 58, 40)
blocks = []


def add(name, texts, picture, circuit, *tags, about=None, item=True, drops="", sounds="stone", hardness=0.4, tool="pickaxe", graphics=None, gameplay=None, **sections):
    play = {**({"drops": drops} if drops else {}), **(gameplay or {})}
    blocks.append(p.block(name, texts, picture, about=about, tags=("circuit", *tags), sounds=V(sounds), hardness=hardness, tool=tool, graphics=graphics or {}, gameplay=play, circuit=circuit, **({} if item else {"item": False}), **sections))


def pair(name, texts, pictures, circuit, *tags, about=None, light=0, first=False, drops="", shapes=(None, None), **sections):
    """Un bloc et son état allumé : `first` dit si c'est l'état allumé que l'on pose."""
    for lit in (False, True):
        ident = name if lit == first else f"{name}_{'on' if lit else 'off'}"
        other = f"{name}_{'off' if first else 'on'}" if lit == first else name
        shape = shapes[lit] or {}
        base = lit == first
        add(ident, texts, pictures[lit], {**circuit, "on": lit, "other": f"circuits:{other}"}, *tags, about=about, item=base, drops=drops or ("" if base else f"circuits:{name}"),
            graphics={"light": light} if lit and light else None, **{**sections, **shape})


FREE = {"gameplay": {"solid": False}, "physics": {"solid": False}}

# ── Fil ────────────────────────────────────────────────────────────────────────────────────────────
wire = [p.texture(f"blocks/wire{s}", Image.new("RGBA", (16, 16), (*c, 255))) for s, c in (("", OFF), ("_on", ON))]
arm = {"north": [-0.07, -0.5, -0.5, 0.07, -0.45, -0.07], "south": [-0.07, -0.5, 0.07, 0.07, -0.45, 0.5], "west": [-0.5, -0.5, -0.07, -0.07, -0.45, 0.07], "east": [0.07, -0.5, -0.07, 0.5, -0.45, 0.07]}
pair("wire", ("Fil de redstone", "Redstone wire", "レッドストーンの導線", "红石导线"), wire, {"role": "wire"}, light=5, drops=V("redstone"), sounds="sand", hardness=0, type="nodebox", nodebox=[[-0.12, -0.5, -0.12, 0.12, -0.44, 0.12]],
     connects={"to": ["#circuit"], **{k: [v] for k, v in arm.items()}}, orientation={"auto": False}, about=("Posez de la redstone au sol : le courant y circule sans s'affaiblir.", "Put redstone on the ground: power runs along it without fading.", "地面にレッドストーンを置くと、信号が弱まらずに流れます。", "将红石放在地上：信号沿线传输且不衰减。"), **FREE)
for b in blocks:
    b["item"] = False


# ── Petits maillages : des boîtes inclinées, chacune d'une teinte de la palette ────────────────────
def mesh(name, boxes, colours):
    """`boxes` : (centre, taille, angle autour de x en degrés, numéro de teinte)."""
    atlas = Image.new("RGBA", (16, 16))
    draw = ImageDraw.Draw(atlas)
    for i, c in enumerate(colours):
        x, y = i % 4 * 4, i // 4 * 4
        draw.rectangle((x, y, x + 3, y + 3), fill=(*c, 255))
        draw.point([(x + 1, y + 1), (x + 2, y + 3)], fill=(*(max(0, v - 16) for v in c), 255))
    lines, count = ["# écrit par tools/luanti/import_circuits.py"], 0
    faces = [((0, 0, -1), (0, 1, 0)), ((0, 0, 1), (0, 1, 0)), ((1, 0, 0), (0, 1, 0)), ((-1, 0, 0), (0, 1, 0)), ((0, 1, 0), (0, 0, -1)), ((0, -1, 0), (0, 0, 1))]
    for centre, size, angle, colour in boxes:
        a = math.radians(angle)
        turn = lambda v: (v[0], v[1] * math.cos(a) - v[2] * math.sin(a), v[1] * math.sin(a) + v[2] * math.cos(a))
        u0, v0 = colour % 4 * 0.25 + 0.02, 1 - (colour // 4 * 0.25 + 0.23)
        for normal, up in faces:
            right = tuple(up[(k + 1) % 3] * normal[(k + 2) % 3] - up[(k + 2) % 3] * normal[(k + 1) % 3] for k in range(3))
            for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                corner = tuple((normal[k] + right[k] * sx + up[k] * sy) * size[k] / 2 for k in range(3))
                q = turn(corner)
                lines.append("v " + " ".join(f"{q[k] + centre[k]:.5f}" for k in range(3)))
                lines.append(f"vt {u0 + (sx + 1) / 2 * 0.21:.4f} {v0 + (sy + 1) / 2 * 0.21:.4f}")
            n = turn(normal)
            lines.append("vn " + " ".join(f"{c:.4f}" for c in n))
            vn = count // 4 + 1
            lines.append("f " + " ".join(f"{count + i}/{count + i}/{vn}" for i in (1, 2, 3, 4)))
            count += 4
    path = p.root / f"models/{name}.obj"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return p.texture(f"blocks/{name}", atlas), {"type": "obj", "path": f"models/{name}.obj"}


STONE, DARK, WOOD, PALE = (128, 128, 130), (84, 84, 88), (150, 108, 62), (206, 170, 112)
# Fixés à une face : « haut » du bloc = vers l'extérieur du support.
levers = [mesh(f"lever{s}", [((0, -0.43, 0), (0.36, 0.14, 0.5), 0, 0), ((0, -0.35, 0), (0.18, 0.04, 0.3), 0, 1), ((0, -0.12, 0.17 * d), (0.11, 0.56, 0.11), 34 * d, 2), ((0, 0.13, 0.33 * d), (0.13, 0.12, 0.13), 34 * d, 3)], (STONE, DARK, WOOD, ON if d > 0 else OFF)) for s, d in (("", -1), ("_on", 1))]
held = lambda box: {"physics": {"solid": False, "collision": {"shape": "FIXED", "fixed": [box]}}}
pair("lever", ("Levier", "Lever", "レバー", "拉杆"), [m[0] for m in levers], {"role": "source", "attached": True, "trigger": "use"}, "circuit_attached", shapes=[m[1] for m in levers], gameplay={"solid": False}, interact={"call": "circuits:use"}, orientation={"auto": False},
     **held([-0.2, -0.5, -0.27, 0.2, 0.2, 0.27]), about=("Clic droit : allume ou coupe le courant, à travers le bloc qui le porte.", "Right click: switches power on or off, through the block it is fixed to.", "右クリックで切り替え。取り付けたブロック越しにも信号を送ります。", "右键：开关信号，可穿过其附着的方块。"))
for kind, texture, seconds, texts in (("stone", "stone", 1.0, ("Bouton de pierre", "Stone button", "石のボタン", "石质按钮")), ("wood", "oak_planks", 1.6, ("Bouton de bois", "Wooden button", "木のボタン", "木质按钮"))):
    pair(f"button_{kind}", texts, [V(texture)] * 2, {"role": "source", "attached": True, "trigger": "use", "seconds": seconds}, "circuit_attached", sounds="stone" if kind == "stone" else "wood", gameplay={"solid": False}, physics={"solid": False}, interact={"call": "circuits:use"},
         orientation={"auto": False}, shapes=[{"type": "nodebox", "nodebox": [[-0.2, -0.5, -0.13, 0.2, h, 0.13]]} for h in (-0.36, -0.46)], about=("Donne une courte impulsion.", "Gives a short pulse.", "短い信号を出します。", "发出短暂脉冲。"))
    plate = ("Dalle de pression en pierre", "Stone pressure plate", "石の感圧板", "石质压力板") if kind == "stone" else ("Dalle de pression en bois", "Wooden pressure plate", "木の感圧板", "木质压力板")
    pair(f"plate_{kind}", plate, [V(texture)] * 2, {"role": "source", "attached": True, "trigger": "step", "seconds": 0.4, "items": kind == "wood"}, "circuit_floor", sounds="stone" if kind == "stone" else "wood", gameplay={"solid": False}, physics={"solid": False}, orientation={"auto": False},
         shapes=[{"type": "nodebox", "nodebox": [[-0.44, -0.5, -0.44, 0.44, h, 0.44]]} for h in (-0.44, -0.475)],
         about=("S'enfonce sous un joueur ou une créature.", "Sinks under a player or a creature.", "プレイヤーや生き物が乗ると沈みます。", "玩家或生物踩上时下沉。") if kind == "stone" else ("S'enfonce sous un joueur, une créature ou un objet au sol.", "Sinks under a player, a creature or a dropped item.", "プレイヤー、生き物、落ちたアイテムで沈みます。", "玩家、生物或掉落物均可触发。"))
torches = [mesh(f"torch{s}", [((0, -0.2, 0), (0.12, 0.6, 0.12), 0, 0), ((0, 0.14, 0), (0.16, 0.14, 0.16), 0, 1)], (PALE, c)) for s, c in (("_off", OFF), ("", ON))]
pair("torch", ("Torche de redstone", "Redstone torch", "レッドストーントーチ", "红石火把"), [m[0] for m in torches], {"role": "torch", "attached": True, "delay": 0.1}, "circuit_attached", first=True, light=8, shapes=[m[1] for m in torches], sounds="wood", hardness=0, gameplay={"solid": False}, orientation={"auto": False},
     **held([-0.1, -0.5, -0.1, 0.1, 0.22, 0.1]), about=("Allumée tant que le bloc qui la porte ne reçoit pas de courant.", "Lit as long as the block holding it gets no power.", "取り付けたブロックに信号が来ると消えます。", "所附方块未充能时保持点亮。"))

# ── Portes : une dalle, le pictogramme pointe vers la sortie (à l'opposé du joueur qui la pose) ─────
SLAB = {"type": "nodebox", "nodebox": [[-0.5, -0.5, -0.5, 0.5, -0.375, 0.5]]}


def face(glyph, lit, delay=0):
    image = Image.new("RGBA", (16, 16), (176, 176, 180, 255))
    draw = ImageDraw.Draw(image)
    draw.rectangle((0, 0, 15, 15), outline=(132, 132, 138, 255))
    draw.rectangle((1, 1, 14, 14), fill=(*(ON if lit else OFF), 255))
    image.alpha_composite(media.image(glyph))
    image = image.transpose(Image.ROTATE_270)  # le pictogramme regarde vers le bas de l'image : le sud du bloc
    draw = ImageDraw.Draw(image)
    for i in range(4 if delay else 0):
        draw.rectangle((3 + i * 3, 2, 3 + i * 3, 3), fill=(255, 214, 90, 255) if i < delay else (60, 60, 66, 255))
    return image


def gate(name, glyph, texts, circuit, about, delay=0, **sections):
    sides = p.texture("blocks/gate_side", media.image("jeija_gate_side.png").resize((16, 16)).convert("L").convert("RGBA")) if not (p.root / "textures/blocks/gate_side.png").exists() else "circuits:blocks/gate_side"
    tops = [{"top": p.texture(f"blocks/{name}{'_on' if lit else ''}", face(glyph, lit, delay)), "side": sides, "bottom": sides} for lit in (False, True)]
    pair(name, texts, tops, {"role": "gate", "delay": 0.05, **circuit}, "circuit_floor", light=4, about=about, **SLAB, **sections)


for step in range(1, 5):
    gate(f"repeater_{step}", "jeija_delayer.png", ("Répéteur", "Repeater", "リピーター", "中继器"), {"logic": "or", "inputs": ["back"], "delay": step / 10, "next": f"circuits:repeater_{step % 4 + 1}"},
         ("Transmet le courant dans un seul sens, avec un retard de {0} dixièmes de seconde. Clic droit : change le retard.".format("1 à 4"), "Passes power one way, 1 to 4 tenths of a second late. Right click: changes the delay.", "信号を一方向に、0.1～0.4秒遅らせて送ります。右クリックで遅延を変更。", "单向传输信号，延迟0.1至0.4秒。右键更改延迟。"),
         delay=step, interact={"call": "circuits:use"}, **({} if step == 1 else {"drops": "circuits:repeater_1"}))
for b in blocks:
    if b["id"].startswith("repeater_") and b["id"] != "repeater_1":
        b["item"] = False
        b["gameplay"]["drops"] = "circuits:repeater_1"
both = {"inputs": ["left", "right"]}
for name, logic, inputs, texts, about in (
        ("gate_not", "nor", {"inputs": ["back"]}, ("Porte NON", "NOT gate", "NOTゲート", "非门"), ("Allumée quand l'arrière est éteint.", "On when its back is off.", "背面がオフのときオン。", "背面断电时输出。")),
        ("gate_and", "and", both, ("Porte ET", "AND gate", "ANDゲート", "与门"), ("Allumée quand ses deux côtés le sont.", "On when both sides are on.", "両側がオンのときオン。", "两侧均通电时输出。")),
        ("gate_nand", "nand", both, ("Porte NON-ET", "NAND gate", "NANDゲート", "与非门"), ("Éteinte seulement quand ses deux côtés sont allumés.", "Off only when both sides are on.", "両側がオンのときだけオフ。", "仅两侧均通电时关闭。")),
        ("gate_or", "or", both, ("Porte OU", "OR gate", "ORゲート", "或门"), ("Allumée quand l'un de ses côtés l'est.", "On when either side is on.", "どちらかの側がオンならオン。", "任一侧通电时输出。")),
        ("gate_nor", "nor", both, ("Porte NON-OU", "NOR gate", "NORゲート", "或非门"), ("Allumée quand ses deux côtés sont éteints.", "On when both sides are off.", "両側がオフのときオン。", "两侧均断电时输出。")),
        ("gate_xor", "xor", both, ("Porte OU exclusif", "XOR gate", "XORゲート", "异或门"), ("Allumée quand un seul de ses côtés l'est.", "On when exactly one side is on.", "片側だけオンのときオン。", "仅一侧通电时输出。"))):
    gate(name, f"jeija_{name}.png", texts, {"logic": logic, **inputs}, about)

# ── Capteurs et horloge ────────────────────────────────────────────────────────────────────────────
pair("clock", ("Horloge à redstone", "Redstone clock", "レッドストーンクロック", "红石时钟"), [{"top": p.texture(f"blocks/clock{s}", (lambda im, c: (ImageDraw.Draw(im).ellipse((2, 2, 13, 13), fill=(232, 224, 204, 255), outline=(*c, 255), width=2), ImageDraw.Draw(im).line((8, 8, 8, 4), fill=(40, 40, 44, 255)), ImageDraw.Draw(im).line((8, 8, 11, 9), fill=(40, 40, 44, 255)), im)[-1])(Image.new("RGBA", (16, 16), (150, 150, 154, 255)), c)), "side": V("stone"), "bottom": V("stone")} for s, c in (("", OFF), ("_on", ON))],
     {"role": "clock", "trigger": "clock"}, "circuit_floor", light=4, type="nodebox", nodebox=[[-0.5, -0.5, -0.5, 0.5, -0.25, 0.5]], about=("Bat sans arrêt. La cadence est un réglage du plugin.", "Ticks forever. Its pace is a setting of the plugin.", "絶えず点滅します。間隔はプラグイン設定で変更できます。", "持续跳动，节奏可在插件功能中设置。"))
pair("light_sensor", ("Capteur de lumière du jour", "Daylight sensor", "日照センサー", "阳光传感器"), [{"top": f"vanilla:daylight_detector_top{t}", "side": V("daylight_detector_side"), "bottom": V("daylight_detector_side")} for t in ("^colorize(16,18,30,0.45)", "")], {"role": "source", "trigger": "light"}, sounds="glass",
     type="nodebox", nodebox=[[-0.5, -0.5, -0.5, 0.5, -0.125, 0.5]], about=("Donne du courant en plein jour, à ciel ouvert.", "Gives power in daylight, under the open sky.", "屋外の昼間に信号を出します。", "白天露天时输出信号。"))
pair("detector", ("Détecteur de joueur", "Player detector", "プレイヤー検知器", "玩家探测器"), [{"top": p.texture(f"blocks/detector{s}", media.image(f"jeija_object_detector_{n}.png")), "side": f"circuits:blocks/detector{s}", "bottom": V("stone")} for s, n in (("", "off"), ("_on", "on"))], {"role": "source", "trigger": "near"}, light=5, hardness=1.5,
     about=("Donne du courant quand un joueur est proche.", "Gives power when a player is close.", "プレイヤーが近づくと信号を出します。", "玩家靠近时输出信号。"))

# ── Récepteurs ─────────────────────────────────────────────────────────────────────────────────────
pair("lamp", ("Lampe de circuit", "Circuit lamp", "回路ランプ", "电路灯"), [V("redstone_lamp"), V("redstone_lamp_on")], {"role": "load"}, light=15, sounds="glass", hardness=0.3, about=("S'éclaire quand elle reçoit du courant.", "Lights up when it gets power.", "信号を受けると光ります。", "通电时点亮。"))
for sticky in (False, True):
    name, top = ("piston_sticky", "piston_top_sticky") if sticky else ("piston", "piston_top")
    texts = ("Piston collant", "Sticky piston", "粘着ピストン", "粘性活塞") if sticky else ("Piston", "Piston", "ピストン", "活塞")
    about = ("Pousse les blocs devant lui, et ramène le premier.", "Pushes the blocks ahead, and pulls the first one back.", "前のブロックを押し、戻るときに一つ引き寄せます。", "推动前方方块，收回时拉回第一个。") if sticky else ("Pousse les blocs devant lui quand il reçoit du courant.", "Pushes the blocks ahead when it gets power.", "信号を受けると前のブロックを押します。", "通电时推动前方方块。")
    pair(name, texts, [{"top": V(top), "side": V("piston_side"), "bottom": V("piston_bottom")}, {"top": V("piston_inner"), "side": V("piston_side"), "bottom": V("piston_bottom")}], {"role": "piston", "sticky": sticky, "head": f"circuits:{name}_head", "delay": 0.05}, "circuit_facing", about=about, hardness=1.5, orientation={"auto": False},
         shapes=[None, {"type": "nodebox", "nodebox": [[-0.5, -0.5, -0.5, 0.5, 0.25, 0.5]]}])
    add(f"{name}_head", ("Tête de piston", "Piston head", "ピストンヘッド", "活塞头"), {"top": V(top), "bottom": V("piston_top"), "side": V("oak_planks")}, {"role": "head"}, item=False, hardness=1.5, drops=f"circuits:{name}", sounds="wood", orientation={"auto": False}, type="nodebox",
        nodebox=[[-0.5, 0.25, -0.5, 0.5, 0.5, 0.5], [-0.125, -0.75, -0.125, 0.125, 0.25, 0.125]])
p.write("blocks/blocks.json", blocks, "Écrit par tools/luanti/import_circuits.py")

# ── Recettes ───────────────────────────────────────────────────────────────────────────────────────
recipes = []


def craft(result, pattern, count=1, **key):
    recipes.append({"type": "recipe", "id": result, "category": "stations", "pattern": pattern, "key": {k: v if ":" in v else V(v) for k, v in key.items()}, "result": {"item": f"circuits:{result}", "count": count}})


R, W = "redstone", "circuits:torch"
craft("lever", ["S", "C"], S="stick", C="cobble")
craft("button_stone", ["S"], 1, S="stone")
craft("button_wood", ["P"], 1, P="oak_planks")
craft("plate_stone", ["SS"], S="stone")
craft("plate_wood", ["PP"], P="oak_planks")
craft("torch", ["R", "S"], R=R, S="stick")
craft("repeater_1", ["TRT", "SSS"], T=W, R=R, S="stone")
craft("gate_not", ["RT ", "SSS"], T=W, R=R, S="stone")
craft("gate_and", ["TTT", "SSS"], 2, T=W, S="stone")
craft("gate_nand", ["TTT", "SRS"], 2, T=W, S="stone", R=R)
craft("gate_or", ["R R", "SSS"], 2, R=R, S="stone")
craft("gate_nor", ["RTR", "SRS"], 2, R=R, S="stone", T=W)
craft("gate_xor", ["TRT", "SRS"], 2, R=R, S="stone", T=W)
craft("clock", [" R ", "RQR", "SSS"], R=R, Q=W, S="stone")
craft("light_sensor", ["GGG", "RRR", "PPP"], G="glass", R=R, P="oak_planks")
craft("detector", ["SRS", "RTR", "SRS"], S="stone", R=R, T=W)
craft("lamp", [" R ", "RLR", " R "], R=R, L="glass")
craft("piston", ["PPP", "CIC", "CRC"], P="oak_planks", C="cobble", I="iron_ingot", R=R)
craft("piston_sticky", ["S", "P"], S="slime_ball", P="circuits:piston")
p.write("recipes/recipes.json", recipes)

# ── Réglages ───────────────────────────────────────────────────────────────────────────────────────
features = []


def feature(name, texts, about, **params):
    key = f"feature.circuits.{name}"
    entry = {"type": "feature", "id": name, "name": p.text(f"{key}.name", *texts), "category": p.text("feature.circuits.category", "Circuits", "Circuits", "回路", "电路"), "description": p.text(f"{key}.description", *about)}
    if params:
        entry["params"] = {k: {**v[0], "label": p.text(f"{key}.param.{k}.label", *v[1])} for k, v in params.items()}
    features.append(entry)


feature("wires", ("Circuits de redstone", "Redstone circuits", "レッドストーン回路", "红石电路"), ("Le courant circule. Éteint : tout reste dans son état.", "Power flows. Off: everything keeps its state.", "信号が流れます。オフにすると状態が固定されます。", "信号流动。关闭后一切保持原状。"),
        maxLength=({"value": 1024, "min": 16, "max": 8192, "step": 16}, ("Fils reliés au plus", "Longest network (wires)", "つながる導線の最大数", "相连导线上限")), clockPeriod=({"value": 1.0, "min": 0.2, "max": 30, "step": 0.1}, ("Cadence des horloges (s)", "Clock period (s)", "クロックの間隔（秒）", "时钟周期（秒）")))
feature("pistons", ("Pistons", "Pistons", "ピストン", "活塞"), ("Les pistons déplacent des blocs.", "Pistons move blocks.", "ピストンがブロックを動かします。", "活塞可移动方块。"), maxPush=({"value": 12, "min": 1, "max": 64, "step": 1}, ("Blocs poussés au plus", "Most blocks pushed", "押せるブロックの最大数", "最多推动方块数")))
feature("openings", ("Portes commandées", "Powered doors", "ドアの制御", "电控门"), ("Portes, trappes et volets s'ouvrent quand ils reçoivent du courant.", "Doors, trapdoors and shutters open when they get power.", "ドア、トラップドア、雨戸が信号で開きます。", "门、活板门和百叶窗通电时打开。"))
feature("sensors", ("Capteurs", "Sensors", "センサー", "传感器"), ("Dalles, détecteurs et capteurs de lumière réagissent.", "Plates, detectors and light sensors react.", "感圧板、検知器、日照センサーが反応します。", "压力板、探测器和阳光传感器可触发。"), radius=({"value": 6, "min": 1, "max": 32, "step": 1}, ("Portée du détecteur (blocs)", "Detector range (blocks)", "検知器の範囲（ブロック）", "探测范围（格）")))
p.write("features/circuits.json", features)

# ── Blocs des autres plugins qui prennent part aux circuits, notes ─────────────────────────────────
NOTES = ["c", "csharp", "d", "dsharp", "e", "f", "fsharp", "g", "gsharp", "a", "asharp", "b"]
for i, n in enumerate(NOTES):
    p.sound(f"note_{i}", media.files[f"mesecons_noteblock_{n}.ogg"])
for n in ("kick", "snare", "hihat", "crash"):
    p.sound(f"note_{n}", media.files[f"mesecons_noteblock_{n}.ogg"])
for name, file in {"piston_extend": "piston_extend", "piston_retract": "piston_retract", "click_on": "mesecons_button_push", "click_off": "mesecons_button_pop", "lever": "mesecons_switch" if "mesecons_switch.ogg" in media.files else "mesecons_lever"}.items():
    p.sound(name, media.files[f"{file}.ogg"])
p.write("config.json", {"type": "config", "values": {
    "circuits": {"blocks": {V("redstone_block"): {"role": "source", "on": True}, V("note_block"): {"role": "note"}, V("tnt"): {"role": "tnt"}},
                 "instruments": {"#stone": "circuits:note_kick", "#sand": "circuits:note_snare", "vanilla:sand": "circuits:note_snare", "vanilla:gravel": "circuits:note_snare", "#glass": "circuits:note_hihat", "vanilla:glass": "circuits:note_hihat", "vanilla:gold_block": "circuits:note_crash"},
                 "fixed": [V("bedrock"), V("obsidian")]}}},
    "Circuits : « blocks » donne un rôle à des blocs d'autres plugins, « instruments » le son d'une boîte à musique selon le bloc du dessous, « fixed » les blocs qu'un piston ne pousse pas.")

for key, texts in {
    "name": ("Circuits", "Circuits", "回路", "电路"), "category": ("mécanismes", "mechanisms", "仕掛け", "机关"),
    "description": ("Fils de redstone, leviers, dalles, portes logiques, capteurs et pistons, d'après le pack Luanti « Mesecons ». Portes, TNT et boîtes à musique répondent au courant.",
                    "Redstone wires, levers, plates, logic gates, sensors and pistons, after the Luanti modpack “Mesecons”. Doors, TNT and note blocks answer to power.",
                    "レッドストーンの導線、レバー、感圧板、論理ゲート、センサー、ピストン。Luanti の「Mesecons」に基づきます。ドア、TNT、音符ブロックも信号に反応します。",
                    "红石导线、拉杆、压力板、逻辑门、传感器与活塞，基于 Luanti 模组包“Mesecons”。门、TNT 和音符盒均响应信号。"),
    "msg.note": ("Note : {0}", "Note: {0}", "音：{0}", "音符：{0}"), "msg.delay": ("Retard : {0} s", "Delay: {0} s", "遅延：{0}秒", "延迟：{0}秒"),
}.items():
    p.text(f"plugin.circuits.{key}", *texts)
p.licence(PACK, "Mesecons", "Jeija, Uberi (Temperest), sfan5, VanessaE and contributors", "gate symbols, detector pictures and sounds CC BY-SA 3.0; no code taken", "LICENSE.txt")
p.finish()
