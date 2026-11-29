r"""Squad8 2026-11-28: the squad members' LP1 hand signals. Their scripts say CMD B 0x11..0x16 = requestAction(2, n); LP1
uHm41's mode-2 handler 0x0082AC30 plays hm04 bank-3 motions there (0x10 a random idle 0x310..0x314, 0x11 0x319,
0x12 / 0x13 / 0x14 0x31A / 0x31B / 0x31C busy until they end, 0x15 0x31C held, 0x16 0x31C on). Sound8 plays their
sounds; now the bodies play LP1's motions too (0x10's idle only with [LP1Test] SquadHandSignals=2: it pauses the brain) (our list lpc\motion\lp1_hm04.lmt as bank 0xE, lp1_leadermot.cpp).
Here: the s223 tour up to s1; members' (2, 0x1n) acts must play bank-0xE motions 0xE19..0xE1C, and nobody stays
stuck in one (the tour still reaches the tutorial Akrid's death)."""
NAME = "s223 squad: members play LP1's hand-signal motions at their acts (2, 0x11..0x16)"
NEEDS = None
TAGS = ("lp1", "s223", "squad8", "handsignals")
XFAIL = None

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _squad3 as Q  # noqa: E402


def run(s):
    seq0 = s.event_seq()
    Q.start(s)
    flags = Q.Flags(s)
    seen = {}

    def look():
        for m in Q.squad(s).get("members", []):
            if m.get("leader") or m.get("vs") or not m.get("unit") or not m.get("awake"):
                continue
            act = s.read("@0x%s+0xB78:u32" % m["unit"]) or 0
            mot = s.read("@0x%s+0x2A4:u32" % m["unit"]) or 0
            if (act & 0xFF) == 2 and ((act >> 8) & 0xFF) >= 0x11:
                seen.setdefault((act >> 8) & 0xFF, set()).add(mot & 0xFFFF)

    Q.walk(s, Q.TO_S1[:8], flags, every=look)
    r = s.call("events", "since", seq0, "--kind", "lp1_log", "--match", "text=*hand signal*", "--limit", "4000")
    notes = [e.get("text", "") for e in r.get("events", [])]
    s.number("hand_signals_logged", len(notes))
    s.check("members asked for LP1 hand signals (CMD B 0x11..0x16)", len(notes) > 0, first=notes[:3])
    mots = sorted({m for v in seen.values() for m in v})
    s.check("their bodies played LP1's motions (bank 0xE, 0xE19..0xE1C) in act (2, 0x1n)",
            seen and all(0xE19 <= m <= 0xE1C for m in mots), acts={hex(k): [hex(m) for m in v] for k, v in seen.items()})
