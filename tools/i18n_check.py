#!/usr/bin/env python3
"""Vérification i18n de Voxelia : catalogues du jeu et des plugins, clés des sources (jeu et plugins C++),
clés inutilisées, textes codés en dur.

Usage : python3 tools/i18n_check.py [--list] [--lax]
  --list : affiche tous les textes codés en dur et toutes les clés inutilisées
  --lax  : les textes codés en dur ne font pas échouer le contrôle

Les langues ajoutées (Studio, panneau « Traductions ») peuvent être incomplètes : leur avancement est affiché, seuls
leurs champs `{}` faux sont des erreurs. Dans les JSON des plugins, un texte visible est
toujours une clé i18n connue : un texte écrit en clair est une erreur.

Code de sortie 1 si une des quatre langues de base ou une clé manque, si les champs `{}` diffèrent, si une clé littérale des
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
OPTIONAL: dict[str, tuple[int, int]] = {}  # langues ajoutées : textes traduits, textes à traduire

CALL = re.compile(r'(?:\b(?:TrF|TrArg|TrN|TrOr|FmtArg|Fmt|Tr|Msg))\(\s*"([^"\\]+)"')
KEY = re.compile(r"[a-z][A-Za-z0-9_]*(?:\.[A-Za-z0-9_\-]+)+$")
STRING = re.compile(r'"((?:[^"\\]|\\.)*)"')
FRENCH = re.compile(
    r"[àâçéèêëîïôùûüœÀÂÇÉÈÊËÎÏÔÙÛŒ«»]"
    r"|\b(?:le|la|les|des|une|pour|avec|dans|sur|sans|est|plus|aucun|aucune|introuvable|inconnue?|impossible|invalide)\b"
)
# Phrase écrite telle quelle, en n'importe quelle langue, dans un appel qui l'affiche (plugins).
SHOWN = re.compile(r"\b(?:Say|Title|Board|BoardLine|Kick|Command)\(|\breturn\s+\"|\{\"(?:title|label|description|text|submit|cancel|subtitle)\",")
PHRASE = re.compile(r"[^\W\d_]{2,}[ '’][^\W\d_]{2,}|[^\W\d_]{3,}[ ]?[.!?…]$")
SQL = re.compile(r"\b(?:SELECT|INSERT|UPDATE|DELETE|CREATE)\b")
# Traces de mise au point : lues par les développeurs, jamais affichées dans l'interface.
DEBUG = re.compile(r"\blog::|\bDIAG_|\bstatic_assert|\bgame::Log\(|\bFail\(")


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
    for file in sorted(directory.glob("*.json")):
        code = file.stem
        if code in REQUIRED:
            continue
        try:
            strings = json.loads(file.read_text(encoding="utf-8")).get("strings", {})
        except (OSError, ValueError) as exc:
            errors.append(f"{name}/{code}.json : illisible ({exc})")
            continue
        for key, text in strings.items():
            if key in reference and fields(text) != fields(reference[key]):
                errors.append(f"{name}/{code}.json : {key} : champs {fields(text)} au lieu de {fields(reference[key])}")
        done, total = OPTIONAL.get(code, (0, 0))
        OPTIONAL[code] = (done + len(set(strings) & set(reference)), total + len(reference))
    return docs


def sources() -> list[Path]:
    roots = [APP / "src", APP / "include"] + [d for plugin in (APP / "plugins").iterdir() for d in (plugin / "src", plugin / "include")]
    return sorted(f for root in roots for f in root.rglob("*") if f.suffix in (".cpp", ".hpp", ".inc"))


def strip_comment(line: str) -> str:
    """Ligne sans son commentaire final (les « // » d'une chaîne sont gardés)."""
    quoted, i = False, 0
    while i < len(line):
        if line[i] == "\\":
            i += 2
            continue
        if line[i] == '"':
            quoted = not quoted
        elif not quoted and line.startswith("//", i):
            return line[:i]
        i += 1
    return line


# Champs visibles des définitions ; « name » et « category » le sont aussi dans plugin.json, features/ et config.json.
VISIBLE = re.compile(r'"(displayName|description|label|group|title|profession|unit|name|category)"\s*:\s*"((?:[^"\\]|\\.)*)"')
ANYWHERE = {"displayName", "description", "label", "group", "title", "profession", "unit"}
NOT_SHOWN = {"i18n", "schemas", "models", "recipes", "sounds", "textures"}


def json_literals(known: set[str]) -> list[str]:
    """Textes visibles des JSON des plugins qui ne sont pas une clé connue."""
    out = []
    for plugin in sorted(p for p in (APP / "plugins").iterdir() if (p / "plugin.json").exists()):
        for file in sorted(plugin.rglob("*.json")):
            parts = file.relative_to(plugin).parts
            if parts[0] in NOT_SHOWN or parts[:2] == ("templates", "rigs"):
                continue
            names = parts[0] in ("plugin.json", "config.json", "features")
            for number, line in enumerate(file.read_text(encoding="utf-8").splitlines(), 1):
                for field, text in VISIBLE.findall(strip_comment(line)):
                    if text and (names or field in ANYWHERE) and text not in known:
                        out.append(f"{file.relative_to(ROOT)}:{number} : « {field} » n'est pas une clé i18n : {text}")
    return out


def main() -> int:
    show, lax = "--list" in sys.argv, "--lax" in sys.argv
    errors: list[str] = []
    app = load(APP / "i18n", errors)
    known = set(app.get("fr", {}))
    print(f"jeu : {len(known)} clés × {len(app)} langues")
    plugins = {}
    for plugin in sorted(p for p in (APP / "plugins").iterdir() if (p / "plugin.json").exists()):
        plugins[plugin.name] = set(load(plugin / "i18n", errors).get("fr", {}))
        print(f"plugin {plugin.name} : {len(plugins[plugin.name])} clés")
    for code, (done, total) in sorted(OPTIONAL.items()):
        print(f"langue ajoutée {code} : {done}/{total} textes")
    everything = known.union(*plugins.values())

    literals: set[str] = set()
    hard: list[str] = []
    for file in sources():
        name = file.relative_to(ROOT)
        for number, line in enumerate(file.read_text(encoding="utf-8").splitlines(), 1):
            if line.lstrip().startswith(("*", "/*")):
                continue
            code = strip_comment(line)
            for key in CALL.findall(code):
                if KEY.match(key) and not key.endswith(".") and key not in everything and f"{key}.other" not in everything:
                    errors.append(f"{name}:{number} : clé absente des catalogues : {key}")
            found = STRING.findall(code)
            literals.update(found)
            if DEBUG.search(code) or "i18n:" in line[len(code):]:
                continue
            shown = "/plugins/" in f"/{name}" and SHOWN.search(code) and not SQL.search(code)
            hard += [f"{name}:{number} : {s}" for s in found if not KEY.match(s) and (FRENCH.search(s) or (shown and PHRASE.search(s) and not re.match(r"[\w-]+\.[\w.-]+$", s)))]

    errors += json_literals(everything)

    # Clés construites à l'exécution : identifiants de formulaire, commandes, effets…
    built = re.compile(r"^(?:settings|newworld|worldsettings|pluginsettings|moddetail|command|role|action|effect|schema|studio\.workspace|plugin\.tag|app\.check)\.")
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
