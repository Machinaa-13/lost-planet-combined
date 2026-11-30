r"""LP1 door sounds (Gait 2026-11-08): LP1's own SE banks of s223's doors, for the DLL's door sound / light port
(work\dll\src\lp1\lp1_doorsfx.cpp).

    python work\lp1-port\lp1_doorsfx.py [--out <game copy>\nativePC\lpc]       (default: game\LP2\nativePC\lpc)

LP2's uOm8317 (uOm8317::vfunc_53 0x00D0CE60) is LP1's door logic (0x0087CF70) without LP1's sound and light calls;
our gate uOm8318 is our own scenery stand-in. LP1 plays, per door unit (sSe 0x009AE9F0(0)):
  request 12  the motor (0x0068D550 start at the door, 0x0068BFA0, stopped with 0x0068C070 when the motion ends)
  request 13  the end clunk (0x0068D550 when it is fully open / shut)
Banks (m00_s220.arc soundN\SE\OM\OM_8317\OM_8317, ...\OM_8318\OM_8318) -> lpc\voice\OM_8317.spc/.srq, OM_8318.spc/.srq,
built with lp1_voice.py's SE bank path (LP1 waves re-encoded, LP1 pitch kept, 2D requests). Each bank gets its own
request group (a new request of the same door bank ends the one before: the clunk ends the motor), not the radio's.
New files only; stdlib only; ~2 s. Stops before a bank when work\STOP exists.
"""
import argparse, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib
import lp1_voice as V

BANKS = [("m00_s220", "OM\\OM_8317\\OM_8317", "OM_8317", 0x7317),
         ("m00_s220", "OM\\OM_8318\\OM_8318", "OM_8318", 0x7318),
         ("m10_s110", "OM\\OM_8300\\OM_8300", "OM_8300", 0x7300),   # Hive2 2026-11-24: s111 iris, request 12 as it shuts
         # Sound10 2026-11-29: LP1's system sounds, for the hint pages (uIdExposition00 0x009590D0: request 1 when a
         # page is drawn and when it is closed, 0 when pages 7 / 8 flip; src\lp1\lp1_hints.cpp)
         ("core_eng", "SYSTEM\\SYSTEM_00\\SYSTEM_00", "SYSTEM_00", 0x7000)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    a = ap.parse_args()
    V.OUT = os.path.join(a.out, "voice")
    man = {"banks": {}}
    for arc, path, name, group in BANKS:
        if os.path.exists(V.STOP):
            print("work\\STOP: stopping before", name)
            break
        V.LINE_GROUP = group
        rows = V.build_se_bank(arc, path, name, man)
        if rows is None:
            print("%s: not found in %s.arc" % (name, arc))
            continue
        print("%s: %d requests -> %s" % (name, len(rows), os.path.join(V.OUT, name + ".srq")))
        for r in rows:
            if not r["silent"]:
                print("   request %2d: %.2f s (kind %s)" % (r["no"], r["seconds"], r["kind"]))
    p = os.path.join(V.OUT, "manifest_doorsfx.json")
    with open(p + ".tmp", "w") as f:
        json.dump(dict(generated_by="work\\lp1-port\\lp1_doorsfx.py (Gait)", **man), f, indent=1)
    os.replace(p + ".tmp", p)


if __name__ == "__main__":
    main()
