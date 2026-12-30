#!/usr/bin/env python3
"""Construit le décor et les entités de MUTE dans Sandbox via pilot : le projet
assets/projects/sandbox/facility est enregistré avant l'export OBJ dans assets/exports/obj
et le JSON de niveau assets/world/facility.json lu par le jeu."""
import json, os, subprocess, sys

ROOT = "/home/clement/Documents/Projects_C_Cpp/apps-lib"
PILOT = f"{ROOT}/build/host/release/bin/pilot"
ASSETS = f"{ROOT}/games/mute/assets"

def call(method, params=None, timeout=120, app="sandbox"):
    cmd = [PILOT, f"--timeout={timeout}", "call", app, method]
    if params is not None:
        cmd.append(json.dumps(params, ensure_ascii=False))
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"{app}.{method} failed: {r.stderr.strip()} {r.stdout[:400]}")
    return json.loads(r.stdout) if r.stdout.strip() else {}

MANIFEST = {}
COLORS = {}
def mat(*args, **kw):
    call("material.set", {"name": args[0], **kw})
    COLORS[args[0]] = kw.get("color", "#9aa0aa")

# Repart d'une scène vide (le projet existe déjà) sans toucher aux matières.
try:
    _sc0 = call("scene.get")
    _ids = [e["id"] for e in _sc0["entities"]]
    if _ids:
        call("entity.remove", {"entities": _ids})
except Exception as _e:
    print("clear:", _e)


def add(shape, size, pos, name, material=None, yaw=0, segments=None, steps=None):
    p = {"shape": shape, "size": [float(size[0]), float(size[1]), float(size[2])],
         "position": [float(pos[0]), float(pos[1]), float(pos[2])], "name": name}
    if material: p["material"] = material
    if yaw: p["yaw"] = float(yaw)
    if segments: p["segments"] = int(segments)
    if steps: p["steps"] = int(steps)
    r = call("entity.add_shape", p)
    MANIFEST[name] = (material or "ConcreteFloor", COLORS.get(material or "ConcreteFloor", "#888888"))
    return r

def wall_x(name, x0, x1, z, h=3.2, t=0.25, material="WallPanel", y=0.0):
    return add("box", [abs(x1 - x0), h, t], [(x0 + x1) / 2, y, z], name, material)

def wall_z(name, x, z0, z1, h=3.2, t=0.25, material="WallPanel", y=0.0):
    return add("box", [t, h, abs(z1 - z0)], [x, y, (z0 + z1) / 2], name, material)

def slab(name, x0, x1, z0, z1, y, h, material="ConcreteFloor", t=0.0):
    # dalle horizontale : dessus à y + h
    return add("box", [abs(x1 - x0), h, abs(z1 - z0)], [(x0 + x1) / 2, y, (z0 + z1) / 2], name, material)

# ── Matières ────────────────────────────────────────────────────────────────
mat("ConcreteFloor", preset="concrete", color="#545b64", kind="pbr", roughness=0.88, metallic=0.0,
    pattern="concrete", accent="#3c424a", scale=3.0, bump=0.012)
mat("WallPanel", preset="plaster", color="#7b838d", kind="pbr", roughness=0.72, metallic=0.05,
    pattern="panel" if False else "stripes", accent="#6a727c", scale=2.5, bump=0.006)
mat("WallDark", preset="concrete", color="#4d5560", kind="pbr", roughness=0.82, metallic=0.08,
    pattern="stripes", accent="#3e454f", scale=2.5, bump=0.006)
