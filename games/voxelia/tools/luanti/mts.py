"""Lecture des schémas `.mts` de Luanti et conversion en structures de Voxelia."""
import struct
import zlib
from pathlib import Path


def read(path: Path):
    """Rend (taille, noms, contenus, probabilités, orientations) ; indice = z·(sy·sx) + y·sx + x."""
    data = path.read_bytes()
    if data[:4] != b"MTSM":
        raise ValueError(f"{path} : pas un schéma")
    version, sx, sy, sz = struct.unpack_from(">4H", data, 4)
    pos = 12
    slices = [127] * sy
    if version >= 3:
        slices = [b & 0x7F for b in data[pos:pos + sy]]
        pos += sy
    count, = struct.unpack_from(">H", data, pos)
    pos += 2
    names = []
    for _ in range(count):
        size, = struct.unpack_from(">H", data, pos)
        names.append(data[pos + 2:pos + 2 + size].decode())
        pos += 2 + size
    raw = zlib.decompress(data[pos:])
    n = sx * sy * sz
    content = struct.unpack_from(f">{n}H", raw)
    prob = [b & 0x7F for b in raw[2 * n:3 * n]] if version >= 4 else [127 if b else 0 for b in raw[2 * n:3 * n]]
    return (sx, sy, sz), names, content, prob, raw[3 * n:4 * n], slices
