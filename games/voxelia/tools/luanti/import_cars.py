#!/usr/bin/env python3
"""Plugin « cars » : automobiles et deux-roues du modpack Luanti « Automobiles Pack » (APercy, code MIT, médias CC BY-SA 3.0)."""
import subprocess

from luanti import Media, Plugin, bounds

p = Plugin("cars")
media = Media("mods/automobiles_pck")
PAINTS = {"red": "#dc1818", "blue": "#0063b0", "green": "#567a42", "yellow": "#ffe400", "white": "#ffffff", "black": "#2b2b2b", "orange": "#ff8b0e", "cyan": "#07b6bc"}
LIGHTS = {"front": "automobiles_front_lights.png", "rear": "automobiles_rear_lights.png", "reverse": "automobiles_grey.png", "turn": "automobiles_turn.png"}
K, G, M, P = "automobiles_black.png", "automobiles_dark_grey.png", "automobiles_metal.png", "automobiles_painting.png"

# roues : (fichier, images), voie, hauteur et écart des essieux ; volant : os du modèle ou maillage posé.
CARS = {
    "beetle": dict(names=("Coccinelle", "Beetle", "ビートル", "甲壳虫汽车"), about=("Petite berline ronde à quatre places, moteur à l'arrière.", "Small round saloon with four seats, engine in the back.", "丸っこい四人乗りの小型車。エンジンは後ろ。", "圆润的四座小轿车，发动机后置。"),
        body="beetle_body.b3d", textures=[K, K, "beetle_painting.png", K, M, K, M, K, M, "beetle_glasses.png", "beetle_interior.png", "#cfc8b4", M, "beetle_painting.png", M, K, "beetle_painting.png", K, M, "beetle_glasses.png"],
        paint="beetle_painting.png", wheel=("beetle_anim_wheel.b3d", [K, M, "beetle_wheel.png"]), track=8.5, axles=(1.8, 27.6), tilt=12, speed=22, pull=7, mass=800,
        lights={"beetle_f_lights.b3d": "front", "beetle_pos_lights.b3d": "rear", "beetle_reverse_lights.b3d": "reverse"}, seats=[(-4, 2, 13.8), (4, 2, 13.8), (-3.5, 2, 5), (3.5, 2, 5)], icon="automobiles_beetle.png", engine="beetle_engine.ogg", horn="beetle_horn.ogg"),
    "convertible": dict(names=("Coccinelle cabriolet", "Beetle convertible", "ビートル・カブリオレ", "甲壳虫敞篷车"), about=("La coccinelle, capote repliée.", "The beetle with its roof folded down.", "幌をたたんだビートル。", "折起车篷的甲壳虫。"),
        same="beetle", body="beetle_body_convertible.b3d", extra={"beetle_top_retracted.b3d": [K]}, icon="automobiles_beetle_conv.png"),
    "buggy": dict(names=("Buggy", "Buggy", "バギー", "沙滩车"), about=("Ses gros pneus et ses longs ressorts aiment le sable et les bosses.", "Its big tyres and long springs like sand and bumps.", "太いタイヤと長いばねで砂地や悪路に強い。", "宽胎与长行程悬挂，适合沙地和颠簸。"),
        body="automobiles_buggy_body.b3d", textures=[K, P, K, K, M, K, M, "automobiles_buggy_fuel.png", M, "automobiles_buggy_windshield.png", M, M, M, K, M, K], paint=P,
        wheel=("automobiles_buggy_f_wheel.b3d", [K, M, "automobiles_buggy_wheel.png"]), rear=("automobiles_buggy_r_wheel.b3d", [K, M, "automobiles_buggy_wheel.png"]), track=8, axles=(0, 23), front_y=-0.7, tilt=15, speed=24, pull=11, mass=500, offroad=0.75, travel=0.35,
        extra={"automobiles_buggy_f_suspension.b3d": [K], "automobiles_buggy_r_suspension.b3d": [K]}, lights={"automobiles_buggy_f_lights.b3d": "front", "automobiles_buggy_r_lights.b3d": "rear"},
        seats=[(-4.25, 0.48, 9.5), (4.25, 0.48, 9.5)], icon="automobiles_buggy.png", engine="buggy_engine.ogg"),
    "catrelle": dict(names=("Catrelle", "Catrelle", "キャトレール", "四轮小货车"), about=("La fourgonnette de campagne : haute, simple, increvable.", "The country runabout: tall, simple, unstoppable.", "背が高く素朴で頑丈な田舎の相棒。", "高大、简单、耐用的乡间小车。"),
        body="automobiles_catrelle_body.b3d", textures=[K, P, K, K, "automobiles_catrelle_bars.png", P, G, K, "", "automobiles_catrelle_lat_glass.png", "automobiles_catrelle_fuel.png", "automobiles_catrelle_glass.png", M, P, G, "automobiles_catrelle_glass.png", K, K], paint=P,
        wheel=("automobiles_catrelle_wheel.b3d", [K, M, "automobiles_catrelle_wheel.png"]), track=7.5, axles=(-0.2, 29), tilt=15, speed=20, pull=6.5, mass=700, offroad=0.65,
        extra={"automobiles_catrelle_seat.b3d": [K]}, lights={"automobiles_catrelle_f_lights.b3d": "front", "automobiles_catrelle_pos_lights.b3d": "rear"}, seats=[(-4, 3, 15), (4, 3, 15), (-4, 3, 7), (4, 3, 7)], icon="automobiles_catrelle.png", engine="automobiles_engine.ogg"),
    "coupe": dict(names=("Coupé", "Coupe", "クーペ", "双门轿跑"), about=("Un coupé nerveux et bien assis sur la route.", "A lively coupe that sits well on the road.", "機敏で路面に吸いつくクーペ。", "灵敏、贴地的双门轿跑。"),
        body="automobiles_coupe_body.b3d", textures=[K, P, K, K, K, "automobiles_coupe_glasses.png", K, "automobiles_grey.png", K, "automobiles_coupe_fuel.png"], paint=P,
        wheel=("automobiles_wheel.b3d", [K, M]), track=9.5, axles=(1.5, 24.5), steering=("automobiles_coupe_drive_wheel.b3d", [K, K, K], (-4.26, 6.01, 14.18)), tilt=15, speed=30, pull=11, mass=1000,
        lights={"automobiles_coupe_f_lights.b3d": "front", "automobiles_coupe_rear_pos_lights.b3d": "rear", "automobiles_coupe_reverse_lights.b3d": "reverse"}, seats=[(-4.25, 0.48, 9.5), (4.25, 0.48, 9.5)], icon="automobiles_coupe.png", engine="coupe_engine.ogg"),
    "delorean": dict(names=("DeLorean", "DeLorean", "デロリアン", "德罗宁"), about=("Carrosserie en acier et portes papillon.", "Steel body and gull-wing doors.", "ステンレスの車体とガルウィングドア。", "不锈钢车身与鸥翼门。"),
        body="automobiles_delorean_body.b3d", textures=[G, P, K, G, "automobiles_delorean_glasses.png", M, K, "automobiles_painting2.png", K, "automobiles_delorean_glasses.png", K, G, "automobiles_delorean_fuel.png", P, K, K, K, "automobiles_painting2.png", K, K], paint=P, steel=True,
        wheel=("automobiles_delorean_wheel.b3d", [K, M, "automobiles_delorean_wheel.png"]), track=9.5, axles=(1.5, 27.7057), tilt=15, speed=34, pull=11, mass=1200,
        extra={"automobiles_delorean_normal_kit.b3d": [K, "automobiles_delorean_glasses.png"]},
        lights={"automobiles_delorean_f_lights.b3d": "front", "automobiles_delorean_rear_pos_lights.b3d": "rear", "automobiles_delorean_reverse_lights.b3d": "reverse"}, seats=[(-4.65, 0.48, 9.5), (4.65, 0.48, 9.5)], icon="automobiles_delorean.png", engine="delorean_engine.ogg"),
    "time_machine": dict(names=("Machine à voyager dans le temps", "Time machine", "タイムマシン", "时间机器"), about=("À 142 km/h, elle saute du jour à la nuit, ou de la nuit au jour.", "At 88 mph (142 km/h) it jumps from day to night, or from night to day.", "時速142 kmで、昼から夜へ、夜から昼へ飛ぶ。", "时速达到142公里时，会在昼夜之间跳跃。"),
        same="delorean", speed=44, pull=15, extra={"automobiles_delorean_time_machine_accessories.b3d": [M, K, G, K, M, "#0063b0", K, "#07B6BC", K, "#c8c8c8", M, "#c8c8c8", K, M, K, K, "automobiles_delorean_brass.png", M, "automobiles_red.png", G, "automobiles_delorean_brass.png", K, G, M, G, M],
                             "automobiles_delorean_time_machine_instruments.b3d": [M, "automobiles_delorean_time.png", M, "automobiles_delorean_flux.png", K, G, "automobiles_delorean_roof_1.png", "automobiles_delorean_roof_2.png"]}),
    "roadster": dict(names=("Torpédo", "Roadster", "ロードスター", "老式敞篷车"), about=("Une ancêtre aux roues hautes, garde-boue noirs et tableau en bois.", "A veteran with tall wheels, black mudguards and a wooden dashboard.", "大きな車輪と木の計器盤を持つクラシックカー。", "高轮、黑挡泥板与木质仪表板的老爷车。"),
        body="automobiles_roadster.b3d", textures=["automobiles_metal2.png", "automobiles_glass.png", P, K, "automobiles_wood.png", K, P, K, "automobiles_metal2.png", K, K, M, "automobiles_wood.png", "automobiles_roadster_fuel.png", "automobiles_metal2.png", "automobiles_glass.png", K, "automobiles_metal2.png", P], paint=P,
        wheel=("automobiles_roadster_wheel.b3d", [K, "automobiles_wood2.png", "automobiles_roadster_wheel.png"]), track=10.26, axles=(0, 24.22), steering=("automobiles_roadster_steering.b3d", [M, "automobiles_wood2.png", M], (-4.25, 12, 14)), tilt=70, speed=17, pull=5, mass=600, offroad=0.7,
        extra={"automobiles_roadster_front_suspension.b3d": [K], "automobiles_roadster_rear_suspension.b3d": [K], "automobiles_roadster_top1.b3d": [M, K, ""]}, lights={"automobiles_roadster_lights.b3d": "automobiles_roadster_lights.png"}, seats=[(-4.25, 7.12, 9.5), (4.25, 7.12, 9.5)], icon="automobiles_roadster.png", engine="roadster_engine.ogg", horn="roadster_horn.ogg"),
    "trans_am": dict(names=("Trans Am", "Trans Am", "トランザム", "火鸟跑车"), about=("Un gros moteur sous un long capot. Attention au train arrière.", "A big engine under a long bonnet. Mind the tail.", "長いボンネットに大排気量。後輪の滑りに注意。", "长引擎盖下的大马力。小心甩尾。"),
        body="automobiles_trans_am_body.b3d", textures=[K, "automobiles_painting2.png", K, "automobiles_trans_am_glasses.png", "automobiles_trans_am_painting.png", K, "#3a3a3a", K, K, "#3a3a3a", "automobiles_trans_am_fuel.png", "automobiles_trans_am_painting.png", "automobiles_trans_am_painting.png", K, M, "automobiles_trans_am_painting.png", "automobiles_painting2.png", K, "automobiles_red.png", "automobiles_trans_am_painting.png"],
        paint="automobiles_trans_am_painting.png", wheel=("automobiles_trans_am_wheel.b3d", [K, M, "automobiles_trans_am_wheel.png"]), track=9.5, axles=(1.5, 27.0), tilt=15, speed=40, pull=13, mass=1500, drift=0.2,
        lights={"automobiles_trans_am_f_lights.b3d": "front", "automobiles_trans_am_r_lights.b3d": "rear", "automobiles_trans_am_rear_lights.b3d": "reverse"}, seats=[(-4, 0.8, 9), (4, 0.8, 9)], icon="automobiles_trans_am.png", engine="trans_am_engine.ogg"),
    "motorcycle": dict(names=("Moto", "Motorcycle", "オートバイ", "摩托车"), about=("Légère et vive ; elle emmène un passager.", "Light and quick; takes one passenger.", "軽くて速い。後ろに一人乗せられる。", "轻快，可载一名乘客。"),
        body="automobiles_motorcycle_body.b3d", textures=[K, K, K, M, P, K, "automobiles_motorcycle_wheel.png", M, K, M, P, P, "#0063b0", "automobiles_red.png"], paint=P, cycle=("bwheel", "fwheel", "eixo_direcao", "descanso"), axles=(0, 17), speed=30, pull=13, mass=200, offroad=0.6,
        lights={"automobiles_motorcycle_lights.b3d": "front", "automobiles_motorcycle_r_lights.b3d": "rear"}, seats=[(0, -1.1, 5.5), (0, -0.3, 0.09)], icon="automobiles_motorcycle.png", engine="motorcycle_engine.ogg"),
    "vespa": dict(names=("Vespa", "Vespa", "ベスパ", "韦士柏"), about=("Le scooter des rues étroites.", "The scooter for narrow streets.", "細い路地にぴったりのスクーター。", "适合窄巷的小型踏板车。"),
        body="automobiles_vespa_body.b3d", textures=[K, K, M, K, P, K, M, P, M], paint=P, cycle=("bwheel", "fwheel", "eixo_direcao", "descanso"), axles=(0, 14.5), speed=18, pull=7, mass=110,
        lights={"automobiles_vespa_lights.b3d": "front", "automobiles_vespa_r_lights.b3d": "rear"}, seats=[(0, -1.1, 5.5), (0, 1, 0.09)], icon="automobiles_vespa.png", engine="vespa_engine.ogg"),
}


