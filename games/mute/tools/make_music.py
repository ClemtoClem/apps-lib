#!/usr/bin/env python3
"""Musique de MUTE, composée dans DAW par `pilot`.

Projets : assets/projects/daw/mute_<nom>.sounddb. Mixages : assets/music/<nom>.wav, que joue
`SoundEngine`. Les boucles se raccordent sans couture : la fin de la réverbération est repliée
sur le début du morceau. Usage : make_music.py [noms…]"""
import array
import json
import math
import random
import subprocess
import sys
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PILOT = ROOT / "build/host/release/bin/pilot"
ASSETS = ROOT / "games/mute/assets"
RATE = 48000


def acoustic(name): return f"{ROOT}/apps/daw/plugins/acoustic/presets/instruments.json#plugin.acoustic.{name}"
def synth(name): return f"{ROOT}/apps/daw/plugins/synths/presets/instruments.json#plugin.synths.{name}"


class Daw:
    """Une instance de DAW propre au script, fermée à la fin."""

    def __enter__(self):
        r = subprocess.run([str(PILOT), "launch", "daw"], capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"DAW ne démarre pas : {r.stderr.strip()}")
        self.pid = str(json.loads(r.stdout)["pid"])
        return self

    def __exit__(self, *_):
        subprocess.run([str(PILOT), "quit", self.pid, "--discard"], check=False, capture_output=True)

    def call(self, method, params=None, timeout=300):
        r = subprocess.run([str(PILOT), f"--timeout={timeout}", "call", self.pid, method, "-"],
                           input=json.dumps(params or {}, ensure_ascii=False), capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"{method} : {r.stderr.strip()} {r.stdout[:400]}")
        return json.loads(r.stdout) if r.stdout.strip() else {}


