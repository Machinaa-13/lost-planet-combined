"""Merge a play session's game\\LP2\\rebuild-verify.csv into work\\rebuild\\tracker.csv (and keep the raw results).

verified : no mismatches at all, and >= MIN_SAMPLES samples in >= 2 real situations
           (real = foot-m<n>, aim-m<n>, vs-m<n> with a sane camera mode; not "menu" or start-up garbage)
failed   : any mismatch (first one kept in notes)
rebuilt  : registered and clean, but not enough situations yet
Results accumulate across sessions in work\\rebuild\\verify_history.csv.

  python py/rebuild_merge.py [--session NAME]
"""
import argparse, collections, csv, datetime, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
GAME = os.path.join(os.path.dirname(WORK), "game", "LP2")
RB = os.path.join(WORK, "rebuild")
MIN_SAMPLES = 5
REAL = re.compile(r"^(foot|aim|vs)-m(\d+)$")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--session", default=datetime.datetime.now().strftime("%Y%m%d-%H%M"))
    a = ap.parse_args()
    hist_path = os.path.join(RB, "verify_history.csv")
    hist = list(csv.DictReader(open(hist_path, encoding="utf-8"))) if os.path.exists(hist_path) else []
    hist = [h for h in hist if h["session"] != a.session]
    for r in csv.DictReader(open(os.path.join(GAME, "rebuild-verify.csv"), encoding="utf-8")):
        r["session"] = a.session
        hist.append(r)
    with open(hist_path, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=["session", "function", "address", "situation", "samples", "mismatches", "first_mismatch"])
        w.writeheader()
        w.writerows(hist)

    per = collections.defaultdict(lambda: {"sit": collections.Counter(), "mis": 0, "first": ""})
    for h in hist:
        p = per[h["address"].lower()]
        m = REAL.match(h["situation"])
        if m and int(m.group(2)) < 100:
            p["sit"][h["situation"]] += int(h["samples"])
        if int(h["mismatches"]):
            p["mis"] += int(h["mismatches"])
            p["first"] = p["first"] or h["first_mismatch"]

    tpath = os.path.join(RB, "tracker.csv")
    rows = list(csv.DictReader(open(tpath, encoding="utf-8")))
    counts = collections.Counter()
    for r in rows:
        p = per.get(r["address"].lower())
        if not p:
            continue
        good = sorted(s for s, n in p["sit"].items() if n >= MIN_SAMPLES)
        total = sum(p["sit"].values())
        if p["mis"]:
            r["status"] = "failed"
            r["notes"] = f"{p['mis']} mismatches; first: {p['first']}"
        elif len(good) >= 2:
            r["status"] = "verified"
            r["notes"] = f"{total} samples, 0 mismatches; situations: {', '.join(good)}"
        else:
            r["status"] = "rebuilt"
            r["notes"] = f"{total} samples, 0 mismatches; needs a 2nd situation (have: {', '.join(good) or 'none'})"
        r["source"] = r["source"] or "dll/src/game/ctrl_camera.cpp"
        counts[r["status"]] += 1
    with open(tpath, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    print(dict(counts))
    for r in rows:
        if r["status"] in ("verified", "rebuilt", "failed"):
            print(f"  {r['status']:8} {r['address']} {r['name']}: {r['notes']}")


if __name__ == "__main__":
    main()
