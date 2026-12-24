r"""The numbers of a failed scenario on both sides (the train tip and main), next to each other (the lead's idea, Turbo3
2026-12-24): a limit that just sits on the edge shows at once. train.py prints this after its main pre-check and after the
confirm runs; by hand, for a train that is over:

  python work\merge\bothsides.py <train id> [scenario ...] [--main TREE] [--tip TREE]     (trees: the 7 letters in the file names)

Example, train 20261224-134117 (limit 0.12):
  lp2_occluders.py, "d22x06 f656: a wall behind the bridge's arch, not a black hole (gap / snow yard > LIMIT)"
      ratio   tip  0.12 FAIL | 0.118 FAIL | 0.157 ok | 0.224 ok     main  0.161 ok | 0.157 ok
      the same tree both passed and failed: the limit is on the edge, or the test isn't steady
"""
import argparse
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DECIMAL = re.compile(r"-?\d+\.\d+")
GOOD = ("PASS", "XPASS", "XFAIL")


def _key(name):
    """The check's name without the measured values some tests write into it (decimals only: s102 / s104 stay apart)"""
    return DECIMAL.sub("#", name or "")


def _show(v):
    if isinstance(v, float):
        return "%g" % round(v, 4)
    if isinstance(v, (list, tuple)):
        return "[%s]" % ", ".join(_show(x) for x in v)
    return str(v)


def _is_number(v):
    if isinstance(v, (list, tuple)):
        return 0 < len(v) <= 4 and all(_is_number(x) and not isinstance(x, (list, tuple)) for x in v)
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def _text(b):
    return (b.decode() if isinstance(b, bytes) else b).strip()


def runs(out, kind, tree, scen):
    """The full results of scen on this tree in the train folder, in the order they ran: [the runner's result]"""
    got = []
    for f in glob.glob(os.path.join(glob.escape(out), "*-%s-%s-*.json" % (kind, tree[:7]))):
        try:
            with open(f, encoding="utf-8") as h:
                stops = json.load(h).get("stops") or []
            t = os.path.getmtime(f)
        except (OSError, ValueError, AttributeError):
            continue
        for st in stops:
            if not any(r.get("scenario") == scen for r in st.get("results") or []):
                continue
            try:     # smoke.py keeps only the verdicts; the runner's own file has the checks
                with open(st.get("json") or "", encoding="utf-8") as h:
                    full = json.load(h).get("results") or []
            except (OSError, ValueError):
                continue
            got += [(t, len(got), r) for r in full if r.get("scenario") == scen]
    return [r for _, _, r in sorted(got, key=lambda x: x[:2])]


def lines(out, kind, tip, main, scens):
    """What the train prints: for each check that failed on either side its numbers in every run of both"""
    text = []
    for scen in scens:
        side = [("tip", runs(out, kind, tip, scen)), ("main", runs(out, kind, main, scen))]
        if not any(r for _, r in side):
            continue
        bad = []       # [key, a name to show], in the order of the test
        for _, rs in side:
            for r in rs:
                for c in r.get("checks") or []:
                    if not c.get("ok") and _key(c.get("name")) not in [b[0] for b in bad]:
                        bad.append((_key(c.get("name")), c.get("name") or "?"))
        for key, name in bad:
            text.append('%s, "%s"' % (scen, name[:150]))
            rows, verdicts = {}, {}
            for s, rs in side:
                for n, r in enumerate(rs):
                    c = next((c for c in r.get("checks") or [] if _key(c.get("name")) == key), None)
                    if c is None:
                        continue
                    ok = bool(c.get("ok"))
                    verdicts.setdefault(s, set()).add(ok)
                    vals = {k: v for k, v in c.items() if k not in ("name", "ok") and _is_number(v)}
                    if "#" in key:
                        vals["in its name"] = " / ".join(DECIMAL.findall(c["name"]))
                    for k, v in (vals or {"": ""}).items():
                        rows.setdefault(k, {}).setdefault(s, []).append(("%s %s" % (_show(v), "ok" if ok else "FAIL")).strip())
            w = max(len(k) for k in rows)
            for k, v in list(rows.items())[:8]:
                text.append("    %-*s  %s" % (w, k, "     ".join(
                    "%s  %s" % (s, " | ".join(v[s]) if s in v else "no run") for s in ("tip", "main"))))
            if any(len(v) == 2 for v in verdicts.values()):
                text.append("    the same tree both passed and failed: the limit is on the edge, or the test isn't steady")
        for s, rs in side:
            for r in rs:
                if r.get("verdict") not in GOOD and not any(not c.get("ok") for c in r.get("checks") or []):
                    text.append("%s, %s: %s %s" % (scen, s, r.get("verdict"), str(r.get("error") or "")[:200]))
    return text


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("train")
    ap.add_argument("scenario", nargs="*")
    ap.add_argument("--kind", default="default")
    ap.add_argument("--main")
    ap.add_argument("--tip")
    a = ap.parse_args()
    sys.path.insert(0, HERE)
    import mergelib as ml
    out = os.path.join(ml.SCRATCH, "train", a.train)
    with open(os.path.join(out, "train.json"), encoding="utf-8") as f:
        t = json.load(f)
    tree = lambda c: _text(ml.git(ml.WORK, "rev-parse", c + "^{tree}"))  # noqa: E731
    tip, base = a.tip or tree(t["tip"]), a.main or tree(t["main"])
    scens = [s if s.endswith(".py") else s + ".py" for s in a.scenario]
    if not scens:
        for f in glob.glob(os.path.join(glob.escape(out), "*-%s-*.json" % a.kind)):
            with open(f, encoding="utf-8") as h:
                scens += [r["scenario"] for st in json.load(h).get("stops") or [] for r in st.get("results") or []
                          if r.get("verdict") not in GOOD]
    text = lines(out, a.kind, tip, base, sorted(set(scens)))
    print("\n".join(text) if text else "nothing failed on %s or %s in %s" % (tip[:7], base[:7], out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
