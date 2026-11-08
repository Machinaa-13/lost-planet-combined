"""LP1 real-time event op 0x18 ("effect n") table -> lpc\\lp1_event_fx.json for the DLL (Stage2, 2026-11-07).

python lp1_event_fx.py [--out <game>\\nativePC\\lpc] [--dry]

Reads LP1's program (source-files\\LP1\\LostPlanetDX10.exe, read-only); writes ONE new generated file (not in git).
The DLL (work\\dll\\src\\lp1\\lp1_stage2.cpp, Lp1EventEffect) reads it.

LP1 uRealEventCtrl::opEffect 0x006A8F30 (op 0x18, one dword n):
  entry = 0x00CBA100 + n * 0x30: f32[3] from (+0), f32[3] to (+0x10), u32 type (+0x20)
  hit = sCollision ray from -> to (FUN_00661930: returns the material, writes the hit point; no hit = 0xFFFFFFFF)
  FUN_0067ECE0(id, material, hit point, direction, 0, 0, 0, 0, 0x12): the shot-hit effect; id by type from a local
    table: type 0 -> 0x040000CD (hit, material bit 0x100 clear) / 0x040000CF (bit set), type 3 -> 0x040000E0 /
    0x040000DF; every other type -> 0x040000CD / 0x040000CF
  playSeByNameAt("WP_COMMON\\WP_COMMON_00\\WP_COMMON_00", request, ctrl, hit point, 0, 1): request 26 for type 3,
    0 for the others
Mission 2 uses it in kind 1 events 1..4 (s124 h7..h10: bursts of fire around the player), 6 (s105 h8: a line of fire
from (61, -16025, -7922) walking towards (-6546, -15840, -10029)), 10 (s105 h9) and 7 / 9 (no Mission 2 zone).
"""
import argparse, json, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
TABLE, STRIDE, COUNT = 0x00CBA100, 0x30, 0x4D     # 77 entries: the highest index any event script uses is 0x4C
SE_BANK = "WP_COMMON_00"
SE_REQ = {3: 26}                                  # others 0
EFFECT_ID = {0: (0x040000CD, 0x040000CF), 3: (0x040000E0, 0x040000DF)}


def table(pe):
    out = []
    for i in range(COUNT):
        b = pe.raw(TABLE + STRIDE * i, STRIDE)
        a = struct.unpack_from("<3f", b, 0)
        z = struct.unpack_from("<3f", b, 0x10)
        t = struct.unpack_from("<I", b, 0x20)[0]
        ids = EFFECT_ID.get(t, EFFECT_ID[0])
        out.append(dict(n=i, start=[round(v, 1) for v in a], end=[round(v, 1) for v in z], type=t,
                        se=dict(bank=SE_BANK, request=SE_REQ.get(t, 0)),
                        lp1_effect=["0x%08X" % ids[0], "0x%08X" % ids[1]]))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    pe = mtlib.PE(mtlib.LP1_EXE)
    j = {"generated_by": "work\\lp1-port\\lp1_event_fx.py (Stage2, 2026-11-07)",
         "source": "LostPlanetDX10.exe 0x00CBA100 (uRealEventCtrl::opEffect 0x006A8F30)",
         "note": "LP1 event op 0x18 'effect n': a ray from start to end, LP1's shot-hit effect at the hit and SE "
                 "WP_COMMON_00 there. Coordinates are LP1 world = ours.",
         "effects": table(pe)}
    print("%d effect entries; types %s" % (len(j["effects"]), sorted({e["type"] for e in j["effects"]})))
    if a.dry:
        return
    p = os.path.join(a.out, "lp1_event_fx.json")
    os.makedirs(a.out, exist_ok=True)
    with open(p + ".tmp", "wb") as f:
        f.write(json.dumps(j, indent=0).encode("utf-8"))
    os.replace(p + ".tmp", p)
    print("wrote", p)


if __name__ == "__main__":
    main()