mat("HazardYellow", color="#e0a91b", kind="plastic", roughness=0.45, pattern="stripes", accent="#171a1f", scale=1.0)
mat("RustMetal", color="#8d5c46", kind="metal", roughness=0.62, pattern="brushed", accent="#6b4536", scale=1.0)
mat("SteelShelf", preset="steel", kind="metal", color="#8d98a6", roughness=0.42, metallic=0.85)
mat("WoodCrate", preset="wood" if False else "oak", color="#9c7447", kind="plastic", roughness=0.72, pattern="wood", accent="#6f4f2d", scale=1.2)
mat("GlassPanel", color="#a9d8ef", kind="glass", opacity=0.32, roughness=0.08)
mat("LightWarm", color="#d8e6ff", kind="emissive", strength=7.0)
mat("LightRed", color="#ff3828", kind="emissive", strength=6.0)
mat("MarkerGreen", color="#29d17a", kind="emissive", strength=2.4)
mat("MarkerRed", color="#e03434", kind="emissive", strength=2.2)
mat("MarkerCyan", color="#35c3e6", kind="emissive", strength=2.0)
mat("LootCeramic", color="#e9e1d0", kind="pbr", roughness=0.22, metallic=0.0)
mat("LootGold", color="#d4a72c", kind="metal", roughness=0.28, pattern="brushed", accent="#a77d1d", scale=0.6)
mat("LootBronze", color="#8f6a3a", kind="metal", roughness=0.45, metallic=0.8)
mat("LootWood", color="#7a4f2e", kind="plastic", roughness=0.5, pattern="wood", accent="#57361d", scale=0.8)
mat("LootElectronics", color="#28323f", kind="pbr", roughness=0.38, metallic=0.25)
mat("LootCrystal", color="#6fdcff", kind="glass", opacity=0.62, roughness=0.04)
mat("LootCanvas", color="#b05d42", kind="plastic", roughness=0.65, pattern="fabric", accent="#5c2d22", scale=0.6)
mat("MachineBody", color="#36404b", kind="pbr", roughness=0.55, metallic=0.55, pattern="brushed", accent="#2a323c", scale=1.0)
mat("TerminalScreen", color="#36d6b0", kind="emissive", strength=3.0)

# ── Dalles (sol) ────────────────────────────────────────────────────────────
slab("Floor_Bay", -6, 6, 4, 10, -0.2, 0.2)
slab("Floor_Corridor", -1.5, 1.5, -5, 4, -0.2, 0.2)
slab("Floor_Storage", -11, -1.5, -5, 4, -0.2, 0.2)
slab("Floor_Workshop", 1.5, 11, -5, 4, -0.2, 0.2)
slab("Floor_Archive", -6, 6, -11, -5, -0.2, 0.2)

# ── Murs ────────────────────────────────────────────────────────────────────
H = 3.2
# Baie d'extraction
wall_x("Wall_BayNorth_L", -6, -1.5, 4, H, material="WallPanel")
wall_x("Wall_BayNorth_R", 1.5, 6, 4, H, material="WallPanel")
wall_z("Wall_BayWest", -6, 4, 10, H, material="WallDark")
wall_z("Wall_BayEast", 6, 4, 10, H, material="WallDark")
wall_x("Wall_BaySouth", -6, 6, 10, H, material="WallPanel")
# Couloir (cloisons avec portes vers stockage et atelier)
wall_z("Wall_CorridorWest_N", -1.5, -5, -1, H, material="WallPanel")
wall_z("Wall_CorridorWest_S", -1.5, 2, 4, H, material="WallPanel")
wall_z("Wall_CorridorEast_N", 1.5, -5, -1, H, material="WallPanel")
wall_z("Wall_CorridorEast_S", 1.5, 2, 4, H, material="WallPanel")
# Stockage Ouest
wall_z("Wall_StorageWest", -11, -5, 4, H, material="WallDark")
wall_x("Wall_StorageNorth", -11, -1.5, -5, H, material="WallDark")
wall_x("Wall_StorageSouth", -11, -6, 4, H, material="WallPanel")
# Atelier Est
wall_z("Wall_WorkshopEast", 11, -5, 4, H, material="WallDark")
wall_x("Wall_WorkshopNorth", 1.5, 11, -5, H, material="WallDark")
wall_x("Wall_WorkshopSouth", 6, 11, 4, H, material="WallPanel")
# Archives Nord
wall_z("Wall_ArchiveWest", -6, -11, -5, H, material="WallDark")
wall_z("Wall_ArchiveEast", 6, -11, -5, H, material="WallDark")
wall_x("Wall_ArchiveNorth", -6, 6, -11, H, material="WallDark")
wall_x("Wall_ArchiveSouth_L", -6, -1.5, -5, H, material="WallPanel")
wall_x("Wall_ArchiveSouth_R", 1.5, 6, -5, H, material="WallPanel")

