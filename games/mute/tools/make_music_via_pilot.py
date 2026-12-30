#!/usr/bin/env python3
"""Crée les morceaux de MUTE dans DAW via pilot : enregistre les projets .sounddb dans
assets/projects/daw AVANT d'exporter les mix WAV dans assets/exports/wav."""
import json, os, subprocess, sys

ROOT = "/home/clement/Documents/Projects_C_Cpp/apps-lib"
PILOT = f"{ROOT}/build/host/release/bin/pilot"
PROJECTS = f"{ROOT}/games/mute/assets/projects/daw"
OUT = f"{ROOT}/games/mute/assets/exports/wav"
os.makedirs(PROJECTS, exist_ok=True)
os.makedirs(OUT, exist_ok=True)

def call(method, params=None, timeout=120):
    cmd = [PILOT, f"--timeout={timeout}", "call", "daw", method]
    if params is not None:
        cmd.append(json.dumps(params, ensure_ascii=False))
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"{method} failed: {r.stderr.strip()} {r.stdout[:500]}")
    try:
        return json.loads(r.stdout) if r.stdout.strip() else {}
    except json.JSONDecodeError:
        return {"raw": r.stdout}

def new_song(title, tempo, beats, bpb=4, unit=4, loop=True):
    call("document.new", {"content": "empty"})
    call("project.set", {"title": title, "tempo": tempo, "beats_per_bar": bpb, "beat_unit": unit,
                         "loop": loop, "loop_start": 0, "loop_end": beats})

def track(name, preset, volume=None, pan=None, params=None):
    p = {"kind": "instrument", "name": name, "preset": preset}
    if volume is not None: p["volume"] = volume
    if pan is not None: p["pan"] = pan
    if params: p["params"] = params
    return call("track.add", p)["id"]

def notes(tid, ns, start=0.0, name="Motif"):
    # ns : [start, length, midi, velocity, pan]
    call("clip.add", {"track": tid, "start": start, "name": name,
                      "notes": [[float(a), float(b), int(c), float(d), float(e)] for a, b, c, d, e in ns]})

def channel(name, tracks, volume=None, pan=None, effects=None):
    p = {"name": name, "tracks": tracks}
    if volume is not None: p["volume"] = volume
    if pan is not None: p["pan"] = pan
    ch = call("channel.add", p)["id"]
    for etype, eparams in (effects or []):
        call("effect.add", {"channel": ch, "type": etype, "params": eparams})
    return ch

def master_fx(effects):
    for etype, eparams in effects:
        call("effect.add", {"channel": 0, "type": etype, "params": eparams})

def finish(name, seconds, gain=8):
    sd = f"{PROJECTS}/{name}.sounddb"
    wav = f"{OUT}/{name}.wav"
    call("document.save", {"path": sd, "overwrite": True})
    res = call("document.export", {"path": wav, "sample_rate": 48000, "overwrite": True, "limiter": True, "gain_db": gain}, timeout=300)
    print(name, res)

# ── 1. facility_ambience : nappe industrielle sombre, 32 s ───────────────────
new_song("MUTE — Facility Ambience", 60, 32)
t_drone = track("Sub drone", "factory/sub_bass", volume="-7 dB",
                params={"cutoff": 420.0, "resonance": 1.1})
notes(t_drone, [(0, 16, 26, 0.55, 0.0), (0, 16, 33, 0.25, 0.0),
                (16, 16, 26, 0.55, 0.0), (16, 16, 34, 0.22, 0.0)], name="Grondement")
t_pad = track("Deep pad", "factory/warm_pad", volume="-10 dB", params={"attack": 2.5, "release": 3.0})
notes(t_pad, [(0, 8, 50, 0.34, -0.25), (0, 8, 57, 0.30, 0.25), (0, 8, 65, 0.26, 0.0),
              (8, 8, 46, 0.34, -0.2), (8, 8, 53, 0.30, 0.2), (8, 8, 62, 0.26, 0.0),
              (16, 8, 43, 0.34, -0.15), (16, 8, 50, 0.30, 0.15), (16, 8, 58, 0.26, 0.0),
              (24, 8, 45, 0.32, -0.2), (24, 8, 52, 0.28, 0.2), (24, 8, 61, 0.24, 0.0)], name="Accords")
