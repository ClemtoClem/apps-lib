#!/usr/bin/env python3
"""Génère les rigs animés et les skins des animaux du plugin vanilla (modèles articulés à la place des .obj figés)."""
import json, random
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent  # dossier du plugin (plugins/vanilla)
TEX = ROOT / "textures" / "entities"

def C(r, g, b): return (r, g, b, 255)
def shade(c, k): return tuple(max(0, min(255, int(v * k))) for v in c[:3]) + (255,)

def rects(uv, size):
    w, h, d = size
    u, v = uv
    return {"negx": (u, v + d, u + d, v + d + h), "posz": (u + d, v + d, u + d + w, v + d + h),
            "posx": (u + d + w, v + d, u + 2 * d + w, v + d + h), "negz": (u + 2 * d + w, v + d, u + 2 * d + 2 * w, v + d + h),
            "posy": (u + d, v, u + d + w, v + d), "negy": (u + d + w, v, u + d + 2 * w, v + d)}

class Builder:
    def __init__(self, width=128, height=128, seed=1):
        self.w, self.h, self.seed = width, height, seed
        self.parts = []
        self.current = None
    def part(self, name, pivot, rotation=(0, 0, 0), look=False, **moves):
        self.current = {"name": name, "pivot": [pivot[0], pivot[1], pivot[2]], "rotation": [rotation[0], rotation[1], rotation[2]], "boxes": [], "moves": {k: list(v) for k, v in moves.items()}, "look": look}
        self.parts.append(self.current)
        return self.current
    def box(self, part, from_, size, color, *, top=None, bottom=None, front=None, back=None, side=None, speckle=0,
            eyes=None, nose=None, stripes=None, mirror=False, **extra):
        w, h, d = [max(1, int(round(v))) for v in size]
        self.current["boxes"].append({"from": [round(float(v), 2) for v in from_], "size": [w, h, d], "color": color, "top": top, "bottom": bottom,
                                   "front": front, "back": back, "side": side, "speckle": speckle, "eyes": eyes, "nose": nose,
                                   "stripes": stripes, "mirror": mirror, **extra})
    def place(self):
        items = []
        for part in self.parts:
            for b in part["boxes"]:
                w, h, d = b["size"]
                items.append((d + h, 2 * d + 2 * w, b))
        items.sort(key=lambda e: (-e[0], -e[1]))
        x = y = shelf = 0
        for rh, rw, b in items:
            if x + rw > self.w:
                x, y, shelf = 0, y + shelf, 0
            if y + rh > self.h:
                raise RuntimeError(f"atlas {self.w}x{self.h} trop petit ({b['size']})")
            b["uv"] = [x, y]
            x += rw + 1
            shelf = max(shelf, rh + 1)
        img = Image.new("RGBA", (self.w, self.h), (0, 0, 0, 0))
        dr = ImageDraw.Draw(img)
        def fill(box, c):
            u0, v0, u1, v1 = [int(round(v)) for v in box]
            if c and u1 > u0 and v1 > v0:
                dr.rectangle([u0, v0, u1 - 1, v1 - 1], fill=c)
        rnd = random.Random(self.seed)
        for part in self.parts:
            for b in part["boxes"]:
                w, h, d = b["size"]
                r = rects(b["uv"], (w, h, d))
                base = b["color"]
                for c in r.values():
                    fill(c, base)
                if b["top"]: fill(r["posy"], b["top"])
                if b["bottom"]: fill(r["negy"], b["bottom"])
                if b["front"]: fill(r["posz"], b["front"])
                if b["back"]: fill(r["negz"], b["back"])
                if b["side"]:
                    fill(r["negx"], b["side"]); fill(r["posx"], b["side"])
                if b["speckle"]:
                    for _ in range(b["speckle"] * 2):
                        k = rnd.choice(["posz", "negx", "posx", "negz", "posy", "negy"])
                        u0, v0, u1, v1 = [int(round(t)) for t in r[k]]
                        if u1 > u0 and v1 > v0:
                            dr.point((rnd.randrange(u0, u1), rnd.randrange(v0, v1)), fill=shade(base, rnd.choice([0.85, 0.92, 1.08])))
                if b["stripes"]:
                    col = b["stripes"]
                    for k in ("negx", "posx", "negz", "posz"):
                        u0, v0, u1, v1 = [int(round(t)) for t in r[k]]
                        for xx in range(u0 + 1, u1, 3):
                            dr.line([(xx, v0), (xx, v1 - 1)], fill=col)
                    u0, v0, u1, v1 = [int(round(t)) for t in r["posy"]]
                    for xx in range(u0, u1, 3):
                        dr.line([(xx, v0), (xx + min(1, u1 - 1 - xx), v0)], fill=col)
                if b["eyes"]:
                    col, white = b["eyes"]
                    u0, v0, u1, v1 = [int(round(t)) for t in r["posz"]]
                    fw, fh = u1 - u0, v1 - v0
                    ew, eh = (1, 1) if fw < 6 else (2, 2)
                    ey = v0 + max(1, int(fh * 0.34))
                    xl, xr = u0 + max(1, fw // 5), u1 - max(1, fw // 5) - ew
                    if white:
                        fill((xl - (1 if ew > 1 else 0), ey, xl + ew, ey + eh), white)
                        fill((xr, ey, xr + ew + (1 if ew > 1 else 0), ey + eh), white)
                    fill((xl, ey, xl + ew, ey + eh), col)
                    fill((xr, ey, xr + ew, ey + eh), col)
                if b["nose"]:
                    u0, v0, u1, v1 = [int(round(t)) for t in r["posz"]]
                    nw = max(1, min(2, (u1 - u0) // 3))
                    nx = (u0 + u1) // 2 - (nw + 1) // 2
                    ny = v1 - max(2, (v1 - v0) // 4) - 1
                    fill((nx, ny, nx + nw, ny + 1), b["nose"])
                if b.get("eyes_top"):
                    u0, v0, u1, v1 = [int(round(t)) for t in r["posy"]]
                    col = b["color"] if not b["eyes"] else b["eyes"][0]
                    fill((u0, v0, u0 + 1, v0 + 1), col); fill((u1 - 1, v0, u1, v0 + 1), col)
        self.img = img
    def json(self, ident):
        parts = []
        for part in self.parts:
            p = {"name": part["name"], "pivot": [round(v, 3) for v in part["pivot"]]}
            if any(abs(v) > 1e-6 for v in part["rotation"]):
                p["rotation"] = [round(v, 3) for v in part["rotation"]]
            p["boxes"] = [{"from": b["from"], "size": b["size"], "uv": b["uv"]} | ({"mirror": True} if b["mirror"] else {}) for b in part["boxes"]]
            if part["look"]:
                p["look"] = True
            for k, v in part["moves"].items():
                p[k] = [v[0], round(v[1], 2), round(v[2], 3)] + ([round(v[3], 3)] if len(v) > 3 else [])
            parts.append(p)
        return {"type": "model", "id": ident, "format": "rig", "textureSize": [self.w, self.h], "parts": parts}

# ── Quadrupède paramétrique ───────────────────────────────────────────────────
def quadruped(b, T, look, *, leg=0.36, body_h=0.34, body_w=0.40, body_l=0.92, head=0.52, snout=0.42, snout_h=0.42, snout_w=0.55,
              neck=0.12, ears="pointy", ear_len=0.34, ear_w=0.22, tail="bushy", tail_len=0.9, tail_w=0.2, tail_segs=2,
              horns=0, mane=None, front_legs=6, back_legs=6, tail_color=None, leg_color=None, snout_color=None, head_color=None,
              body_color=None, stride=True, stripes=None, trunk=False, tusks=False, seed=0, paw_type=None, long_neck=False):
    fur = look["fur"]; belly = look.get("belly", shade(fur, 1.35)); paw = look.get("paw", shade(fur, 0.7)); eye = look.get("eye", C(24, 20, 18))
    muzzle = look.get("muzzle", shade(fur, 1.2)); accent = look.get("accent", fur)
    rnd = random.Random(1000 + int(T * 17) + seed)
    def ph(): return rnd.uniform(0, 360)
    Lc, Wc, Hc, Hl = T * body_l, T * body_w, T * body_h, T * leg
    pb = b.part("body", (0, Hl + Hc * 0.5, 0), idle_pos=["y", 0, 0.08, 0.7])
    b.box(pb, (-Wc / 2, Hl, -Lc / 2), (Wc, Hc, Lc), body_color or fur, top=shade(fur, 0.88), bottom=belly, speckle=max(2, int(Lc * 1.5)), stripes=stripes)
    if look.get("cheeks") and not long_neck:  # poitrail
        b.box(pb, (-Wc * 0.42, Hl + Hc * 0.08, Lc / 2 - 0.1), (Wc * 0.84, Hc * 0.82, 1), look["cheeks"])
    s = T * head
    hy = Hl + Hc - s * 0.12
    hz = Lc / 2 + s * 0.22
    if long_neck:
        hy = Hl + Hc + T * neck
        hz = Lc / 2 + s * 0.25
        nk = b.part("neck", (0, Hl + Hc * 0.6, Lc / 2 - s * 0.25 * 0.5), rotation=(-28, 0, 0), idle=["x", ph(), 2.0, 0.6], walk=["x", 90, 2.0])
        b.box(nk, (-Wc * 0.32, Hl + Hc * 0.55, Lc / 2 - 0.3), (Wc * 0.64, T * neck + s * 0.35, Wc * 0.5), head_color or fur, bottom=belly, speckle=2)
        if mane:
            b.box(nk, (-Wc * 0.16, Hl + Hc * 0.6 + T * neck * 0.6, Lc / 2 - s * 0.25), (Wc * 0.32, T * neck * 0.9, Wc * 0.68), mane, role="mane")
    hp = b.part("head", (0, hy - s * 0.15, hz - s * 0.6), look=True, idle=["x", ph(), 3.0, 0.55], walk=["x", 90, 2.0])
    hc = head_color or fur
    b.box(hp, (-s * 0.5, hy, hz - s * 0.5), (s, s, s), hc, top=shade(hc, 0.9), bottom=belly, speckle=max(1, int(s)), eyes=(eye, look.get("eye_white")), role="head", nose=None)
    snz = max(1, int(round(s * snout)))
    snw = max(1, int(round(s * snout_w))); snh = max(1, int(round(s * snout_h)))
    b.box(hp, (-snw / 2, hy + (s - snh) * 0.42, hz + s * 0.5), (snw, snh, snz), snout_color or muzzle, top=shade(snout_color or muzzle, 1.05), bottom=belly,
          nose=C(40, 28, 26), role="snout")
    if look.get("cheeks") and not long_neck:
        for sx in (-1, 1):
            b.box(hp, (sx * s * 0.42 - (0 if sx > 0 else s * 0.2), hy + s * 0.14, hz + s * 0.2), (s * 0.2, s * 0.36, s * 0.4), look["cheeks"], role="cheek")
    # oreilles
    if ears:
        for i, sx in enumerate((1, -1)):
            ep = b.part("ear_l" if sx > 0 else "ear_r", (sx * s * 0.32, hy + s * 0.9, hz - s * 0.15), idle=["z", 180 * i, 4.0, 1.8])
            ecol = look.get("ear", accent)
            ed = max(1, int(round(s * 0.18)))
            if ears == "pointy":
                ew, eh = max(1, int(round(s * ear_w))), max(1, int(round(s * ear_len)))
                b.box(ep, (sx * s * 0.32 - (0 if sx > 0 else ew), hy + s * 0.94, hz - s * 0.15 - ed / 2), (ew, eh, ed), hc, front=look.get("ear_inner"), side=shade(hc, 0.92), back=shade(hc, 0.85), role="ear")
            elif ears == "round":
                ew = max(2, int(round(s * 0.34)))
                b.box(ep, (sx * (s * 0.5 - s * 0.12) - (0 if sx > 0 else ew), hy + s * 0.84, hz - s * 0.05), (ew, ew, max(1, ed)), ecol, top=shade(ecol, 0.9), front=look.get("ear_inner"), bottom=shade(ecol, 0.8), role="ear")
            elif ears == "floppy":
                ew, eh = max(1, int(round(s * 0.24))), max(2, int(round(s * ear_len)))
                b.box(ep, (sx * s * 0.46 - (0 if sx > 0 else ew), hy + s * 0.35, hz - s * 0.2), (ew, eh, max(1, int(round(s * 0.3)))), ecol, role="ear", speckle=2)
    if horns:
        for sx in (-1, 1):
            w = max(1, int(round(s * 0.14)))
            b.box(hp, (sx * s * 0.3 - w / 2, hy + s, hz - s * 0.2), (w, max(1, int(round(s * 0.3))), w), look.get("horn", C(232, 222, 198)), role="horn")
            if horns == 2:
                b.box(hp, (sx * s * 0.38 - w / 2, hy + s * 1.25, hz - s * 0.2), (w, max(1, int(round(s * 0.22))), w), look.get("horn", C(232, 222, 198)), role="horn")
    if mane and not long_neck:
        b.box(hp, (-max(1, int(round(s * 0.16))), hy + s * 0.9, hz - s * 0.12), (max(2, int(round(s * 0.32))), max(1, int(round(s * 0.24))), max(2, int(round(s * 0.8)))), mane, role="mane")
        b.box(pb, (-max(1, int(round(Wc * 0.14))), Hl + Hc - 0.1, -Lc / 2 + 0.4), (max(2, int(round(Wc * 0.28))), max(1, int(round(Hc * 0.3))), max(2, int(round(Lc * 0.6)))), mane, role="mane", bottom=shade(mane, 0.85))
    if trunk:
        c = snout_color or muzzle
        t1 = b.part("trunk1", (0, hy + s * 0.15, hz + s * 0.65), idle=["x", 0, 4.0, 0.6])
        b.box(t1, (-max(1, int(round(s * 0.18))), hy - s * 0.5, hz + s * 0.55), (s * 0.36, s * 0.8, s * 0.3), c, role="snout")
        t2 = b.part("trunk2", (0, hy - s * 0.45, hz + s * 0.7), idle=["x", 70, 8.0, 0.6])
        b.box(t2, (-max(1, int(round(s * 0.13))), hy - s * 1.1, hz + s * 0.62), (s * 0.26, s * 0.72, s * 0.24), c, role="snout")
    if tusks:
        for sx in (-1, 1):
            b.box(hp, (sx * s * 0.28, hy - s * 0.02, hz + s * 0.55), (max(1, s * 0.12), s * 0.45, max(1, s * 0.12)), C(240, 234, 214), role="tusk")
    # pattes (4, deux segments) : fl / fr phase 0, bl / br phase 180
    lw = max(2, int(round(Wc * 0.27))); lc = leg_color or shade(fur, 0.86)
    pawc = look.get("paw") or lc
    up = max(1, int(round(Hl * 0.55)))
    for i, (sx, front) in enumerate(((1, True), (-1, True), (1, False), (-1, False))):
        phase = 0 if (i in (0, 3)) else 180
        lx = sx * (Wc / 2 - lw / 2 - 0.25)
        lz = (Lc / 2 - lw * 0.55) if front else (-Lc / 2 + lw * 0.35)
        tag = ("fl" if sx > 0 else "fr") if front else ("bl" if sx > 0 else "br")
        if not stride:
            p = b.part("leg_" + tag, (lx, Hl + Hc * 0.18, lz), idle=["z", 90 * sx, 0.0, 0.5], walk=["z", 0, 0.0, 0.5])
            b.box(p, (lx - lw / 2, 0, lz - lw / 2), (lw, Hl + Hc * 0.22, lw), lc, bottom=shade(pawc, 0.78), speckle=1, role="leg")
            continue
        p1 = b.part("leg_" + tag, (lx, Hl + Hc * 0.22, lz), walk=["x", phase, front_legs if front else back_legs, 0.9])
        b.box(p1, (lx - lw / 2, Hl - up, lz - lw / 2), (lw, up + Hc * 0.3, lw), lc, top=shade(lc, 0.9), speckle=1, role="leg")
        p2 = b.part("paw_" + tag, (lx, Hl - up, lz), walk=["x", phase + 22, (front_legs if front else back_legs) * 0.55, 0.9])
        b.box(p2, (lx - lw / 2, 0, lz - lw / 2), (lw, Hl - up, max(1, int(round(lw * 1.12)))), pawc if paw_type != "hoof" else shade(pawc, 0.7),
              bottom=shade(pawc, 0.72), speckle=1, role="paw")
    # queue
    if tail:
        tw = max(1, int(round(T * tail_w))); tl = T * tail_len
        tcol = tail_color or fur; tip = look.get("tail_tip")
        if tail == "curl":
            p = b.part("tail1", (0, Hl + Hc * 0.82, -Lc / 2 + 0.05), rotation=(35, 0, 0), idle=["z", 0, 18.0, 3.4])
            for k in range(3):
                b.box(p, ((k % 2) * 1.2 - 1.2, Hl + Hc * 0.86 + k * 0.9, -Lc / 2 - 0.7 - k * 1.1), (tw, max(1, int(round(T * 0.16))), max(1, tw)), tcol, role="tail")
        else:
            segs = max(1, tail_segs); seglen = max(1, int(round(tl / segs)))
            factor = 1.8 if tail in ("bushy", "fluffy") else 1.0
            prev_z = -Lc / 2 + 0.05
            for k in range(segs):
                pv = (0, Hl + Hc * 0.88, prev_z) if k == 0 else (0, Hl + Hc * 0.88 - (seglen * 0.25 * k if tail != "thin" else 0), prev_z)
                rot = ([46 if tail != "thin" else 20, 0, 0] if k == 0 else [8, 0, 0])
                if k == 0:
                    p = b.part("tail1", pv, rotation=rot, idle=["z", 0, 10.0 + 3 * segs, 1.8], walk=["x", 90, 4.0])
                else:
                    p = b.part(f"tail{k + 1}", pv, rotation=rot, idle=["z", 45 * k, 14.0 + 4 * k, 2.3], walk=["x", 130, 6.0])
                ww = max(1, int(round(tw * factor * (1.15 - 0.25 * k))))
                col = tip if (tip and k == segs - 1) else tcol
                b.box(p, (-ww / 2, Hl + Hc * 0.88 - (ww * (0.5 + 0.08 * k)), prev_z - seglen * (1.0 if k else 0.85)), (ww, ww, seglen + (1 if k == 0 else 0)),
                      col, top=shade(col, 0.9), bottom=shade(col, 1.25), speckle=2, role="tail")
                prev_z -= seglen * 0.96
    return s

# ── Oiseau ────────────────────────────────────────────────────────────────────
def bird(b, T, look, *, body_w=0.42, body_h=0.5, body_l=0.52, head=0.42, leg_len=0.18, fold_wings=True, tail_len=0.5,
         tail_w=0.3, crest=False, penguin=False, wing_color=None, beak_len=0.28, seed=0):
    fur = look["fur"]; belly = look.get("belly", shade(fur, 1.3)); beak_c = look.get("beak", C(232, 170, 50)); eye = look.get("eye", C(20, 18, 16))
    rnd = random.Random(2000 + seed); ph = lambda: rnd.uniform(0, 360)
    W, Hc, Lc = max(2, int(round(T * body_w))), max(2, int(round(T * body_h))), max(2, int(round(T * body_l)))
    Hl = max(1, int(round(T * leg_len)))
    pb = b.part("body", (0, Hl + Hc * 0.5, 0), idle=["x", 0, 2.2, 1.2], idle_pos=["y", 0, 0.08, 1.2])
    b.box(pb, (-W / 2, Hl, -Lc / 2), (W, Hc, Lc), fur, top=shade(fur, 0.88), bottom=belly, front=belly, back=shade(fur, 0.85), speckle=max(2, int(T * 0.8)), role="body")
    s = max(2, int(round(T * head)))
    hy = Hl + Hc - max(1, int(round(s * 0.15)))
    hz = max(1, int(round(Lc * 0.2)))
    hp = b.part("head", (0, Hl + Hc - s * 0.3, Lc * 0.05), look=True, idle=["x", ph(), 5.0, 1.7])
    b.box(hp, (-s / 2, hy, hz - s / 2), (s, s, s), fur, top=shade(fur, 0.9), bottom=belly, front=look.get("face", belly), eyes=(eye, look.get("eye_white")), speckle=max(1, s // 2), role="head")
    bk = max(1, int(round(s * beak_len)))
    b.box(hp, (-max(1, int(round(s * 0.22))), hy + max(1, int(round(s * 0.3))), hz + s / 2), (max(2, int(round(s * 0.44))), max(1, int(round(s * 0.3))), bk + 1), beak_c, top=shade(beak_c, 1.1), bottom=shade(beak_c, 0.8), role="beak")
    if crest:
        b.box(hp, (-max(1, int(round(s * 0.14))), hy + s, hz - max(1, int(round(s * 0.25)))), (max(2, int(round(s * 0.28))), max(1, int(round(s * 0.35))), max(2, int(round(s * 0.55)))), look.get("crest", C(214, 54, 46)), role="crest")
    aw, al = max(1, int(round(T * 0.14))), max(2, int(round(T * (0.46 if (fold_wings or penguin) else 0.75))))
    wcol = wing_color or shade(fur, 0.82)
    for i, sx in enumerate((1, -1)):
        if penguin:
            p = b.part("flipper_l" if sx > 0 else "flipper_r", (sx * W / 2, Hl + Hc * 0.78, 0), rotation=(0, 0, sx * 16), idle=["z", 180 * i, 18.0, 1.7], walk=["z", 0, 30.0, 0.9])
            b.box(p, (sx * W / 2 - (0 if sx > 0 else aw), Hl + Hc * 0.16, -al * 0.3), (aw, max(2, int(round(Hc * 0.62))), al * 0.66), wcol, bottom=belly, speckle=1, mirror=(sx > 0), role="wing")
            continue
        p = b.part("wing_l" if sx > 0 else "wing_r", (sx * W / 2 * 0.9, Hl + Hc * 0.82, 0), rotation=(0, 0, sx * (-6 if fold_wings else 0)),
                   idle=["z", 180 * i, (11.0 if fold_wings else 32.0), (3.0 if fold_wings else 8.0)], walk=["z", 180 * i, (5.0 if fold_wings else 18.0), 0.9])
        if fold_wings:
            b.box(p, (sx * W / 2 - (0 if sx > 0 else aw), Hl + Hc * 0.1, -al * 0.35), (aw, max(2, int(round(Hc * 0.64))), al), wcol, top=shade(wcol, 0.9), bottom=shade(wcol, 0.78), speckle=2, mirror=(sx > 0), role="wing")
        else:
            ah = max(1, int(round(T * 0.15)))
            b.box(p, (sx * W / 2 - (0 if sx > 0 else aw * 2), Hl + Hc * 0.78, -al * 0.15), (aw * 2, ah, al), wcol, top=look.get("wing_top", shade(wcol, 0.9)), bottom=shade(wcol, 0.75), speckle=2, mirror=(sx > 0), role="wing")
    tw, tl = max(1, int(round(T * tail_w))), max(1, int(round(T * tail_len)))
    pt = b.part("tail", (0, Hl + Hc * 0.35, -Lc * 0.5), rotation=(-22, 0, 0), idle=["z", 0, 6.0, 2.2], walk=["z", 0, 5.0, 0.9])
    b.box(pt, (-tw / 2, max(0, int(round(Hl + Hc * 0.12))), -Lc * 0.5 - tl), (tw, max(1, int(round(T * 0.12))), tl), shade(fur, 0.8), top=look.get("tail_top", shade(fur, 0.7)), bottom=shade(fur, 1.1), speckle=2, role="tail")
    lw = max(1, int(round(W * 0.18))); lc = look.get("leg", beak_c)
    for i, sx in enumerate((1, -1)):
        px = sx * max(1, int(round(W * 0.22)))
        p = b.part("leg_l" if sx > 0 else "leg_r", (px, Hl, 0), walk=["x", 0 if sx > 0 else 180, 26.0, 0.9])
        b.box(p, (px - lw / 2, 0, -lw / 2), (lw, max(1, Hl), lw), lc, bottom=shade(lc, 0.75), role="leg")
        b.box(p, (px - max(1, lw), 0, -lw), (lw * 2 + 1, max(1, lw), max(2, lw * 2)), lc, role="paw")

# ── Petit animal bas (grenouille, tortue, axolotl, crocodile) ────────────────
def critter(b, T, look, *, length=1.1, body_h=0.42, body_w=0.62, head=0.45, legs=4, leg_len=0.16, tail=None, tail_len=0.9,
            tail_w=0.16, tail_segs=2, shell=False, gills=False, splay=0.0, eyes_top=False, seed=0):
    fur = look["fur"]; belly = look.get("belly", shade(fur, 1.3)); paw = look.get("paw", shade(fur, 0.8)); eye = look.get("eye", C(20, 18, 16)); accent = look.get("accent", fur)
    rnd = random.Random(3000 + seed); ph = lambda: rnd.uniform(0, 360)
    Hc, Wc, Lc = max(2, int(round(T * body_h))), max(2, int(round(T * body_w))), max(2, int(round(T * length)))
    y0 = max(1, int(round(T * leg_len))) if not shell else max(1, int(round(T * leg_len)) + 1)
    pb = b.part("body", (0, y0 + Hc * 0.5, 0), idle=["x", 0, 1.5, 1.5], idle_pos=["y", 0, 0.06, 1.5])
    b.box(pb, (-Wc / 2, y0, -Lc / 2), (Wc, Hc, Lc), fur, top=shade(fur, 0.9), bottom=belly, front=belly, speckle=max(2, int(Lc * 1.2)), role="body")
    if shell:
        sh = look.get("shell", shade(fur, 0.8))
        b.box(pb, (-Wc * 0.54, y0 + Hc * 0.3, -Lc * 0.52), (max(2, Wc * 1.08), max(1, Hc * 0.62), max(2, Lc * 1.04)), sh, top=shade(sh, 1.08), bottom=shade(sh, 1.12), speckle=max(3, int(Lc * 2)), role="shell")
        b.box(pb, (-Wc * 0.36, y0 + Hc * 0.88, -Lc * 0.36), (max(2, Wc * 0.72), max(1, Hc * 0.3), max(2, Lc * 0.72)), shade(sh, 1.12), top=shade(sh, 1.18), bottom=shade(sh, 0.9), role="shell")
        b.box(pb, (-Wc * 0.46, y0 - 0.15, -Lc * 0.44), (max(2, Wc * 0.92), max(1, Hc * 0.2), max(2, Lc * 0.88)), belly, role="shell")
    s = max(2, int(round(T * head)))
    hy = y0 + int(round(Hc * (0.42 if not eyes_top else 0.3)))
    hz = Lc / 2 + s * 0.3
    hp = b.part("head", (0, y0 + Hc * 0.6, Lc / 2 - s * 0.15), look=True, idle=["x", ph(), 3.5, 0.7], walk=["z", 0, 2.5, 0.9])
    hw = s if not eyes_top else max(2, int(round(s * 1.15))) + 1
    b.box(hp, (-hw / 2, hy, hz - s / 2), (hw, s, s), fur, top=shade(fur, 0.92), bottom=belly, front=look.get("face", accent) if look.get("face") else None,
          eyes=(eye, None), eyes_top=eyes_top, speckle=max(1, s // 2), role="head", nose=C(40, 28, 26) if look.get("nose") else None)
    if eyes_top:
        for sx in (-1, 1):
            bx = sx * (hw / 2) - max(1, int(round(s * 0.3))) * (0.9 if sx > 0 else -0.1)
            b.box(hp, (bx - s * 0.12, hy + s * 0.95, hz - s * 0.15), (max(1, s * 0.3), max(1, s * 0.3), max(1, s * 0.35)), accent, role="bump")
            b.box(hp, (bx - s * 0.06, hy + s * 1.22, hz - s * 0.05), (max(1, s * 0.18), max(1, s * 0.14), max(1, s * 0.22)), C(250, 214, 62) if look.get("eye_yellow") else eye, role="eye")
    if gills:
        gc = look.get("gills", shade(fur, 0.86))
        gl = max(1, int(round(s * 0.5)))
        for sx in (-1, 1):
            for k in range(3):
                p = b.part(f"gill_{'l' if sx > 0 else 'r'}{k}", (sx * s * 0.55, hy + s * 0.6, hz - s * 0.1), idle=["x", k * 35 + (0 if sx > 0 else 25), 10.0 + 3 * k, 2.1 + 0.35 * k])
                b.box(p, (sx * (hw * 0.5) - (0 if sx > 0 else gl), hy + max(1, int(round(s * (0.55 - 0.14 * k)))), hz - max(1, int(round(s * 0.25)))),
                      (gl, max(1, round(s * 0.18)), max(1, round(s * 0.2))), gc, role="gill")
    if legs:
        lw = max(1, int(round(T * (0.2 if legs == 4 else 0.14)))); lh = max(1, int(round(T * leg_len)))
        ll = max(2, int(round(Wc * 0.28))) if splay else lw
        for i, (sx, front) in enumerate(((1, True), (-1, True), (1, False), (-1, False))[:legs]):
            phase = 0 if (i in (0, 3)) else 180
            lx = sx * (Wc / 2 + (splay * lw if splay else 0) - lw * 0.4)
            lz = (Lc * 0.32 if front else -Lc * 0.36)
            p = b.part(("leg_" if front else "hleg_") + ("l" if sx > 0 else "r"), (lx, lh + Hc * 0.05, lz), walk=["x", phase, 24.0, 0.9], rotation=(0, 0, sx * (-splay * 28 if splay else 0)))
            if splay:
                b.box(p, (lx - lw * 0.4, max(1, int(round(lh * 0.25))), lz - lw * 0.4), (max(1, lw * 0.8), lh, max(1, lw * 0.8)), paw, bottom=shade(paw, 0.8), role="leg")
                b.box(p, (lx - (ll * 0.2 if sx > 0 else ll * 0.8), max(1, int(round(lh * 0.25))), lz - lw * 0.4), (ll, max(1, lh * 0.45), max(1, lw * 0.8)), paw, bottom=shade(paw, 0.8), role="leg")
            else:
                b.box(p, (lx - lw / 2, 0, lz - lw / 2), (lw, lh + Hc * 0.08, max(1, int(round(lw * (1.3 if front else 1.15)))),), paw if look.get("paw") else fur,
                      bottom=shade(paw, 0.75), speckle=1, role="leg")
    if tail:
        tw = max(1, int(round(T * tail_w))); tl = T * tail_len
        prev_z = -Lc / 2 + 0.05
        segs = max(1, tail_segs); seglen = max(1, int(round(tl / segs)))
        for k in range(segs):
            ww = max(1, int(round(tw * (1.15 - 0.22 * k))))
            p = b.part(f"tail{k + 1}", (0, y0 + Hc * 0.5, prev_z), idle=["y", k * 30, 9.0 + 5.0 * k, 2.4 + 0.45 * k], walk=["y", k * 30, 10.0 + 4.0 * k, 0.9])
            if tail in ("thick",):
                b.box(p, (-ww / 2, y0 + Hc * 0.5 - ww / 2, prev_z - seglen * 0.98), (ww, ww, seglen), fur, top=shade(fur, 0.9), bottom=shade(fur, 1.2), side=accent, speckle=1, role="tail")
                if k == 0:
                    b.box(p, (-max(1, int(round(ww * 0.3))), y0 + Hc * 0.5 + ww / 2 - 0.2, prev_z - seglen * 0.85), (max(2, ww * 0.6), max(1, int(round(T * 0.12))), max(2, int(round(seglen * 0.8)))), shade(fur, 0.78), role="ridge")
            else:
                fh = max(2, int(round(Hc * (0.6 if tail == "fin" else 0.5))))
                b.box(p, (-ww / 2, y0 + Hc * 0.5 - fh * 0.3, prev_z - seglen * 0.98), (ww, fh, seglen), fur, top=shade(fur, 0.9), bottom=belly, side=accent, speckle=1, role="tail")
                if tail == "fin":
                    b.box(p, (-1, y0 + Hc * 0.5 + fh * 0.6, prev_z - max(2, int(round(seglen * 0.85)))), (2, max(1, int(round(T * 0.14))), max(2, int(round(seglen * 0.75)))), shade(accent, 1.18), role="fin")
            prev_z -= seglen * 0.93

# ── Atelier : chaque animal construit son rig et sa skin ────────────────────
def build_all(out: Path):
    rigs = []
    def finish(b, ident, hook=None):
        if hook: hook(b)
        b.place()
        d = out / ident; d.mkdir(parents=True, exist_ok=True)
        b.img.save(d / f"{ident}.png")
        rigs.append(b.json(ident))

    # Chat : gris tigré, yeux verts, oreilles pointues, longue queue
    b = Builder(seed=3)
    quadruped(b, 9.6, {"fur": C(118, 116, 124), "belly": C(220, 214, 204), "paw": C(198, 192, 186), "muzzle": C(214, 206, 196), "eye": C(64, 190, 88),
                       "eye_white": C(236, 240, 214), "ear_inner": C(222, 152, 158), "cheeks": C(226, 220, 210)},
              leg=0.36, body_h=0.34, body_w=0.38, body_l=0.88, head=0.52, snout=0.26, snout_h=0.38, snout_w=0.62, ears="pointy", ear_len=0.32,
              tail="fluffy", tail_len=1.0, tail_w=0.15, tail_segs=2, front_legs=7, back_legs=7, stripes=C(76, 74, 84), seed=1)
    finish(b, "cat")

    # Chien : brun, oreilles tombantes, queue touffue
    b = Builder(seed=5)
    quadruped(b, 12.8, {"fur": C(156, 118, 74), "belly": C(224, 204, 172), "paw": C(214, 196, 168), "muzzle": C(196, 168, 132), "eye": C(36, 26, 20),
                        "cheeks": C(214, 190, 156), "ear": C(122, 86, 54)},
              leg=0.40, body_h=0.32, body_w=0.36, body_l=0.94, head=0.5, snout=0.42, snout_h=0.42, snout_w=0.62, ears="floppy", ear_len=0.36,
              tail="bushy", tail_len=0.72, tail_w=0.18, tail_segs=2, front_legs=8, back_legs=8, seed=2)
    finish(b, "dog")

    # Renard : roux, joues et ventre blancs, oreilles noires, queue à bout blanc
    b = Builder(seed=7)
    quadruped(b, 11.2, {"fur": C(210, 118, 48), "belly": C(244, 238, 226), "paw": C(44, 34, 30), "muzzle": C(248, 242, 232), "eye": C(176, 124, 28),
                        "cheeks": C(248, 242, 232), "accent": C(40, 32, 30), "tail_tip": C(248, 240, 228), "ear_inner": C(60, 44, 40)},
              leg=0.34, body_h=0.32, body_w=0.34, body_l=0.96, head=0.48, snout=0.56, snout_h=0.34, snout_w=0.5, ears="pointy", ear_len=0.42,
              tail="bushy", tail_len=1.05, tail_w=0.22, tail_segs=2, front_legs=8, back_legs=8, tail_color=C(206, 112, 44), seed=3)
    finish(b, "fox")

    # Ours : grand brun, oreilles rondes, museau clair
    b = Builder(256, 256, seed=9)
    quadruped(b, 20.8, {"fur": C(104, 72, 48), "belly": C(150, 118, 86), "paw": C(64, 46, 34), "muzzle": C(176, 146, 108), "eye": C(24, 18, 14),
                        "cheeks": C(140, 106, 74), "ear": C(92, 64, 44)},
              leg=0.32, body_h=0.38, body_w=0.46, body_l=0.86, head=0.44, snout=0.4, snout_h=0.46, snout_w=0.6, ears="round",
              tail="bushy", tail_len=0.28, tail_w=0.18, tail_segs=1, front_legs=11, back_legs=11, seed=4)
    finish(b, "bear")

    # Panda : blanc, membres noirs, oreilles rondes noires
    b = Builder(256, 256, seed=11)
    boy = C(32, 30, 34)
    quadruped(b, 20.0, {"fur": C(238, 236, 230), "belly": C(250, 250, 246), "paw": boy, "muzzle": C(244, 242, 236), "eye": boy,
                        "cheeks": C(246, 244, 238), "ear": boy, "accent": boy},
              leg=0.32, body_h=0.38, body_w=0.5, body_l=0.86, head=0.46, snout=0.34, snout_h=0.4, snout_w=0.56, ears="round",
              tail="bushy", tail_len=0.2, tail_w=0.16, tail_segs=1, front_legs=10, back_legs=10, seed=5)
    def panda_hook(b):
        for part in b.parts:
            if part["name"].startswith(("leg_", "paw_", "ear_")) or part["name"] == "body":
                for bx in part["boxes"]:
                    if part["name"] == "body":
                        bx["color"] = C(34, 32, 36); bx["top"] = C(26, 24, 28); bx["bottom"] = C(244, 242, 236); bx["front"] = C(244, 242, 236)
                    else:
                        bx["color"] = boy; bx["top"] = C(44, 42, 46); bx["bottom"] = C(26, 24, 28); bx["front"] = None
        # épaules noires : bande autour du poitrail
        body = next(p for p in b.parts if p["name"] == "body")
        bb = body["boxes"][0]
        x, y, z = bb["from"]; w, h, d = bb["size"]
        b.box(body, (x - 0.5, y + h * 0.15, z + d * 0.62), (w + 1, h * 0.8, d * 0.28), boy, top=C(44, 42, 46), bottom=C(26, 24, 28), role="band")
    finish(b, "panda", panda_hook)

    # Éléphant : gris, grandes oreilles, trompe articulée, défenses
    b = Builder(256, 256, seed=13)
    look = {"fur": C(148, 148, 152), "belly": C(168, 168, 172), "paw": C(118, 118, 124), "muzzle": C(142, 142, 148), "eye": C(28, 24, 22), "horn": C(240, 234, 214)}
    quadruped(b, 41.6, look, leg=0.40, body_h=0.38, body_w=0.54, body_l=0.76, head=0.42, snout=0.3, snout_h=0.5, snout_w=0.62, neck=0.04,
              ears=None, tail="thin", tail_len=0.55, tail_w=0.07, tail_segs=2, trunk=True, tusks=True, front_legs=12, back_legs=12, seed=6)
    def elephant_hook(b):
        hp = next(p for p in b.parts if p["name"] == "head")
        hb = hp["boxes"][0]; hx, hy, hz = hb["from"]; s = hb["size"][0]
        for i, sx in enumerate((1, -1)):
            ep = b.part("ear_l" if sx > 0 else "ear_r", (sx * s * 0.5, hy + s * 0.72, hz + s * 0.2), idle=["y", 180 * i, 9.0, 1.3])
            b.box(ep, (sx * (s * 0.5) - (0 if sx > 0 else s * 0.48), hy + s * 0.1, hz + s * 0.08), (max(2, s * 0.48), max(2, s * 0.95), max(1, s * 0.14)),
                  C(136, 136, 142), side=C(168, 150, 152), top=C(150, 150, 156), bottom=C(120, 120, 126), front=C(168, 150, 152), role="ear")
    finish(b, "elephant", elephant_hook)

    # Petit cochon : rose, tire-bouchon
    b = Builder(seed=15)
    quadruped(b, 9.6, {"fur": C(236, 164, 172), "belly": C(248, 200, 204), "paw": C(208, 138, 146), "muzzle": C(246, 178, 186), "eye": C(26, 20, 20),
                       "cheeks": C(248, 198, 202), "ear": C(226, 148, 158)},
              leg=0.30, body_h=0.36, body_w=0.46, body_l=0.86, head=0.52, snout=0.34, snout_h=0.42, snout_w=0.64, ears="floppy", ear_len=0.26,
              tail="curl", tail_len=0.38, tail_w=0.16, tail_segs=1, front_legs=8, back_legs=8, seed=7)
    finish(b, "piglet")

    # Souris : grise, grandes oreilles rondes roses, longue queue fine
    b = Builder(seed=17)
    quadruped(b, 4.4, {"fur": C(150, 148, 152), "belly": C(220, 216, 214), "paw": C(214, 176, 176), "muzzle": C(214, 210, 208), "eye": C(24, 20, 22),
                       "ear": C(222, 172, 178), "ear_inner": C(236, 190, 196)},
              leg=0.32, body_h=0.34, body_w=0.44, body_l=0.9, head=0.6, snout=0.44, snout_h=0.36, snout_w=0.5, ears="round",
              tail="thin", tail_len=1.5, tail_w=0.16, tail_segs=2, front_legs=10, back_legs=10, tail_color=C(214, 172, 174), seed=8)
    finish(b, "mouse")

    # Taupe : dodue, museau pointu, pattes griffues en avant
    b = Builder(seed=19)
    quadruped(b, 6.4, {"fur": C(74, 62, 56), "belly": C(112, 96, 86), "paw": C(212, 176, 160), "muzzle": C(184, 152, 142), "eye": C(70, 58, 52)},
              leg=0.15, body_h=0.46, body_w=0.56, body_l=1.0, head=0.42, snout=0.66, snout_h=0.3, snout_w=0.46, ears=None,
              tail="thin", tail_len=0.45, tail_w=0.16, tail_segs=1, front_legs=14, back_legs=10, seed=9)
    finish(b, "mole")

    # Lapin : longues oreilles, grandes pattes arrière, queue ronde blanche
    b = Builder(seed=21)
    quadruped(b, 8.8, {"fur": C(176, 160, 146), "belly": C(232, 224, 212), "paw": C(222, 208, 194), "muzzle": C(228, 216, 204), "eye": C(30, 22, 20),
                       "tail_tip": C(242, 238, 232), "ear_inner": C(228, 188, 188)},
              leg=0.30, body_h=0.36, body_w=0.4, body_l=0.84, head=0.5, snout=0.24, snout_h=0.4, snout_w=0.68, ears="pointy", ear_len=0.92, ear_w=0.2,
              tail="bushy", tail_len=0.26, tail_w=0.24, tail_segs=1, front_legs=8, back_legs=16, tail_color=C(240, 236, 230), seed=10)
    finish(b, "bunny")

    # Singe : brun, visage et oreilles clairs, longue queue en 3 segments
    b = Builder(256, 256, seed=23)
    quadruped(b, 14.4, {"fur": C(122, 86, 58), "belly": C(208, 170, 132), "paw": C(92, 62, 44), "muzzle": C(214, 178, 140), "eye": C(30, 20, 16),
                        "cheeks": C(220, 186, 148), "face": C(216, 180, 142), "accent": C(214, 178, 140), "ear": C(200, 160, 124)},
              leg=0.38, body_h=0.33, body_w=0.36, body_l=0.7, head=0.56, snout=0.22, snout_h=0.44, snout_w=0.72, ears="round",
              tail="thin", tail_len=1.25, tail_w=0.16, tail_segs=3, front_legs=12, back_legs=10, head_color=C(128, 90, 60), seed=11)
    finish(b, "monkey")

    # Licorne : blanche, crinière rose, corne dorée, sabots
    b = Builder(256, 256, seed=25)
    look = {"fur": C(242, 238, 244), "belly": C(250, 248, 252), "paw": C(206, 190, 150), "muzzle": C(242, 228, 236), "eye": C(60, 40, 110),
            "cheeks": C(250, 246, 250), "horn": C(244, 214, 120), "accent": C(226, 184, 226)}
    quadruped(b, 32.0, look, leg=0.44, body_h=0.28, body_w=0.30, body_l=0.84, head=0.34, snout=0.5, snout_h=0.44, snout_w=0.6, neck=0.16, long_neck=True,
              ears="pointy", ear_len=0.3, tail="bushy", tail_len=0.95, tail_w=0.16, tail_segs=2, mane=C(236, 150, 214), front_legs=14, back_legs=14,
              snout_color=C(242, 228, 236), body_color=C(242, 238, 244), leg_color=C(234, 230, 240), paw_type="hoof", seed=12)
    def unicorn_hook(b):
        hp = next(p for p in b.parts if p["name"] == "head")
        hb = hp["boxes"][0]; hx, hy, hz = hb["from"]; s = hb["size"][0]
        for k, (w, y, col) in enumerate(((0.24, 0.34, look["horn"]), (0.16, 0.28, C(232, 196, 96)), (0.1, 0.24, look["horn"]))):
            b.box(hp, (hx + s * 0.5 - s * w * 0.5 + k * 1.1, hy + s * (0.94 + 0.32 * k), hz + s * 0.36), (max(1, int(round(s * w))), max(1, int(round(s * y))), max(1, int(round(s * w)))), col, role="horn")
    finish(b, "unicorn", unicorn_hook)

    # Perroquet : rouge, ailes déployées bleues et jaunes, longue queue, huppe
    b = Builder(seed=27)
    look = {"fur": C(214, 52, 46), "belly": C(226, 70, 56), "eye": C(20, 16, 16), "eye_white": C(244, 240, 224), "beak": C(40, 36, 38),
            "crest": C(244, 202, 52), "face": C(244, 232, 216), "leg": C(90, 84, 88), "tail_top": C(56, 104, 208)}
    bird(b, 14.0, look, body_w=0.42, body_h=0.52, body_l=0.46, head=0.42, leg_len=0.2, fold_wings=False, tail_len=1.15, tail_w=0.24, crest=True,
         wing_color=C(56, 104, 208), beak_len=0.42, seed=1)
    finish(b, "parrot")

    # Pingouin : dos noir, ventre blanc, ailerons, bec et pieds orange
    b = Builder(seed=29)
    look = {"fur": C(34, 38, 48), "belly": C(244, 246, 248), "face": C(244, 246, 248), "eye": C(20, 18, 18), "beak": C(240, 162, 48), "leg": C(240, 162, 48)}
    bird(b, 14.4, look, body_w=0.46, body_h=0.58, body_l=0.46, head=0.4, leg_len=0.12, penguin=True, tail_len=0.22, tail_w=0.3, wing_color=C(34, 38, 48), beak_len=0.36, seed=2)
    finish(b, "penguin")

    # Grenouille : verte, accroupie, yeux globuleux, grandes pattes écartées
    b = Builder(seed=31)
    critter(b, 7.2, {"fur": C(92, 156, 66), "belly": C(206, 218, 150), "paw": C(110, 150, 66), "muzzle": C(120, 172, 80), "eye": C(26, 22, 20),
                     "accent": C(110, 166, 74), "nose": True, "eye_yellow": True},
            length=1.02, body_h=0.46, body_w=0.66, head=0.5, legs=4, leg_len=0.26, tail=None, splay=0.4, eyes_top=True, seed=1)
    finish(b, "frog")

    # Tortue : carapace, tête ridée, 4 nageoires, petite queue
    b = Builder(seed=33)
    critter(b, 8.0, {"fur": C(112, 142, 78), "belly": C(216, 204, 150), "paw": C(100, 128, 68), "muzzle": C(126, 152, 86), "eye": C(24, 20, 18),
                     "shell": C(132, 96, 48), "accent": C(116, 146, 80)},
            length=0.92, body_h=0.34, body_w=0.66, head=0.36, legs=4, leg_len=0.16, tail="thin", tail_len=0.28, tail_w=0.16, tail_segs=1, shell=True, splay=0.35, seed=2)
    finish(b, "turtle")

    # Axolotl : rose, ouïes en panache, longue queue à nageoire
    b = Builder(seed=35)
    critter(b, 6.4, {"fur": C(242, 168, 176), "belly": C(252, 206, 210), "paw": C(232, 148, 158), "muzzle": C(248, 184, 190), "eye": C(28, 22, 24),
                     "gills": C(214, 74, 84), "accent": C(244, 140, 152)},
            length=0.86, body_h=0.36, body_w=0.48, head=0.54, legs=4, leg_len=0.17, tail="fin", tail_len=1.05, tail_w=0.28, tail_segs=3, gills=True, seed=3)
    finish(b, "axolotl")

    # Crocodile : vert foncé, long museau, mâchoire articulée, longue queue, pattes courtes
    b = Builder(seed=37)
    look = {"fur": C(74, 112, 62), "belly": C(168, 176, 110), "paw": C(64, 96, 54), "muzzle": C(84, 120, 68), "eye": C(232, 184, 44), "accent": C(64, 98, 54), "nose": True}
    critter(b, 9.6, look, length=1.3, body_h=0.36, body_w=0.56, head=0.42, legs=4, leg_len=0.2, tail="thick", tail_len=1.45, tail_w=0.3, tail_segs=3, splay=0.35, seed=4)
    def croc_hook(b):
        hp = next(p for p in b.parts if p["name"] == "head")
        hb = hp["boxes"][0]; hx, hy, hz = hb["from"]; s = hb["size"][0]
        b.box(hp, (hx + s * 0.17, hy + s * 0.2, hz + s), (max(2, int(round(s * 0.66))), max(1, int(round(s * 0.36))), max(2, int(round(s * 1.25)))),
              look["muzzle"], top=shade(look["muzzle"], 0.88), bottom=look["belly"], nose=C(36, 46, 30), role="snout")
        jaw = b.part("jaw", (0, hy + s * 0.2, hz + s * 0.9), idle=["x", 0, 9.0, 1.4])
        b.box(jaw, (hx + s * 0.19, hy - s * 0.04, hz + s * 0.9), (max(2, int(round(s * 0.62))), max(1, int(round(s * 0.16))), max(2, int(round(s * 1.2)))),
              look["belly"], top=C(214, 120, 112), bottom=look["fur"], role="jaw")
        # rangée de dents sur le museau supérieur
        for k in range(4):
            b.box(hp, (hx + s * 0.22 + k * s * 0.14, hy + s * 0.14, hz + s * 1.6), (max(1, s * 0.08), max(1, s * 0.12), max(1, s * 0.12)), C(244, 240, 224), role="tooth")
    finish(b, "crocodile", croc_hook)

    return rigs

if __name__ == "__main__":
    rigs = build_all(TEX)
    print(f"{len(rigs)} rigs:", ", ".join(r["id"] for r in rigs))
    dst = ROOT / "models" / "mobs.json"
    dst.write_text(json.dumps(rigs, ensure_ascii=False, separators=(",", ":")) + "\n")
