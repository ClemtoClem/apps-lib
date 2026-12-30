"""Modélisation de MUTE dans Sandbox, par `pilot`.

`Sandbox` parle à l'application ; `Model` construit un objet par matière et par partie animée
(volumes chanfreinés, profils tournés, tubes, volumes organiques) puis le dépose dans la scène.
Conventions : mètres, y vers le haut, l'avant regarde +z, l'origine au sol au centre de l'objet.
"""
import hashlib
import json
import math
import os
import random
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PILOT = ROOT / "build/host/release/bin/pilot"
ASSETS = ROOT / "games/mute/assets"


class Sandbox:
    """Une instance de Sandbox propre au script : `with Sandbox() as sandbox`. Elle est désignée
    par son pid (une autre fenêtre ouverte n'est jamais touchée) et fermée à la fin, sauf avec
    `--keep` pour regarder le résultat."""

    def __init__(self):
        r = subprocess.run([str(PILOT), "launch", "sandbox"], capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"Sandbox ne démarre pas : {r.stderr.strip()}")
        self.pid = str(json.loads(r.stdout)["pid"])

    def __enter__(self):
        return self

    def __exit__(self, *_):
        if "--keep" in sys.argv:
            print(f"Sandbox reste ouvert : pid {self.pid}")
        else:
            subprocess.run([str(PILOT), "quit", self.pid, "--discard"], check=False, capture_output=True)

    def call(self, method, params=None, timeout=120):
        r = subprocess.run([str(PILOT), f"--timeout={timeout}", "call", self.pid, method, "-"],
                           input=json.dumps(params or {}, ensure_ascii=False), capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"{method} : {r.stderr.strip()} {r.stdout[:400]}")
        return json.loads(r.stdout) if r.stdout.strip() else {}

    def new_project(self, name):
        """Projet vide `assets/projects/sandbox/<name>`, rouvert et vidé s'il existe."""
        self.call("project.create", {"folder": str(ASSETS / "projects/sandbox"), "name": name, "discard": True})
        ids = [e["id"] for e in self.call("scene.get")["entities"]]
        if ids:
            self.call("entity.remove", {"entities": ids})

    def materials(self, palette):
        for name, settings in palette.items():
            self.call("material.set", {"name": name, **settings})


# ── Transformations ─────────────────────────────────────────────────────────

