r"""Unit-bank cue counts, LP1 vs ours (Sound5, 2026-11-26): footsteps, class banks, Akrid, weapons, materials.

    python work\lp1ref\unitcues.py <lp1.json> <ours.json> [--stage s223] [--banks MT_,HM_] [--md out.md]

cues.py lists unit banks once per stage ("bank" rows); this counts their requests: LP1's lp1_se_req events (lp1door,
one per bank + request per second for unit sounds) against ours' cue_se (lp1_cuelog.cpp, same rule) of LP1 banks we play
(lpc\<stage>\sound\unit\<BANK>, lpc\voice\sound\<BANK>P) and cue_sev voices of LP2's own unit banks (LP2 names, so
they show up as "LP2 only"). Both files are compare.py outputs (lp1.json / ours.json) or door event dumps.
"""
import argparse, collections, json, os, re, sys

UNIT = re.compile(r"^(AK|HM|VS|WP|SH|MT|PL|EM|NPC)_|_VOICE|^SE_", re.I)


def events(path):
    with open(path) as f:
        d = json.load(f)
    out = []

    def walk(x):
        if isinstance(x, dict):
            if "kind" in x and ("path" in x or "se" in x):
                out.append(x)
            for v in x.values():
                if isinstance(v, (dict, list)):
                    walk(v)
        elif isinstance(x, list):
            for v in x:
                walk(v)
    walk(d)
    return out


def bank_of(p):
    return (p or "").replace("/", "\\").split("\\")[-1].upper()


def lp1_counts(evs):
    c = collections.Counter()
    for e in evs:
        if e.get("kind") != "lp1_se_req":
            continue
        b = bank_of(e.get("path"))
        if UNIT.search(b):
            c[(b, int(e.get("request", -1)))] += 1
    return c


def ours_counts(evs):
    c = collections.Counter()
    for e in evs:
        k, p = e.get("kind"), (e.get("path") or "")
        b = bank_of(p)
        pl = p.lower()
        if k == "cue_se" and ("\\sound\\unit\\" in pl or pl.startswith("lpc\\voice\\")):   # + lp1_ak10's 2D lpc\voice\AK_1000
            if pl.startswith("lpc\\voice\\sound\\") and b.endswith("P"):
                b = b[:-1]
            if UNIT.search(b):
                c[(b, int(e.get("request", -1)))] += 1
        elif k in ("cue_se", "cue_sev") and not pl.startswith("lpc\\") and UNIT.search(b):
            c[("LP2:" + b, int(e.get("request", -1)) if k == "cue_se" else -1)] += 1
    return c


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("lp1")
    ap.add_argument("ours")
    ap.add_argument("--banks", default="")
    ap.add_argument("--md")
    a = ap.parse_args()
    l1, o = lp1_counts(events(a.lp1)), ours_counts(events(a.ours))
    want = [w.strip().upper() for w in a.banks.split(",") if w.strip()]
    keys = sorted(set(l1) | set(o), key=lambda k: (k[0].startswith("LP2:"), k[0], k[1]))
    lines = ["| bank | request | LP1 | ours |", "|---|---|---|---|"]
    tb = collections.defaultdict(lambda: [0, 0])
    for k in keys:
        if want and not any(k[0].replace("LP2:", "").startswith(w) for w in want):
            continue
        lines.append("| %s | %s | %d | %d |" % (k[0], k[1] if k[1] >= 0 else "voice", l1.get(k, 0), o.get(k, 0)))
        tb[k[0]][0] += l1.get(k, 0)
        tb[k[0]][1] += o.get(k, 0)
    lines += ["", "| bank | LP1 | ours |", "|---|---|---|"]
    for b in sorted(tb, key=lambda x: (x.startswith("LP2:"), x)):
        lines.append("| %s | %d | %d |" % (b, tb[b][0], tb[b][1]))
    txt = "\n".join(lines)
    print(txt)
    if a.md:
        with open(a.md, "w") as f:
            f.write(txt + "\n")


if __name__ == "__main__":
    main()
