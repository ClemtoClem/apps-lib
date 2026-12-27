#!/usr/bin/env python3
"""Vérification i18n de Voxelia : catalogues du jeu et des mods, clés des sources et des scripts,
clés inutilisées, textes codés en dur.

Usage : python3 tools/i18n_check.py [--list] [--lax]
  --list : affiche tous les textes codés en dur et toutes les clés inutilisées
  --lax  : les textes codés en dur ne font pas échouer le contrôle

Code de sortie 1 si une langue ou une clé manque, si les champs `{}` diffèrent, si une clé littérale des
sources est absente des catalogues, ou s'il reste un texte codé en dur. Un littéral français qui n'est
pas affiché (mot-clé accepté, donnée) se signale par `// i18n: …raison…` sur sa ligne.
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "games/voxelia"
REQUIRED = ("fr", "en", "ja", "zh-CN")

CALL = re.compile(r'(?:\b(?:TrF|TrArg|TrN|TrOr|FmtArg|Fmt|Tr|Msg)|\bi18n\.(?:tr|msg)|\bvoxel\.tr)\(\s*"([^"\\]+)"')
KEY = re.compile(r"[a-z][A-Za-z0-9_]*(?:\.[A-Za-z0-9_\-]+)+$")
STRING = re.compile(r'"((?:[^"\\]|\\.)*)"')
FRENCH = re.compile(
    r"[àâçéèêëîïôùûüœÀÂÇÉÈÊËÎÏÔÙÛŒ«»]"
    r"|\b(?:le|la|les|des|une|pour|avec|dans|sur|sans|est|plus|aucun|aucune|introuvable|inconnue?|impossible|invalide)\b"
)
# Traces de mise au point : lues par les développeurs, jamais affichées dans l'interface.
DEBUG = re.compile(r"\blog::|\bDIAG_|\bstatic_assert|\bgame\.log\(|\bprint\(")


def fields(pattern: str) -> list[str]:
    """Champs d'un motif, numéro d'ordre compris (« {} {:.1f} » → « 0: », « 1:.1f »)."""
    out, index = [], 0
    for m in re.finditer(r"\{\{|\}\}|\{([^{}]*)\}|[{}]", pattern):
        if m.group(0) in ("{{", "}}"):
            continue
        if m.group(1) is None:
            return ["<accolade isolée>"]
        number, _, spec = m.group(1).partition(":")
        if number and not number.isdigit():
            return [f"<champ {m.group(1)}>"]
        out.append(f"{number or index}:{spec}")
        index += 1
    return sorted(out)


def load(directory: Path, errors: list[str]) -> dict[str, dict[str, str]]:
    docs: dict[str, dict[str, str]] = {}
    name = directory.relative_to(ROOT)
    for code in REQUIRED:
        file = directory / f"{code}.json"
        try:
            doc = json.loads(file.read_text(encoding="utf-8"))
        except (OSError, ValueError) as exc:
            errors.append(f"{name}/{code}.json : illisible ({exc})")
            continue
        if doc.get("locale") != code or not str(doc.get("language", "")).strip():
            errors.append(f"{name}/{code}.json : « locale » ou « language » faux")
        docs[code] = doc.get("strings", {})
    reference = docs.get("fr", {})
    for code, strings in docs.items():
        for key in sorted(set(reference) ^ set(strings)):
            errors.append(f"{name} : {key} absente de {code if key in reference else 'fr'}")
        for key, text in strings.items():
            if not isinstance(text, str) or not text.strip():
                errors.append(f"{name}/{code}.json : {key} vide")
            elif key in reference and fields(text) != fields(reference[key]):
                errors.append(f"{name}/{code}.json : {key} : champs {fields(text)} au lieu de {fields(reference[key])}")
    return docs


def sources() -> list[Path]:
    cpp = [f for d in ("src", "include") for f in (APP / d).rglob("*") if f.suffix in (".cpp", ".hpp")]
    return sorted(cpp + list((APP / "mods").rglob("*.script")))


def strip_comment(line: str, script: bool) -> str:
    """Ligne sans son commentaire final (les « // » et « # » d'une chaîne sont gardés)."""
    mark, quoted, i = "#" if script else "//", False, 0
    while i < len(line):
        if line[i] == "\\":
            i += 2
            continue
        if line[i] == '"':
            quoted = not quoted
        elif not quoted and line.startswith(mark, i):
            return line[:i]
        i += 1
    return line


def main() -> int:
    show, lax = "--list" in sys.argv, "--lax" in sys.argv
    errors: list[str] = []
    app = load(APP / "i18n", errors)
    known = set(app.get("fr", {}))
    print(f"jeu : {len(known)} clés × {len(app)} langues")
    mods = {}
    for mod in sorted(p for p in (APP / "mods").iterdir() if (p / "mod.json").exists()):
        mods[mod.name] = set(load(mod / "i18n", errors).get("fr", {}))
        print(f"mod {mod.name} : {len(mods[mod.name])} clés")
    everything = known.union(*mods.values())

    literals: set[str] = set()
    hard: list[str] = []
    for file in sources():
        script = file.suffix == ".script"
        name = file.relative_to(ROOT)
        for number, line in enumerate(file.read_text(encoding="utf-8").splitlines(), 1):
            if line.lstrip().startswith(("*", "/*")):
                continue
            code = strip_comment(line, script)
            for key in CALL.findall(code):
                if KEY.match(key) and not key.endswith(".") and key not in everything and f"{key}.other" not in everything:
                    errors.append(f"{name}:{number} : clé absente des catalogues : {key}")
            found = STRING.findall(code)
            literals.update(found)
            if DEBUG.search(code) or "i18n:" in line[len(code):]:
                continue
            hard += [f"{name}:{number} : {s}" for s in found if FRENCH.search(s) and not KEY.match(s)]

    # Clés construites à l'exécution : identifiants de formulaire, commandes, effets…
    built = re.compile(r"^(?:settings|newworld|worldsettings|modsettings|moddetail|command|role|action|effect|app\.check)\.")
    unused = sorted(
        k for k in known
        if k not in literals and re.sub(r"\.(?:one|few|many|other)$", "", k) not in literals and not built.match(k)
        and not any(k.startswith(s) for s in literals if s.endswith(".") and s.count(".") >= 2)
        and not any(k == f"{s}.{end}" for s in (k.rsplit(".", 1)[0],) if s in literals for end in ("label", "desc", "placeholder", "tooltip"))
    )
    print(f"clés inutilisées (indicatif) : {len(unused)}")
    print(f"textes codés en dur : {len(hard)}")
    for item in unused if show else []:
        print("  inutilisée :", item)
    for item in hard if show else hard[:15]:
        print("  en dur :", item)
    if hard and not lax:
        errors.append(f"{len(hard)} texte(s) codé(s) en dur")
    for error in errors[:200]:
        print("ERREUR :", error)
    print("i18n :", f"{len(errors)} erreur(s)" if errors else "tout est en ordre")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
