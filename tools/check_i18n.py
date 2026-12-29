#!/usr/bin/env python3
"""Vérifie les catalogues i18n des applications (dossiers i18n/ ou lang/).

Contrôles :
  * mêmes clés dans tous les fichiers <langue>.json d'un catalogue ;
  * locale = nom du fichier, nom de langue renseigné ;
  * mêmes champs de formatage ({}, {:g}…) entre la langue source et chaque traduction ;
  * clés littérales utilisées par ui::Tr / i18n::Tr / Fmt / TrF / TrArg présentes dans le catalogue.
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def fields(pattern: str) -> list[str]:
    """Champs d'un motif avec leur rang : « {} {:g} » et « {1:g} {0} » sont équivalents."""
    out: list[str] = []
    for m in re.finditer(r"\{\{|\}\}|\{([^{}]*)\}|[{}]", pattern):
        if m.group(0) in ("{{", "}}"):
            continue
        if m.group(1) is None:
            return ["<invalide>"]
        number, _, spec = m.group(1).partition(":")
        out.append(f"{number or len(out)}:{spec}")
    return sorted(out)


def first_argument_literals(source: str, start: int) -> list[str]:
    """Littéraux du premier argument d'un appel dont la parenthèse s'ouvre juste avant `start` (hors appels imbriqués)."""
    literals: list[str] = []
    depth = 0
    for token in re.finditer(r'"((?:[^"\\]|\\.)*)"|\'(?:[^\'\\]|\\.)*\'|[()\[\]{},;]', source[start:start + 2000]):
        text = token.group(0)
        if text[0] == '"':
            if depth == 0:
                literals.append(token.group(1))
        elif text in "([{":
            depth += 1
        elif text in ")]}":
            depth -= 1
            if depth < 0:
                break
        elif text in ",;" and depth == 0:
            break
    return literals


def string_literals(source: str) -> list[tuple[str, str]]:
    """(clé, type d'appel) pour les clés littérales de traduction."""
    calls = []
    # Chaque appel, puis tous les littéraux de son premier argument : `Tr(ok ? "a.b" : "c.d")` en a deux.
    for match in re.finditer(r'\b(Tr|TrF|TrArg|Fmt|FmtArg)\(', source):
        for literal in first_argument_literals(source, match.end()):
            calls.append((match.group(1), literal.replace('\\"', '"').replace("\\\\", "\\")))
    return calls


def check_catalog(directory: Path) -> tuple[list[str], dict[str, set[str]]]:
    errors: list[str] = []
    files = sorted(directory.glob("*.json"))
    if not files:
        return [f"{directory}: aucun fichier JSON"], {}
    catalogs: dict[str, dict[str, str]] = {}
    for file in files:
        try:
            doc = json.loads(file.read_text(encoding="utf-8"))
        except Exception as exc:  # noqa: BLE001 - rapport lisible
            errors.append(f"{file}: JSON invalide ({exc})")
            continue
        strings = doc.get("strings")
        if not isinstance(strings, dict):
            errors.append(f"{file}: l'objet « strings » est requis")
            continue
        locale = doc.get("locale")
        if locale != file.stem:
            errors.append(f"{file}: locale={locale!r}, attendu {file.stem!r}")
        if not isinstance(doc.get("language"), str) or not doc["language"].strip():
            errors.append(f"{file}: nom de langue (« language ») manquant")
        catalogs[file.stem] = {k: v for k, v in strings.items() if isinstance(k, str) and isinstance(v, str)}
        if len(catalogs[file.stem]) != len(strings):
            errors.append(f"{file}: clés ou valeurs non textuelles")
    if not catalogs:
        return errors, {}
    reference_code = "fr" if "fr" in catalogs else sorted(catalogs)[0]
    reference = catalogs[reference_code]
    keys_sets: dict[str, set[str]] = {}
    for code, strings in catalogs.items():
        keys = set(strings)
        keys_sets[code] = keys
        missing = set(reference) - keys
        extra = keys - set(reference)
        if missing:
            errors.append(f"{directory / (code + '.json')}: {len(missing)} clé(s) manquante(s), ex. {sorted(missing)[:3]}")
        if extra:
            errors.append(f"{directory / (code + '.json')}: {len(extra)} clé(s) en trop, ex. {sorted(extra)[:3]}")
        for key, value in strings.items():
            source = reference.get(key)
            if source is not None and fields(source) != fields(value):
                errors.append(f"{directory / (code + '.json')}: placeholders différents pour {key!r}")
    return errors, keys_sets


def main() -> int:
    errors: list[str] = []
    catalogs: list[tuple[Path, set[str], set[str]]] = []  # (dossier, clés, dossier app)
    for base in [ROOT / "apps", ROOT / "games", ROOT / "examples"]:
        if not base.is_dir():
            continue
        for app in sorted(p for p in base.iterdir() if p.is_dir()):
            for name in ("i18n", "lang"):
                directory = app / name
                if not directory.is_dir():
                    continue
                app_errors, keys = check_catalog(directory)
                errors.extend(app_errors)
                all_keys = set().union(*keys.values()) if keys else set()
                catalogs.append((directory, all_keys, app))

    # Clés littérales des sources : chaque clé doit exister dans le catalogue de l'application.
    for directory, keys, app in catalogs:
        for source in list(app.glob("src/**/*.cpp")) + list(app.glob("include/**/*.hpp")):
            text = source.read_text(encoding="utf-8", errors="ignore")
            for kind, key in string_literals(text):
                if "." not in key or key.startswith(("http", ".")):  # « .keys » : suffixe d'une clé calculée
                    continue
                # « Tr("ui.clip." + id) » : préfixe complété à l'exécution, des clés doivent commencer ainsi.
                if not (any(k.startswith(key) for k in keys) if key.endswith(".") else key in keys):
                    errors.append(f"{source.relative_to(ROOT)}: clé {kind}({key!r}) absente du catalogue")
    if errors:
        for error in errors:
            print("ERREUR:", error)
        print(f"\n{len(errors)} erreur(s) i18n")
        return 1
    for directory, keys, app in catalogs:
        print(f"{directory.relative_to(ROOT)} : {len(list(directory.glob('*.json')))} langue(s), {len(keys)} clés")
    return 0


if __name__ == "__main__":
    sys.exit(main())
