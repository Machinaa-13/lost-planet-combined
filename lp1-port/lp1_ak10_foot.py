#!/usr/bin/env python3
r"""Crumble2 2026-11-26: the Green Eye's foot shapes for the NEVEC structures (parity s223-WC05 / OB10).

    python lp1_ak10_foot.py [--out <lpc>]          -> <lpc>\s223\ak10\ak10_foot.json

LP1's uAk10::footEffects (0x007813C0) arms hit shapes 0x27..0x2F / 0x3E during each motion's attack window with attack
entries of the uAk10 parameter block (+0x1128 = 0x00CA1E90, 11 x 0x28 bytes); only entries whose target word (+0x20) has
bit 31 damage a uOm8604. This writes the entries (from LostPlanetDX10.exe) and the shapes (LP1's HIT list
collision\ak\ak10\ak10 in m00_s220.arc, 52 bytes each) for work\dll\src\lp1\lp1_ak10.cpp (FootShapes). Reads only the
player's LP1 files; needs nothing else in --out (temp + replace)."""
import argparse
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib      # noqa: E402
import lp1_ak10   # noqa: E402  (lp1_collision: the HIT list)

ATTACK_ENTRIES, ATTACK_ENTRY_COUNT = 0x00CA1E90, 11
FOOT_SHAPES = tuple(range(0x27, 0x30)) + (0x3E,)


def build():
    pe = mtlib.PE(mtlib.LP1_EXE)
    hit, _ = lp1_ak10.lp1_collision()
    if not hit:
        raise SystemExit(r"no HIT list collision\ak\ak10\ak10 in m00_s220.arc")
    n = struct.unpack_from("<I", hit, 8)[0]
    return {
        "generated_by": r"work\lp1-port\lp1_ak10_foot.py (Crumble2, 2026-11-26)",
        "source": r"LostPlanetDX10.exe 0x%08X + m00_s220.arc collision\ak\ak10\ak10 (LP1, read only)" % ATTACK_ENTRIES,
        "attack_entries": {"addr": "%08X" % ATTACK_ENTRIES, "count": ATTACK_ENTRY_COUNT,
                           "hex": pe.raw(ATTACK_ENTRIES, 0x28 * ATTACK_ENTRY_COUNT).hex()},
        "foot_shapes": [{"index": i, "hex": hit[12 + 52 * i:12 + 52 * (i + 1)].hex()} for i in FOOT_SHAPES if i < n],
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    a = ap.parse_args()
    if os.path.exists(os.path.join(mtlib.WORK, "STOP")):
        print(r"work\STOP present: not starting")
        return
    path = os.path.join(a.out, "s223", "ak10", "ak10_foot.json")
    data = json.dumps(build(), indent=1).encode()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path) and open(path, "rb").read() == data:
        print("same:", path)
        return
    with open(path + ".tmp", "wb") as f:
        f.write(data)
    os.replace(path + ".tmp", path)
    print("written:", path)


if __name__ == "__main__":
    main()