def seconds(file: str) -> float:
    out = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", str(media.files[file])], capture_output=True, text=True, check=True)
    return round(float(out.stdout), 2)


def picture(name: str) -> str:
    """Image d'une matière ; « #rrggbb » : peinture unie de cette couleur."""
    label = name.removeprefix("automobiles_").removesuffix(".png") if not name.startswith("#") else f"flat_{name[1:].lower()}"
    path = f"entities/parts/{label}"
    return p.texture(path, media.image(f"{P}^[multiply:{name}" if name.startswith("#") else name))


items, recipes, sounds = [], [], {}
for name, car in CARS.items():
    if "same" in car:
        base = CARS[car["same"]]
        car = {**base, **car}
    pictures: list[str] = []

    def slots(textures) -> list[int]:
        out = []
        for t in textures:
            if not t:
                out.append(-1)
            elif t == car["paint"]:
                out.append(0)
            else:
                if t not in pictures:
                    pictures.append(t)
                out.append(pictures.index(t) + 1)
        return out

    def mesh(file: str) -> str:
        return p.file(media.files[file], f"models/{file}")

    y, front = car["axles"]
    rear_z, front_z, front_y = -front / 2, front / 2, car.get("front_y", y)
    cycle = car.get("cycle")
    body = {"name": "body", "path": mesh(car["body"]), "materials": slots(car["textures"])}
    pieces = [body]
    wheels = []
    if cycle:
        low, high = bounds(media.files[car["body"]], cycle[0])
        radius = (high[1] - low[1]) / 20
        ground = -low[1]
        body["bones"] = [{"bone": cycle[0], "part": "wheel_rear"}, {"bone": cycle[1], "part": "wheel_front"}, {"bone": cycle[2], "part": "steering"}, {"bone": cycle[3], "part": ""}]
        for at, z in (("rear", rear_z), ("front", front_z)):  # deux appuis par roue : l'équilibre du pilote
            for x in (-3, 3):
                wheels.append({"part": f"wheel_{at}" if x < 0 else "", "position": [x / 10, round(radius, 3), round(-z / 10, 3)], "radius": round(radius, 3), "steered": at == "front", "driven": at == "rear"})
    else:
        low, high = bounds(media.files[car["wheel"][0]])
        radius = (high[1] - low[1]) / 20
        low_r, high_r = bounds(media.files[car.get("rear", car["wheel"])[0]])
        ground = max(-y + (high_r[1] - low_r[1]) / 2, -front_y + (high[1] - low[1]) / 2)
        for at, z, height, (file, textures) in (("front", front, front_y, car["wheel"]), ("rear", 0, y, car.get("rear", car["wheel"]))):
            for side, x in (("left", car["track"]), ("right", -car["track"])):
                pieces.append({"name": f"wheel_{at}_{side}", "path": mesh(file), "materials": slots(textures), "position": [x, height, z], "rotation": [0, 0 if side == "left" else 180, 0]})
                wheels.append({"part": f"wheel_{at}_{side}", "steered": at == "front", "driven": at == "rear"})
        if "steering" in car:
            file, textures, (x, sy, z) = car["steering"]
            pieces.append({"name": "steering", "path": mesh(file), "materials": slots(textures), "position": [-x, sy, z], "rotation": [car["tilt"], 0, 0]})
        else:
            body["bones"] = [{"bone": "drive_wheel", "part": "steering"}]
    for file, textures in car.get("extra", {}).items():
        place = {"position": [0, front_y, front]} if "f_susp" in file or "front_susp" in file else {"position": [0, y, 0]} if "susp" in file else {}
        pieces.append({"name": "body", "path": mesh(file), "materials": slots(textures), **place})
    for file, kind in car["lights"].items():
        pieces.append({"name": "lights", "path": mesh(file), "materials": slots([LIGHTS.get(kind, kind)])})
    for piece in pieces:  # origine : au sol, au milieu des essieux
        x, py, z = piece.get("position", [0, 0, 0])
        piece["position"] = [x, round(py + ground, 3), round(z - front / 2, 3)]
    p.write(f"models/{name}.json", {"type": "model", "id": name, "format": "assembly", "unitsPerBlock": 10, "pieces": pieces})

    low, high = bounds(media.files[car["body"]])
    width, height, length = (high[0] - low[0]) / 10, (high[1] + ground) / 10, (high[2] - low[2]) / 10
    side = 0.9 if cycle else round(min(width, 2.0), 2)
    box = round(min(height, 1.8), 2)
    shine = "#d2d6da" if car.get("steel") else None
    paints = {"steel": shine} if shine else PAINTS
    skins = [p.texture(f"entities/{car.get('same', name)}/{c}", media.image(f"{car['paint']}^[multiply:{v}")) for c, v in paints.items()]
    texts = f"entity.cars.{name}"
    engine = car["engine"].removesuffix("_engine.ogg") + "_engine"
    sounds[engine] = car["engine"]
    horn = car.get("horn", "automobiles_horn.ogg")
    sounds[horn.split("_")[0] + "_horn"] = horn
    p.write(f"entities/{name}.json", {
        "type": "interactive", "id": name, "displayName": p.text(f"{texts}.name", *car["names"]), "description": p.text(f"{texts}.description", *car["about"]), "tags": ["vehicle", "car"],
        "shape": {"type": "rig", "template": f"cars:{name}", "scale": 1.0, "yaw": 0.0},
        "assets": {"skins": skins, "materials": [picture(t) for t in pictures]},
        "collision": {"size": {"x": side, "y": box, "z": side}, "collider": [side, box, side]},
        "physics": {"mass": car["mass"], "maxSpeed": car["speed"] * 2},
        "vehicle": {
            "wheels": wheels,
            "engine": {"topSpeed": car["speed"], "reverseSpeed": 6, "acceleration": car["pull"], "braking": 20, "coasting": 4},
            "steering": {"angle": 32, "response": 6, "highSpeed": 0.35, "part": "steering", "tilt": 0 if not cycle else 90, "ratio": 1.0 if cycle else 2.5} | ({} if cycle else {"tilt": car["tilt"]}),
            "tyres": {"grip": 1.5, "drift": car.get("drift", 0.3)},
            "suspension": {"frequency": 2.2 if car.get("travel") else 2.6, "damping": 0.5, "travel": car.get("travel", 0.18)},
            "chassis": {"centreOfMass": [0, 0.45, 0], "size": [round(width, 2), round(height, 2), round(length, 2)], "clearance": 0.2, "maxTilt": 60, "slopeEffect": 0.3, "stepHeight": 0.65},
        },
        "controls": [{"id": "wheel", "part": "steering", "label": p.text("plugin.cars.control.wheel", "Volant : démarrer ou couper le moteur", "Steering wheel: start or stop the engine", "ハンドル：エンジンの始動と停止", "方向盘：启动或关闭发动机")}],
        "behaviors": [{"id": "cars:drive", "offroad": car.get("offroad", 0.5), "engine": f"cars:{engine}", "loop": seconds(car["engine"]), "horn": f"cars:{horn.split('_')[0]}_horn", **({"warp": 39.3} if name == "time_machine" else {})}],
        # milieu du corps assis, depuis le centre de la boîte : x à droite, y, z vers l'arrière
        "car": {"seats": [[round(x / 10, 3), round((sy + ground) / 10 + (0.52 if cycle else 0.26 if name in ("coupe", "delorean", "time_machine", "trans_am") else 0.4) - box / 2, 3), round(-(z - front / 2) / 10, 3)] for x, sy, z in car["seats"]]},
    })
    items.append(p.item(name, car["names"], p.texture(f"items/{name}", media.image(car["icon"] + ("^[colorize:#07B6BC:60" if name == "time_machine" else ""))), about=car["about"], tags=("tools", "vehicle"), maxStack=1, onUse="cars:place"))
    core = {"beetle": "red_dye", "convertible": "white_wool", "buggy": "yellow_dye", "catrelle": "white_dye", "coupe": "blue_dye", "delorean": "iron_block", "time_machine": "diamond", "roadster": "oak_planks", "trans_am": "orange_dye", "motorcycle": "black_dye", "vespa": "green_dye"}[name]
    recipes.append({"type": "recipe", "id": name, "category": "tools", "pattern": ["III", " X ", "WEW"] if cycle else ["IGI", "WXW", "WEW"],
                    "key": {"I": "vanilla:iron_ingot", "X": f"vanilla:{core}", "W": "cars:wheel", "E": "cars:engine", **({} if cycle else {"G": "vanilla:glass"})}, "result": {"item": name, "count": 1}})
