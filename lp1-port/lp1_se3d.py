r"""LP1 SE banks as POSITIONAL LP2 banks (Sound, 2026-11-24): LP1 plays its object / unit sounds at a position
(LP1 sSound request 0x0047D070, "type 1 sub 1": door motors, roof pieces, ...); the 2D banks of lp1_voice.py /
lp1_doorsfx.py play them everywhere at one level. This builds the same LP1 waves / programs / splits / pitch as a
3D bank, with lp1_hivesound.py's LP2 template (aArea_1_02's positional BG request 4: +0x15 = 1, own group per
request; Hive2's builder, reused), for the DLL to play with sSound 0x00577060 (res, request, owner, float pos[4], 0,
0) at the unit (src\lp1\lp1_doorsfx.cpp, lp1_objsfx.cpp).

    python work\lp1-port\lp1_se3d.py [--out <game copy>\nativePC\lpc]        (default: game\LP2\nativePC\lpc)

Writes (new files only) lpc\voice\sound\<NAME>P.spc / .srq (package path lpc\voice\sound\<NAME>P) and
manifest_se3d.json there. Stdlib only, a few seconds; stops before a bank when work\STOP exists.
"""
import argparse, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_hivesound as HS  # noqa: E402

SRC1 = os.path.join(mtlib.ROOT, "source-files", "LP1")
STOP = os.path.join(mtlib.WORK, "STOP")
B = chr(92)
# (LP1 archive, LP1 path under soundN\se\, our name): the banks LP1 plays at a unit in M0 / M1
BANKS = [("m00_s220", "OM\\OM_8317\\OM_8317", "OM_8317P"),   # s223 doors (motor 12, clunk 13)
         ("m00_s220", "OM\\OM_8318\\OM_8318", "OM_8318P"),   # s223 end gate
         ("m10_s100", "OM\\om_8601\\om_8601", "OM_8601P"),   # s104 roof pieces (12 fall, 13 land)
         ("m10_s100", "OM\\om_860e\\om_860e", "OM_860EP"),   # s104 knocked props (12)
         ("s104", "EF\\EF_WATER\\EF_WATER", "EF_WATERP"),
         ("m10_s110", "OM\\om_860f\\om_860f", "OM_860FP"),   # s111 hive nests (12)   # s104 water (22: a uAk09 falls into the water)
         # Sound4 2026-11-26: s111 the boss's rocks / pieces break (12, uOm862e::vfunc_63 0x008DF0A0 on stage 0x111);
         # s111 water drips (0, effect s11103's drops landing: uPlanetEffectField::vfunc_35 0x00901F90)
         ("m10_s110", "OM\\OM_8633\\OM_8633", "OM_8633P"),
         ("s111", "EF\\EF_SUITEKI\\EF_SUITEKI", "EF_SUITEKIP"),
         # Map223 2026-12-02 (MissionDiff: LP1 plays them positional, ours 2D): s223's breakables (lp1_break.cpp)
         ("m00_s220", "OM\\OM_8604\\OM_8604", "OM_8604P"),   # NEVEC structures (12 break)
         ("m00_s220", "OM\\OM_863F\\OM_863F", "OM_863FP"),   # glass hatch (12 shatter)
         ("m00_s220", "OM\\OM_8637\\OM_8637", "OM_8637P")]   # catwalk bridges (12 collapse)


def find(arc, path):
    want = ("soundn" + B + "se" + B + path).lower()
    spc = srq = None
    for e in arc.entries:
        if e.name.lower() == want:
            if e.data[:4] == b"SPAC":
                spc = e.data
            elif e.data[:4] == b"SREQ":
                srq = e.data
    return spc, srq


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    a = ap.parse_args()
    out = os.path.join(a.out, "voice", "sound")
    man = {"generated_by": "work\\lp1-port\\lp1_se3d.py (Sound)", "banks": {}}
    arcs = {}
    for arcname, path, name in BANKS:
        if os.path.exists(STOP):
            print("work\\STOP: stopping before", name)
            break
        if arcname not in arcs:
            arcs[arcname] = mtlib.Arc(os.path.join(SRC1, arcname + ".arc"))
        arc = arcs[arcname]
        spc, srq = find(arc, path)
        if spc is None or srq is None:
            print("%s: %s not in %s.arc" % (name, path, arcname))
            continue
        old = HS.lp1_bank
        HS.lp1_bank = lambda _arc, _name, s=spc, q=srq: (s, q)   # Hive2's builder, our LP1 path
        try:
            m = {}
            # Loop 2026-11-29: LP1's own loop points only (these are one-shots; a whole-wave loop never ended)
            p = HS.build_bank("voice", arc, name, out, m, zone_loops=False)
        finally:
            HS.lp1_bank = old
        man["banks"][name] = dict(m.get("se_banks", {}).get(name, {}), lp1=path, arc=arcname, package=p)
        print("%s: %s -> %s (%d requests)" % (name, path, p, len(man["banks"][name].get("requests", []))))
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, "manifest_se3d.json.tmp"), "w") as f:
        json.dump(man, f, indent=1)
    os.replace(os.path.join(out, "manifest_se3d.json.tmp"), os.path.join(out, "manifest_se3d.json"))


if __name__ == "__main__":
    main()