# ── Portes / cadres métalliques (décor) ─────────────────────────────────────
for name, x, z, horiz in [("DoorFrame_BayCorridor", 0, 4, True), ("DoorFrame_Storage", -1.5, 0.5, False),
                           ("DoorFrame_Workshop", 1.5, 0.5, False), ("DoorFrame_Archive", 0, -5, True)]:
    if horiz:
        add("box", [0.18, 2.6, 0.32], [x - 1.65, 0, z], name + "_L", "HazardYellow")
        add("box", [0.18, 2.6, 0.32], [x + 1.65, 0, z], name + "_R", "HazardYellow")
        add("box", [3.5, 0.2, 0.34], [x, 2.6, z], name + "_Top", "HazardYellow")
    else:
        add("box", [0.32, 2.6, 0.18], [x, 0, z - 1.65], name + "_L", "HazardYellow")
        add("box", [0.32, 2.6, 0.18], [x, 0, z + 1.65], name + "_R", "HazardYellow")
        add("box", [0.34, 0.2, 3.5], [x, 2.6, z], name + "_Top", "HazardYellow")

# ── Baie d'extraction : zone, chariot, spawn ────────────────────────────────
add("box", [4.2, 0.04, 3.0], [0, 0.0, 6.4], "ExtractionZone", "MarkerGreen")
add("box", [1.5, 0.35, 0.9], [0, 0.45, 6.4], "ExtractionCart_Bed", "RustMetal")
add("box", [1.7, 0.12, 1.05], [0, 0.80, 6.4], "ExtractionCart_Rim", "HazardYellow")
add("cylinder", [0.55, 0.45, 0.55], [0.0, 0.32, 6.4], "ExtractionCart_Beacon", "MarkerGreen", segments=16)
for i, (dx, dz) in enumerate([(-0.68, -0.42), (0.68, -0.42), (-0.68, 0.42), (0.68, 0.42)]):
    add("cylinder", [0.42, 0.14, 0.42], [dx, 0.14, 6.4 + dz], f"ExtractionCart_Wheel{i}", "MachineBody", yaw=90, segments=16)
add("cylinder", [0.8, 0.05, 0.8], [2.8, 0.0, 8.6], "PlayerSpawn_A", "MarkerCyan", segments=24)
add("cylinder", [0.8, 0.05, 0.8], [3.9, 0.0, 8.6], "PlayerSpawn_B", "MarkerCyan", segments=24)
add("cylinder", [0.8, 0.05, 0.8], [-3.0, 0.0, 8.6], "PlayerSpawn_C", "MarkerCyan", segments=24)
add("cylinder", [0.8, 0.05, 0.8], [-4.1, 0.0, 8.6], "PlayerSpawn_D", "MarkerCyan", segments=24)
add("box", [0.7, 1.5, 0.45], [-5.2, 0, 9.2], "Terminal_Bay", "MachineBody")
add("box", [0.55, 0.42, 0.05], [-5.2, 0.95, 8.96], "Terminal_Bay_Screen", "TerminalScreen")
# caisses et piliers dans la baie
add("box", [1.2, 1.2, 1.2], [-4.8, 0, 5.2], "Crate_Bay_1", "WoodCrate")
add("box", [1.0, 1.0, 1.0], [-3.5, 0, 5.3], "Crate_Bay_2", "WoodCrate")
add("box", [0.6, 0.6, 0.6], [-4.4, 1.2, 5.25], "Crate_Bay_3", "WoodCrate")
add("cylinder", [0.32, 3.2, 0.32], [-5.2, 0, 4.8], "Pillar_Bay_1", "SteelShelf", segments=16)
add("cylinder", [0.32, 3.2, 0.32], [5.2, 0, 4.8], "Pillar_Bay_2", "SteelShelf", segments=16)

# ── Couloir : tuyaux, caisses, machine ──────────────────────────────────────
add("cylinder", [0.22, 8.8, 0.22], [1.15, 2.65, -0.5], "Pipe_Corridor_Top", "RustMetal", yaw=0, segments=12)
# tuyau le long de Z : un cylindre droit est vertical ; on le couche via plusieurs sections ou boîte
add("box", [0.22, 0.22, 8.8], [1.1, 2.7, -0.5], "Pipe_Corridor_Main", "RustMetal")
add("box", [0.18, 0.18, 4.0], [-1.1, 2.75, 0.5], "Pipe_Corridor_Side", "SteelShelf")
add("box", [0.9, 1.4, 0.7], [0.9, 0, 3.0], "Machine_VentCorridor", "MachineBody")
add("box", [0.55, 0.35, 0.05], [0.9, 1.65, 3.37], "Machine_VentGrammar", "LightRed") if False else None
add("box", [0.5, 0.25, 0.05], [0.9, 1.6, 3.36], "Machine_VentStatus", "LightRed")
add("box", [0.9, 0.9, 0.9], [-0.85, 0, -3.8], "Crate_Corridor_1", "WoodCrate")