items += [
    p.item("wheel", ("Roue", "Wheel", "車輪", "车轮"), p.texture("items/wheel", media.image("automobiles_wheel_icon.png"))),
    p.item("engine", ("Moteur", "Engine", "エンジン", "发动机"), p.texture("items/engine", media.image("automobiles_engine.png"))),
]
recipes += [
    {"type": "recipe", "id": "wheel", "category": "materials", "pattern": [" C ", "CIC", " C "], "key": {"C": "vanilla:coal", "I": "vanilla:iron_ingot"}, "result": {"item": "wheel", "count": 2}},
    {"type": "recipe", "id": "engine", "category": "materials", "pattern": ["III", "IRI", "III"], "key": {"I": "vanilla:iron_ingot", "R": "vanilla:redstone"}, "result": {"item": "engine", "count": 1}},
]
sounds |= {"collision": "automobiles_collision.ogg", "drifting": "automobiles_drifting.ogg"}
for sound, file in sounds.items():
    p.sound(sound, media.files[file])
p.write("items/items.json", items)
p.write("recipes/recipes.json", recipes)
for key, texts in {
    "name": ("Automobiles", "Cars", "自動車", "汽车"), "category": ("véhicules", "vehicles", "乗り物", "载具"),
    "description": ("Neuf voitures, une moto et un scooter à conduire, seul ou avec des passagers, d'après le modpack Luanti « Automobiles Pack » d'APercy.",
                    "Nine cars, a motorcycle and a scooter to drive, alone or with passengers, after APercy's Luanti modpack “Automobiles Pack”.",
                    "一人でも同乗者とでも運転できる車9台、オートバイ、スクーター。APercy の Luanti モッドパック「Automobiles Pack」より。", "九辆汽车、一辆摩托车和一辆踏板车，可独自或载客驾驶，源自 APercy 的 Luanti 模组包“Automobiles Pack”。"),
    "setting.fuel.label": ("Les moteurs consomment du charbon", "Engines burn coal", "エンジンは石炭を消費する", "发动机消耗煤炭"),
    "msg.start": ("Clique sur le volant pour démarrer.", "Click the steering wheel to start.", "ハンドルをクリックして始動。", "点击方向盘启动。"),
    "msg.keys": ("Sauter : frein à main. Sprinter : klaxon. S'accroupir : descendre. Une teinture change la peinture.", "Jump: handbrake. Sprint: horn. Sneak: get out. A dye repaints the car.",
                 "ジャンプ：サイドブレーキ。ダッシュ：クラクション。しゃがむ：降車。染料で塗り替え。", "跳跃：手刹。疾跑：喇叭。潜行：下车。染料可重新喷漆。"),
    "msg.passenger": ("Tu montes comme passager.", "You get in as a passenger.", "同乗者として乗った。", "你以乘客身份上车。"), "msg.full": ("Il n'y a plus de place.", "There is no seat left.", "満席です。", "没有空位了。"),
    "msg.engine_on": ("Moteur en marche", "Engine on", "エンジン始動", "发动机启动"), "msg.engine_off": ("Moteur coupé", "Engine off", "エンジン停止", "发动机关闭"),
    "msg.empty": ("Réservoir vide : clique la voiture avec du charbon.", "Out of fuel: click the car with coal.", "燃料切れ。石炭を持って車をクリック。", "燃料耗尽：手持煤炭点击车辆。"),
    "msg.fuel": ("Réservoir : {} %", "Fuel: {} %", "燃料：{} %", "燃料：{} %"), "msg.warp": ("Où on va, on n'a pas besoin de route.", "Where we're going, we don't need roads.", "これから行く所に道はいらない。", "我们要去的地方不需要道路。"),
    "gauge.unit": ("km/h", "km/h", "km/h", "公里/时"), "gauge.off": ("Moteur coupé", "Engine off", "停止中", "已熄火"), "gauge.on": ("Vitesse", "Speed", "速度", "速度"), "gauge.reverse": ("Marche arrière", "Reverse", "後退", "倒车"),
    "command.car.usage": ("/car <modèle> [couleur] [drive]", "/car <model> [colour] [drive]", "/car <車種> [色] [drive]", "/car <车型> [颜色] [drive]"), "command.car.description": ("Gare une voiture devant toi ; « drive » t'installe au volant, moteur en marche.", "Parks a car in front of you; “drive” puts you at the wheel with the engine running.", "目の前に車を出す。「drive」で運転席に座り、エンジンもかかる。", "在你面前停放一辆车；加上“drive”会让你坐上驾驶座并启动发动机。"),
    "msg.models": ("Modèles : {}", "Models: {}", "車種：{}", "车型：{}"),
}.items():
    p.text("plugin.cars." + key, *texts)
p.licence("mods/automobiles_pck", "Automobiles Pack", "APercy (Alexsandro Percy)", "code MIT, models, pictures and sounds CC BY-SA 3.0", "LICENSE", "license_media.txt", "automobiles_lib/sounds/horn_licence.txt")
p.finish()
