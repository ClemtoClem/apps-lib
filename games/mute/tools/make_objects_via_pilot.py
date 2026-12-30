#!/usr/bin/env python3
"""Bibliothèque d'objets réutilisables MUTE créée dans Sandbox via pilot : chaque groupe est
enregistré en .object dans assets/projects/sandbox/objects/objects, puis la scène est
exportée en OBJ dans assets/exports/obj/hero_objects.obj."""
import json, os, subprocess

ROOT = "/home/clement/Documents/Projects_C_Cpp/apps-lib"
PILOT = f"{ROOT}/build/host/release/bin/pilot"
ASSETS = f"{ROOT}/games/mute/assets"

def call(method, params=None, timeout=120):
    cmd = [PILOT, f"--timeout={timeout}", "call", "sandbox", method]
    if params is not None:
        cmd.append(json.dumps(params, ensure_ascii=False))
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"{method} failed: {r.stderr.strip()} {r.stdout[:400]}")
    return json.loads(r.stdout) if r.stdout.strip() else {}

def mat(name, **kw):
    call("material.set", {"name": name, **kw})

def add(shape, size, pos, name, material=None, yaw=0, segments=None):
    p = {"shape": shape, "size": [float(v) for v in size], "position": [float(v) for v in pos], "name": name}
    if material: p["material"] = material
    if yaw: p["yaw"] = float(yaw)
    if segments: p["segments"] = int(segments)
    return call("entity.add_shape", p)

os.makedirs(f"{ASSETS}/sandbox", exist_ok=True)
call("project.create", {"folder": f"{ASSETS}/projects/sandbox", "name": "objects", "discard": True})
# Le projet existe peut-être déjà avec des entités : on repart d'une scène vide.
try:
    sc0 = call("scene.get")
    ids = [e["id"] for e in sc0["entities"]]
    if ids: call("entity.remove", {"entities": ids})
except Exception:
    pass

mat("ConcreteFloor", preset="concrete", color="#545b64", kind="pbr", roughness=0.88, pattern="concrete", accent="#3c424a", scale=3.0, bump=0.012)
mat("LootCeramic", color="#e9e1d0", kind="pbr", roughness=0.22, metallic=0.0)
mat("LootGold", color="#d4a72c", kind="metal", roughness=0.28, pattern="brushed", accent="#a77d1d", scale=0.6)
mat("LootBronze", color="#8f6a3a", kind="metal", roughness=0.45, metallic=0.8)
mat("LootWood", color="#7a4f2e", kind="plastic", roughness=0.5, pattern="wood", accent="#57361d", scale=0.8)
mat("LootElectronics", color="#28323f", kind="pbr", roughness=0.38, metallic=0.25)
mat("LootCrystal", color="#6fdcff", kind="glass", opacity=0.62, roughness=0.04)
mat("LootCanvas", color="#b05d42", kind="plastic", roughness=0.65, pattern="fabric", accent="#5c2d22", scale=0.6)
mat("MachineBody", color="#36404b", kind="pbr", roughness=0.55, metallic=0.55, pattern="brushed", accent="#2a323c", scale=1.0)
mat("SteelShelf", preset="steel", kind="metal", color="#8d98a6", roughness=0.42, metallic=0.85)
mat("TerminalScreen", color="#36d6b0", kind="emissive", strength=3.0)
mat("LightRed", color="#ff3828", kind="emissive", strength=6.0)
mat("MarkerGreen", color="#29d17a", kind="emissive", strength=2.4)


objects = []

def save_group(name, description):
    g = call("entity.group", {"entities": [x[0] for x in PARTS], "name": name})
    gid = g["id"] if isinstance(g, dict) and "id" in g else (g.get("entity", {}).get("id") if isinstance(g, dict) else None)
    if gid is None:
        # la réponse peut être l'entité parente directement
        gid = g.get("entity") if isinstance(g.get("entity"), int) else None
    if gid is None:
        sc = call("scene.get")
        gid = next(e["id"] for e in sc["entities"] if e["name"] == name)
    path = f"{ASSETS}/projects/sandbox/objects/objects/{name}.object"
    res = call("document.save_object", {"entity": gid, "path": path, "description": description, "overwrite": True})
    objects.append((name, res))
    return gid

# Positions des objets exposés dans la scène de bibliothèque (une rangée) et leur cellule de travail.
CELLS = [(0, 0), (2.6, 0), (5.2, 0), (7.8, 0), (10.4, 0), (0, 4), (2.6, 4), (5.2, 4), (7.8, 4), (10.4, 4)]
def cell(i):
    return CELLS[i][0], CELLS[i][1]