def rotation(rx=0, ry=0, rz=0):
    """Matrice 3×3 (degrés), appliquée dans l'ordre x, y, z."""
    x, y, z = (math.radians(a) for a in (rx, ry, rz))
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    mx = [[1, 0, 0], [0, cx, -sx], [0, sx, cx]]
    my = [[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]]
    mz = [[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]
    return mul(mz, mul(my, mx))


def mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def turn(m, v):
    return tuple(sum(m[i][k] * v[k] for k in range(3)) for i in range(3))


def add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def scale(a, k): return (a[0] * k, a[1] * k, a[2] * k)
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(a):
    n = math.sqrt(dot(a, a))
    return (0, 1, 0) if n < 1e-9 else (a[0] / n, a[1] / n, a[2] / n)


# ── Modèle ──────────────────────────────────────────────────────────────────

class Model:
    """Objet nommé, une suite de maillages rangés par (partie, matière)."""

    def __init__(self, name, seed=1):
        self.name = name
        self.dice = random.Random(seed)
        self.meshes = {}      # (partie, matière) → (sommets, faces)
        self.pivots = {}      # partie → point de rotation
        self._part = ""
        self._mat = ""
        self._stack = [(rotation(), (0, 0, 0))]

    # État courant -----------------------------------------------------------
    def part(self, name, pivot=(0, 0, 0)):
        self._part = name
        self.pivots[name] = pivot
        return self

    def mat(self, name):
        self._mat = name
        return self

    def at(self, position=(0, 0, 0), rx=0, ry=0, rz=0):
        """Repère local : `with m.at((x, y, z), ry=90): …`."""
        model = self

        class Frame:
            def __enter__(self):
                r, t = model._stack[-1]
                model._stack.append((mul(r, rotation(rx, ry, rz)), add(turn(r, position), t)))

            def __exit__(self, *_):
                model._stack.pop()
        return Frame()

    def add(self, vertices, faces):
        r, t = self._stack[-1]
        vs, fs = self.meshes.setdefault((self._part, self._mat), ([], []))
        base = len(vs)
        vs.extend(add(turn(r, v), t) for v in vertices)
        for f in faces:
            # Une face gauche est découpée, une arête nulle retirée.
            ring = [i for k, i in enumerate(f) if dist(vertices[i], vertices[f[k - 1]]) > 1e-6]
            if len(ring) < 3:
                continue
            if len(ring) == 3 or flat([vertices[i] for i in ring]):
                fs.append([base + i for i in ring])
            else:
                fs.extend([base + ring[0], base + ring[k], base + ring[k + 1]] for k in range(1, len(ring) - 1)
                          if area(vertices[ring[0]], vertices[ring[k]], vertices[ring[k + 1]]) > 1e-9)
        return self

    # Volumes ----------------------------------------------------------------
    def box(self, center, size, bevel=0.0):
        """Boîte centrée ; `bevel` : arêtes chanfreinées (elles accrochent la lumière)."""
        h = [s * 0.5 for s in size]
        c = min(bevel, *(v * 0.49 for v in h))
        if c <= 1e-4:
            v = [(x, y, z) for x in (-h[0], h[0]) for y in (-h[1], h[1]) for z in (-h[2], h[2])]
            f = [[0, 1, 3, 2], [4, 6, 7, 5], [0, 4, 5, 1], [2, 3, 7, 6], [0, 2, 6, 4], [1, 5, 7, 3]]
            return self.add([add(p, center) for p in v], f)
        # Chaque coin devient trois sommets, un par face.
        v, index = [], {}
        for sx in (-1, 1):
            for sy in (-1, 1):
                for sz in (-1, 1):
                    s = (sx, sy, sz)
                    for axis in range(3):
                        index[(s, axis)] = len(v)
                        v.append(tuple(s[k] * (h[k] if k == axis else h[k] - c) for k in range(3)))
        f = []
        for axis in range(3):
            a, b = (axis + 1) % 3, (axis + 2) % 3
            for side in (-1, 1):
                ring = []
                for sa, sb in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                    s = [0, 0, 0]
                    s[axis], s[a], s[b] = side, sa, sb
                    ring.append(index[(tuple(s), axis)])
                f.append(ring if side > 0 else ring[::-1])
            # Quatre chanfreins parallèles à cet axe.
            for sa in (-1, 1):
                for sb in (-1, 1):
                    lo, hi = [0, 0, 0], [0, 0, 0]
                    lo[axis], hi[axis] = -1, 1
                    lo[a] = hi[a] = sa
                    lo[b] = hi[b] = sb
                    ring = [index[(tuple(lo), a)], index[(tuple(hi), a)], index[(tuple(hi), b)], index[(tuple(lo), b)]]
                    f.append(ring if sa * sb < 0 else ring[::-1])
        for s in {k[0] for k in index}:
            ring = [index[(s, 0)], index[(s, 1)], index[(s, 2)]]
            f.append(ring if s[0] * s[1] * s[2] > 0 else ring[::-1])
        return self.add([add(p, center) for p in v], f)

    def span(self, lo, hi, bevel=0.0):
        """Boîte donnée par ses deux coins."""
        return self.box([(a + b) * 0.5 for a, b in zip(lo, hi)], [b - a for a, b in zip(lo, hi)], bevel)

    def lathe(self, profile, n=20, center=(0, 0, 0)):
        """Tourne un profil [(rayon, hauteur)…], de bas en haut, autour de y."""
        v, f, rings = [], [], []
        for r, y in profile:
            if r < 1e-5:
                rings.append([len(v)] * n)
                v.append((0, y, 0))
            else:
                rings.append(list(range(len(v), len(v) + n)))
                v.extend((r * math.cos(2 * math.pi * i / n), y, r * math.sin(2 * math.pi * i / n)) for i in range(n))
        for lo, hi in zip(rings, rings[1:]):
            for i in range(n):
                j = (i + 1) % n
                f.append(dedupe([lo[i], hi[i], hi[j], lo[j]]))
        if profile[0][0] > 1e-5:
            f.append(rings[0])
        if profile[-1][0] > 1e-5:
            f.append(rings[-1][::-1])
        return self.add([add(p, center) for p in v], f)

    def cylinder(self, a, b, r, r2=None, n=14, bevel=0.0):
        """Cylindre (ou cône) du point `a` au point `b`."""
        r2 = r if r2 is None else r2
        length = dist(a, b)
        c = min(bevel, length * 0.4, r * 0.6)
        profile = [(r - c, 0), (r, c), (r2, length - c), (max(0, r2 - c), length)] if c > 0 else [(r, 0), (r2, length)]
        with self.along(a, b):
            return self.lathe(profile, n)

    def along(self, a, b):
        """Repère dont l'axe y va de `a` vers `b`."""
        up = unit(sub(b, a))
        side = unit(cross((0, 0, 1) if abs(up[2]) < 0.9 else (1, 0, 0), up))
        front = cross(side, up)
        frame = [[side[i], up[i], front[i]] for i in range(3)]
        model = self

        class Frame:
            def __enter__(self):
                r, t = model._stack[-1]
                model._stack.append((mul(r, frame), add(turn(r, a), t)))

            def __exit__(self, *_):
                model._stack.pop()
        return Frame()

    def tube(self, points, radii, n=10, flat_by=1.0):
        """Tube courbe, bouts arrondis ; `flat_by` < 1 l'aplatit."""
        if not isinstance(radii, (list, tuple)):
            radii = [radii] * len(points)
        # Bouts arrondis : un anneau serré avant la pointe.
        first, last = unit(sub(points[0], points[1])), unit(sub(points[-1], points[-2]))
        path = [add(points[0], scale(first, radii[0] * 0.8))] + list(points) + [add(points[-1], scale(last, radii[-1] * 0.8))]
        rs = [radii[0] * 0.45] + list(radii) + [radii[-1] * 0.45]
        v, f, side = [], [], None
        for k, p in enumerate(path):
            d = unit(sub(path[min(k + 1, len(path) - 1)], path[max(k - 1, 0)]))
            if side is None:
                side = unit(cross((0, 1, 0) if abs(d[1]) < 0.9 else (1, 0, 0), d))
            side = unit(sub(side, scale(d, dot(side, d))))
            up = cross(d, side)
            for i in range(n):
                a = 2 * math.pi * i / n
                v.append(add(p, add(scale(side, math.cos(a) * rs[k]), scale(up, math.sin(a) * rs[k] * flat_by))))
        for k in range(len(path) - 1):
            for i in range(n):
                j = (i + 1) % n
                f.append([k * n + i, k * n + j, (k + 1) * n + j, (k + 1) * n + i])
        f.append(list(range(n))[::-1])
        f.append([(len(path) - 1) * n + i for i in range(n)])
        return self.add(v, f)

    def blob(self, center, radii, n=14, m=9, lumps=0.0, pinch=0.0):
        """Ellipsoïde ; `lumps` le bosselle, `pinch` resserre le haut (> 0) ou le bas (< 0)."""
        phase = [self.dice.uniform(0, 6.28) for _ in range(6)]
        v, f = [(0, -1, 0)], []
        for k in range(1, m):
            a = math.pi * k / m - math.pi / 2
            for i in range(n):
                b = 2 * math.pi * i / n
                v.append((math.cos(a) * math.cos(b), math.sin(a), math.cos(a) * math.sin(b)))
        v.append((0, 1, 0))
        out = []
        for x, y, z in v:
            k = 1 + lumps * (math.sin(3 * x + phase[0]) * math.sin(4 * y + phase[1]) + 0.6 * math.sin(5 * z + phase[2]) * math.sin(6 * x + phase[3]) + 0.4 * math.sin(9 * y + phase[4]))
            w = k * (1 - pinch * (y * 0.5 + 0.5)) if pinch >= 0 else k * (1 + pinch * (0.5 - y * 0.5))
            out.append((center[0] + x * w * radii[0], center[1] + y * k * radii[1], center[2] + z * w * radii[2]))
        top = len(v) - 1
        for i in range(n):
            j = (i + 1) % n
            f.append([0, 1 + i, 1 + j])
            f.append([top, 1 + (m - 2) * n + j, 1 + (m - 2) * n + i])
            for k in range(m - 2):
                f.append([1 + k * n + i, 1 + (k + 1) * n + i, 1 + (k + 1) * n + j, 1 + k * n + j])
        return self.add(out, f)

    def plate(self, outline, thickness, bevel=0.0):
        """Plaque : contour [(x, y)…] antihoraire vu de face (+z), centrée sur z = 0."""
        n, h = len(outline), thickness * 0.5
        v = [(x, y, -h) for x, y in outline] + [(x, y, h) for x, y in outline]
        f = [list(range(n))[::-1], [n + i for i in range(n)]] + [[i, (i + 1) % n, n + (i + 1) % n, n + i] for i in range(n)]
        return self.add(v, f)

    def cloth(self, rows, thickness=0.012):
        """Drap : rangées de points de même longueur, cousues, avec une épaisseur."""
        w, h = len(rows[0]), len(rows)
        front = [p for row in rows for p in row]
        v = list(front)
        for r in range(h):
            for c in range(w):
                a = rows[r][min(c + 1, w - 1)], rows[r][max(c - 1, 0)]
                b = rows[min(r + 1, h - 1)][c], rows[max(r - 1, 0)][c]
                normal = unit(cross(sub(*a), sub(*b)))
                v.append(add(rows[r][c], scale(normal, thickness)))
        k, f = w * h, []
        for r in range(h - 1):
            for c in range(w - 1):
                q = [r * w + c, r * w + c + 1, (r + 1) * w + c + 1, (r + 1) * w + c]
                f.append(q)
                f.append([k + i for i in q[::-1]])
        for r in range(h - 1):
            f.append([r * w, (r + 1) * w, k + (r + 1) * w, k + r * w])
            f.append([(r + 1) * w + w - 1, r * w + w - 1, k + r * w + w - 1, k + (r + 1) * w + w - 1])
        for c in range(w - 1):
            f.append([c + 1, c, k + c, k + c + 1])
            f.append([(h - 1) * w + c, (h - 1) * w + c + 1, k + (h - 1) * w + c + 1, k + (h - 1) * w + c])
        return self.add(v, f)

    # Dépôt dans la scène ----------------------------------------------------
    def bounds(self):
        points = [v for vs, _ in self.meshes.values() for v in vs]
        return [min(p[k] for p in points) for k in range(3)], [max(p[k] for p in points) for k in range(3)]

    def triangles(self):
        return sum(len(f) - 2 for _, fs in self.meshes.values() for f in fs)

    def place(self, sandbox, position):
        ids = []
        for (part, material), (vertices, faces) in self.meshes.items():
            used = sorted({i for f in faces for i in f})
            rank = {i: k for k, i in enumerate(used)}
            name = ".".join(s for s in (self.name, part, material) if s)
            made = sandbox.call("entity.add_mesh", {
                "vertices": [[round(c, 5) for c in vertices[i]] for i in used], "faces": [[rank[i] for i in f] for f in faces],
                "position": list(position), "name": name, "material": material})
            ids.append(made["id"])
        if len(ids) > 1:
            sandbox.call("entity.group", {"entities": ids, "name": self.name})
        return ids


def dist(a, b):
    return math.sqrt(dot(sub(a, b), sub(a, b)))


def dedupe(ring):
    return [i for k, i in enumerate(ring) if i != ring[k - 1]]


def area(a, b, c):
    n = cross(sub(b, a), sub(c, a))
    return 0.5 * math.sqrt(dot(n, n))


def flat(points):
    normal = (0, 0, 0)
    for k, p in enumerate(points):
        q = points[(k + 1) % len(points)]
        normal = add(normal, cross(p, q))
    normal = unit(normal)
    return all(abs(dot(sub(p, points[0]), normal)) < 1e-5 for p in points)


def publish(sandbox, models, project, out, columns, cell, note=""):
    """Pose les modèles en damier, enregistre le projet, exporte `assets/models/<out>.gltf` et son
    index (origine de chaque modèle, pivots des parties animées), que lit le jeu."""
    index = {}
    for i, m in enumerate(models):
        at = ((i % columns) * cell, 0.0, (i // columns) * cell)
        m.place(sandbox, at)
        lo, hi = m.bounds()
        index[m.name] = {"origin": list(at), "min": [round(v, 4) for v in lo], "max": [round(v, 4) for v in hi],
                         "pivots": {k: list(v) for k, v in m.pivots.items() if k}}
        print(f"{m.name:28s} {m.triangles():5d} triangles")
    sandbox.call("document.save", {"path": str(ASSETS / f"projects/sandbox/{project}/scenes/main.scene"), "overwrite": True})
    os.makedirs(ASSETS / "models", exist_ok=True)
    sandbox.call("document.export", {"path": str(ASSETS / f"models/{out}.gltf"), "overwrite": True}, timeout=300)
    share_textures(out)
    with open(ASSETS / f"models/{out}.json", "w", encoding="utf-8") as f:
        json.dump(index, f, indent=1, ensure_ascii=False)
        f.write("\n")


def share_textures(out):
    """Met en commun les images identiques des exports : `models/textures/<empreinte>.png`."""
    folder = ASSETS / "models"
    (folder / "textures").mkdir(exist_ok=True)
    path = folder / f"{out}.gltf"
    gltf = json.loads(path.read_text(encoding="utf-8"))
    for image in gltf.get("images", []):
        source = folder / image.get("uri", "")
        if not image.get("uri", "").startswith(f"{out}_") or not source.is_file():
            continue
        name = f"textures/{hashlib.sha1(source.read_bytes()).hexdigest()[:12]}.png"
        os.replace(source, folder / name)
        image["uri"] = name
    path.write_text(json.dumps(gltf, ensure_ascii=False), encoding="utf-8")
    for stale in folder.glob(f"{out}_[0-9]*.png"):
        stale.unlink()