t_glass = track("Glass texture", "factory/glass_pad", volume="-14 dB", pan=0.2)
notes(t_glass, [(2, 4, 74, 0.30, -0.5), (7, 5, 77, 0.24, 0.4), (13, 4, 81, 0.22, 0.6),
                (18, 5, 76, 0.24, -0.3), (24, 4, 79, 0.20, 0.5), (29, 3, 84, 0.18, -0.5)], name="Reflets")
t_pulse = track("Distant pulse", "factory/kick", volume="-17 dB", params={"drum_decay": 0.8})
notes(t_pulse, [(0, 0.5, 36, 0.34, 0.0), (4, 0.5, 36, 0.26, 0.0), (8, 0.5, 36, 0.30, 0.0),
                (12, 0.5, 36, 0.22, 0.0), (16, 0.5, 36, 0.32, 0.0), (20, 0.5, 36, 0.24, 0.0),
                (24, 0.5, 36, 0.30, 0.0), (28, 0.5, 36, 0.22, 0.0)], name="Pulsation")
channel("Drone & nappes", [t_drone, t_pad], volume="-3 dB",
        effects=[("filter", {"filter_type": "lowpass", "cutoff": 2600.0, "resonance": 0.8}),
                 ("reverb", {"mix": 0.42, "room_size": 0.88, "damping": 0.45, "pre_delay": 0.03})])
channel("Textures", [t_glass, t_pulse], volume="-5 dB",
        effects=[("delay", {"mix": 0.35, "sync": "1/4", "feedback": 0.48, "tone": 5200.0, "ping_pong": True}),
                 ("reverb", {"mix": 0.35, "room_size": 0.92, "damping": 0.5})])
master_fx([("limiter", {"ceiling": -1.5, "release": 0.25})])
finish("facility_ambience", 32)

# ── 2. stinger_quota : validation du quota, 4 s ─────────────────────────────
new_song("MUTE — Stinger Quota", 120, 8)
t_bell = track("Bell arpeggio", "factory/glass_pad", volume="-6 dB")
notes(t_bell, [(0, 2.0, 74, 0.8, -0.3), (0.5, 2.0, 77, 0.72, 0.3), (1.0, 2.0, 81, 0.74, -0.15),
               (1.5, 3.0, 86, 0.8, 0.15), (3.0, 3.0, 89, 0.55, 0.0)], name="Validation")
t_chord = track("Warm resolution", "factory/warm_pad", volume="-10 dB")
notes(t_chord, [(0, 8, 50, 0.5, -0.2), (0, 8, 57, 0.45, 0.2), (0, 8, 62, 0.42, 0.0), (0, 8, 65, 0.4, 0.0)], name="Accord")
t_sub = track("Sub", "factory/sub_bass", volume="-9 dB")
notes(t_sub, [(0, 4, 38, 0.5, 0.0)], name="Basse")
channel("Stinger", [t_bell, t_chord, t_sub], volume="-3 dB",
        effects=[("reverb", {"mix": 0.38, "room_size": 0.8, "damping": 0.35})])
master_fx([("limiter", {"ceiling": -1.0, "release": 0.15})])
finish("stinger_quota", 4, gain=7)

# ── 3. stinger_alert : alerte critique, 3.4 s ───────────────────────────────
new_song("MUTE — Stinger Alert", 140, 8)
t_growl = track("Growl", "factory/acid_bass", volume="-5 dB", params={"cutoff": 650.0, "resonance": 2.2})
notes(t_growl, [(0, 2, 26, 0.9, 0.0), (2, 1, 27, 0.9, 0.0), (3, 2, 26, 0.85, 0.0), (5, 3, 25, 0.8, 0.0)], name="Grondement")
t_metal = track("Metal stab", "factory/glass_pad", volume="-8 dB")
notes(t_metal, [(0, 1, 86, 0.8, -0.4), (1, 1, 82, 0.7, 0.4), (3, 1, 87, 0.8, -0.2),
                (5, 1, 83, 0.7, 0.2), (6, 2, 88, 0.65, 0.0)], name="Lames")