# ── Stockage Ouest : étagères, caisses, trésors ─────────────────────────────
# Étagères le long du mur ouest
for r, z in enumerate([-3.8, -1.6, 0.6, 2.8]):
    add("box", [0.65, 2.3, 0.12], [-10.45, 0, z - 0.9], f"Shelf_{r}_PostA", "SteelShelf")
    add("box", [0.65, 2.3, 0.12], [-10.45, 0, z + 0.9], f"Shelf_{r}_PostB", "SteelShelf")
    for level, y in enumerate([0.45, 1.1, 1.75]):
        add("box", [1.5, 0.08, 1.95], [-10.1, y, z], f"Shelf_{r}_Board{level}", "SteelShelf")
# Caisses empilées
for i, (x, z, s, y) in enumerate([(-8.0, -4.2, 1.1, 0), (-6.7, -4.3, 0.9, 0), (-7.5, -3.8, 0.7, 1.1),
                                 (-8.4, 2.9, 1.2, 0), (-7.1, 3.1, 0.85, 0), (-3.0, -4.2, 1.0, 0),
                                 (-4.3, 2.8, 1.1, 0), (-9.2, 0.5, 0.8, 0)]):
    add("box", [s, s, s], [x, y, z], f"Crate_Storage_{i}", "WoodCrate")
# Poutres / colonnes
add("cylinder", [0.34, 3.2, 0.34], [-6.2, 0, 2.0], "Pillar_Storage_1", "SteelShelf", segments=16)
add("cylinder", [0.34, 3.2, 0.34], [-6.2, 0, -3.0], "Pillar_Storage_2", "SteelShelf", segments=16)
# Trésors stockage
add("cylinder", [0.46, 0.78, 0.46], [-9.95, 1.14, -1.6], "Loot_Vase_A", "LootCeramic", segments=20)
add("sphere", [0.46, 0.38, 0.46], [-9.95, 1.14, -1.6], "Loot_Vase_A_Body", "LootCeramic", segments=16) if False else None
add("cylinder", [0.4, 0.55, 0.4], [-9.95, 1.83, 0.6], "Loot_Vase_B", "LootCeramic", segments=18)
add("box", [0.42, 1.15, 0.42], [-9.95, 0.49, 2.8], "Loot_Statue_Base", "LootBronze")
add("capsule", [0.34, 1.05, 0.34], [-9.95, 0.55, 2.8], "Loot_Statue_Figure", "LootGold", segments=16)
add("cylinder", [0.34, 0.14, 0.34], [-9.95, 1.6, 2.8], "Loot_Statue_Halo", "LootGold", segments=16)
add("box", [0.5, 0.5, 0.38], [-7.95, 0.08, -4.2], "Loot_Clock", "LootWood")
add("cylinder", [0.3, 0.05, 0.3], [-7.95, 0.35, -4.39], "Loot_Clock_Face", "LootGold", yaw=90, segments=20)
add("box", [0.95, 0.95, 0.95], [-8.4, 1.2, 2.9], "Loot_SmallSafe", "LootElectronics")

# ── Atelier Est : établis, machines, trésors ────────────────────────────────
add("box", [4.2, 0.85, 1.0], [6.0, 0, -4.2], "Bench_Workshop_Main", "WoodCrate")
add("box", [0.08, 1.0, 1.08], [4.0, 0, -4.2], "Bench_Legs_L", "SteelShelf")
add("box", [0.08, 1.0, 1.08], [8.0, 0, -4.2], "Bench_Legs_R", "SteelShelf")
add("box", [1.8, 0.85, 0.9], [9.6, 0, 1.6], "Bench_Workshop_Side", "WoodCrate")
add("box", [0.9, 2.0, 0.55], [10.1, 0, -3.6], "Locker_Workshop", "MachineBody")
add("box", [1.1, 1.3, 0.7], [8.7, 0, -0.4], "Machine_Lathe", "RustMetal")
add("box", [0.45, 0.45, 0.25], [8.7, 1.3, -0.4], "Machine_Lathe_Head", "SteelShelf")
add("box", [0.7, 1.1, 0.55], [3.1, 0, 2.6], "Machine_Welder", "MachineBody")
add("box", [0.5, 0.3, 0.05], [3.1, 1.05, 2.9], "Machine_Welder_Screen", "TerminalScreen")
add("cylinder", [0.34, 3.2, 0.34], [4.0, 0, 1.0], "Pillar_Workshop_1", "SteelShelf", segments=16)
add("cylinder", [0.34, 3.2, 0.34], [4.0, 0, -2.8], "Pillar_Workshop_2", "SteelShelf", segments=16)
for i, (x, z, s, y) in enumerate([(2.6, -3.8, 1.0, 0), (9.8, 3.0, 1.1, 0), (2.5, -1.8, 0.85, 0)]):
    add("box", [s, s, s], [x, y, z], f"Crate_Workshop_{i}", "WoodCrate")
