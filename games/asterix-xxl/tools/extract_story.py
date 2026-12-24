#!/usr/bin/env python3
"""Extrait l'histoire d'Astérix & Obélix XXL (GBA) depuis la ROM.

Tables repérées par rétro-ingénierie (voir docs/games/asterix-xxl/REVERSE-ENGINEERING.md) :

  0x059ac8  360 pointeurs = 60 répliques × 6 langues (FR, EN, DE, ES, IT, NL)
  0x0541a0  12 descripteurs de niveau (28 octets), dans l'ordre du jeu
  0x05919c  table des noms de niveaux (12 × 6 pointeurs)

Le texte est en CP1252, chaque « page » est terminée par NUL et les pages d'une
même réplique sont séparées par 0xFF. Les blocs de texte sont rangés par scène :
FR (toutes les répliques), puis EN, DE, ES, IT, NL.

Usage :
    python3 games/asterix-xxl/tools/extract_story.py [rom.gba]
"""

from __future__ import annotations

import json
import os
import struct
import sys
from dataclasses import dataclass

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ROM = os.path.join(
    ROOT, "..", "..", "assets", "roms", "gba",
    "Asterix-&-Obelix-XXL-Europe-En-Fr-De-Es-It-Nl",
    "Asterix & Obelix XXL (Europe) (En,Fr,De,Es,It,Nl).gba",
)

LANGS = ["fr", "en", "de", "es", "it", "nl"]
TEXT_BASE = 0x59AC8
LEVEL_TABLE = 0x541A0
LEVEL_NAMES = 0x5919C

# Scènes narratives identifiées par l'analyse des groupes de pointeurs et du contenu.
# (id, première réplique, dernière réplique, où elle se joue)
SCENES = [
    ("intro_chasse", 38, 45, "avant Gaule 1 : chasse, orage, village en flammes"),
    ("intro_panoramix", 46, 51, "avant Gaule 1 : César, la carte brisée, départ pour la Normandie"),
    ("normandie", 0, 6, "après Normandie 2 : groupe libéré sur le glacier, Falbala à Athènes"),
    ("grece", 15, 22, "après Grèce 2 : Falbala et Bonemine libérées, Agécanonix à Genève"),
    ("helvetie", 7, 14, "après Helvétie 2 : Assurancetourix prisonnier en Égypte"),
    ("egypte", 23, 31, "après Égypte 2 : Assurancetourix libéré, Abraracourcix à Rome"),
    ("victoire", 52, 59, "après Rome 2 : César vaincu, tous les Gaulois libérés"),
    ("epilogue", 32, 37, "retour au village : banquet final"),
]


def cstr(data: bytes, offset: int) -> str:
    end = data.find(b"\x00", offset)
    raw = data[offset:end] if end >= 0 else data[offset:offset + 256]
    raw = bytes(b for b in raw if b == 0x0A or b == 0x0D or b >= 0x20)
    try:
        return raw.decode("cp1252").strip()
    except UnicodeDecodeError:
        return raw.decode("latin1").strip()


def read_u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def pages(data: bytes, start: int, end: int) -> list[str]:
    out: list[str] = []
    i = start
    while i < end:
        j = data.find(b"\x00", i)
        if j < 0 or j >= end:
            break
        raw = data[i:j]
        # 0xFF sépare les pages ; on nettoie les octets de contrôle.
        raw = raw.lstrip(b"\xff")
        raw = bytes(b for b in raw if b == 0x0A or b == 0x0D or b >= 0x20)
        if raw:
            try:
                text = raw.decode("cp1252").strip()
            except UnicodeDecodeError:
                text = raw.decode("latin1").strip()
            if text:
                out.append(text)
        i = j + 1
    return out


def clean_level_name(raw: str) -> str:
    # Tous les noms commencent par un préfixe de contrôle de 2 octets
    # (ex. « \D », « `D », « TD », « XD », « @D », « PD », « LD », « DD »).
    return raw[2:].strip() if len(raw) > 2 else raw.strip()