PARTS = []
def part(i, shape, size, local_pos, name, material=None, yaw=0, segments=None):
    ox, oz = cell(i)
    r = add(shape, size, (ox + local_pos[0], local_pos[1], oz + local_pos[2]), name, material, yaw, segments)
    PARTS.append((r["id"], name))

# ── Obj_Vase ────────────────────────────────────────────────────────────────
i = 0; PARTS = []
part(i, "cylinder", [0.36, 0.07, 0.36], [0, 0, 0], "Vase_Base", "LootCeramic", segments=24)
part(i, "sphere", [0.46, 0.54, 0.46], [0, 0.05, 0], "Vase_Belly", "LootCeramic", segments=24)
part(i, "cylinder", [0.20, 0.24, 0.20], [0, 0.55, 0], "Vase_Neck", "LootCeramic", segments=20)
part(i, "cylinder", [0.30, 0.06, 0.30], [0, 0.78, 0], "Vase_Lip", "LootGold", segments=24)
save_group("Obj_Vase", "Vase en céramique fragile — trésor de MUTE")

# ── Obj_Statue ──────────────────────────────────────────────────────────────
i = 1; PARTS = []
part(i, "box", [0.62, 0.22, 0.62], [0, 0, 0], "Statue_Plinth", "SteelShelf")
part(i, "capsule", [0.36, 0.86, 0.36], [0, 0.22, 0], "Statue_Body", "LootBronze", segments=20)
part(i, "sphere", [0.30, 0.32, 0.30], [0, 1.04, 0], "Statue_Head", "LootGold", segments=18)
part(i, "box", [0.78, 0.10, 0.16], [0, 0.82, 0], "Statue_Arms", "LootBronze")
part(i, "cylinder", [0.42, 0.05, 0.42], [0, 1.36, 0], "Statue_Halo", "LootGold", segments=20)
save_group("Obj_Statue", "Statuette dorée — trésor lourd et fragile")

# ── Obj_Clock ───────────────────────────────────────────────────────────────
i = 2; PARTS = []
part(i, "box", [0.54, 0.62, 0.34], [0, 0.08, 0], "Clock_Case", "LootWood")
part(i, "cylinder", [0.42, 0.05, 0.42], [0, 0.28, 0.18], "Clock_Face", "LootGold", yaw=90, segments=28)
part(i, "box", [0.08, 0.09, 0.08], [-0.2, 0, 0.12], "Clock_FootL", "LootWood")
part(i, "box", [0.08, 0.09, 0.08], [0.2, 0, 0.12], "Clock_FootR", "LootWood")
part(i, "box", [0.40, 0.08, 0.30], [0, 0.72, 0], "Clock_Top", "LootWood")
save_group("Obj_Clock", "Horloge de collection — mécanisme délicat")

# ── Obj_Radio ───────────────────────────────────────────────────────────────
i = 3; PARTS = []
part(i, "box", [0.72, 0.40, 0.30], [0, 0.05, 0], "Radio_Body", "LootWood")
part(i, "cylinder", [0.26, 0.05, 0.26], [-0.16, 0.15, 0.17], "Radio_Speaker", "LootElectronics", yaw=90, segments=24)
part(i, "box", [0.24, 0.10, 0.04], [0.20, 0.29, 0.17], "Radio_Dial", "TerminalScreen")
part(i, "box", [0.12, 0.06, 0.04], [0.20, 0.14, 0.17], "Radio_Knob", "LootGold")
part(i, "cylinder", [0.04, 0.52, 0.04], [0.32, 0.45, 0], "Radio_Antenna", "SteelShelf", segments=8)
save_group("Obj_Radio", "Poste radio ancien — électronique fragile")

# ── Obj_Safe ────────────────────────────────────────────────────────────────
i = 4; PARTS = []
part(i, "box", [0.86, 1.0, 0.78], [0, 0, 0], "Safe_Body", "MachineBody")
part(i, "box", [0.78, 0.90, 0.05], [0, 0.05, 0.40], "Safe_Door", "SteelShelf")
part(i, "cylinder", [0.26, 0.08, 0.26], [0.08, 0.40, 0.45], "Safe_Dial", "LootGold", yaw=90, segments=24)
part(i, "box", [0.08, 0.28, 0.06], [-0.22, 0.38, 0.46], "Safe_Handle", "LootGold")
part(i, "box", [0.08, 0.12, 0.08], [-0.3, 0, 0.3], "Safe_FootL", "MachineBody")
part(i, "box", [0.08, 0.12, 0.08], [0.3, 0, 0.3], "Safe_FootR", "MachineBody")
save_group("Obj_Safe", "Coffre-fort lourd — valeur élevée, très résistant")