# Trésors atelier
add("box", [0.75, 0.42, 0.32], [5.2, 0.87, -4.2], "Loot_Radio", "LootWood")
add("cylinder", [0.26, 0.05, 0.26], [5.04, 0.95, -4.03], "Loot_Radio_Speaker", "LootElectronics", yaw=90, segments=16)
add("cylinder", [0.06, 0.55, 0.06], [5.52, 1.29, -4.2], "Loot_Radio_Antenna", "SteelShelf", segments=8)
add("box", [0.95, 0.58, 0.12], [7.0, 0.87, -4.2], "Loot_Monitor", "LootElectronics")
add("box", [0.82, 0.45, 0.03], [7.0, 0.93, -4.13], "Loot_Monitor_Screen", "TerminalScreen")
add("box", [0.9, 1.05, 0.8], [10.0, 0.02, -4.5], "Loot_ServerDrive", "LootElectronics")
add("box", [0.72, 0.16, 0.06], [10.0, 0.72, -4.09], "Loot_ServerDrive_Led", "MarkerGreen")
add("box", [1.1, 1.25, 0.9], [9.55, 0.87, 1.55], "Loot_Safe", "MachineBody")
add("cylinder", [0.3, 0.08, 0.3], [9.55, 1.48, 2.03], "Loot_Safe_Dial", "LootGold", yaw=90, segments=18)

# ── Archives Nord : serveurs, autel, alarme, trésors ────────────────────────
for i, x in enumerate([-4.4, -3.2, -2.0, 2.0, 3.2, 4.4]):
    add("box", [0.95, 2.1, 0.8], [x, 0, -10.2], f"ServerRack_Archive_{i}", "MachineBody")
    add("box", [0.65, 0.12, 0.05], [x, 1.55, -9.78], f"ServerRack_Archive_{i}_LedA", "TerminalScreen")
    add("box", [0.65, 0.08, 0.05], [x, 1.25, -9.78], f"ServerRack_Archive_{i}_LedB", "MarkerGreen")
add("box", [1.6, 0.75, 1.1], [0, 0, -8.4], "Altar_Archive", "SteelShelf")
add("box", [0.9, 0.65, 0.6], [0, 0.75, -8.4], "Machine_Alarm", "MachineBody")
add("cylinder", [0.34, 0.22, 0.34], [0, 1.4, -8.4], "Machine_Alarm_Siren", "LightRed", segments=20)
add("box", [0.5, 0.35, 0.05], [0, 1.05, -8.08], "Machine_Alarm_Panel", "LightRed")
add("cylinder", [0.34, 3.2, 0.34], [-4.8, 0, -5.8], "Pillar_Archive_1", "SteelShelf", segments=16)
add("cylinder", [0.34, 3.2, 0.34], [4.8, 0, -5.8], "Pillar_Archive_2", "SteelShelf", segments=16)
add("box", [1.0, 1.0, 1.0], [-5.0, 0, -6.3], "Crate_Archive_1", "WoodCrate")
add("box", [0.9, 0.9, 0.9], [5.0, 0, -6.2], "Crate_Archive_2", "WoodCrate")
# Trésors archives
add("cylinder", [0.34, 0.95, 0.34], [0, 0.75, -8.4], "Loot_Crystal", "LootCrystal", segments=6)
add("box", [0.08, 1.25, 0.95], [5.4, 0.02, -5.18], "Loot_Painting", "LootCanvas", yaw=0)
add("box", [0.12, 1.37, 1.07], [5.44, 0.0, -5.18], "Loot_Painting_Frame", "LootGold", yaw=0)
add("box", [0.55, 0.42, 0.34], [-5.2, 0.08, -6.2], "Loot_ArchiveTape", "LootElectronics")