class Song:
    def __init__(self, daw, name, tempo, beats):
        self.daw, self.name, self.tempo, self.beats = daw, name, tempo, beats
        daw.call("document.new", {"content": "empty"})
        daw.call("project.set", {"title": f"MUTE — {name}", "tempo": tempo, "beats_per_bar": 4, "beat_unit": 4,
                                 "loop": True, "loop_start": 0, "loop_end": beats})

    def track(self, name, preset, notes, volume=-6, pan=0.0, **params):
        """`notes` : (début, durée, note MIDI, force)."""
        p = {"kind": "instrument", "name": name, "preset": preset, "volume": f"{volume} dB", "pan": pan}
        if params:
            p["params"] = params
        t = self.daw.call("track.add", p)["id"]
        self.daw.call("clip.add", {"track": t, "start": 0, "name": name, "notes": [[float(a), float(b), int(c), float(d)] for a, b, c, d in notes]})
        return t

    def channel(self, name, tracks, effects=(), volume=0):
        """Rend les identifiants des effets, pour `automate`."""
        c = self.daw.call("channel.add", {"name": name, "tracks": list(tracks), "volume": f"{volume} dB"})["id"]
        return [self.daw.call("effect.add", {"channel": c, "type": kind, "params": params})["id"] for kind, params in effects]

    def automate(self, target, points):
        """`points` : (temps, valeur) ; `target` : « effect:12/cutoff ». Une boucle finit sur sa valeur de départ."""
        t = self.daw.call("track.add", {"kind": "automation", "target": target})["id"]
        self.daw.call("clip.add", {"track": t, "start": 0, "points": [[float(a), v, "smooth"] for a, v in points]})

    def finish(self, level, loop, longest=0.0):
        """Enregistre le projet, exporte, ramène au niveau RMS `level` (dBFS) et referme la boucle.
        `longest` : durée maximale d'un signal (s)."""
        (ASSETS / "projects/daw").mkdir(parents=True, exist_ok=True)
        (ASSETS / "music").mkdir(parents=True, exist_ok=True)
        self.daw.call("document.save", {"path": str(ASSETS / f"projects/daw/mute_{self.name}.sounddb"), "overwrite": True})
        path = ASSETS / f"music/{self.name}.wav"
        self.daw.call("document.export", {"path": str(path), "sample_rate": RATE, "format": "pcm16", "tail": 12, "overwrite": True, "limiter": True})
        with wave.open(str(path)) as w:
            channels = w.getnchannels()
            data = array.array("h", w.readframes(w.getnframes()))
        length = round(self.beats * 60 / self.tempo * RATE) * channels
        if loop:
            body = array.array("i", data[:length])
            body.extend([0] * (length - len(body)))
            for i in range(length, len(data)):
                body[(i - length) % length] += data[i]
            data = body
        else:
            end = len(data)
            while end > RATE // 5 * channels and max(map(abs, data[end - 480 * channels:end]), default=0) < 33:
                end -= 480 * channels
            if longest:
                end = min(end, int(longest * RATE) * channels)
            data = array.array("f", data[:end])
            fade = min(end, RATE // 5 * channels)
            for i in range(fade):
                data[end - 1 - i] *= i / fade
        gain = 10 ** (level / 20) / max(math.sqrt(sum(x * x for x in data) / len(data)), 1.0)
        peak = max(max(data), -min(data)) * gain

        def shape(x):  # écrêtage doux des seules pointes, à −1 dBFS
            x *= gain
            return x if -0.6 <= x <= 0.6 else math.copysign(0.6 + 0.29 * math.tanh((abs(x) - 0.6) / 0.29), x)
        out = array.array("h", [int(32767 * shape(x)) for x in data])
        with wave.open(str(path), "w") as w:
            w.setnchannels(channels), w.setsampwidth(2), w.setframerate(RATE)
            w.writeframes(out.tobytes())
        print(f"{self.name:18s} {len(data) / channels / RATE:6.1f} s   crête {20 * math.log10(peak):6.1f} dB   {path.stat().st_size / 1e6:5.1f} Mo", flush=True)


def chord(start, length, keys, force): return [(start, length, k, force) for k in keys]
def hall(mix=0.5, size=0.92, damping=0.5): return ("reverb", {"mix": mix, "room_size": size, "damping": damping, "pre_delay": 0.04})
def low(cutoff, resonance=0.7): return ("filter", {"filter_type": "lowpass", "cutoff": cutoff, "resonance": resonance})
def high(cutoff): return ("filter", {"filter_type": "highpass", "cutoff": cutoff, "resonance": 0.7})


# ── Avant la mission : menu, salon, trajet ──────────────────────────────────
# Les trois morceaux et leurs signaux partagent un motif de quatre notes : ré, fa, mi, la grave.

MOTIF = ((0, 1.5, 0), (1.5, 1.5, 3), (3, 1, 2), (4, 4, -5))  # début, durée, demi-tons depuis la tonique


def motif(at, key, force, stretch=1.0, notes=4, steps=()):
    """`steps` : autres hauteurs sur le même rythme, pour répondre au motif dans un autre accord."""
    return [(at + a * stretch, d * stretch * 0.97, key + (steps[i] if steps else k), force * (1 - 0.06 * i)) for i, (a, d, k) in enumerate(MOTIF[:notes])]


ROUND = {"octave": 0, "sub_level": 0.25}  # basse ronde, audible sur de petites enceintes (le préréglage joue une octave plus bas)
TAPE_SLOW = 0  # rang de « 7.5 ips » : son nom, qui commence par un chiffre, est refusé
def vhs(depth, wow): return [("modulation:vibrato", {"rate": 0.37, "depth": depth, "spread": 0.35}), ("saturation:tape", {"drive": 5.0, "speed": TAPE_SLOW, "wow": wow, "flutter": 0.2, "hiss": 0.06})]


def theme(daw):
    """Menu principal : synthés analogiques fatigués. 40 mesures ; l'arpège et le pouls se taisent de 24 à 40."""
    s = Song(daw, "theme", 72, 160)
    rng = random.Random(7)
    home = ((38, (50, 57, 62, 65)), (34, (50, 58, 62, 65)), (31, (50, 55, 58, 69)), (33, (49, 57, 62, 64)))
    away = ((38, (50, 57, 64, 65)), (36, (48, 57, 60, 65)), (39, (51, 58, 62, 67)), (33, (49, 55, 61, 64)))
    form = home + home + away + away + home  # un accord toutes les deux mesures
    pads, bass, arp, pulse = [], [], [], []
    for i, (root, keys) in enumerate(form):
        t = i * 8
        pads += chord(t, 8, keys, 0.5)
        bass += [(t, 7.6, root, 0.6)] if i % 2 else [(t, 5.5, root, 0.6), (t + 6, 1.8, root + 12, 0.35)]
        if t < 96:
            ladder = [keys[1] + 12, keys[2] + 12, keys[3] + 12, keys[2] + 12]
            for k in range(16):
                if k % 8 in (3, 7) and rng.random() < 0.6:
                    continue
                arp.append((t + k * 0.5, 0.4, ladder[k % 4] + (12 if k % 16 == 10 else 0), 0.8 if k % 4 == 0 else 0.55))
            pulse += [(t + b, 0.3, 58, 0.5 if b % 4 == 0 else 0.32) for b in (0, 2.5, 4, 6.5)] if t >= 32 else []
    call = motif(16, 74, 0.5) + motif(32, 74, 0.6) + motif(48, 74, 0.55, notes=3) + motif(64, 74, 0.6) + motif(80, 77, 0.55)
    organ = motif(96, 62, 0.5, 2) + motif(128, 62, 0.5, 2)
    box = motif(104, 86, 0.32) + motif(120, 86, 0.3, steps=(2, 5, 3, -1)) + motif(148, 86, 0.3, notes=3)
    tape = s.track("Nappe VHS", "factory/warm_pad", pads, -9, -0.15, osc2_detune=17.0, cutoff=900.0, attack=1.4, release=2.6, lfo_rate=0.23, lfo_depth=0.12, lfo_target="cutoff")
    strings = s.track("Cordes usées", synth("preset.vintage_strings"), pads, -17, 0.25, brightness=0.35, attack=1.8, release=2.6)
    sub = s.track("Basse ronde", "factory/sub_bass", bass, -8, **ROUND)
    steps = s.track("Arpège", "factory/pluck", arp, 2, 0.18, osc1_wave="square", osc2_wave="sawtooth", osc2_detune=13.0, cutoff=1500.0, sustain=0.15, release=0.35)
    lead = s.track("Motif", "factory/square_lead", call, -11, -0.08, osc1_wave="triangle", octave=0, cutoff=1800.0, glide=0.09, attack=0.04, release=0.7, lfo_depth=0.05)
    cheap = s.track("Orgue bon marché", acoustic("choice.transistor"), organ, -13, 0.1)
    toy = s.track("Boîte à musique abîmée", acoustic("choice.music_box"), box, 2, 0.35, detune=14.0)
    beat = s.track("Pouls", "factory/kick", pulse, -3)
    dust = s.track("Bande", synth("choice.vinyl"), [(0, 162, 60, 0.4)], -14)
    s.channel("Nappes", [tape, strings], [*vhs(13.0, 0.4), low(1900), hall(0.35, 0.9)], -1)
    s.channel("Grave", [sub, beat], [low(420)])
    gate = s.channel("Arpège", [steps], [low(1100, 1.2), ("chorus", {"mix": 0.4, "rate": 0.3}), ("delay", {"mix": 0.32, "sync": "1/8d", "feedback": 0.45, "tone": 1900.0}), hall(0.3, 0.85)], 2)
    s.automate(f"effect:{gate[0]}/cutoff", [(0, 1000), (32, 1600), (64, 4200), (88, 2200), (96, 1400), (160, 1000)])
    s.channel("Motif", [lead, cheap, toy], [("modulation:vibrato", {"rate": 0.6, "depth": 11.0}), low(3000), ("delay", {"mix": 0.28, "sync": "1/4d", "feedback": 0.42, "tone": 1700.0}), hall(0.45, 0.93)], -1)
    s.channel("Bande", [dust], [high(900)])
    s.finish(-21, True)


def lobby(daw):
    """Salon : lounge d'ascenseur sur un disque abîmé. 40 mesures ; balais et contrebasse se taisent de 16 à 32."""
    s = Song(daw, "lobby", 74, 160)
    rng = random.Random(12)
    swing = lambda x: x + (0.14 if abs(x % 1 - 0.5) < 0.01 else 0)
    ring = ((38, (53, 57, 60, 64)), (31, (53, 58, 62, 69)), (36, (52, 57, 58, 62)), (41, (52, 55, 57, 60)), (34, (50, 57, 62, 65)), (40, (50, 55, 58, 64)), (33, (49, 55, 58, 65)), (38, (53, 57, 60, 64)))
    # Le tour d'accords dérape un demi-ton trop haut la deuxième et la dernière fois.
    slip = (*ring[:6], (39, (50, 55, 58, 65)), (33, (49, 55, 58, 64)))
    ep, bass, brush = [], [], []

    def comp(bar, keys, force):
        for a, d, f in ((0, 1.4, 1.0), (1.5, 0.45, 0.6), (3, 0.8, 0.72)) if bar % 2 == 0 else ((0.5, 1.8, 0.85), (2.5, 1.2, 0.7)):
            if rng.random() < 0.12:
                continue  # le pianiste oublie
            t = bar * 4 + swing(a)
            ep.extend((t + 0.012 * i + rng.uniform(0, 0.02), d, k, force * f * rng.uniform(0.85, 1.05)) for i, k in enumerate(keys))
    for start, turn in ((0, ring), (8, slip), (32, slip)):
        for i, (root, keys) in enumerate(turn):
            bar = start + i
            comp(bar, keys, 0.5)
            t = bar * 4
            bass += [(t, 1.7, root, 0.55), (t + 2, 1.2, root + (7 if root < 38 else -5), 0.42), (t + swing(3.5), 0.4, turn[(i + 1) % 8][0] + 1, 0.3)]
            brush += [(t, 0.3, 36, 0.34), (t + 1, 0.3, 38, 0.3), (t + 2, 0.3, 42, 0.26), (t + 3, 0.3, 38, 0.32), (t + swing(1.5), 0.2, 42, 0.18), (t + swing(3.5), 0.2, 42, 0.2)]
    # Creux : accords tenus, puis le sillon qui saute avant la reprise.
    wide = ((38, ring[0][1]), (34, ring[4][1]), (31, ring[1][1]), (33, ring[6][1]), (38, ring[0][1]), (39, slip[6][1]), (31, ring[1][1]))
    for i, (_, keys) in enumerate(wide):
        ep.extend((64 + i * 8 + 0.05 * k, 6.5, key, 0.42) for k, key in enumerate(keys))
    for i in range(10):
        ep.extend((120 + i * 0.75, 0.5, k, 0.4 - 0.012 * i) for k in ring[6][1])
    tune = [(swing(a) if d < 1 else a, d, k, f) for a, d, k, f in motif(32, 74, 0.5) + motif(40, 74, 0.45, steps=(2, 5, 3, -2)) + motif(48, 74, 0.5) + motif(56, 74, 0.46, steps=(0, 3, 1, -1)) + motif(128, 74, 0.5) + motif(144, 74, 0.46, notes=3)]
    lost = motif(72, 86, 0.4) + motif(88, 86, 0.36, notes=3) + motif(96, 86, 0.36, 1.5)
    rhodes = s.track("Rhodes étouffé", acoustic("choice.electric"), ep, -6, -0.1, hardness=0.25, detune=7.0)
    vibes = s.track("Vibraphone du hall", acoustic("choice.vibraphone"), tune, -10, 0.25, tremolo=0.5, tremolo_rate=4.2)
    toy = s.track("Boîte à musique abîmée", acoustic("choice.music_box"), lost, 0, 0.35, detune=16.0)
    wood = s.track("Contrebasse", acoustic("choice.acoustic_bass"), bass, -8)
    kit = s.track("Balais", acoustic("preset.brush_kit"), brush, -5, 0.1)
    roots = [(i * 4, 4, r, 0.5) for i, (r, _) in enumerate((*ring, *slip))] + [(64 + i * 8, 8, r, 0.6) for i, (r, _) in enumerate(wide)] + [(120, 8, 33, 0.6)] + [(128 + i * 4, 4, r, 0.5) for i, (r, _) in enumerate(slip)]
    floor = s.track("Sous-sol", synth("preset.dark_strings"), [(a, d, k, f) for a, d, k, f in roots] + [(a, d, k + 7, f * 0.7) for a, d, k, f in roots if d == 8], -19, attack=1.2, release=2.2)
    cable = s.track("Câbles", "factory/sub_bass", [(i * 32, 32, k, 0.35) for i, k in enumerate((38, 38, 38, 39, 38))], -20, **ROUND, attack=1.5, release=2.5)
    vinyl = s.track("Craquements", synth("choice.vinyl"), [(0, 162, 60, 0.6)], -9)
    s.channel("Tourne-disque", [rhodes, vibes, toy], [("glitch:bitcrusher", {"bits": 11.0, "sample_rate": 16000.0, "high_cut": 6000.0, "mix": 0.5}), *vhs(17.0, 0.55), high(140), low(1500), hall(0.28, 0.7, 0.6)], 0)
    s.channel("Contrebasse", [wood], [low(900), ("saturation:tape", {"drive": 5.0, "speed": TAPE_SLOW, "wow": 0.3})], -1)
    s.channel("Balais", [kit], [low(4200), ("saturation:tape", {"drive": 6.0, "speed": TAPE_SLOW, "wow": 0.3}), hall(0.16, 0.55)], -1)
    s.channel("Sous-sol", [floor, cable], [low(380), hall(0.4, 0.95)])
    s.channel("Sillon", [vinyl], [high(600), low(6500)])
    s.finish(-21, True)


def transit(daw):
    """Trajet : le véhicule roule vers le lieu. 32 mesures en si, la note du 60 Hz ; le tic régulier n'entre
    qu'à la mesure 16, la tension culmine à la mesure 26 puis retombe pour reboucler."""
    s = Song(daw, "transit", 64, 128)
    rng = random.Random(31)
    roots = (35, 35, 34, 35, 31, 35, 36, 35)  # quatre mesures chacune
    engine = [(i * 16, 16, r, 0.6) for i, r in enumerate(roots)]
    hum = [(0, 128, 35, 0.5), (0, 128, 47, 0.22), (0, 128, 54, 0.12)]
    cluster = [(48, 20, 59, 0.3), (64, 24, 62, 0.32), (80, 26, 61, 0.36), (92, 20, 66, 0.4), (96, 16, 67, 0.34)]
    metal = [(rng.uniform(i * 11, i * 11 + 7), rng.uniform(4, 9), rng.choice((35, 42, 47, 49, 54)), rng.uniform(0.18, 0.34)) for i in range(11)]
    ring = [(9, 6, 47, 0.2), (39, 6, 42, 0.22), (71, 6, 47, 0.24), (101, 6, 48, 0.26)]
    relays = [(t := rng.uniform(1, 62), 0.1, rng.choice((60, 64, 67)), rng.uniform(0.35, 0.75)) for _ in range(16)]
    relays += [(a + 0.11, 0.1, k + 3, f * 0.7) for a, _, k, f in relays[::2]]
    ticks = []
    for b in range(64, 128):
        fade = min(1.0, (b - 60) / 24, (130 - b) / 14)
        ticks += [(b, 0.1, 62, 0.7 * fade)] + ([(b + 0.5, 0.1, 57, 0.42 * fade)] if b % 4 in (1, 3) else []) + ([(b + 0.75, 0.1, 69, 0.36 * fade)] if b % 8 == 6 else [])
    thump = [(b + a, 0.3, 60, f * min(1.0, (b - 60) / 28, (132 - b) / 16)) for b in range(64, 128, 4) for a, f in ((0, 0.55), (0.42, 0.3))]
    fragment = motif(20, 71, 0.36, notes=2) + motif(52, 71, 0.4, notes=3) + motif(84, 71, 0.46, notes=3) + motif(112, 71, 0.34, notes=2)
    motor = s.track("Châssis", "factory/square_lead", engine, -10, osc1_wave="sawtooth", cutoff=170.0, resonance=1.2, octave=0, sub_level=0.4, filter_amount=0.0, glide=0.6, attack=0.9, release=1.4, lfo_depth=0.0)
    mains = s.track("Secteur 60 Hz", synth("preset.halo_pad"), hum, -17, attack=1.5, release=2.0)
    coil = s.track("Bobine", "factory/sub_bass", [(0, 128, 35, 0.5)], -15, **ROUND, attack=1.5, release=2.0)
    plates = s.track("Tôles", synth("preset.bowed_metal"), metal, -8, 0.35)
    frame = s.track("Longeron", acoustic("choice.church_bell"), ring, -13, -0.4)
    relay = s.track("Relais", "factory/rim", relays, 2, 0.5, tune=5.0)
    clock = s.track("Tic", "factory/rim", ticks, 1, -0.3, tune=-4.0)
    heart = s.track("Pouls", "factory/kick", thump, -4)
    choir = s.track("Tension", synth("preset.dark_strings"), cluster, -25, attack=4.0, release=4.0)
    lead = s.track("Motif", acoustic("choice.transistor"), fragment, -20, 0.1)
    s.channel("Moteur", [motor, coil], [("modulation:tremolo", {"sync": True, "division": "1/8", "depth": 0.35}), ("drive", {"drive": 6.0, "mix": 0.4}), low(300)])
    s.channel("Secteur", [mains], [("saturation:tape", {"drive": 5.0, "wow": 0.1, "hiss": 0.1}), low(900)])
    s.channel("Tableau électrique", [relay, clock], [low(4200), ("delay", {"mix": 0.16, "sync": "free", "time": 0.19, "feedback": 0.35, "tone": 1800.0}), hall(0.22, 0.5)], 3)
    s.channel("Carcasse", [plates, frame], [low(2400), ("delay", {"mix": 0.3, "sync": "free", "time": 0.63, "feedback": 0.5, "tone": 1500.0}), hall(0.5, 0.94)])
    s.channel("Pouls", [heart], [low(170)])
    rise = s.channel("Appréhension", [choir, lead], [low(500), *vhs(10.0, 0.35), hall(0.5, 0.95)])
    s.automate(f"effect:{rise[0]}/cutoff", [(0, 900), (40, 900), (104, 3400), (122, 1000), (128, 900)])
    s.finish(-23, True)


# ── Fonds : ce que l'on entend quand rien ne se passe ───────────────────────

def drones(s, keys, step, volume=-10):
    return s.track("Bourdon", "factory/sub_bass", [(i * step, step, k, 0.5) for i, k in enumerate(keys)], volume, cutoff=300.0)


def far(rng, beats, count, keys, force=(0.12, 0.3), length=(2, 6)):
    return [(rng.uniform(1, beats - 8), rng.uniform(*length), rng.choice(keys), rng.uniform(*force)) for _ in range(count)]


def industrial(daw):
    s = Song(daw, "amb_industrial", 60, 56)
    rng = random.Random(4)
    hum = drones(s, (26, 26, 25, 27), 14)
    wind = s.track("Conduits", synth("choice.wind"), [(0, 56, 48, 0.4)], -15)
    metal = s.track("Structure", synth("preset.fm_metal"), far(rng, 56, 7, (31, 34, 38, 43, 46)), -17, -0.3)
    groan = s.track("Tôles", synth("preset.bowed_metal"), far(rng, 56, 5, (33, 38, 40, 45), (0.15, 0.3), (5, 9)), -14, 0.3)
    bell = s.track("Cuve", acoustic("choice.church_bell"), far(rng, 56, 3, (36, 41), (0.08, 0.16)), -20)
    s.channel("Machines mortes", [hum, wind], [low(900), hall(0.25)])
    s.channel("Échos", [metal, groan, bell], [low(2200), ("delay", {"mix": 0.3, "sync": "free", "time": 0.71, "feedback": 0.5, "tone": 1800.0}), hall(0.7, 0.98)])
    s.finish(-29, True)


def office(daw):
    s = Song(daw, "amb_office", 60, 56)
    rng = random.Random(9)
    hum = drones(s, (28, 28, 28, 27), 14, -13)
    neon = s.track("Néons", synth("preset.glass_harmonica"), [(0, 28, 83, 0.12), (28, 28, 83, 0.1), (14, 20, 71, 0.08)], -23, 0.2)
    air = s.track("Ventilation", synth("choice.wind"), [(0, 56, 40, 0.3)], -16)
    keys = s.track("Souvenir", acoustic("choice.felt"), [(9, 5, 64, 0.16), (10.5, 5, 71, 0.13), (12, 5, 67, 0.12), (37, 5, 64, 0.15), (38.5, 6, 72, 0.12)], -13, -0.35)
    knock = s.track("Tuyaux", acoustic("choice.temple_blocks"), far(rng, 56, 5, (36, 38, 41), (0.08, 0.2), (0.3, 0.5)), -18, 0.5)
    s.channel("Bâtiment", [hum, air, neon], [low(1500), hall(0.2, 0.7)])
    s.channel("Étages", [keys, knock], [low(1100), hall(0.75, 0.96, 0.7)])
    s.finish(-31, True)


def hallways(daw):
    # La musique d'ambiance d'un centre commercial qui n'a jamais été coupée, dix fois trop lente.
    s = Song(daw, "amb_public", 46, 48)
    chords = ((53, 57, 60, 64), (50, 53, 57, 60), (55, 58, 62, 65), (48, 52, 58, 62), (53, 57, 60, 67), (49, 52, 55, 58))
    ep = s.track("Piano électrique", acoustic("choice.wurlitzer"), sum((chord(i * 8, 7.5, c, 0.3) for i, c in enumerate(chords)), []), -10)
    tune = s.track("Air de magasin", acoustic("choice.vibraphone"), [(2, 1.5, 72, 0.3), (3.5, 1.5, 76, 0.28), (5, 3, 74, 0.26), (10, 2, 69, 0.28), (12, 4, 72, 0.26), (18, 1.5, 70, 0.28), (19.5, 4, 74, 0.26),
                                                                      (26, 3, 67, 0.26), (34, 1.5, 72, 0.3), (35.5, 1.5, 76, 0.28), (37, 4, 79, 0.24), (42, 4, 73, 0.24)], -12, 0.15)
    hum = drones(s, (29, 26, 24), 16, -18)
    air = s.track("Verrière", synth("choice.wind"), [(0, 48, 45, 0.35)], -17)
    s.channel("Haut-parleurs", [ep, tune], [high(260), low(1300), ("modulation:vibrato", {}), ("saturation:tape", {}), hall(0.8, 0.98, 0.6)], -2)
    s.channel("Volume vide", [hum, air], [low(1100), hall(0.3)])
    s.finish(-30, True)


def sterile(daw):
    s = Song(daw, "amb_lab", 60, 56)
    rng = random.Random(21)
    hum = drones(s, (24, 24, 30, 24), 14, -14)
    tone = s.track("Champ", synth("preset.halo_pad"), [(0, 28, 42, 0.25), (28, 28, 41, 0.25), (14, 28, 54, 0.14)], -16)
    glass = s.track("Verrerie", acoustic("choice.crotales"), far(rng, 56, 6, (84, 86, 90, 91), (0.05, 0.13)), -20, 0.4)
    grain = s.track("Données", synth("preset.frozen_texture"), [(6, 14, 60, 0.18), (34, 14, 54, 0.18)], -19, -0.4)
    s.channel("Installation", [hum, tone], [low(1200), hall(0.4)])
    s.channel("Résidus", [glass, grain], [low(5200), ("delay", {"mix": 0.35, "sync": "free", "time": 0.93, "feedback": 0.55, "tone": 2600.0}), hall(0.7, 0.97)])
    s.finish(-31, True)


# ── Couches : montent avec la menace, par-dessus le fond ────────────────────

def tension(daw):
    s = Song(daw, "tension", 60, 32)
    strings = s.track("Cordes", acoustic("choice.tremolo_strings"), [(0, 16, 50, 0.35), (0, 16, 51, 0.3), (16, 16, 49, 0.35), (16, 16, 50, 0.3)], -9)
    bass = s.track("Contrebasses", acoustic("choice.double_basses"), [(0, 8, 26, 0.5), (8, 8, 27, 0.5), (16, 8, 26, 0.5), (24, 8, 25, 0.5)], -7)
    dark = s.track("Lames", synth("preset.dark_strings"), [(4, 6, 75, 0.2), (12, 5, 74, 0.2), (20, 6, 76, 0.2), (27, 5, 74, 0.2)], -18, 0.3)
    heart = s.track("Battement", "factory/kick", sum(([(b, 0.3, 60, 0.6), (b + 0.32, 0.3, 58, 0.4)] for b in range(32)), []), 0)
    s.channel("Cordes", [strings, bass, dark], [low(1700), hall(0.45)])
    s.channel("Battement", [heart], [low(160), hall(0.12, 0.6)])
    s.finish(-24, True)


def chase(daw):
    s = Song(daw, "chase", 132, 64)
    rng = random.Random(3)
    line = (26, 26, 27, 26, 26, 29, 27, 26)
    run = [(i * 0.5, 0.45, line[(i // 2) % 8] + (12 if i % 2 else 0) + (1 if i // 64 else 0), 0.85 if i % 4 == 0 else 0.6) for i in range(128)]
    basses = s.track("Ostinato", acoustic("choice.spiccato"), run, -6)
    sub = s.track("Basse", synth("preset.growl_bass"), [(i * 4, 3.8, 26 + (0, 1, 0, 3)[i % 4], 0.6) for i in range(16)], -13)
    drums = s.track("Tambours", "factory/tom", sum(([(b, 0.4, 36, 0.95), (b + 1.5, 0.4, 41, 0.6), (b + 2, 0.4, 36, 0.8), (b + 2.75, 0.3, 43, 0.5), (b + 3.5, 0.3, 40, 0.65)] for b in range(0, 64, 4)), []), -6)
    kick = s.track("Choc", "factory/kick", [(b, 0.4, 60, 0.9) for b in range(0, 64, 2)], -8)
    iron = s.track("Ferraille", synth("preset.fm_metal"), [(b + rng.choice((1, 3)), 0.6, rng.choice((55, 61, 66)), rng.uniform(0.3, 0.55)) for b in range(0, 64, 4)], -14, 0.35)
    shriek = s.track("Glissés", acoustic("choice.tremolo_strings"), sum((chord(b, 7.5, (74 + d, 75 + d, 80 + d), 0.45) for b, d in ((0, 0), (16, 1), (32, 2), (48, 3))), []), -14, -0.2)
    s.channel("Cordes", [basses, shriek, sub], [("drive", {"drive": 8.0, "mix": 0.4}), hall(0.2, 0.7)])
    s.channel("Percussions", [drums, kick, iron], [hall(0.3, 0.75)])
    s.finish(-18, True)


# ── Signaux ─────────────────────────────────────────────────────────────────

def join(daw):
    """Un joueur entre au salon : un relais colle, une note grave."""
    s = Song(daw, "sting_join", 120, 2)
    relay = s.track("Relais", "factory/rim", [(0, 0.1, 64, 0.9), (0.09, 0.1, 57, 0.6)], -8, tune=4.0)
    tone = s.track("Note", acoustic("choice.electric"), [(0.12, 1.3, 50, 0.7), (0.12, 1.3, 57, 0.35)], -5, hardness=0.3)
    sub = s.track("Grave", "factory/sub_bass", [(0.12, 0.9, 38, 0.6)], -9, **ROUND, release=0.3)
    s.channel("Signal", [relay, tone, sub], [low(3200), hall(0.14, 0.4)])
    s.finish(-22, False, 1.4)


def launch(daw):
    """Départ : la bande s'arrête, l'accord du menu s'effondre, puis un choc très grave."""
    s = Song(daw, "sting_launch", 60, 4)
    fall = dict(osc1_wave="sawtooth", octave=0, sub_level=0.2, cutoff=2600.0, filter_amount=0.0, legato=True, level=0.45, attack=0.01, release=0.25, lfo_depth=0.0)
    voices = [s.track(f"Bande {i + 1}", "factory/square_lead", [(0, 0.42, k, 0.7), (0.38, 1.05, k - 36, 0.7)], -13, p, glide=g, **fall) for i, (k, p, g) in enumerate(((62, -0.3, 0.5), (69, 0.0, 0.55), (77, 0.3, 0.6)))]
    clicks = s.track("Mécanisme", "factory/rim", [(0, 0.1, 66, 0.8), (0.42, 0.1, 58, 0.5), (0.72, 0.1, 54, 0.45), (1.12, 0.1, 50, 0.4)], -13, 0.2)
    deep = s.track("Fond", "factory/sub_bass", [(1.4, 1.9, 38, 0.9)], -3, octave=0, sub_level=0.6, release=0.8)
    hit = s.track("Choc", "factory/kick", [(1.4, 0.5, 55, 0.9)], -4)
    iron = s.track("Cuve", acoustic("choice.church_bell"), [(1.4, 2.4, 38, 0.4)], -13)
    stop = s.channel("Bande", [*voices, clicks], [low(3600), ("saturation:tape", {"drive": 7.0, "wow": 0.4}), hall(0.18, 0.6)])
    s.automate(f"effect:{stop[0]}/cutoff", [(0, 3600), (0.4, 3000), (1.4, 260), (4, 260)])
    s.channel("Impact", [deep, hit, iron], [low(900), hall(0.3, 0.9)])
    s.finish(-18, False, 3.9)


def quota(daw):
    s = Song(daw, "sting_quota", 84, 8)
    bell = s.track("Cloches", acoustic("choice.tubular_bells"), [(0, 5, 62, 0.6), (1, 5, 69, 0.55), (2, 6, 74, 0.6)], -8)
    pad = s.track("Accord", synth("preset.halo_pad"), chord(0, 7, (50, 57, 62, 66), 0.4), -12)
    s.channel("Signal", [bell, pad], [hall(0.5)])
    s.finish(-19, False)


def spotted(daw):
    s = Song(daw, "sting_spotted", 120, 6)
    hit = s.track("Choc", "factory/kick", [(0, 0.5, 57, 1.0)], -4)
    boom = s.track("Impact", synth("choice.impact"), [(0, 3, 36, 0.9)], -8)
    strings = s.track("Cordes", acoustic("choice.tremolo_strings"), chord(0, 3.4, (73, 74, 79, 80), 0.9), -6)
    metal = s.track("Lame", synth("preset.fm_metal"), [(0, 3, 50, 0.8), (0.1, 3, 57, 0.6)], -10)
    s.channel("Sursaut", [hit, boom, strings, metal], [("drive", {"drive": 6.0, "mix": 0.3}), hall(0.35, 0.85)])
    s.finish(-17, False)


def win(daw):
    s = Song(daw, "win", 66, 16)
    piano = s.track("Piano", acoustic("choice.felt"), [(0, 4, 50, 0.5), (0, 4, 57, 0.4), (1, 3, 66, 0.45), (2, 3, 69, 0.45), (4, 4, 55, 0.5), (4, 4, 62, 0.4), (5, 3, 71, 0.45), (6, 3, 74, 0.5),
                                                          (8, 4, 57, 0.45), (8, 4, 61, 0.4), (9, 3, 69, 0.45), (10, 2, 73, 0.4), (12, 6, 50, 0.5), (12, 6, 62, 0.4), (12.5, 6, 66, 0.42), (13, 6, 74, 0.45)], -6)
    choir = s.track("Chœur", acoustic("choice.ooh_choir"), chord(0, 4, (62, 66), 0.3) + chord(4, 4, (62, 67), 0.3) + chord(8, 4, (61, 64), 0.3) + chord(12, 5, (62, 66, 69), 0.32), -14)
    s.channel("Retour", [piano, choir], [low(4500), hall(0.5)])
    s.finish(-20, False)


def lose(daw):
    s = Song(daw, "lose", 52, 12)
    piano = s.track("Piano", acoustic("choice.prepared"), [(0, 4, 38, 0.6), (2, 3, 65, 0.4), (3, 3, 64, 0.36), (5, 4, 34, 0.5), (6, 4, 61, 0.34), (8, 5, 26, 0.6)], -6)
    strings = s.track("Cordes", synth("preset.dark_strings"), chord(0, 5, (38, 45, 53), 0.4) + chord(5, 6, (34, 41, 49), 0.4), -9)
    ghost = s.track("Souffle", synth("choice.ghost"), [(4, 6, 48, 0.3)], -18)
    s.channel("Extinction", [piano, strings, ghost], [low(2200), hall(0.6, 0.97)])
    s.finish(-20, False)


SONGS = {"theme": theme, "lobby": lobby, "transit": transit, "sting_join": join, "sting_launch": launch, "amb_industrial": industrial, "amb_office": office, "amb_public": hallways, "amb_lab": sterile,
         "tension": tension, "chase": chase, "sting_quota": quota, "sting_spotted": spotted, "win": win, "lose": lose}

if __name__ == "__main__":
    with Daw() as studio:
        for song in sys.argv[1:] or SONGS:
            SONGS[song](studio)