# ── Obj_Monitor ─────────────────────────────────────────────────────────────
i = 5; PARTS = []
part(i, "box", [0.86, 0.52, 0.12], [0, 0.16, 0], "Monitor_Body", "LootElectronics")
part(i, "box", [0.74, 0.40, 0.03], [0, 0.22, 0.075], "Monitor_Screen", "TerminalScreen")
part(i, "box", [0.30, 0.08, 0.24], [0, 0.08, -0.05], "Monitor_Stand", "MachineBody")
part(i, "box", [0.50, 0.06, 0.34], [0, 0, -0.05], "Monitor_Foot", "MachineBody")
save_group("Obj_Monitor", "Écran de surveillance — appareil électronique fragile")

# ── Obj_Crystal ─────────────────────────────────────────────────────────────
i = 6; PARTS = []
part(i, "cylinder", [0.42, 0.16, 0.42], [0, 0, 0], "Crystal_Pedestal", "SteelShelf", segments=20)
part(i, "cone", [0.26, 0.55, 0.26], [0, 0.16, 0], "Crystal_Lower", "LootCrystal", segments=6)
part(i, "cone", [0.26, 0.55, 0.26], [0, 0.71, 0], "Crystal_Upper", "LootCrystal", segments=6)
save_group("Obj_Crystal", "Cristal de données — très fragile, forte valeur")

# ── Obj_Painting ────────────────────────────────────────────────────────────
i = 7; PARTS = []
part(i, "box", [0.92, 0.72, 0.06], [0, 0.12, 0], "Painting_Canvas", "LootCanvas")
part(i, "box", [1.02, 0.08, 0.10], [0, 0.84, 0], "Painting_FrameTop", "LootGold")
part(i, "box", [1.02, 0.08, 0.10], [0, 0.04, 0], "Painting_FrameBottom", "LootGold")
part(i, "box", [0.08, 0.72, 0.10], [-0.47, 0.12, 0], "Painting_FrameLeft", "LootGold")
part(i, "box", [0.08, 0.72, 0.10], [0.47, 0.12, 0], "Painting_FrameRight", "LootGold")
save_group("Obj_Painting", "Tableau encadré — toile fragile")

# ── Obj_ServerDrive ─────────────────────────────────────────────────────────
i = 8; PARTS = []
part(i, "box", [0.42, 0.80, 0.66], [0, 0, 0], "Drive_Case", "LootElectronics")
part(i, "box", [0.36, 0.10, 0.04], [0, 0.66, 0.34], "Drive_LedA", "MarkerGreen")
part(i, "box", [0.36, 0.08, 0.04], [0, 0.50, 0.34], "Drive_LedB", "TerminalScreen")
part(i, "box", [0.20, 0.04, 0.08], [0, 0.76, 0.24], "Drive_Handle", "SteelShelf")
save_group("Obj_ServerDrive", "Baie de disques — électronique fragile")

# ── Obj_AlarmMachine ────────────────────────────────────────────────────────
i = 9; PARTS = []
part(i, "box", [0.84, 0.62, 0.60], [0, 0, 0], "Alarm_Body", "MachineBody")
part(i, "cylinder", [0.34, 0.22, 0.34], [0, 0.72, 0], "Alarm_Siren", "LightRed", segments=20)
part(i, "box", [0.52, 0.18, 0.04], [0, 0.35, 0.31], "Alarm_Panel", "LightRed")
part(i, "box", [0.90, 0.06, 0.66], [0, 0.0, 0], "Alarm_Plinth", "SteelShelf")
save_group("Obj_AlarmMachine", "Machine d'alarme industrielle — source de bruit fixe")

# Sol de présentation
add("box", [14.0, 0.2, 9.0], [5.2, -0.2, 2.0], "LibraryFloor", "ConcreteFloor")
call("environment.set", {"preset": "night", "sun_hour": 21.0, "sun_intensity": 0.35, "ambient": 0.25, "fog_density": 0.012, "exposure": 1.1})
call("camera.set", {"view": "iso"})
call("view.add", {"name": "Bibliothèque"})
scene_path = f"{ASSETS}/projects/sandbox/objects/scenes/main.scene"
call("document.save", {"path": scene_path, "overwrite": True})
os.makedirs(f"{ASSETS}/models", exist_ok=True)
try:
    os.makedirs(f"{ASSETS}/exports/obj", exist_ok=True)
    call("document.export", {"path": f"{ASSETS}/exports/obj/hero_objects.obj", "overwrite": True})
except Exception as e:
    print("export gltf:", e)
try:
    call("render.image", {"path": f"{ASSETS}/world/objects_preview.png", "overwrite": True, "engine": "raster", "width": 1280, "height": 720}, timeout=120)
except Exception as e:
    print("render:", e)

print(json.dumps(objects, indent=1)[:1200])
print("OK objects")