# ── Marqueurs d'ennemis, lumières ───────────────────────────────────────────
for name, x, z in [("EnemySpawn_A", -3.2, -8.2), ("EnemySpawn_B", 8.2, -2.2), ("EnemySpawn_C", -8.2, 1.4),
                   ("EnemySpawn_D", 0.0, -1.5)]:
    add("cylinder", [0.9, 0.05, 0.9], [x, 0, z], name, "MarkerRed" if name.endswith(("A", "B")) else "HazardYellow", segments=20)

lights = [("Light_Bay", 0, 2.95, 7.0), ("Light_Bay_Cart", 0, 2.95, 5.8),
          ("Light_Corridor_1", 0, 2.95, 2.2), ("Light_Corridor_2", 0, 2.95, -2.2),
          ("Light_Storage_1", -6.2, 2.95, 1.5), ("Light_Storage_2", -6.2, 2.95, -2.5),
          ("Light_Workshop_1", 6.2, 2.95, 1.0), ("Light_Workshop_2", 6.2, 2.95, -2.5),
          ("Light_Archive_1", -3.0, 2.95, -8.0), ("Light_Archive_2", 3.0, 2.95, -8.0)]
for name, x, y, z in lights:
    add("box", [1.4, 0.08, 0.35], [x, y, z], name, "LightWarm")
    call("entity.set_behavior", {"entity": None}) if False else None
# comportement lampe : retrouver les ids
scene = call("scene.get")
by_name = {e["name"]: e["id"] for e in scene["entities"]}
for name, x, y, z in lights:
    eid = by_name[name]
    call("entity.set_behavior", {"entity": eid, "light": True, "light_kind": "point", "light_color": "#d8e6ff",
                                 "light_intensity": 10.0, "light_range": 10.0})
# Alarmes : petite lumière rouge sur la sirène
for nm in ["Machine_VentStatus", "Machine_Alarm_Siren"]:
    if nm in by_name:
        call("entity.set_behavior", {"entity": by_name[nm], "light": True, "light_kind": "point",
                                     "light_color": "#ff3828", "light_intensity": 4.0, "light_range": 4.5})

# ── Ambiance, caméra, vue de départ ─────────────────────────────────────────
call("environment.set", {"preset": "night", "sun_hour": 22.0, "sun_intensity": 0.35, "ambient": 0.22, "fog_density": 0.018, "exposure": 1.15})
call("camera.set", {"eye": [2.8, 1.65, 8.6], "target": [0.0, 1.2, 2.0], "fov": 72})
call("view.add", {"name": "Départ"})
call("camera.set", {"view": "iso"})

# ── Sauvegarde, export, rendu, JSON de niveau ───────────────────────────────
scene_path = f"{ASSETS}/projects/sandbox/facility/scenes/main.scene"
call("document.save", {"path": scene_path, "overwrite": True})
os.makedirs(f"{ASSETS}/world", exist_ok=True)
os.makedirs(f"{ASSETS}/exports/obj", exist_ok=True)
call("document.export", {"path": f"{ASSETS}/exports/obj/facility.obj", "overwrite": True})
try:
    call("render.image", {"path": f"{ASSETS}/world/facility_preview.png", "overwrite": True,
                          "engine": "raster", "width": 1280, "height": 720}, timeout=120)
except Exception as e:
    print("render preview:", e)

scene = call("scene.get")
colors = {m["name"]: m.get("color", "#888888") for m in scene["materials"]}
level = {"w": 0, "name": "SITE-07 — Entrepôt de récupération", "entities": []}
for e in scene["entities"]:
    level["entities"].append({
        "id": e["id"], "name": e["name"], "position": e["position"], "size": e["size"], "yaw": e.get("yaw", 0),
        "material": MANIFEST.get(e["name"], (None, "#888888"))[0],
        "color": MANIFEST.get(e["name"], (None, "#888888"))[1],
        "bounds": e.get("bounds"),
    })
with open(f"{ASSETS}/world/facility.json", "w") as f:
    json.dump(level, f, indent=1)
print("Facility entities:", len(scene["entities"]))
print("OK facility")