def main() -> int:
    rom_path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_ROM
    rom_path = os.path.abspath(rom_path)
    data = open(rom_path, "rb").read()
    if data[0xAC:0xB0] != b"BLXP":
        print(f"ROM inattendue : code {data[0xAC:0xB0]!r}", file=sys.stderr)
        return 1

    ptrs = [read_u32(data, TEXT_BASE + 4 * i) - 0x08000000 for i in range(360)]

    # Noms des 12 niveaux, six langues, dans l'ordre du jeu.
    level_names: list[list[str]] = []
    for level in range(12):
        block = LEVEL_NAMES + 4 * 6 * level
        names = []
        for lang in range(6):
            ptr = read_u32(data, block + 4 * lang) - 0x08000000
            names.append(clean_level_name(cstr(data, ptr)))
        level_names.append(names)

    # Texte des scènes : renvoie une liste de répliques, chacune avec 6 langues.
    # Les blocs de texte sont rangés par scène puis par langue ; la fin du bloc
    # néerlandais (dernière langue) est le début de la scène suivante DANS LE FICHIER.
    scene_fr_starts = sorted(ptrs[first * 6] for _, first, _, _ in SCENES)
    scenes = []
    for scene_id, first, last, where in SCENES:
        nl_end = next((s for s in scene_fr_starts if s > ptrs[last * 6 + 5]), 0x490E6C)
        lines = []
        for line in range(first, last + 1):
            texts = []
            for lang in range(6):
                start = ptrs[line * 6 + lang]
                if line < last:
                    end = ptrs[(line + 1) * 6 + lang]
                elif lang < 5:
                    end = ptrs[first * 6 + lang + 1]
                else:
                    end = nl_end
                texts.append("\n".join(pages(data, start, end)))
            lines.append(dict(zip(LANGS, texts)))
        scenes.append({"id": scene_id, "where": where, "lines": lines})

    story = {"title": "Astérix & Obélix XXL", "levels": level_names, "scenes": scenes}

    # JSON lisible (asset de référence).
    out_dir = os.path.join(ROOT, "assets", "story")
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "story.json"), "w", encoding="utf-8") as f:
        json.dump(story, f, ensure_ascii=False, indent=2)
        f.write("\n")

    # Source C++ générée (aucun parseur à embarquer).
    def cpp_str(s: str) -> str:
        return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'

    # Mise à jour des catalogues i18n de l'application (les autres clés sont conservées).
    i18n_dir = os.path.join(ROOT, "i18n")
    os.makedirs(i18n_dir, exist_ok=True)
    lang_names = {"fr": "Français", "en": "English", "de": "Deutsch", "es": "Español", "it": "Italiano", "nl": "Nederlands"}
    for lang_index, code in enumerate(LANGS):
        path = os.path.join(i18n_dir, f"{code}.json")
        doc = {"locale": code, "language": lang_names[code], "strings": {}}
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                doc = json.load(f)
            doc.setdefault("strings", {})
        for i, names in enumerate(level_names):
            doc["strings"][f"level.{i}"] = names[lang_index]
        for scene in scenes:
            for i, line in enumerate(scene["lines"]):
                doc["strings"][f"story.{scene['id']}.{i}"] = line[code]
        doc["strings"] = dict(sorted(doc["strings"].items()))
        with open(path, "w", encoding="utf-8") as f:
            json.dump(doc, f, ensure_ascii=False, indent=2)
            f.write("\n")

    header = """#pragma once
// Métadonnées des scènes ; les textes sont dans games/asterix-xxl/i18n/<langue>.json
// (clés « story.<id>.<ligne> »), générées par tools/extract_story.py.
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

namespace asterix::story {

struct Scene {
	const char *id;
	const char *where;
	size_t count;
};

/// Clé i18n de la ligne `line` de la scène `sceneId`.
[[nodiscard]] inline std::string LineKey(std::string_view sceneId, size_t line) {
	return std::format("story.{}.{}", sceneId, line);
}

extern const Scene kScenes[];
extern const size_t kSceneCount;

} // namespace asterix::story
"""
    with open(os.path.join(ROOT, "include", "asterix", "story_data.hpp"), "w", encoding="utf-8") as f:
        f.write(header)

    cpp = ['// Métadonnées des scènes du remake ; les textes sont dans i18n/<langue>.json.',
           '#include "asterix/story_data.hpp"', "", "namespace asterix::story {", "", "const Scene kScenes[] = {"]
    for scene in scenes:
        cpp.append(f'\t{{"{scene["id"]}", {cpp_str(scene["where"])}, {len(scene["lines"])}}},')
    cpp.append("};")
    cpp.append("const size_t kSceneCount = sizeof(kScenes) / sizeof(kScenes[0]);")
    cpp.append("")
    cpp.append("} // namespace asterix::story")
    with open(os.path.join(ROOT, "src", "story_data.cpp"), "w", encoding="utf-8") as f:
        f.write("\n".join(cpp) + "\n")

    # Script français lisible (documentation).
    doc_dir = os.path.join(ROOT, "..", "..", "docs", "games", "asterix-xxl")
    os.makedirs(doc_dir, exist_ok=True)
    with open(os.path.join(doc_dir, "SCRIPT-FR.md"), "w", encoding="utf-8") as f:
        f.write("# Script français extrait de la ROM\n\n")
        f.write("> Généré par `games/asterix-xxl/tools/extract_story.py` depuis la ROM GBA.\n\n")
        f.write("## Niveaux\n\n")
        for i, names in enumerate(level_names):
            f.write(f"{i + 1:02d}. **{names[0]}** — {names[1]}\n")
        f.write("\n")
        for scene in scenes:
            f.write(f"## {scene['id']}\n\n*{scene['where']}*\n\n")
            for i, line in enumerate(scene["lines"]):
                f.write(f"**{i + 1:02d}.** {line['fr']}\n\n")

    total_lines = sum(len(s["lines"]) for s in scenes)
    print(f"→ {len(level_names)} niveaux, {len(scenes)} scènes, {total_lines} répliques")
    print(f"→ {os.path.join(out_dir, 'story.json')}")
    print(f"→ {os.path.join(ROOT, 'src', 'story_data.cpp')}")
    print(f"→ {os.path.join(doc_dir, 'SCRIPT-FR.md')}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
