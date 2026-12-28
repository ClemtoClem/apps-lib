#!/usr/bin/env python3
"""Un état = un bloc : réécrit blocks/blocks.json pour le moteur (qui n'a pas d'« états »).

L'état par défaut garde le nom du bloc ; les autres s'appellent « bloc_état ».
À relancer après gen_content.py. Les scripts changent d'état avec el_block_state().
"""
import json, re, sys
from pathlib import Path

path = Path(__file__).parent.parent / "blocks" / "blocks.json"
raw = path.read_text()
head = [l for l in raw.split("\n") if l.startswith("//")]
blocks = json.loads(re.sub(r",(\s*[\]}])", r"\1", re.sub(r"^\s*//.*$", "", raw, flags=re.M)))


def merge(a, b):
    out = dict(a)
    for k, v in b.items():
        out[k] = merge(out[k], v) if isinstance(v, dict) and isinstance(out.get(k), dict) and k != "textures" else v
    return out


def light_level(light):
    if not light or light.get("enabled") is False:
        return 0
    return max(3, min(14, round(4 + light.get("intensity", 1) * 1.5)))


def finish(b):
    light = light_level(b.pop("light", None))
    if light:
        b.setdefault("graphics", {})["light"] = light
    physics = b.get("physics", {})
    if "solid" in physics:
        b["gameplay"] = dict(b.get("gameplay", {}), solid=physics["solid"])
        physics = {k: v for k, v in physics.items() if k != "solid"}
        b.pop("physics")
        if physics:
            b["physics"] = physics
    if b.get("gameplay", {}).get("drops") == "":
        b["gameplay"].pop("drops")
        if "no_drop" not in b.setdefault("tags", []):
            b["tags"].append("no_drop")
    return b


out = []
for b in blocks:
    states = b.pop("states", None)
    default = b.pop("defaultState", None)
    if not states:
        out.append(finish(b))
        continue
    for name, st in states.items():
        v = json.loads(json.dumps(merge(b, st)))
        if name != default:
            v["id"] = f"{b['id']}_{name}"
            v["item"] = False
        out.append(finish(v))
path.write_text("\n".join(head) + ("\n" if head else "") + "[\n" + ",\n".join("\t" + json.dumps(x, ensure_ascii=False) for x in out) + "\n]\n")
print(len(out), "blocs")
