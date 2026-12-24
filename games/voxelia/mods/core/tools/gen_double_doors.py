#!/usr/bin/env python3
"""Portes miroir (blocks/double_doors.json) d'après les portes de blocks/furniture.json.

Une porte miroir a ses charnières de l'autre côté. Elle est posée tournée d'un demi-tour : sa
forme est donc celle de l'autre état de la porte d'origine. scripts/doors.script la met en place
quand deux portes sont côte à côte.
"""
import json
import pathlib
import re

BLOCKS = pathlib.Path(__file__).resolve().parent.parent / "blocks"


def load(path):
    return json.loads(re.sub(r"^\s*//.*$", "", path.read_text(encoding="utf-8"), flags=re.M))


def main():
    defs = {d["id"]: d for d in load(BLOCKS / "furniture.json")}
    out = []
    for door in list(defs.values()):
        base = door["id"]
        if "door" not in door.get("tags", []) or door.get("item") is False or "swing" not in door.get("interact", {}):
            continue
        # État miroir → (id d'origine, état qui a la bonne forme).
        opened = door["interact"]["toggle"]
        top, top_open = door["parts"][0]["block"], defs[opened]["parts"][0]["block"]
        side = 1 if door["interact"]["turn"] == 1 else -1
        names = {base: f"{base}_mirror", opened: f"{base}_mirror_open", top: f"{base}_mirror_top", top_open: f"{base}_mirror_top_open"}
        for source, shape in ((base, opened), (opened, base), (top, top_open), (top_open, top)):
            d = json.loads(json.dumps(defs[source]))
            d["id"] = names[source]
            d["nodebox"] = defs[shape]["nodebox"]
            d["item"] = False
            d.pop("icon", None)
            gameplay = d.setdefault("gameplay", {})
            if "partOf" not in d:
                gameplay["drops"] = base
                d["parts"][0]["block"] = names[d["parts"][0]["block"]]
                d["interact"]["toggle"] = names[d["interact"]["toggle"]]
                d["interact"]["turn"] = defs[shape]["interact"]["turn"]
                d["interact"]["swing"] = defs[shape]["interact"]["swing"]
                d["door"] = {"base": source, "side": side}
                d["tags"] = d["tags"] + ["door_mirror"]
            elif "interact" in d:
                d["interact"]["toggle"] = names[d["interact"]["toggle"]]
            out.append(d)
    header = "// Portes miroir (doubles portes) : fichier produit par tools/gen_double_doors.py.\n"
    (BLOCKS / "double_doors.json").write_text(header + json.dumps(out, ensure_ascii=False, indent="\t") + "\n", encoding="utf-8")
    print(len(out), "blocs")


if __name__ == "__main__":
    main()
