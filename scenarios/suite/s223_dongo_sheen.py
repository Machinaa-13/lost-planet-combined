r"""Dead3 2026-12-22 (parity s223-WC03): the s223 tutorial Dongo's shell sheen. LP1's Akrid sheen on s223 is its
reflection only (no attr-8 specular lights there) of LP1's live room cube; ours (lp1_akspec.py: LP1's words 16..19 +
the neutral cube) read 6-24 % darker at LP1's spot and facing. lp1_akglow.cpp: [LP1Look] AkridEnvScale (default
s223:2) multiplies the env power word (material +0x3C, file 1.0) on that stage. Same pose (work\scratch\dead3\
sheen_var.py): far / near / side luma x1 57.9 / 58.5 / 34.6, x2 68.3 / 70.9 / 45.2, LP1 61.8 / 77.1 / 42.0.
  1. fresh s223, the squad's way to s1 (_squad3): the tutorial Dongo is up.
  2. every one of its materials has env power 2.5 (LP1's file 1.0 x 2.5).
Hive8 2026-12-22: with LP1's specular mask on the Dongo (lp1_akspec.py; LP2's was plain white) and LP1's light the match
is x2.5 (s223/09:2.5): far / near / side 56 / 60 / 37, LP1 62 / 77 / 42 (work\scratch\hive6\dongo_n3.jpg).
Paint2 2026-12-22: with LP1's per-vertex shade on the Dongo too (lp1_akspec.py carry_shade) x2.5 reads 44 / 47 / 33;
x3.5 54 / 57 / 39, x4.25 61 / 64 / 45, x5 67 / 71 / 50: now x4.25 (s223/09:4.25; needs the shaded ak09.mod)."""
NAME = "s223 tutorial Dongo: LP1's brighter reflection on s223 (env power x4.25)"
NEEDS = None
TAGS = ("s223", "dongo_sheen")
XFAIL = None

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    Q.start(s)
    fl = Q.Flags(s)
    Q.walk(s, Q.TO_S1, fl)
    us = []
    for _ in range(20):
        us = [u for u in s.units("--kind", "all", "--raw", "--limit", "0") if u["class"] == "uAk09"]
        if us:
            break
        s.sleep(0.5)
    s.check("1. the tutorial Dongo is up", bool(us))
    if not us:
        return
    s.sleep(1.0)
    a = int(us[0]["addr"], 16)
    mp = s.read("@0x%X+0x124:u32" % a)
    n = s.read("@0x%X+0x128:u32" % a) or 0
    env = [s.read("@0x%X+0x3C:f32" % s.read("@0x%X+0x%X:u32" % (mp, 4 * i))) for i in range(min(n, 16))]
    s.number("env_power", env)
    s.check("2. every material's env power is 4.25 (LP1's 1.0 x AkridEnvScale s223/09:4.25)",
            bool(env) and all(e is not None and abs(e - 4.25) < 0.01 for e in env), env=env)