t_hit = track("Impact", "factory/kick", volume="-6 dB", params={"drum_decay": 0.9})
notes(t_hit, [(0, 0.5, 36, 0.95, 0.0), (4, 0.5, 36, 0.85, 0.0)], name="Choc")
channel("Menace", [t_growl, t_metal, t_hit], volume="-2 dB",
        effects=[("drive", {"drive": 0.45, "mix": 0.6}),
                 ("reverb", {"mix": 0.22, "room_size": 0.75, "damping": 0.55})])
master_fx([("limiter", {"ceiling": -0.8, "release": 0.1})])
finish("stinger_alert", 3, gain=10)

# ── 4. lobby_theme : attente calme et froide, 22.9 s ────────────────────────
new_song("MUTE — Lobby Theme", 84, 32)
t_lpad = track("Pad froid", "factory/warm_pad", volume="-11 dB", params={"attack": 1.2, "release": 2.0})
notes(t_lpad, [(0, 8, 50, 0.34, -0.25), (0, 8, 57, 0.30, 0.25), (0, 8, 62, 0.28, 0.0), (0, 8, 65, 0.24, 0.0),
               (8, 8, 46, 0.34, -0.2), (8, 8, 53, 0.30, 0.2), (8, 8, 58, 0.28, 0.0), (8, 8, 62, 0.24, 0.0),
               (16, 8, 41, 0.34, -0.2), (16, 8, 48, 0.30, 0.2), (16, 8, 53, 0.28, 0.0), (16, 8, 57, 0.24, 0.0),
               (24, 8, 48, 0.34, -0.2), (24, 8, 55, 0.30, 0.2), (24, 8, 60, 0.28, 0.0), (24, 8, 64, 0.24, 0.0)], name="Nappe")
t_arp = track("Arpege", "factory/pluck", volume="-12 dB", params={"decay": 0.35, "cutoff": 1800.0})
arp = []
roots = [62, 65, 69, 72, 65, 69, 74, 77, 69, 72, 77, 81, 72, 76, 79, 84]
for i, key in enumerate(roots):
    arp.append((i * 0.5, 0.45, key, 0.42 if i % 2 == 0 else 0.32, -0.35 if i % 2 == 0 else 0.35))
    arp.append((16 + i * 0.5, 0.45, key - 12 if key > 70 else key, 0.28, 0.3 if i % 2 == 0 else -0.3))
notes(t_arp, arp, name="Arpege")
t_lsub = track("Sub", "factory/sub_bass", volume="-12 dB")
notes(t_lsub, [(0, 8, 38, 0.45, 0.0), (8, 8, 34, 0.42, 0.0), (16, 8, 29, 0.44, 0.0), (24, 8, 36, 0.42, 0.0)], name="Fond")
t_lkick = track("Pouls", "factory/kick", volume="-19 dB")
notes(t_lkick, [(0, 0.4, 36, 0.3, 0.0), (8, 0.4, 36, 0.25, 0.0), (16, 0.4, 36, 0.3, 0.0), (24, 0.4, 36, 0.25, 0.0)], name="Battement")
channel("Nappes", [t_lpad, t_lsub], volume="-4 dB",
        effects=[("reverb", {"mix": 0.35, "room_size": 0.82, "damping": 0.45})])
channel("Arpege", [t_arp, t_lkick], volume="-5 dB",
        effects=[("delay", {"mix": 0.3, "sync": "1/8", "feedback": 0.42, "tone": 6000.0, "ping_pong": True}),
                 ("reverb", {"mix": 0.25, "room_size": 0.8, "damping": 0.4})])
master_fx([("limiter", {"ceiling": -1.2, "release": 0.2})])
finish("lobby_theme", 23, gain=9)
print("OK")
