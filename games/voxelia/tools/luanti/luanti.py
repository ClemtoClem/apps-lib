"""Outils communs des imports Luanti : images composées, sons, identifiants, textes en quatre langues, licences.

Un script d'import (`import_*.py`) décrit ce qu'il reprend d'un mod et écrit un dossier de plugin complet. Il
se relance sans danger : il ne touche que les fichiers qu'il écrit, jamais `src/` ni `README.md`.
"""
from __future__ import annotations

import json
import re
import shutil
import struct
import sys
from pathlib import Path

from PIL import Image, ImageChops

ROOT = Path(__file__).resolve().parents[2]
PLUGINS = ROOT / "plugins"
LUANTI = Path.home() / ".minetest"
LANGUAGES = ("fr", "en", "ja", "zh-CN")
NAMES = {"fr": "Français", "en": "English", "ja": "日本語", "zh-CN": "简体中文"}


def load(path: Path):
    """JSON d'un plugin : les lignes qui commencent par « // » sont des commentaires."""
    return json.loads(re.sub(r"^\s*//.*$", "", path.read_text(encoding="utf-8"), flags=re.M))


class Media:
    """Fichiers (images, modèles, sons) des mods, par nom : comme Luanti, un nom vaut pour tout le jeu."""

    def __init__(self, *roots: str):
        self.files: dict[str, Path] = {}
        for root in roots:
            for f in sorted((LUANTI / root).rglob("*")):
                if f.is_file() and f.suffix in (".png", ".jpg", ".ogg", ".b3d", ".obj", ".mts"):
                    self.files.setdefault(f.name, f)

    def image(self, expression: str) -> Image.Image:
        """Image d'une expression de texture : « a.png^b.png », « (…) », « ^[multiply:#rrggbb »…"""
        image, rest = self._chain(expression)
        if rest:
            raise ValueError(f"texture illisible : {expression!r}, reste {rest!r}")
        return image

    def _chain(self, s: str) -> tuple[Image.Image, str]:
        base: Image.Image | None = None
        while s and s[0] != ")":
            if s[0] == "^":
                s = s[1:]
            elif s[0] == "(":
                layer, s = self._chain(s[1:])
                s = s[1:]
                base = layer if base is None else over(base, layer)
            elif s[0] == "[":
                end = next((i for i, c in enumerate(s) if c in "^)"), len(s))
                base = self._modify(base, s[1:end])
                s = s[end:]
            else:
                end = next((i for i, c in enumerate(s) if c in "^)"), len(s))
                name = s[:end]
                if name not in self.files:
                    raise FileNotFoundError(f"texture {name}")
                layer = Image.open(self.files[name]).convert("RGBA")
                base = layer if base is None else over(base, layer)
                s = s[end:]
        if base is None:
            raise ValueError("texture vide")
        return base, s

    def _modify(self, base: Image.Image | None, op: str) -> Image.Image:
        name, _, arg = op.partition(":")
        if base is None:
            raise ValueError(f"modificateur sans image : {op}")
        r, g, b, a = base.split()
        if name == "opacity":
            return Image.merge("RGBA", (r, g, b, a.point(lambda v: v * int(arg) // 255)))
        if name == "multiply":
            tint = colour(arg)
            return Image.merge("RGBA", tuple(c.point(lambda v, k=k: v * k // 255) for c, k in zip((r, g, b), tint)) + (a,))
        if name == "colorize":
            what, _, ratio = arg.partition(":")
            tint = colour(what)
            k = (tint[3] if not ratio or ratio == "alpha" else int(ratio)) / 255
            return Image.merge("RGBA", tuple(c.point(lambda v, t=t: round(v + (t - v) * k)) for c, t in zip((r, g, b), tint)) + (a,))
        if name == "verticalframe":
            count, index = (int(v) for v in arg.split(":"))
            h = base.height // count
            return base.crop((0, index * h, base.width, (index + 1) * h))
        if name.startswith("transform"):
            for step in re.findall(r"FX|FY|R\d+", name[9:]):
                base = base.transpose({"FX": Image.FLIP_LEFT_RIGHT, "FY": Image.FLIP_TOP_BOTTOM, "R90": Image.ROTATE_90,
                                       "R180": Image.ROTATE_180, "R270": Image.ROTATE_270}[step])
            return base
        if name == "resize":
            w, h = (int(v) for v in arg.lower().split("x"))
            return base.resize((w, h), Image.NEAREST)
        if name == "brighten":
            return Image.merge("RGBA", tuple(c.point(lambda v: (v + 255) // 2) for c in (r, g, b)) + (a,))
        if name == "noalpha":
            return Image.merge("RGBA", (r, g, b, a.point(lambda _: 255)))
        raise ValueError(f"modificateur inconnu : {op}")


def over(base: Image.Image, layer: Image.Image) -> Image.Image:
    size = (max(base.width, layer.width), max(base.height, layer.height))
    fit = lambda i: i if i.size == size else i.resize(size, Image.NEAREST)
    return Image.alpha_composite(fit(base), fit(layer))


def colour(text: str) -> tuple[int, int, int, int]:
    named = {"white": "ffffff", "black": "000000", "red": "ff0000", "green": "008000", "blue": "0000ff"}
    h = named.get(text, text.lstrip("#"))
    if len(h) in (3, 4):
        h = "".join(c * 2 for c in h)
    v = [int(h[i:i + 2], 16) for i in range(0, len(h), 2)]
    return (v[0], v[1], v[2], v[3] if len(v) > 3 else 255)


def clips(**named) -> list[dict]:
    """Animations d'un maillage : nom=(première image, dernière, images par seconde[, boucle])."""
    return [{"name": n, "from": v[0], "to": v[1], "fps": v[2], "loop": v[3] if len(v) > 3 else True} for n, v in named.items()]


def bounds(path: Path, bone: str = "") -> tuple[list[float], list[float]]:
    """Boîte d'un `.b3d` au repos (unités du fichier) ; avec `bone` : ce que porte surtout cet os."""
    data, points = path.read_bytes(), []
    weights: dict[tuple[int, int], tuple[float, str]] = {}

    def turn(q, v):
        w, u = q[0], q[1:]
        cross = lambda a, b: (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
        t = [2 * c for c in cross(u, v)]
        c = cross(u, t)
        return tuple(v[i] - w * t[i] + c[i] for i in range(3))  # sens de rotation de Blitz3D

    def chunks(pos, end):
        while pos + 8 <= end:
            size = struct.unpack_from("<I", data, pos + 4)[0]
            yield data[pos:pos + 4], pos + 8, min(pos + 8 + size, end)
            pos += 8 + size

    def node(pos, end, place, mesh):
        stop = data.index(0, pos)
        name = data[pos:stop].decode("latin1")
        v = struct.unpack_from("<10f", data, stop + 1)
        here = lambda q, v=v, place=place: place([v[i] + c for i, c in enumerate(turn(v[6:], [q[k] * v[3 + k] for k in range(3)]))])
        for tag, a, b in chunks(stop + 41, end):
            if tag == b"MESH":
                mesh = len(meshes)
                meshes.append(None)
                for t, c, d in chunks(a + 4, b):
                    if t == b"VRTS":
                        flags, sets, size = struct.unpack_from("<3i", data, c)
                        step = 4 * (3 + (3 if flags & 1 else 0) + (4 if flags & 2 else 0) + sets * size)
                        for i, at in enumerate(range(c + 12, d - step + 1, step)):
                            points.append((mesh, i, here(struct.unpack_from("<3f", data, at))))
            elif tag == b"BONE":
                for at in range(a, b - 7, 8):
                    vertex, weight = struct.unpack_from("<If", data, at)
                    if weight > weights.get((mesh, vertex), (0.0, ""))[0]:
                        weights[mesh, vertex] = (weight, name)
            elif tag == b"NODE":
                node(a, b, here, mesh)

    meshes: list = []
    for tag, a, b in chunks(12, len(data)):
        if tag == b"NODE":
            node(a, b, lambda q: q, -1)
    kept = [q for m, i, q in points if not bone or weights.get((m, i), (0, ""))[1] == bone]
    return [min(q[k] for q in kept) for k in range(3)], [max(q[k] for q in kept) for k in range(3)]


class Plugin:
    """Dossier de plugin en cours d'écriture."""

    def __init__(self, name: str, keep: tuple[str, ...] = ()):
        self.id = name
        self.keep = (f"plugin.{name}.", *keep)  # textes écrits à la main, conservés par `finish`
        self.root = PLUGINS / name
        self.texts: dict[str, dict[str, str]] = {lang: {} for lang in LANGUAGES}
        self.sounds: dict[str, str] = {}
        self.credits: list[str] = []

    def text(self, key: str, fr: str, en: str, ja: str, zh: str) -> str:
        for lang, value in zip(LANGUAGES, (fr, en, ja, zh)):
            self.texts[lang][key] = value
        return key

    def write(self, relative: str, data, comment: str = "") -> None:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        text = json.dumps(data, ensure_ascii=False, indent="\t") + "\n"
        path.write_text((f"// {comment}\n" if comment else "") + text, encoding="utf-8")

    def texture(self, relative: str, image: Image.Image) -> str:
        path = self.root / "textures" / f"{relative}.png"
        path.parent.mkdir(parents=True, exist_ok=True)
        image.save(path, optimize=True)
        return f"{self.id}:{relative}"

    def file(self, source: Path, relative: str) -> str:
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, path)
        return relative

    def sound(self, name: str, source: Path) -> str:
        """Déclare un son ; rend son identifiant court."""
        self.sounds[name] = self.file(source, f"sounds/{name}.ogg")
        return name

    def voice(self, media: Media, name: str, idle=None, hurt=None, death=None) -> dict[str, str]:
        """Cris d'une créature, prêts pour `creature(sounds=…)`."""
        roles = {"idle": idle, "hurt": hurt, "death": death}
        return {role: self.sound(f"{name}_{role}", media.files[f]) for role, f in roles.items() if f}

    def creature(self, media: Media, name: str, mesh: str, skins: dict[str, str], size, health: int, speed: float, names, about, clip, *,
                 tags=("animal",), physics=None, behaviors=(), native=("wander", "float"), biomes=(), chance=0.006, group=3, on=("vanilla:grass",),
                 night=False, water=False, replaces="", drops=(), sounds=None, husbandry=None, xp=2, jump=7, scale=1.0, extra=None) -> None:
        """Créature à maillage animé : modèle, images au choix (`skins`), textes et définition.

        `size` : (côté, hauteur) de la boîte, en blocs. `scale` : blocs par unité du fichier (`visual_size` / 10 dans Luanti).
        """
        path = self.file(media.files[mesh], f"models/{name}.b3d")
        self.write(f"models/{name}.json", {"type": "model", "id": name, "format": "b3d", "path": path, "unitsPerBlock": 1, "clips": clip})
        pictures = [self.texture(f"entities/{name}/{label}", media.image(expression)) for label, expression in skins.items()]
        kind = f"entity.{self.id}.{name}"
        entity = {
            "type": "creature", "id": name,
            "displayName": self.text(f"{kind}.name", *names), "description": self.text(f"{kind}.description", *about),
            "tags": list(tags),
            "shape": {"type": "rig", "template": f"{self.id}:{name}", "scale": scale, "yaw": 0.0},
            "assets": {"skins": pictures},
            "collision": {"size": {"x": size[0], "y": size[1], "z": size[0]}, "collider": [size[0], size[1], size[0]]},
            "physics": {"mass": round(size[0] * size[0] * size[1] * 300, 1), "maxSpeed": speed, "jumpSpeed": jump, **(physics or {})},
            "health": health,
            "behaviors": [*behaviors, *native],
            "xp": xp,
        }
        if sounds:
            entity["assets"]["sounds"] = {k: f"{self.id}:{v}" for k, v in sounds.items()}
        if drops:
            entity["drops"] = [list(d) for d in drops]
        if husbandry:
            entity["husbandry"] = husbandry
        if biomes:
            entity["spawn"] = {"biomes": [b if ":" in b else f"vanilla:{b}" for b in biomes], "chance": chance, "max": group, "onBlocks": list(on),
                               **({"night": True} if night else {}), **({"water": True} if water else {}), **({"replaces": replaces} if replaces else {})}
        entity.update(extra or {})
        self.write(f"entities/{name}.json", entity)

    def block(self, name: str, names, picture, *, about=None, tags=("stone",), sounds="vanilla:stone", hardness=2.0, tool="pickaxe", **sections) -> dict:
        """Définition d'un bloc. `picture` : identifiant d'image, ou dictionnaire des faces."""
        key = f"block.{self.id}.{name}"
        graphics = {"textures": picture} if isinstance(picture, (dict, list)) else {"texture": picture}
        block = {"id": name, "displayName": self.text(f"{key}.name", *names), "tags": list(tags), "graphics": {**graphics, **sections.pop("graphics", {})},
                 "sounds": sounds, "gameplay": {"hardness": hardness, "tool": tool, **sections.pop("gameplay", {})}, **sections}
        if about:
            block["description"] = self.text(f"{key}.description", *about)
        return block

    def item(self, name: str, names, icon: str, *, about=None, tags=("material",), **sections) -> dict:
        key = f"item.{self.id}.{name}"
        item = {"type": "tool" if "tool" in sections else "item", "id": name, "displayName": self.text(f"{key}.name", *names), "icon": icon, "tags": list(tags), **sections}
        if about:
            item["description"] = self.text(f"{key}.description", *about)
        return item

    def licence(self, mod: str, title: str, author: str, terms: str, *files: str) -> None:
        """Recopie les licences d'un mod et l'ajoute aux remerciements."""
        for f in files:
            self.file(LUANTI / mod / f, f"licenses/{Path(mod).name}-{Path(f).name}")
        self.credits.append(f"- **{title}**, {author} — {terms}")

    def finish(self) -> None:
        if self.sounds:
            self.write("sounds/assets.json", [{"type": "sound", "id": n, "path": p} for n, p in sorted(self.sounds.items())])
        for lang in LANGUAGES:
            path = self.root / "i18n" / f"{lang}.json"
            old = json.loads(path.read_text(encoding="utf-8"))["strings"] if path.exists() else {}
            own = {k: v for k, v in old.items() if k.startswith(self.keep) and k not in self.texts[lang]}
            strings = dict(sorted({**own, **self.texts[lang]}.items()))
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(json.dumps({"locale": lang, "language": NAMES[lang], "strings": strings}, ensure_ascii=False, indent="\t") + "\n", encoding="utf-8")
        credits = "# Credits\n\nPictures, sounds and models taken from Luanti mods (converted by `tools/luanti`):\n\n" + "\n".join(self.credits) + "\n\nTheir licence files are in `licenses/`.\n"
        (self.root / "CREDITS.md").write_text(credits, encoding="utf-8")
        print(f"{self.id} : écrit dans {self.root}", file=sys.stderr)
