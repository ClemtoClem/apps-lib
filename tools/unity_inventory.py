#!/usr/bin/env python3
"""Inventory Unity Addressables bundles and extract readable TextAssets.

Usage: unity_inventory.py <bundle-dir> <out-dir>
Outputs inventory.json, containers.txt, text/<bundle>/<asset>.txt and audio/texture names.
Only reads local files extracted by the user from their own APK.
"""
import json
import os
import sys
import traceback
from pathlib import Path

import UnityPy


def safe_name(s: str) -> str:
    return "".join(c if c.isalnum() or c in "._-@()" else "_" for c in s)[:180]


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    root = Path(sys.argv[1])
    out = Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    text_dir = out / "text"
    inventory = []
    containers = []
    bundles = sorted(root.rglob("*.bundle"))
    for index, path in enumerate(bundles, 1):
        rel = str(path.relative_to(root))
        entry = {"bundle": rel, "size": path.stat().st_size, "counts": {}, "objects": []}
        try:
            env = UnityPy.load(str(path))
            for key in getattr(env, "container", {}) or {}:
                containers.append(f"{rel}\t{key}")
            for obj in env.objects:
                type_name = obj.type.name
                entry["counts"][type_name] = entry["counts"].get(type_name, 0) + 1
                if type_name not in {
                    "TextAsset", "MonoBehaviour", "Texture2D", "Sprite", "AudioClip",
                    "Mesh", "AnimationClip", "Font", "Shader", "Material", "GameObject",
                    "ScriptableObject",
                }:
                    continue
                name = ""
                try:
                    name = obj.peek_name() or ""
                except Exception:
                    pass
                record = {"type": type_name, "name": name}
                if type_name == "TextAsset":
                    try:
                        data = obj.read()
                        name = getattr(data, "m_Name", name) or name
                        record["name"] = name
                        text = getattr(data, "m_Script", None)
                        if text is None:
                            text = getattr(data, "m_Text", None)
                        if text is not None:
                            if isinstance(text, bytes):
                                raw = text
                            else:
                                raw = str(text).encode("utf-8", "replace")
                            record["text_bytes"] = len(raw)
                            if len(raw) <= 8 * 1024 * 1024:
                                target = text_dir / safe_name(Path(rel).name) / (safe_name(name) or "unnamed")
                                target = target.with_suffix(".txt")
                                target.parent.mkdir(parents=True, exist_ok=True)
                                target.write_bytes(raw)
                                record["text"] = str(target)
                    except Exception as exc:
                        record["error"] = f"{type(exc).__name__}: {exc}"
                elif type_name in {"Texture2D", "Sprite", "AudioClip", "Mesh", "AnimationClip", "Font", "Shader"}:
                    try:
                        data = obj.read()
                        record["name"] = getattr(data, "m_Name", name) or name
                        if type_name == "Texture2D":
                            record["width"] = getattr(data, "m_Width", None)
                            record["height"] = getattr(data, "m_Height", None)
                        if type_name == "AudioClip":
                            record["length"] = getattr(data, "m_Length", None)
                            record["channels"] = getattr(data, "m_Channels", None)
                            record["frequency"] = getattr(data, "m_Frequency", None)
                    except Exception as exc:
                        record["error"] = f"{type(exc).__name__}: {exc}"
                entry["objects"].append(record)
            print(f"[{index}/{len(bundles)}] {rel}: {len(entry['objects'])} assets", flush=True)
        except Exception as exc:
            entry["error"] = f"{type(exc).__name__}: {exc}"
            print(f"[{index}/{len(bundles)}] {rel}: ERROR {exc}", flush=True)
            traceback.print_exc()
        inventory.append(entry)
    with open(out / "inventory.json", "w", encoding="utf-8") as fh:
        json.dump(inventory, fh, ensure_ascii=False, indent=1)
    with open(out / "containers.txt", "w", encoding="utf-8") as fh:
        fh.write("\n".join(containers))
    total = sum(sum(e["counts"].values()) for e in inventory)
    print(f"done: {len(bundles)} bundles, {total} objects, {len(containers)} containers -> {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
